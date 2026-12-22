#include "ui/window.hpp"
#include "ui/style.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <string>

namespace gnss::ui {

namespace {

std::string escape_markup(const std::string& text) {
    char* escaped = g_markup_escape_text(text.c_str(), static_cast<gssize>(text.size()));
    std::string out(escaped ? escaped : "");
    g_free(escaped);
    return out;
}

std::string format_hover_markup(const core::HoverInfo& info) {
    std::ostringstream oss;
    oss << "<b>" << escape_markup(info.title) << "</b>";
    if (!info.subtitle.empty()) {
        oss << "\n<small>" << escape_markup(info.subtitle) << "</small>";
    }
    if (!info.details.empty()) {
        oss << "\n\n<tt>" << escape_markup(info.details) << "</tt>";
    }
    return oss.str();
}

const char* constellation_css_class(char sys) noexcept {
    switch (sys) {
        case 'G': return "sat-gps";
        case 'R': return "sat-glonass";
        case 'E': return "sat-galileo";
        case 'C': return "sat-beidou";
        default:  return "sat-other";
    }
}

GtkEntry* create_text_entry(const char* placeholder, int min_width = -1) {
    GtkWidget* entry = gtk_entry_new();
    if (placeholder) {
        gtk_entry_set_placeholder_text(GTK_ENTRY(entry), placeholder);
    }
    if (min_width > 0) {
        gtk_widget_set_size_request(entry, min_width, -1);
    }
    gtk_widget_set_cursor_from_name(entry, "text");
    if (GtkEditable* delegate = gtk_editable_get_delegate(GTK_EDITABLE(entry))) {
        gtk_widget_set_cursor_from_name(GTK_WIDGET(delegate), "text");
    }
    return GTK_ENTRY(entry);
}

bool parse_user_timestamp(const char* text, int64_t base_day_start_ns, int64_t& out_ns) {
    if (!text || text[0] == '\0') return false;
    while (*text == ' ' || *text == '\t') ++text;
    if (*text == '\0') return false;

    // 1) Try full date + time: "YYYY-MM-DD HH:MM:SS"
    int y = 0, mo = 0, d = 0, h = 0, mi = 0;
    double s = 0.0;
    if (std::sscanf(text, "%d-%d-%d %d:%d:%lf", &y, &mo, &d, &h, &mi, &s) >= 3) {
        out_ns = rinex::calendar_to_unix_ns(y, mo, d, h, mi, s);
        return true;
    }

    // 2) Time-of-day only: "HH:MM:SS", "HH:MM", or "HH" (anchored to the RINEX file's day)
    h = 0; mi = 0; s = 0.0;
    const int n = std::sscanf(text, "%d:%d:%lf", &h, &mi, &s);
    if (n >= 1) {
        const int64_t offset_ns =
            (static_cast<int64_t>(h) * 3600LL + static_cast<int64_t>(mi) * 60LL) * 1'000'000'000LL
            + static_cast<int64_t>(s * 1e9);
        out_ns = base_day_start_ns + offset_ns;
        return true;
    }
    return false;
}

ActiveFormat detect_file_format(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == ".ems") return ActiveFormat::Ems;
    if (ext == ".csv" || ext == ".dat" || ext == ".txt" || ext == ".tsv") return ActiveFormat::Tabular;
    if (ext == ".h5" || ext == ".hdf5" || ext == ".he5") return ActiveFormat::Hdf5;
    if (ext == ".nav" || (ext.size() == 4 && std::isdigit(static_cast<unsigned char>(ext[1])) &&
                          std::isdigit(static_cast<unsigned char>(ext[2])) &&
                          (ext[3] == 'n' || ext[3] == 'g' || ext[3] == 'p' || ext[3] == 'l'))) {
        return ActiveFormat::RinexNav;
    }
    return ActiveFormat::RinexObs;
}

/// Try to parse a user bound as a 1-based epoch/record index (e.g. "#150" or "150").
/// Returns false if the string looks like a timestamp (contains ':' or '-').
bool try_parse_epoch_number(const char* text, size_t& out_1based) noexcept {
    if (!text) return false;
    while (*text == ' ' || *text == '\t') ++text;
    if (*text == '\0') return false;
    if (std::strchr(text, ':') != nullptr || std::strchr(text, '-') != nullptr) {
        return false;
    }
    if (*text == '#') ++text;
    while (*text == ' ' || *text == '\t') ++text;
    char* end = nullptr;
    const long v = std::strtol(text, &end, 10);
    if (end == text || v <= 0) return false;
    while (*end == ' ' || *end == '\t') ++end;
    if (*end != '\0') return false;
    out_1based = static_cast<size_t>(v);
    return true;
}

std::vector<std::string> split_comma_tokens(const char* text) {
    std::vector<std::string> out;
    if (!text) return out;
    std::string cur;
    auto flush = [&]() {
        size_t s = 0;
        while (s < cur.size() && std::isspace(static_cast<unsigned char>(cur[s]))) ++s;
        size_t e = cur.size();
        while (e > s && std::isspace(static_cast<unsigned char>(cur[e - 1]))) --e;
        if (e > s) out.push_back(cur.substr(s, e - s));
        cur.clear();
    };
    for (const char* p = text; *p != '\0'; ++p) {
        if (*p == ',' || *p == ';') flush();
        else cur.push_back(*p);
    }
    flush();
    return out;
}

const char* color_tag_to_obs_css(core::ColorTag tag) noexcept {
    switch (tag) {
        case core::ColorTag::ObsPseudorange:  return "obs-pseudorange";
        case core::ColorTag::ObsCarrierPhase: return "obs-phase";
        case core::ColorTag::ObsDoppler:      return "obs-doppler";
        case core::ColorTag::ObsSnr:          return "obs-snr";
        case core::ColorTag::Warning:         return "obs-warning";
        case core::ColorTag::Muted:           return "obs-muted";
        default:                              return "";
    }
}

struct EpochCardWidgets;

struct ObsCellWidgets {
    GtkWidget* label = nullptr;
    EpochCardWidgets* card = nullptr;
    size_t sat_idx = 0;
    size_t slot_idx = 0;
    const char* color_class = "";
};

struct SatRowWidgets {
    GtkWidget* row_box = nullptr;
    GtkWidget* badge = nullptr;
    const char* badge_class = "";
    std::vector<std::unique_ptr<ObsCellWidgets>> cells;
};

struct TabCellWidgets {
    GtkWidget* label = nullptr;
    EpochCardWidgets* card = nullptr;
    size_t col_idx = 0;
    bool is_file_b = false;
    const char* color_class = "";
};

struct DiffHeaderClickData {
    MainWindow* win;
    bool is_file_b;
    int col_idx;
};

void on_diff_hdr_btn_clicked(GtkButton*, gpointer user_data) {
    auto* d = static_cast<DiffHeaderClickData*>(user_data);
    d->win->on_diff_header_clicked(d->is_file_b, d->col_idx);
}

void destroy_diff_hdr_data(gpointer data, GClosure*) {
    delete static_cast<DiffHeaderClickData*>(data);
}

/// Pooled widgets owned by a single recycled GtkListItem.
/// Reused across bind() calls so fast scrollbar dragging allocates ZERO widgets.
struct EpochCardWidgets {
    MainWindow* win = nullptr;
    GtkWidget* card = nullptr;
    GtkWidget* ep_label = nullptr;
    size_t epoch_idx = 0;
    bool flag_warning = false;
    std::vector<SatRowWidgets> sat_rows;

    // Pooled EMS single-line row + inline drop-down drawer widgets
    GtkWidget* ems_box = nullptr;
    GtkWidget* ems_prn_badge = nullptr;
    GtkWidget* ems_mt_badge = nullptr;
    GtkWidget* ems_hex_label = nullptr;
    const char* ems_mt_class = "";

    GtkWidget* ems_dropdown = nullptr;
    GtkWidget* ems_dropdown_title = nullptr;
    GtkWidget* ems_dropdown_body = nullptr;

    // Pooled Tabular / HDF5 / KDiff side-by-side single-line row widgets
    GtkWidget* tab_box = nullptr;
    GtkWidget* tab_row_num = nullptr;
    GtkWidget* tab_a_box = nullptr;
    GtkWidget* diff_divider = nullptr;
    GtkWidget* tab_b_box = nullptr;
    std::vector<std::unique_ptr<TabCellWidgets>> tab_cells;
    std::vector<std::unique_ptr<TabCellWidgets>> tab_cells_b;
};

void destroy_card_widgets(gpointer data) {
    delete static_cast<EpochCardWidgets*>(data);
}

gboolean on_epoch_query_tooltip(
    GtkWidget*, int, int, gboolean, GtkTooltip* tooltip, gpointer user_data) {
    auto* card = static_cast<EpochCardWidgets*>(user_data);
    if (!card->win->hover_enabled()) return FALSE;
    if (card->win->active_format() == ActiveFormat::RinexObs && card->win->rinex_index()) {
        const core::HoverInfo info = card->win->rinex_index()->describe_epoch(card->epoch_idx);
        gtk_tooltip_set_markup(tooltip, format_hover_markup(info).c_str());
        return TRUE;
    }
    if (card->win->active_format() == ActiveFormat::RinexNav && card->win->rinex_nav_index()) {
        const core::HoverInfo info = card->win->rinex_nav_index()->describe_record_header(card->epoch_idx);
        gtk_tooltip_set_markup(tooltip, format_hover_markup(info).c_str());
        return TRUE;
    }
    if (card->win->active_format() == ActiveFormat::Ems && card->win->ems_index()) {
        const core::HoverInfo info = card->win->ems_index()->describe_message_header(card->epoch_idx);
        gtk_tooltip_set_markup(tooltip, format_hover_markup(info).c_str());
        return TRUE;
    }
    return FALSE;
}

void update_ems_dropdown_widget(EpochCardWidgets* card) {
    if (!card->win->ems_index()) return;
    const bool expanded = card->win->is_ems_row_expanded(card->epoch_idx);
    if (!expanded) {
        gtk_widget_set_visible(card->ems_dropdown, FALSE);
        return;
    }
    const auto* msg = card->win->ems_index()->read_message(card->epoch_idx);
    if (!msg) return;
    const core::HoverInfo info = card->win->ems_index()->describe_hex250(*msg);
    const std::string title_line = info.title + "   —   " + info.subtitle;
    gtk_label_set_text(GTK_LABEL(card->ems_dropdown_title), title_line.c_str());
    gtk_label_set_text(GTK_LABEL(card->ems_dropdown_body), info.details.c_str());
    gtk_widget_set_visible(card->ems_dropdown, TRUE);
}

void on_epoch_clicked(GtkGestureClick*, int, double, double, gpointer user_data) {
    auto* card = static_cast<EpochCardWidgets*>(user_data);
    if (card->win->active_format() == ActiveFormat::RinexObs && card->win->rinex_index()) {
        card->win->show_inspector(card->win->rinex_index()->describe_epoch(card->epoch_idx));
    } else if (card->win->active_format() == ActiveFormat::RinexNav && card->win->rinex_nav_index()) {
        card->win->show_inspector(card->win->rinex_nav_index()->describe_record_header(card->epoch_idx));
    } else if (card->win->active_format() == ActiveFormat::Ems && card->win->ems_index()) {
        // In EMS mode, toggle the inline drop-down drawer right below the row!
        card->win->toggle_ems_row_expanded(card->epoch_idx);
        update_ems_dropdown_widget(card);
    }
}

gboolean on_obs_query_tooltip(
    GtkWidget*, int, int, gboolean, GtkTooltip* tooltip, gpointer user_data) {
    auto* cell = static_cast<ObsCellWidgets*>(user_data);
    if (!cell->card->win->hover_enabled()) return FALSE;
    if (cell->card->win->active_format() == ActiveFormat::RinexObs && cell->card->win->rinex_index()) {
        const auto* ep = cell->card->win->rinex_index()->read_epoch(cell->card->epoch_idx);
        if (!ep) return FALSE;
        const core::HoverInfo info = cell->card->win->rinex_index()->describe_observable(*ep, cell->sat_idx, cell->slot_idx);
        gtk_tooltip_set_markup(tooltip, format_hover_markup(info).c_str());
        return TRUE;
    }
    if (cell->card->win->active_format() == ActiveFormat::RinexNav && cell->card->win->rinex_nav_index()) {
        const auto* rec = cell->card->win->rinex_nav_index()->read_record(cell->card->epoch_idx);
        if (!rec) return FALSE;
        const core::HoverInfo info = cell->card->win->rinex_nav_index()->describe_param(*rec, cell->slot_idx);
        gtk_tooltip_set_markup(tooltip, format_hover_markup(info).c_str());
        return TRUE;
    }
    return FALSE;
}

void on_obs_clicked(GtkGestureClick*, int, double, double, gpointer user_data) {
    auto* cell = static_cast<ObsCellWidgets*>(user_data);
    if (cell->card->win->active_format() == ActiveFormat::RinexObs && cell->card->win->rinex_index()) {
        const auto* ep = cell->card->win->rinex_index()->read_epoch(cell->card->epoch_idx);
        if (!ep) return;
        cell->card->win->show_inspector(
            cell->card->win->rinex_index()->describe_observable(*ep, cell->sat_idx, cell->slot_idx));
    } else if (cell->card->win->active_format() == ActiveFormat::RinexNav && cell->card->win->rinex_nav_index()) {
        const auto* rec = cell->card->win->rinex_nav_index()->read_record(cell->card->epoch_idx);
        if (!rec) return;
        cell->card->win->show_inspector(
            cell->card->win->rinex_nav_index()->describe_param(*rec, cell->slot_idx));
    }
}

gboolean on_ems_hex_query_tooltip(
    GtkWidget*, int, int, gboolean, GtkTooltip* tooltip, gpointer user_data) {
    auto* card = static_cast<EpochCardWidgets*>(user_data);
    if (!card->win->hover_enabled() || !card->win->ems_index()) return FALSE;
    const auto* msg = card->win->ems_index()->read_message(card->epoch_idx);
    if (!msg) return FALSE;
    const core::HoverInfo info = card->win->ems_index()->describe_hex250(*msg);
    gtk_tooltip_set_markup(tooltip, format_hover_markup(info).c_str());
    return TRUE;
}

void on_ems_hex_clicked(GtkGestureClick*, int, double, double, gpointer user_data) {
    auto* card = static_cast<EpochCardWidgets*>(user_data);
    if (!card->win->ems_index()) return;
    card->win->toggle_ems_row_expanded(card->epoch_idx);
    update_ems_dropdown_widget(card);
}

core::HoverInfo describe_tab_cell_on_demand(TabCellWidgets* cell) {
    auto* win = cell->card->win;
    const size_t r = cell->card->epoch_idx;
    if (win->active_format() == ActiveFormat::Tabular && win->tabular_index()) {
        if (const auto* row = win->tabular_index()->read_row(r)) {
            return win->tabular_index()->describe_cell(*row, cell->col_idx);
        }
    } else if (win->active_format() == ActiveFormat::Hdf5 && win->hdf5_reader()) {
        if (const auto* row = win->hdf5_reader()->read_row(r)) {
            return win->hdf5_reader()->describe_cell(*row, cell->col_idx);
        }
    } else if (win->active_format() == ActiveFormat::Diff && win->diff_engine()) {
        const auto sbs = win->diff_engine()->compare_side_by_side_row(r);
        return win->diff_engine()->describe_side_by_side_cell(sbs, cell->is_file_b, cell->col_idx);
    }
    return {};
}

gboolean on_tab_cell_query_tooltip(
    GtkWidget*, int, int, gboolean, GtkTooltip* tooltip, gpointer user_data) {
    auto* cell = static_cast<TabCellWidgets*>(user_data);
    if (!cell->card->win->hover_enabled()) return FALSE;
    const core::HoverInfo info = describe_tab_cell_on_demand(cell);
    if (info.title.empty()) return FALSE;
    gtk_tooltip_set_markup(tooltip, format_hover_markup(info).c_str());
    return TRUE;
}

void on_tab_cell_clicked(GtkGestureClick*, int, double, double, gpointer user_data) {
    auto* cell = static_cast<TabCellWidgets*>(user_data);
    const core::HoverInfo info = describe_tab_cell_on_demand(cell);
    if (!info.title.empty()) {
        cell->card->win->show_inspector(info);
    }
}

const char* quick_obs_css_class(
    char obs_type_char, bool present, uint8_t lli) noexcept {
    if (!present) return "obs-muted";
    if (lli != 0) return "obs-warning";
    switch (obs_type_char) {
        case 'C': return "obs-pseudorange";
        case 'L': return "obs-phase";
        case 'D': return "obs-doppler";
        case 'S': return "obs-snr";
        default:  return "";
    }
}

struct ProgressPayload {
    MainWindow* win;
    double fraction;
};

struct IndexDonePayload {
    MainWindow* win;
    ActiveFormat format;
    std::unique_ptr<rinex::RinexObsIndex> rinex_index;
    std::unique_ptr<rinex::RinexNavIndex> rinex_nav_index;
    std::unique_ptr<ems::EmsIndex> ems_index;
    std::unique_ptr<tabular::TabularIndex> tabular_index;
    std::unique_ptr<hdf5::Hdf5Reader> hdf5_reader;
    std::unique_ptr<diff::TabularDiff> diff_engine;
    diff::DiffConfig diff_cfg;
    std::filesystem::path path;
    std::filesystem::path path_b;
    bool ok;
    std::string error;
};

} // namespace

MainWindow::MainWindow(AdwApplication* app) {
    window_ = ADW_APPLICATION_WINDOW(adw_application_window_new(GTK_APPLICATION(app)));
    gtk_window_set_default_size(GTK_WINDOW(window_), 1280, 820);

    // Register local hicolor icon path so the SVG logo works both uninstalled and installed.
    GdkDisplay* display = gdk_display_get_default();
    if (display) {
        GtkIconTheme* theme = gtk_icon_theme_get_for_display(display);
#ifdef GNSS_ICON_DIR
        gtk_icon_theme_add_search_path(theme, GNSS_ICON_DIR);
#endif
    }
    gtk_window_set_default_icon_name("org.gnss.Viewer");
    gtk_window_set_icon_name(GTK_WINDOW(window_), "org.gnss.Viewer");

    // Load GNOME Light/Dark-aware CSS theme.
    GtkCssProvider* css = gtk_css_provider_new();
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(css, kAppCss);
#else
    gtk_css_provider_load_from_data(css, kAppCss, -1);
#endif
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    model_ = gnss_epoch_list_model_new();
    build_ui();
}

MainWindow::~MainWindow() {
    cancel_indexing_.store(true, std::memory_order_relaxed);
    if (index_thread_.joinable()) {
        index_thread_.join();
    }
    if (model_) {
        g_object_unref(model_);
    }
}

void MainWindow::present() {
    gtk_window_present(GTK_WINDOW(window_));
}

void MainWindow::build_ui() {
    GtkWidget* main_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    // ---- Header Bar ----
    GtkWidget* header_bar = adw_header_bar_new();
    title_widget_ = ADW_WINDOW_TITLE(adw_window_title_new("GNSS & Data Viewer", "Home"));
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header_bar), GTK_WIDGET(title_widget_));

    GtkWidget* home_btn = gtk_button_new_with_label("Home");
    gtk_widget_set_cursor_from_name(home_btn, "pointer");
    g_signal_connect(home_btn, "clicked", G_CALLBACK(&MainWindow::on_home_clicked), this);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header_bar), home_btn);

    GtkWidget* open_btn = gtk_button_new_with_label("Open File");
    gtk_widget_set_cursor_from_name(open_btn, "pointer");
    gtk_widget_add_css_class(open_btn, "suggested-action");
    g_signal_connect(open_btn, "clicked", G_CALLBACK(&MainWindow::on_open_clicked), this);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header_bar), open_btn);

    GtkWidget* color_btn = gtk_toggle_button_new_with_label("Colors");
    gtk_widget_set_cursor_from_name(color_btn, "pointer");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(color_btn), TRUE);
    g_signal_connect(color_btn, "toggled", G_CALLBACK(&MainWindow::on_colors_toggled), this);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header_bar), color_btn);

    GtkWidget* hover_btn = gtk_toggle_button_new_with_label("Hover");
    gtk_widget_set_cursor_from_name(hover_btn, "pointer");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(hover_btn), TRUE);
    g_signal_connect(hover_btn, "toggled", G_CALLBACK(&MainWindow::on_hover_toggled), this);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header_bar), hover_btn);

    gtk_box_append(GTK_BOX(main_vbox), header_bar);

    // ---- Progress Bar (hidden unless indexing) ----
    progress_bar_ = GTK_PROGRESS_BAR(gtk_progress_bar_new());
    gtk_widget_set_visible(GTK_WIDGET(progress_bar_), FALSE);
    gtk_box_append(GTK_BOX(main_vbox), GTK_WIDGET(progress_bar_));

    // ---- Page Stack: "home" (operator launcher) vs "viewer" ----
    page_stack_ = gtk_stack_new();
    gtk_widget_set_vexpand(page_stack_, TRUE);
    gtk_widget_add_css_class(page_stack_, "colors-enabled");
    content_root_ = page_stack_;

    gtk_stack_add_named(GTK_STACK(page_stack_), build_home_page(), "home");

    // ---- Viewer Page (Time-Frame Bar + Stats Bar + Virtualized List + Inspector) ----
    viewer_page_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    tf_bar_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(tf_bar_, "timeframe-bar");

    start_time_entry_ = create_text_entry("Start: HH:MM:SS or #", 142);
    g_signal_connect(start_time_entry_, "activate", G_CALLBACK(&MainWindow::on_filter_activate), this);

    end_time_entry_ = create_text_entry("End: HH:MM:SS or #", 142);
    g_signal_connect(end_time_entry_, "activate", G_CALLBACK(&MainWindow::on_filter_activate), this);

    GtkWidget* filter_btn = gtk_button_new_with_label("Apply");
    gtk_widget_set_cursor_from_name(filter_btn, "pointer");
    g_signal_connect(filter_btn, "clicked", G_CALLBACK(&MainWindow::on_filter_clicked), this);

    GtkWidget* reset_btn = gtk_button_new_with_label("Reset");
    gtk_widget_set_cursor_from_name(reset_btn, "pointer");
    g_signal_connect(reset_btn, "clicked", G_CALLBACK(&MainWindow::on_reset_clicked), this);

    jump_epoch_entry_ = create_text_entry("Epoch #", 84);
    g_signal_connect(jump_epoch_entry_, "activate", G_CALLBACK(&MainWindow::on_jump_activate), this);

    GtkWidget* jump_btn = gtk_button_new_with_label("Go");
    gtk_widget_set_cursor_from_name(jump_btn, "pointer");
    g_signal_connect(jump_btn, "clicked", G_CALLBACK(&MainWindow::on_jump_clicked), this);

    const char* const constellations[] = {"All Constellations", "G (GPS)", "R (GLONASS)", "E (Galileo)", "C (BeiDou)", "J (QZSS)", nullptr};
    constellation_dropdown_ = GTK_DROP_DOWN(gtk_drop_down_new_from_strings(constellations));
    gtk_widget_set_cursor_from_name(GTK_WIDGET(constellation_dropdown_), "pointer");
    g_signal_connect(constellation_dropdown_, "notify::selected", G_CALLBACK(&MainWindow::on_constellation_changed), this);

    sat_filter_entry_ = create_text_entry("Sats: G01,E05", 130);
    g_signal_connect(sat_filter_entry_, "activate", G_CALLBACK(&MainWindow::on_sat_filter_activate), this);

    gtk_box_append(GTK_BOX(tf_bar_), GTK_WIDGET(start_time_entry_));
    gtk_box_append(GTK_BOX(tf_bar_), GTK_WIDGET(end_time_entry_));
    gtk_box_append(GTK_BOX(tf_bar_), filter_btn);
    gtk_box_append(GTK_BOX(tf_bar_), reset_btn);
    gtk_box_append(GTK_BOX(tf_bar_), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    gtk_box_append(GTK_BOX(tf_bar_), GTK_WIDGET(jump_epoch_entry_));
    gtk_box_append(GTK_BOX(tf_bar_), jump_btn);
    gtk_box_append(GTK_BOX(tf_bar_), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    gtk_box_append(GTK_BOX(tf_bar_), GTK_WIDGET(constellation_dropdown_));
    gtk_box_append(GTK_BOX(tf_bar_), GTK_WIDGET(sat_filter_entry_));
    gtk_box_append(GTK_BOX(viewer_page_), tf_bar_);

    // ---- Data / HDF5 / KDiff Toolbar (visible in Tabular, HDF5, and Diff modes) ----
    data_bar_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(data_bar_, "timeframe-bar");
    gtk_widget_set_visible(data_bar_, FALSE);

    const char* const empty_ds[] = {"(No dataset)", nullptr};
    hdf5_ds_dropdown_ = GTK_DROP_DOWN(gtk_drop_down_new_from_strings(empty_ds));
    gtk_widget_set_visible(GTK_WIDGET(hdf5_ds_dropdown_), FALSE);
    g_signal_connect(hdf5_ds_dropdown_, "notify::selected", G_CALLBACK(&MainWindow::on_hdf5_dataset_changed), this);

    data_jump_entry_ = create_text_entry("Row #", 84);
    g_signal_connect(data_jump_entry_, "activate", G_CALLBACK(&MainWindow::on_data_jump_activate), this);

    GtkWidget* data_jump_btn = gtk_button_new_with_label("Go");
    gtk_widget_set_cursor_from_name(data_jump_btn, "pointer");
    g_signal_connect(data_jump_btn, "clicked", G_CALLBACK(&MainWindow::on_data_jump_clicked), this);

    diff_controls_box_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_visible(diff_controls_box_, FALSE);

    diff_cols_entry_ = create_text_entry("Cols: all or a,b", 140);
    g_signal_connect(diff_cols_entry_, "activate", G_CALLBACK(&MainWindow::on_diff_apply_activate), this);

    diff_start_entry_ = create_text_entry("Row start", 80);
    g_signal_connect(diff_start_entry_, "activate", G_CALLBACK(&MainWindow::on_diff_apply_activate), this);

    diff_end_entry_ = create_text_entry("Row end", 80);
    g_signal_connect(diff_end_entry_, "activate", G_CALLBACK(&MainWindow::on_diff_apply_activate), this);

    diff_tol_entry_ = create_text_entry("Tol: 0", 74);
    g_signal_connect(diff_tol_entry_, "activate", G_CALLBACK(&MainWindow::on_diff_apply_activate), this);

    diff_only_chk_ = GTK_CHECK_BUTTON(gtk_check_button_new_with_label("Only Diffs"));
    gtk_widget_set_cursor_from_name(GTK_WIDGET(diff_only_chk_), "pointer");

    GtkWidget* diff_apply_btn = gtk_button_new_with_label("Apply Diff");
    gtk_widget_set_cursor_from_name(diff_apply_btn, "pointer");
    g_signal_connect(diff_apply_btn, "clicked", G_CALLBACK(&MainWindow::on_diff_apply_clicked), this);

    GtkWidget* diff_clear_pairs_btn = gtk_button_new_with_label("Clear Pairs");
    gtk_widget_set_cursor_from_name(diff_clear_pairs_btn, "pointer");
    g_signal_connect(diff_clear_pairs_btn, "clicked", G_CALLBACK(&MainWindow::on_diff_clear_pairs_clicked), this);

    diff_pair_hint_lbl_ = GTK_LABEL(gtk_label_new("Click A header → B header to pair"));
    gtk_widget_add_css_class(GTK_WIDGET(diff_pair_hint_lbl_), "stats-item");

    gtk_box_append(GTK_BOX(diff_controls_box_), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    gtk_box_append(GTK_BOX(diff_controls_box_), GTK_WIDGET(diff_cols_entry_));
    gtk_box_append(GTK_BOX(diff_controls_box_), GTK_WIDGET(diff_start_entry_));
    gtk_box_append(GTK_BOX(diff_controls_box_), GTK_WIDGET(diff_end_entry_));
    gtk_box_append(GTK_BOX(diff_controls_box_), GTK_WIDGET(diff_tol_entry_));
    gtk_box_append(GTK_BOX(diff_controls_box_), GTK_WIDGET(diff_only_chk_));
    gtk_box_append(GTK_BOX(diff_controls_box_), diff_apply_btn);
    gtk_box_append(GTK_BOX(diff_controls_box_), diff_clear_pairs_btn);
    gtk_box_append(GTK_BOX(diff_controls_box_), GTK_WIDGET(diff_pair_hint_lbl_));

    gtk_box_append(GTK_BOX(data_bar_), GTK_WIDGET(hdf5_ds_dropdown_));
    gtk_box_append(GTK_BOX(data_bar_), GTK_WIDGET(data_jump_entry_));
    gtk_box_append(GTK_BOX(data_bar_), data_jump_btn);
    gtk_box_append(GTK_BOX(data_bar_), diff_controls_box_);
    gtk_box_append(GTK_BOX(viewer_page_), data_bar_);

    // ---- Top Stats Summary Bar (hidden until file is loaded) ----
    stats_bar_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(stats_bar_, "stats-bar");
    gtk_widget_set_visible(stats_bar_, FALSE);

    stats_first_lbl_ = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(stats_first_lbl_), "stats-item");
    stats_last_lbl_ = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(stats_last_lbl_), "stats-item");
    stats_rate_lbl_ = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(stats_rate_lbl_), "stats-item");
    stats_missing_lbl_ = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(stats_missing_lbl_), "stats-item");

    stats_sats_btn_ = GTK_BUTTON(gtk_button_new_with_label("Stats & Satellites"));
    gtk_widget_set_cursor_from_name(GTK_WIDGET(stats_sats_btn_), "pointer");
    g_signal_connect(stats_sats_btn_, "clicked", G_CALLBACK(&MainWindow::on_stats_clicked), this);

    gtk_box_append(GTK_BOX(stats_bar_), GTK_WIDGET(stats_first_lbl_));
    gtk_box_append(GTK_BOX(stats_bar_), GTK_WIDGET(stats_last_lbl_));
    gtk_box_append(GTK_BOX(stats_bar_), GTK_WIDGET(stats_rate_lbl_));
    gtk_box_append(GTK_BOX(stats_bar_), GTK_WIDGET(stats_missing_lbl_));
    gtk_box_append(GTK_BOX(stats_bar_), GTK_WIDGET(stats_sats_btn_));
    gtk_box_append(GTK_BOX(viewer_page_), stats_bar_);

    // ---- Column Header Strip (for Tabular / HDF5 / KDiff) ----
    col_header_bar_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_add_css_class(col_header_bar_, "col-header-bar");
    gtk_widget_set_visible(col_header_bar_, FALSE);
    gtk_box_append(GTK_BOX(viewer_page_), col_header_bar_);

    // Virtualized ListView backed by GnssEpochListModel
    GtkListItemFactory* factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "setup", G_CALLBACK(&MainWindow::on_factory_setup), this);
    g_signal_connect(factory, "bind", G_CALLBACK(&MainWindow::on_factory_bind), this);
    g_signal_connect(factory, "unbind", G_CALLBACK(&MainWindow::on_factory_unbind), this);

    GtkNoSelection* selection = gtk_no_selection_new(G_LIST_MODEL(g_object_ref(model_)));
    list_view_ = gtk_list_view_new(GTK_SELECTION_MODEL(selection), factory);

    scrolled_window_ = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled_window_), list_view_);
    gtk_widget_set_hexpand(scrolled_window_, TRUE);
    gtk_widget_set_vexpand(scrolled_window_, TRUE);

    // ---- Right-Hand Click-to-Inspect Side Panel (resizable via GtkPaned) ----
    inspector_pane_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(inspector_pane_, "inspector-pane");
    gtk_widget_set_size_request(inspector_pane_, 220, -1);
    gtk_widget_set_hexpand(inspector_pane_, FALSE);
    gtk_widget_set_visible(inspector_pane_, FALSE);

    GtkWidget* insp_top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(insp_top, "inspector-header");
    GtkWidget* insp_hdr_lbl = gtk_label_new("INSPECTOR");
    gtk_label_set_xalign(GTK_LABEL(insp_hdr_lbl), 0.0f);
    gtk_widget_set_hexpand(insp_hdr_lbl, TRUE);
    GtkWidget* close_insp_btn = gtk_button_new_with_label("×");
    gtk_widget_set_cursor_from_name(close_insp_btn, "pointer");
    g_signal_connect(close_insp_btn, "clicked", G_CALLBACK(&MainWindow::on_inspector_close_clicked), this);
    gtk_box_append(GTK_BOX(insp_top), insp_hdr_lbl);
    gtk_box_append(GTK_BOX(insp_top), close_insp_btn);

    GtkWidget* insp_body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);

    inspector_title_ = GTK_LABEL(gtk_label_new(""));
    gtk_label_set_xalign(inspector_title_, 0.0f);
    gtk_label_set_wrap(inspector_title_, TRUE);
    gtk_label_set_wrap_mode(inspector_title_, PANGO_WRAP_WORD_CHAR);
    gtk_label_set_selectable(inspector_title_, TRUE);
    gtk_widget_add_css_class(GTK_WIDGET(inspector_title_), "inspector-title");

    inspector_subtitle_ = GTK_LABEL(gtk_label_new(""));
    gtk_label_set_xalign(inspector_subtitle_, 0.0f);
    gtk_label_set_wrap(inspector_subtitle_, TRUE);
    gtk_label_set_wrap_mode(inspector_subtitle_, PANGO_WRAP_WORD_CHAR);
    gtk_label_set_selectable(inspector_subtitle_, TRUE);
    gtk_widget_add_css_class(GTK_WIDGET(inspector_subtitle_), "inspector-subtitle");

    inspector_details_ = GTK_LABEL(gtk_label_new(""));
    gtk_label_set_xalign(inspector_details_, 0.0f);
    gtk_label_set_wrap(inspector_details_, TRUE);
    gtk_label_set_wrap_mode(inspector_details_, PANGO_WRAP_WORD_CHAR);
    gtk_label_set_selectable(inspector_details_, TRUE);
    gtk_widget_add_css_class(GTK_WIDGET(inspector_details_), "inspector-details");

    gtk_box_append(GTK_BOX(insp_body), GTK_WIDGET(inspector_title_));
    gtk_box_append(GTK_BOX(insp_body), GTK_WIDGET(inspector_subtitle_));
    gtk_box_append(GTK_BOX(insp_body), GTK_WIDGET(inspector_details_));

    GtkWidget* insp_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(insp_scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(insp_scroll), insp_body);
    gtk_widget_set_vexpand(insp_scroll, TRUE);

    gtk_box_append(GTK_BOX(inspector_pane_), insp_top);
    gtk_box_append(GTK_BOX(inspector_pane_), insp_scroll);

    workspace_paned_ = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_vexpand(workspace_paned_, TRUE);
    gtk_paned_set_start_child(GTK_PANED(workspace_paned_), scrolled_window_);
    gtk_paned_set_resize_start_child(GTK_PANED(workspace_paned_), TRUE);
    gtk_paned_set_shrink_start_child(GTK_PANED(workspace_paned_), TRUE);
    gtk_paned_set_end_child(GTK_PANED(workspace_paned_), inspector_pane_);
    gtk_paned_set_resize_end_child(GTK_PANED(workspace_paned_), FALSE);
    gtk_paned_set_shrink_end_child(GTK_PANED(workspace_paned_), FALSE);
    gtk_paned_set_wide_handle(GTK_PANED(workspace_paned_), TRUE);
    gtk_box_append(GTK_BOX(viewer_page_), workspace_paned_);

    gtk_stack_add_named(GTK_STACK(page_stack_), viewer_page_, "viewer");
    gtk_stack_set_visible_child_name(GTK_STACK(page_stack_), "home");

    gtk_box_append(GTK_BOX(main_vbox), page_stack_);
    adw_application_window_set_content(window_, main_vbox);
}

GtkWidget* MainWindow::build_home_page() {
    GtkWidget* outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_halign(outer, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(outer, GTK_ALIGN_CENTER);

    GtkWidget* card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(card, "home-card");

    GtkWidget* title = gtk_label_new("GNSS & DATA VIEWER");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_widget_add_css_class(title, "home-title");

    GtkWidget* subtitle = gtk_label_new("Select a GNSS, Tabular (.csv/.dat/.txt), HDF5, or KDiff comparison.");
    gtk_label_set_xalign(GTK_LABEL(subtitle), 0.0f);
    gtk_widget_add_css_class(subtitle, "home-subtitle");

    gtk_box_append(GTK_BOX(card), title);
    gtk_box_append(GTK_BOX(card), subtitle);

    // ---- Section 1: Dataset ----
    GtkWidget* sec1 = gtk_label_new("1. DATASET");
    gtk_label_set_xalign(GTK_LABEL(sec1), 0.0f);
    gtk_widget_add_css_class(sec1, "home-section");
    gtk_box_append(GTK_BOX(card), sec1);

    GtkWidget* type_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* type_lbl = gtk_label_new("Mode / Type:");
    gtk_label_set_xalign(GTK_LABEL(type_lbl), 0.0f);
    gtk_widget_add_css_class(type_lbl, "home-label");
    const char* const types[] = {
        "Auto-Detect",
        "RINEX Observation (.rnx / .obs)",
        "RINEX Navigation (.nav / .rnx)",
        "EGNOS Message Server (.ems)",
        "Tabular Output (.csv / .dat / .txt)",
        "HDF5 Dataset (.h5 / .hdf5)",
        "Compare Two Files (KDiff)",
        nullptr
    };
    home_type_dropdown_ = GTK_DROP_DOWN(gtk_drop_down_new_from_strings(types));
    gtk_widget_set_hexpand(GTK_WIDGET(home_type_dropdown_), TRUE);
    g_signal_connect(home_type_dropdown_, "notify::selected", G_CALLBACK(&MainWindow::on_home_type_changed), this);
    gtk_box_append(GTK_BOX(type_row), type_lbl);
    gtk_box_append(GTK_BOX(type_row), GTK_WIDGET(home_type_dropdown_));
    gtk_box_append(GTK_BOX(card), type_row);

    GtkWidget* path_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* path_lbl = gtk_label_new("File A / Path:");
    gtk_label_set_xalign(GTK_LABEL(path_lbl), 0.0f);
    gtk_widget_add_css_class(path_lbl, "home-label");
    home_path_entry_ = create_text_entry("/path/to/file.rnx, .ems, .csv, .dat, .h5");
    gtk_widget_set_hexpand(GTK_WIDGET(home_path_entry_), TRUE);
    GtkWidget* browse_btn = gtk_button_new_with_label("Browse...");
    gtk_widget_set_cursor_from_name(browse_btn, "pointer");
    g_signal_connect(browse_btn, "clicked", G_CALLBACK(&MainWindow::on_home_browse_clicked), this);
    gtk_box_append(GTK_BOX(path_row), path_lbl);
    gtk_box_append(GTK_BOX(path_row), GTK_WIDGET(home_path_entry_));
    gtk_box_append(GTK_BOX(path_row), browse_btn);
    gtk_box_append(GTK_BOX(card), path_row);

    // File B row (visible only in KDiff mode)
    home_path_b_row_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_visible(home_path_b_row_, FALSE);
    GtkWidget* path_b_lbl = gtk_label_new("File B (Diff):");
    gtk_label_set_xalign(GTK_LABEL(path_b_lbl), 0.0f);
    gtk_widget_add_css_class(path_b_lbl, "home-label");
    home_path_b_entry_ = create_text_entry("/path/to/second_file.csv or .dat");
    gtk_widget_set_hexpand(GTK_WIDGET(home_path_b_entry_), TRUE);
    GtkWidget* browse_b_btn = gtk_button_new_with_label("Browse...");
    gtk_widget_set_cursor_from_name(browse_b_btn, "pointer");
    g_signal_connect(browse_b_btn, "clicked", G_CALLBACK(&MainWindow::on_home_browse_b_clicked), this);
    gtk_box_append(GTK_BOX(home_path_b_row_), path_b_lbl);
    gtk_box_append(GTK_BOX(home_path_b_row_), GTK_WIDGET(home_path_b_entry_));
    gtk_box_append(GTK_BOX(home_path_b_row_), browse_b_btn);
    gtk_box_append(GTK_BOX(card), home_path_b_row_);

    // ---- Section 2A: GNSS Load Filters ----
    home_gnss_filters_box_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget* sec2 = gtk_label_new("2. GNSS LOAD FILTERS (OPTIONAL)");
    gtk_label_set_xalign(GTK_LABEL(sec2), 0.0f);
    gtk_widget_add_css_class(sec2, "home-section");
    gtk_box_append(GTK_BOX(home_gnss_filters_box_), sec2);

    GtkWidget* time_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* time_lbl = gtk_label_new("Time / Epoch:");
    gtk_label_set_xalign(GTK_LABEL(time_lbl), 0.0f);
    gtk_widget_add_css_class(time_lbl, "home-label");
    home_start_entry_ = create_text_entry("Start: HH:MM:SS or #epoch");
    gtk_widget_set_hexpand(GTK_WIDGET(home_start_entry_), TRUE);
    home_end_entry_ = create_text_entry("End: HH:MM:SS or #epoch");
    gtk_widget_set_hexpand(GTK_WIDGET(home_end_entry_), TRUE);
    gtk_box_append(GTK_BOX(time_row), time_lbl);
    gtk_box_append(GTK_BOX(time_row), GTK_WIDGET(home_start_entry_));
    gtk_box_append(GTK_BOX(time_row), GTK_WIDGET(home_end_entry_));
    gtk_box_append(GTK_BOX(home_gnss_filters_box_), time_row);

    GtkWidget* const_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* const_lbl = gtk_label_new("Constellation:");
    gtk_label_set_xalign(GTK_LABEL(const_lbl), 0.0f);
    gtk_widget_add_css_class(const_lbl, "home-label");
    const char* const constellations[] = {"All Constellations", "G (GPS)", "R (GLONASS)", "E (Galileo)", "C (BeiDou)", "J (QZSS)", nullptr};
    home_constellation_dropdown_ = GTK_DROP_DOWN(gtk_drop_down_new_from_strings(constellations));
    gtk_widget_set_cursor_from_name(GTK_WIDGET(home_constellation_dropdown_), "pointer");
    gtk_widget_set_hexpand(GTK_WIDGET(home_constellation_dropdown_), TRUE);
    gtk_box_append(GTK_BOX(const_row), const_lbl);
    gtk_box_append(GTK_BOX(const_row), GTK_WIDGET(home_constellation_dropdown_));
    gtk_box_append(GTK_BOX(home_gnss_filters_box_), const_row);

    GtkWidget* sats_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* sats_lbl = gtk_label_new("Satellites:");
    gtk_label_set_xalign(GTK_LABEL(sats_lbl), 0.0f);
    gtk_widget_add_css_class(sats_lbl, "home-label");
    home_sats_entry_ = create_text_entry("e.g. G01, G12, E05 (leave blank for all)");
    gtk_widget_set_hexpand(GTK_WIDGET(home_sats_entry_), TRUE);
    gtk_box_append(GTK_BOX(sats_row), sats_lbl);
    gtk_box_append(GTK_BOX(sats_row), GTK_WIDGET(home_sats_entry_));
    gtk_box_append(GTK_BOX(home_gnss_filters_box_), sats_row);
    gtk_box_append(GTK_BOX(card), home_gnss_filters_box_);

    // ---- Section 2B: KDiff Comparison Options (visible in KDiff mode) ----
    home_diff_filters_box_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_visible(home_diff_filters_box_, FALSE);

    GtkWidget* sec2b = gtk_label_new("2. KDIFF COMPARISON OPTIONS");
    gtk_label_set_xalign(GTK_LABEL(sec2b), 0.0f);
    gtk_widget_add_css_class(sec2b, "home-section");
    gtk_box_append(GTK_BOX(home_diff_filters_box_), sec2b);

    GtkWidget* dcol_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* dcol_lbl = gtk_label_new("Columns:");
    gtk_label_set_xalign(GTK_LABEL(dcol_lbl), 0.0f);
    gtk_widget_add_css_class(dcol_lbl, "home-label");
    home_diff_cols_entry_ = create_text_entry("e.g. x_err, z_err or 1, 3 (blank = all)");
    gtk_widget_set_hexpand(GTK_WIDGET(home_diff_cols_entry_), TRUE);
    gtk_box_append(GTK_BOX(dcol_row), dcol_lbl);
    gtk_box_append(GTK_BOX(dcol_row), GTK_WIDGET(home_diff_cols_entry_));
    gtk_box_append(GTK_BOX(home_diff_filters_box_), dcol_row);

    GtkWidget* dline_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* dline_lbl = gtk_label_new("Line Range:");
    gtk_label_set_xalign(GTK_LABEL(dline_lbl), 0.0f);
    gtk_widget_add_css_class(dline_lbl, "home-label");
    home_diff_start_row_entry_ = create_text_entry("Start row (1)");
    gtk_widget_set_hexpand(GTK_WIDGET(home_diff_start_row_entry_), TRUE);
    home_diff_end_row_entry_ = create_text_entry("End row (all)");
    gtk_widget_set_hexpand(GTK_WIDGET(home_diff_end_row_entry_), TRUE);
    gtk_box_append(GTK_BOX(dline_row), dline_lbl);
    gtk_box_append(GTK_BOX(dline_row), GTK_WIDGET(home_diff_start_row_entry_));
    gtk_box_append(GTK_BOX(dline_row), GTK_WIDGET(home_diff_end_row_entry_));
    gtk_box_append(GTK_BOX(home_diff_filters_box_), dline_row);

    GtkWidget* dtol_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* dtol_lbl = gtk_label_new("Tolerance:");
    gtk_label_set_xalign(GTK_LABEL(dtol_lbl), 0.0f);
    gtk_widget_add_css_class(dtol_lbl, "home-label");
    home_diff_tol_entry_ = create_text_entry("e.g. 1e-6 (0 = exact)");
    gtk_widget_set_hexpand(GTK_WIDGET(home_diff_tol_entry_), TRUE);
    home_diff_only_chk_ = GTK_CHECK_BUTTON(gtk_check_button_new_with_label("Only Differences"));
    gtk_widget_set_cursor_from_name(GTK_WIDGET(home_diff_only_chk_), "pointer");
    gtk_box_append(GTK_BOX(dtol_row), dtol_lbl);
    gtk_box_append(GTK_BOX(dtol_row), GTK_WIDGET(home_diff_tol_entry_));
    gtk_box_append(GTK_BOX(dtol_row), GTK_WIDGET(home_diff_only_chk_));
    gtk_box_append(GTK_BOX(home_diff_filters_box_), dtol_row);
    gtk_box_append(GTK_BOX(card), home_diff_filters_box_);

    // ---- Action Buttons ----
    GtkWidget* act_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_top(act_row, 10);
    gtk_widget_set_halign(act_row, GTK_ALIGN_END);

    GtkWidget* clear_btn = gtk_button_new_with_label("Clear Filters");
    gtk_widget_set_cursor_from_name(clear_btn, "pointer");
    g_signal_connect(clear_btn, "clicked", G_CALLBACK(&MainWindow::on_home_clear_clicked), this);

    GtkWidget* load_btn = gtk_button_new_with_label("Load & Inspect");
    gtk_widget_set_cursor_from_name(load_btn, "pointer");
    gtk_widget_add_css_class(load_btn, "suggested-action");
    g_signal_connect(load_btn, "clicked", G_CALLBACK(&MainWindow::on_home_load_clicked), this);

    gtk_box_append(GTK_BOX(act_row), clear_btn);
    gtk_box_append(GTK_BOX(act_row), load_btn);
    gtk_box_append(GTK_BOX(card), act_row);

    gtk_box_append(GTK_BOX(outer), card);
    return outer;
}

void MainWindow::show_home_page() {
    gtk_stack_set_visible_child_name(GTK_STACK(page_stack_), "home");
    adw_window_title_set_subtitle(title_widget_, "Home");
}

void MainWindow::apply_satellite_filter_from_text(const char* text) {
    satellite_filter_.clear();
    if (!text) return;
    std::string cur;
    auto flush = [&]() {
        if (cur.empty()) return;
        for (char& c : cur) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        // Normalize "G1" -> "G01"
        if (cur.size() == 2 && std::isalpha(static_cast<unsigned char>(cur[0])) &&
            std::isdigit(static_cast<unsigned char>(cur[1]))) {
            cur = std::string(1, cur[0]) + "0" + cur[1];
        }
        satellite_filter_.insert(cur);
        cur.clear();
    };
    for (const char* p = text; *p != '\0'; ++p) {
        if (*p == ',' || *p == ';' || std::isspace(static_cast<unsigned char>(*p))) {
            flush();
        } else {
            cur.push_back(*p);
        }
    }
    flush();
}

void MainWindow::open_file(const std::filesystem::path& path, ActiveFormat forced_format) {
    cancel_indexing_.store(true, std::memory_order_relaxed);
    if (index_thread_.joinable()) {
        index_thread_.join();
    }
    cancel_indexing_.store(false, std::memory_order_relaxed);

    gtk_stack_set_visible_child_name(GTK_STACK(page_stack_), "viewer");
    set_indexing_state(true, 0.0, ("Indexing " + path.filename().string() + "...").c_str());

    index_thread_ = std::jthread([this, path, forced_format]() {
        const ActiveFormat fmt = (forced_format != ActiveFormat::None)
            ? forced_format
            : detect_file_format(path);
        std::string err;
        uint64_t last_reported_pct = 0;

        auto progress_cb = [this, &last_reported_pct](uint64_t done, uint64_t total) {
            if (total == 0) return;
            const uint64_t pct = (done * 100) / total;
            if (pct > last_reported_pct) {
                last_reported_pct = pct;
                auto* payload = new ProgressPayload{this, static_cast<double>(done) / static_cast<double>(total)};
                g_idle_add(
                    [](gpointer data) -> gboolean {
                        std::unique_ptr<ProgressPayload> p(static_cast<ProgressPayload*>(data));
                        gtk_progress_bar_set_fraction(p->win->progress_bar_, p->fraction);
                        return G_SOURCE_REMOVE;
                    },
                    payload);
            }
        };

        std::unique_ptr<rinex::RinexObsIndex> new_rnx;
        std::unique_ptr<rinex::RinexNavIndex> new_nav;
        std::unique_ptr<ems::EmsIndex> new_ems;
        std::unique_ptr<tabular::TabularIndex> new_tab;
        std::unique_ptr<hdf5::Hdf5Reader> new_h5;
        bool ok = false;

        if (fmt == ActiveFormat::Ems) {
            new_ems = std::make_unique<ems::EmsIndex>(512);
            ok = new_ems->open_and_index(path, progress_cb, &cancel_indexing_, &err);
        } else if (fmt == ActiveFormat::RinexNav) {
            new_nav = std::make_unique<rinex::RinexNavIndex>(256);
            ok = new_nav->open_and_index(path, progress_cb, &cancel_indexing_, &err);
        } else if (fmt == ActiveFormat::Tabular) {
            new_tab = std::make_unique<tabular::TabularIndex>(512);
            ok = new_tab->open_and_index(path, progress_cb, &cancel_indexing_, &err);
        } else if (fmt == ActiveFormat::Hdf5) {
            new_h5 = std::make_unique<hdf5::Hdf5Reader>(256);
            ok = new_h5->open(path, &err);
        } else {
            new_rnx = std::make_unique<rinex::RinexObsIndex>(256);
            ok = new_rnx->open_and_index(path, progress_cb, &cancel_indexing_, &err);
        }

        auto* done_payload = new IndexDonePayload{
            this, fmt, std::move(new_rnx), std::move(new_nav), std::move(new_ems), std::move(new_tab),
            std::move(new_h5), nullptr, {}, path, {}, ok, std::move(err)};
        g_idle_add(
            [](gpointer data) -> gboolean {
                std::unique_ptr<IndexDonePayload> p(static_cast<IndexDonePayload*>(data));
                auto* win = p->win;
                win->set_indexing_state(false);
                if (!p->ok) {
                    adw_window_title_set_subtitle(win->title_widget_, ("Error: " + p->error).c_str());
                    return G_SOURCE_REMOVE;
                }

                win->highlighted_epoch_.reset();
                win->expanded_ems_rows_.clear();
                gtk_widget_set_visible(win->inspector_pane_, FALSE);
                win->active_format_ = p->format;
                win->rinex_index_ = std::move(p->rinex_index);
                win->rinex_nav_index_ = std::move(p->rinex_nav_index);
                win->ems_index_ = std::move(p->ems_index);
                win->tabular_index_ = std::move(p->tabular_index);
                win->hdf5_reader_ = std::move(p->hdf5_reader);
                win->diff_engine_.reset();

                gsize total_items = 0;
                std::string subtitle;
                const bool is_gnss = (win->active_format_ == ActiveFormat::RinexObs ||
                                      win->active_format_ == ActiveFormat::RinexNav ||
                                      win->active_format_ == ActiveFormat::Ems);
                gtk_widget_set_visible(win->tf_bar_, is_gnss ? TRUE : FALSE);
                gtk_widget_set_visible(win->data_bar_, is_gnss ? FALSE : TRUE);
                gtk_widget_set_visible(win->diff_controls_box_, FALSE);
                gtk_widget_set_visible(GTK_WIDGET(win->hdf5_ds_dropdown_), win->active_format_ == ActiveFormat::Hdf5 ? TRUE : FALSE);

                if (win->active_format_ == ActiveFormat::RinexObs && win->rinex_index_) {
                    const auto& hdr = win->rinex_index_->header();
                    total_items = win->rinex_index_->epoch_count();
                    subtitle = (hdr.marker_name.empty() ? p->path.filename().string() : hdr.marker_name)
                             + " • " + std::to_string(total_items) + " epochs";
                    gtk_widget_set_visible(GTK_WIDGET(win->constellation_dropdown_), TRUE);
                    gtk_widget_set_visible(GTK_WIDGET(win->sat_filter_entry_), TRUE);
                    gtk_widget_set_visible(win->col_header_bar_, FALSE);
                } else if (win->active_format_ == ActiveFormat::RinexNav && win->rinex_nav_index_) {
                    total_items = win->rinex_nav_index_->record_count();
                    subtitle = p->path.filename().string() + " • " + std::to_string(total_items) + " nav records";
                    gtk_widget_set_visible(GTK_WIDGET(win->constellation_dropdown_), TRUE);
                    gtk_widget_set_visible(GTK_WIDGET(win->sat_filter_entry_), TRUE);
                    gtk_widget_set_visible(win->col_header_bar_, FALSE);
                } else if (win->active_format_ == ActiveFormat::Ems && win->ems_index_) {
                    total_items = win->ems_index_->message_count();
                    subtitle = p->path.filename().string() + " • " + std::to_string(total_items) + " EMS msgs";
                    gtk_widget_set_visible(GTK_WIDGET(win->constellation_dropdown_), FALSE);
                    gtk_widget_set_visible(GTK_WIDGET(win->sat_filter_entry_), FALSE);
                    gtk_widget_set_visible(win->col_header_bar_, FALSE);
                } else if (win->active_format_ == ActiveFormat::Tabular && win->tabular_index_) {
                    total_items = win->tabular_index_->row_count();
                    subtitle = p->path.filename().string() + " • " + std::to_string(total_items)
                             + " rows x " + std::to_string(win->tabular_index_->column_count()) + " cols";
                    win->rebuild_column_header_bar(win->tabular_index_->headers());
                } else if (win->active_format_ == ActiveFormat::Hdf5 && win->hdf5_reader_) {
                    std::vector<const char*> ds_names;
                    for (const auto& ds : win->hdf5_reader_->datasets()) ds_names.push_back(ds.path.c_str());
                    ds_names.push_back(nullptr);
                    gtk_drop_down_set_model(win->hdf5_ds_dropdown_, G_LIST_MODEL(gtk_string_list_new(ds_names.data())));
                    total_items = win->hdf5_reader_->row_count();
                    subtitle = p->path.filename().string() + " • " + std::to_string(win->hdf5_reader_->datasets().size()) + " datasets";
                    win->rebuild_column_header_bar(win->hdf5_reader_->headers());
                }

                adw_window_title_set_subtitle(win->title_widget_, subtitle.c_str());
                win->update_stats_bar();

                gtk_stack_set_visible_child_name(GTK_STACK(win->page_stack_), "viewer");
                gnss_epoch_list_model_set_range(win->model_, 0, total_items);

                if (is_gnss && (!win->pending_start_time_.empty() || !win->pending_end_time_.empty())) {
                    gtk_editable_set_text(GTK_EDITABLE(win->start_time_entry_), win->pending_start_time_.c_str());
                    gtk_editable_set_text(GTK_EDITABLE(win->end_time_entry_), win->pending_end_time_.c_str());
                    win->pending_start_time_.clear();
                    win->pending_end_time_.clear();
                    win->apply_time_filter();
                }
                return G_SOURCE_REMOVE;
            },
            done_payload);
    });
}

void MainWindow::open_diff_files(
    const std::filesystem::path& path_a,
    const std::filesystem::path& path_b,
    const diff::DiffConfig& initial_cfg) {
    cancel_indexing_.store(true, std::memory_order_relaxed);
    if (index_thread_.joinable()) {
        index_thread_.join();
    }
    cancel_indexing_.store(false, std::memory_order_relaxed);

    gtk_stack_set_visible_child_name(GTK_STACK(page_stack_), "viewer");
    set_indexing_state(true, 0.0, "Indexing both files for KDiff...");

    index_thread_ = std::jthread([this, path_a, path_b, initial_cfg]() {
        auto engine = std::make_unique<diff::TabularDiff>();
        std::string err;
        uint64_t last_pct = 0;
        const bool ok = engine->open_files(
            path_a, path_b,
            [this, &last_pct](uint64_t done, uint64_t total) {
                if (total == 0) return;
                const uint64_t pct = (done * 100) / total;
                if (pct > last_pct) {
                    last_pct = pct;
                    auto* p = new ProgressPayload{this, static_cast<double>(done) / static_cast<double>(total)};
                    g_idle_add(
                        [](gpointer data) -> gboolean {
                            std::unique_ptr<ProgressPayload> pl(static_cast<ProgressPayload*>(data));
                            gtk_progress_bar_set_fraction(pl->win->progress_bar_, pl->fraction);
                            return G_SOURCE_REMOVE;
                        },
                        p);
                }
            },
            &cancel_indexing_, &err);
        if (ok) {
            engine->configure(initial_cfg);
        }

        auto* done_payload = new IndexDonePayload{
            this, ActiveFormat::Diff, nullptr, nullptr, nullptr, nullptr, nullptr,
            std::move(engine), initial_cfg, path_a, path_b, ok, std::move(err)};
        g_idle_add(
            [](gpointer data) -> gboolean {
                std::unique_ptr<IndexDonePayload> p(static_cast<IndexDonePayload*>(data));
                auto* win = p->win;
                win->set_indexing_state(false);
                if (!p->ok) {
                    adw_window_title_set_subtitle(win->title_widget_, ("Error: " + p->error).c_str());
                    return G_SOURCE_REMOVE;
                }

                win->highlighted_epoch_.reset();
                win->expanded_ems_rows_.clear();
                gtk_widget_set_visible(win->inspector_pane_, FALSE);
                win->active_format_ = ActiveFormat::Diff;
                win->rinex_index_.reset();
                win->rinex_nav_index_.reset();
                win->ems_index_.reset();
                win->tabular_index_.reset();
                win->hdf5_reader_.reset();
                win->diff_engine_ = std::move(p->diff_engine);

                gtk_widget_set_visible(win->tf_bar_, FALSE);
                gtk_widget_set_visible(win->data_bar_, TRUE);
                gtk_widget_set_visible(GTK_WIDGET(win->hdf5_ds_dropdown_), FALSE);
                gtk_widget_set_visible(win->diff_controls_box_, TRUE);

                win->pending_pair_col_a_ = -1;
                win->interactive_pairs_.clear();
                win->rebuild_diff_header_bar();

                std::string subtitle = "KDiff: " + p->path.filename().string() + "  ┃  " + p->path_b.filename().string();
                adw_window_title_set_subtitle(win->title_widget_, subtitle.c_str());
                win->update_stats_bar();

                gtk_stack_set_visible_child_name(GTK_STACK(win->page_stack_), "viewer");
                gnss_epoch_list_model_set_range(win->model_, 0, win->diff_engine_->display_row_count());
                return G_SOURCE_REMOVE;
            },
            done_payload);
    });
}

void MainWindow::rebuild_column_header_bar(const std::vector<std::string>& cols) {
    while (GtkWidget* child = gtk_widget_get_first_child(col_header_bar_)) {
        gtk_box_remove(GTK_BOX(col_header_bar_), child);
    }
    GtkWidget* row_hdr = gtk_label_new("ROW");
    gtk_label_set_xalign(GTK_LABEL(row_hdr), 0.0f);
    gtk_widget_add_css_class(row_hdr, "tab-row-num");
    gtk_box_append(GTK_BOX(col_header_bar_), row_hdr);

    const size_t max_show = std::min<size_t>(cols.size(), 24);
    for (size_t c = 0; c < max_show; ++c) {
        GtkWidget* lbl = gtk_label_new(cols[c].c_str());
        gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_END);
        gtk_widget_add_css_class(lbl, "col-header-cell");
        gtk_box_append(GTK_BOX(col_header_bar_), lbl);
    }
    gtk_widget_set_visible(col_header_bar_, TRUE);
}

void MainWindow::rebuild_diff_header_bar() {
    if (!diff_engine_) return;
    while (GtkWidget* child = gtk_widget_get_first_child(col_header_bar_)) {
        gtk_box_remove(GTK_BOX(col_header_bar_), child);
    }

    GtkWidget* row_hdr = gtk_label_new("ROW");
    gtk_label_set_xalign(GTK_LABEL(row_hdr), 0.0f);
    gtk_widget_add_css_class(row_hdr, "tab-row-num");
    gtk_box_append(GTK_BOX(col_header_bar_), row_hdr);

    // Collect which columns are currently paired for header highlight
    std::unordered_set<int> paired_a, paired_b;
    for (const auto& m : diff_engine_->column_mappings()) {
        if (m.col_a >= 0) paired_a.insert(m.col_a);
        if (m.col_b >= 0) paired_b.insert(m.col_b);
    }

    const auto& hdrs_a = diff_engine_->index_a().headers();
    const size_t max_a = std::min<size_t>(hdrs_a.size(), 12);
    for (size_t c = 0; c < max_a; ++c) {
        const std::string lbl = "A: " + hdrs_a[c];
        GtkWidget* btn = gtk_button_new_with_label(lbl.c_str());
        gtk_widget_add_css_class(btn, "col-header-btn");
        gtk_widget_set_cursor_from_name(btn, "pointer");
        if (pending_pair_col_a_ == static_cast<int>(c)) {
            gtk_widget_add_css_class(btn, "col-header-pending");
        } else if (paired_a.count(static_cast<int>(c))) {
            gtk_widget_add_css_class(btn, "col-header-paired");
        }
        g_signal_connect_data(
            btn, "clicked", G_CALLBACK(on_diff_hdr_btn_clicked),
            new DiffHeaderClickData{this, false, static_cast<int>(c)},
            destroy_diff_hdr_data, static_cast<GConnectFlags>(0));
        gtk_box_append(GTK_BOX(col_header_bar_), btn);
    }

    GtkWidget* div = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(div, "diff-divider");
    gtk_box_append(GTK_BOX(col_header_bar_), div);

    const auto& hdrs_b = diff_engine_->index_b().headers();
    const size_t max_b = std::min<size_t>(hdrs_b.size(), 12);
    for (size_t c = 0; c < max_b; ++c) {
        const std::string lbl = "B: " + hdrs_b[c];
        GtkWidget* btn = gtk_button_new_with_label(lbl.c_str());
        gtk_widget_add_css_class(btn, "col-header-btn");
        gtk_widget_set_cursor_from_name(btn, "pointer");
        if (paired_b.count(static_cast<int>(c))) {
            gtk_widget_add_css_class(btn, "col-header-paired");
        }
        g_signal_connect_data(
            btn, "clicked", G_CALLBACK(on_diff_hdr_btn_clicked),
            new DiffHeaderClickData{this, true, static_cast<int>(c)},
            destroy_diff_hdr_data, static_cast<GConnectFlags>(0));
        gtk_box_append(GTK_BOX(col_header_bar_), btn);
    }

    // Update hint label
    if (pending_pair_col_a_ >= 0 && static_cast<size_t>(pending_pair_col_a_) < hdrs_a.size()) {
        const std::string msg = "Pick File B col to pair with [A: " + hdrs_a[static_cast<size_t>(pending_pair_col_a_)] + "]";
        gtk_label_set_text(diff_pair_hint_lbl_, msg.c_str());
    } else if (!interactive_pairs_.empty()) {
        std::string msg = "Paired (" + std::to_string(interactive_pairs_.size()) + ")";
        gtk_label_set_text(diff_pair_hint_lbl_, msg.c_str());
    } else {
        gtk_label_set_text(diff_pair_hint_lbl_, "Click A header → B header to pair");
    }

    gtk_widget_set_visible(col_header_bar_, TRUE);
}

void MainWindow::on_diff_header_clicked(bool is_file_b, int col_idx) {
    if (active_format_ != ActiveFormat::Diff || !diff_engine_) return;
    if (!is_file_b) {
        // Clicked a File A header -> select it as pending left column (toggle off if clicked again)
        pending_pair_col_a_ = (pending_pair_col_a_ == col_idx) ? -1 : col_idx;
        rebuild_diff_header_bar();
        return;
    }

    // Clicked a File B header
    if (pending_pair_col_a_ < 0) {
        gtk_label_set_text(diff_pair_hint_lbl_, "First click a File A header on the left");
        return;
    }

    const std::pair<int, int> pair{pending_pair_col_a_, col_idx};
    if (std::find(interactive_pairs_.begin(), interactive_pairs_.end(), pair) == interactive_pairs_.end()) {
        interactive_pairs_.push_back(pair);
    }
    pending_pair_col_a_ = -1;
    apply_diff_controls();
}

void MainWindow::clear_interactive_pairs() {
    pending_pair_col_a_ = -1;
    interactive_pairs_.clear();
    gtk_editable_set_text(GTK_EDITABLE(diff_cols_entry_), "");
    apply_diff_controls();
}

void MainWindow::update_stats_bar() {
    auto trim_time = [](const std::string& full_ts) -> std::string {
        // Show "HH:MM:SS" if "YYYY-MM-DD HH:MM:SS..."
        const size_t sp = full_ts.find(' ');
        if (sp != std::string::npos && sp + 9 <= full_ts.size()) {
            return full_ts.substr(sp + 1, 8);
        }
        return full_ts;
    };

    char buf[96];
    if (active_format_ == ActiveFormat::RinexObs && rinex_index_) {
        const auto& st = rinex_index_->stats();
        gtk_label_set_text(stats_first_lbl_, ("FIRST: " + trim_time(st.first_epoch_str)).c_str());
        gtk_label_set_text(stats_last_lbl_, ("LAST: " + trim_time(st.last_epoch_str)).c_str());
        std::snprintf(buf, sizeof(buf), "RATE: %.3fs", st.sampling_rate_sec);
        gtk_label_set_text(stats_rate_lbl_, buf);
        std::snprintf(buf, sizeof(buf), "MISSING: %zu", st.missing_epochs);
        gtk_label_set_text(stats_missing_lbl_, buf);
        if (st.missing_epochs > 0) gtk_widget_add_css_class(GTK_WIDGET(stats_missing_lbl_), "stats-warning");
        else gtk_widget_remove_css_class(GTK_WIDGET(stats_missing_lbl_), "stats-warning");

        std::snprintf(buf, sizeof(buf), "SATS: %zu [Details]", st.satellites.size());
        gtk_button_set_label(stats_sats_btn_, buf);
        gtk_widget_set_visible(stats_bar_, TRUE);
    } else if (active_format_ == ActiveFormat::RinexNav && rinex_nav_index_) {
        const auto& st = rinex_nav_index_->stats();
        gtk_label_set_text(stats_first_lbl_, ("FIRST TOC: " + trim_time(st.first_toc_str)).c_str());
        gtk_label_set_text(stats_last_lbl_, ("LAST TOC: " + trim_time(st.last_toc_str)).c_str());
        std::snprintf(buf, sizeof(buf), "RECORDS: %zu", rinex_nav_index_->record_count());
        gtk_label_set_text(stats_rate_lbl_, buf);
        std::snprintf(buf, sizeof(buf), "RINEX v%.2f", st.version);
        gtk_label_set_text(stats_missing_lbl_, buf);
        gtk_widget_remove_css_class(GTK_WIDGET(stats_missing_lbl_), "stats-warning");
        std::snprintf(buf, sizeof(buf), "SATS: %zu [Details]", st.satellites.size());
        gtk_button_set_label(stats_sats_btn_, buf);
        gtk_widget_set_visible(stats_bar_, TRUE);
    } else if (active_format_ == ActiveFormat::Ems && ems_index_) {
        const auto& st = ems_index_->stats();
        gtk_label_set_text(stats_first_lbl_, ("FIRST: " + trim_time(st.first_epoch_str)).c_str());
        gtk_label_set_text(stats_last_lbl_, ("LAST: " + trim_time(st.last_epoch_str)).c_str());
        std::snprintf(buf, sizeof(buf), "RATE: %.1fs", st.sampling_rate_sec);
        gtk_label_set_text(stats_rate_lbl_, buf);
        std::snprintf(buf, sizeof(buf), "MISSING: %zu", st.missing_epochs);
        gtk_label_set_text(stats_missing_lbl_, buf);
        if (st.missing_epochs > 0) gtk_widget_add_css_class(GTK_WIDGET(stats_missing_lbl_), "stats-warning");
        else gtk_widget_remove_css_class(GTK_WIDGET(stats_missing_lbl_), "stats-warning");

        std::snprintf(buf, sizeof(buf), "PRNs: %zu / MTs [Details]", st.prns.size());
        gtk_button_set_label(stats_sats_btn_, buf);
        gtk_widget_set_visible(stats_bar_, TRUE);
    } else if (active_format_ == ActiveFormat::Tabular && tabular_index_) {
        std::snprintf(buf, sizeof(buf), "ROWS: %zu", tabular_index_->row_count());
        gtk_label_set_text(stats_first_lbl_, buf);
        std::snprintf(buf, sizeof(buf), "COLS: %zu", tabular_index_->column_count());
        gtk_label_set_text(stats_last_lbl_, buf);
        gtk_label_set_text(stats_rate_lbl_, ("DELIM: " + tabular_index_->delimiter_name()).c_str());
        std::snprintf(buf, sizeof(buf), "SIZE: %.2f MB", static_cast<double>(tabular_index_->file_size()) / (1024.0 * 1024.0));
        gtk_label_set_text(stats_missing_lbl_, buf);
        gtk_widget_remove_css_class(GTK_WIDGET(stats_missing_lbl_), "stats-warning");
        gtk_button_set_label(stats_sats_btn_, "Columns [Details]");
        gtk_widget_set_visible(stats_bar_, TRUE);
    } else if (active_format_ == ActiveFormat::Hdf5 && hdf5_reader_) {
        std::snprintf(buf, sizeof(buf), "ROWS: %zu", hdf5_reader_->row_count());
        gtk_label_set_text(stats_first_lbl_, buf);
        std::snprintf(buf, sizeof(buf), "COLS: %zu", hdf5_reader_->column_count());
        gtk_label_set_text(stats_last_lbl_, buf);
        const auto* ds = hdf5_reader_->active_dataset();
        gtk_label_set_text(stats_rate_lbl_, ("TYPE: " + (ds ? ds->type_desc : "HDF5")).c_str());
        std::snprintf(buf, sizeof(buf), "DATASETS: %zu", hdf5_reader_->datasets().size());
        gtk_label_set_text(stats_missing_lbl_, buf);
        gtk_widget_remove_css_class(GTK_WIDGET(stats_missing_lbl_), "stats-warning");
        gtk_button_set_label(stats_sats_btn_, "HDF5 Tree [Details]");
        gtk_widget_set_visible(stats_bar_, TRUE);
    } else if (active_format_ == ActiveFormat::Diff && diff_engine_) {
        std::snprintf(buf, sizeof(buf), "VISIBLE: %zu", diff_engine_->display_row_count());
        gtk_label_set_text(stats_first_lbl_, buf);
        std::snprintf(buf, sizeof(buf), "COMPARED: %zu", diff_engine_->total_compared_rows());
        gtk_label_set_text(stats_last_lbl_, buf);
        std::snprintf(buf, sizeof(buf), "COLS: %zu", diff_engine_->column_mappings().size());
        gtk_label_set_text(stats_rate_lbl_, buf);
        if (diff_engine_->diffs_counted()) {
            std::snprintf(buf, sizeof(buf), "DIFFS: %zu", diff_engine_->differing_row_count());
            gtk_label_set_text(stats_missing_lbl_, buf);
            if (diff_engine_->differing_row_count() > 0) gtk_widget_add_css_class(GTK_WIDGET(stats_missing_lbl_), "stats-warning");
            else gtk_widget_remove_css_class(GTK_WIDGET(stats_missing_lbl_), "stats-warning");
        } else {
            std::snprintf(buf, sizeof(buf), "TOL: %.3g", diff_engine_->config().numeric_tolerance);
            gtk_label_set_text(stats_missing_lbl_, buf);
            gtk_widget_remove_css_class(GTK_WIDGET(stats_missing_lbl_), "stats-warning");
        }
        gtk_button_set_label(stats_sats_btn_, "Diff Summary");
        gtk_widget_set_visible(stats_bar_, TRUE);
    } else {
        gtk_widget_set_visible(stats_bar_, FALSE);
    }
}

void MainWindow::set_indexing_state(bool indexing, double fraction, const char* status) {
    gtk_widget_set_visible(GTK_WIDGET(progress_bar_), indexing ? TRUE : FALSE);
    gtk_progress_bar_set_fraction(progress_bar_, fraction);
    if (status) {
        adw_window_title_set_subtitle(title_widget_, status);
    }
}

void MainWindow::apply_time_filter() {
    constexpr int64_t kDayNs = 86400LL * 1'000'000'000LL;
    const char* s_txt = gtk_editable_get_text(GTK_EDITABLE(start_time_entry_));
    const char* e_txt = gtk_editable_get_text(GTK_EDITABLE(end_time_entry_));

    auto resolve_bounds = [&](size_t total_n, int64_t first_ns, int64_t last_ns,
                              const std::function<std::pair<size_t, size_t>(int64_t, int64_t)>& time_fn) {
        if (total_n == 0) return;
        const int64_t base_day = (first_ns / kDayNs) * kDayNs;
        size_t b = 0;
        size_t e = total_n;

        size_t ep_start = 0, ep_end = 0;
        const bool start_is_ep = try_parse_epoch_number(s_txt, ep_start);
        const bool end_is_ep = try_parse_epoch_number(e_txt, ep_end);

        if (start_is_ep || end_is_ep) {
            if (start_is_ep) {
                b = std::min(ep_start - 1, total_n);
            } else if (s_txt && s_txt[0] != '\0') {
                int64_t t_s = first_ns;
                if (parse_user_timestamp(s_txt, base_day, t_s)) b = time_fn(t_s, last_ns).first;
            }
            if (end_is_ep) {
                e = std::min(ep_end, total_n);
            } else if (e_txt && e_txt[0] != '\0') {
                int64_t t_e = last_ns;
                if (parse_user_timestamp(e_txt, base_day, t_e)) e = time_fn(first_ns, t_e).second;
            }
            if (e < b) e = b;
            gnss_epoch_list_model_set_range(model_, b, e);
            return;
        }

        int64_t start_ns = first_ns;
        int64_t end_ns = last_ns;
        if (s_txt && s_txt[0] != '\0') parse_user_timestamp(s_txt, base_day, start_ns);
        if (e_txt && e_txt[0] != '\0') parse_user_timestamp(e_txt, base_day, end_ns);
        const auto [tb, te] = time_fn(start_ns, end_ns);
        gnss_epoch_list_model_set_range(model_, tb, te);
    };

    if (active_format_ == ActiveFormat::RinexObs && rinex_index_ && rinex_index_->epoch_count() > 0) {
        resolve_bounds(
            rinex_index_->epoch_count(),
            rinex_index_->epochs().front().timestamp_ns,
            rinex_index_->epochs().back().timestamp_ns,
            [this](int64_t a, int64_t b) { return rinex_index_->find_time_range(a, b); });
    } else if (active_format_ == ActiveFormat::RinexNav && rinex_nav_index_ && rinex_nav_index_->record_count() > 0) {
        resolve_bounds(
            rinex_nav_index_->record_count(),
            rinex_nav_index_->entries().front().toc_ns,
            rinex_nav_index_->entries().back().toc_ns,
            [this](int64_t a, int64_t b) { return rinex_nav_index_->find_time_range(a, b); });
    } else if (active_format_ == ActiveFormat::Ems && ems_index_ && ems_index_->message_count() > 0) {
        resolve_bounds(
            ems_index_->message_count(),
            ems_index_->entries().front().timestamp_ns,
            ems_index_->entries().back().timestamp_ns,
            [this](int64_t a, int64_t b) { return ems_index_->find_time_range(a, b); });
    }
}

void MainWindow::show_inspector(const core::HoverInfo& info) {
    gtk_label_set_text(inspector_title_, info.title.c_str());
    gtk_label_set_text(inspector_subtitle_, info.subtitle.c_str());
    gtk_label_set_text(inspector_details_, info.details.c_str());
    const bool was_visible = gtk_widget_get_visible(inspector_pane_) != FALSE;
    gtk_widget_set_visible(inspector_pane_, TRUE);
    if (!was_visible && workspace_paned_) {
        const int w = gtk_widget_get_width(workspace_paned_);
        if (w > 340) {
            gtk_paned_set_position(GTK_PANED(workspace_paned_), w - 280);
        }
    }
}

bool MainWindow::toggle_ems_row_expanded(gsize idx) {
    if (expanded_ems_rows_.count(idx)) {
        expanded_ems_rows_.erase(idx);
        return false;
    }
    expanded_ems_rows_.insert(idx);
    return true;
}

bool MainWindow::is_ems_row_expanded(gsize idx) const noexcept {
    return expanded_ems_rows_.count(idx) > 0;
}

void MainWindow::reset_time_filter() {
    highlighted_epoch_.reset();
    satellite_filter_.clear();
    constellation_filter_ = '\0';
    gtk_editable_set_text(GTK_EDITABLE(start_time_entry_), "");
    gtk_editable_set_text(GTK_EDITABLE(end_time_entry_), "");
    gtk_editable_set_text(GTK_EDITABLE(sat_filter_entry_), "");
    gtk_drop_down_set_selected(constellation_dropdown_, 0);
    if (active_format_ == ActiveFormat::RinexObs && rinex_index_) {
        gnss_epoch_list_model_set_range(model_, 0, rinex_index_->epoch_count());
    } else if (active_format_ == ActiveFormat::RinexNav && rinex_nav_index_) {
        gnss_epoch_list_model_set_range(model_, 0, rinex_nav_index_->record_count());
    } else if (active_format_ == ActiveFormat::Ems && ems_index_) {
        gnss_epoch_list_model_set_range(model_, 0, ems_index_->message_count());
    }
}

void MainWindow::jump_to_epoch() {
    const gsize total_count =
        (active_format_ == ActiveFormat::RinexObs && rinex_index_) ? rinex_index_->epoch_count() :
        (active_format_ == ActiveFormat::RinexNav && rinex_nav_index_) ? rinex_nav_index_->record_count() :
        (active_format_ == ActiveFormat::Ems && ems_index_) ? ems_index_->message_count() : 0;
    if (total_count == 0) return;

    const char* txt = gtk_editable_get_text(GTK_EDITABLE(jump_epoch_entry_));
    if (!txt || txt[0] == '\0') return;

    // Strip leading whitespace and optional '#' (accepts both "#420" and "420").
    while (*txt == ' ' || *txt == '\t') ++txt;
    if (*txt == '#') ++txt;
    while (*txt == ' ' || *txt == '\t') ++txt;

    char* endptr = nullptr;
    const long target_1based = std::strtol(txt, &endptr, 10);
    if (endptr == txt || target_1based <= 0) return;

    const gsize target_idx = static_cast<gsize>(target_1based - 1);
    if (target_idx >= total_count) return;

    // If the target epoch is outside the currently filtered window, reset to full range.
    gsize begin = gnss_epoch_list_model_get_begin(model_);
    guint count = g_list_model_get_n_items(G_LIST_MODEL(model_));
    if (target_idx < begin || target_idx >= begin + count) {
        gnss_epoch_list_model_set_range(model_, 0, total_count);
        begin = 0;
        count = g_list_model_get_n_items(G_LIST_MODEL(model_));
    }
    if (count == 0) return;

    highlighted_epoch_ = target_idx;
    refresh_visible_list();

    const guint pos = static_cast<guint>(target_idx - begin);

#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_list_view_scroll_to(GTK_LIST_VIEW(list_view_), pos, GTK_LIST_SCROLL_FOCUS, nullptr);
#else
    if (!gtk_widget_activate_action(list_view_, "list.scroll-to-item", "u", pos)) {
        GtkAdjustment* vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scrolled_window_));
        if (vadj) {
            const double upper = gtk_adjustment_get_upper(vadj);
            const double page = gtk_adjustment_get_page_size(vadj);
            const double max_val = (upper > page) ? (upper - page) : 0.0;
            const double ratio = static_cast<double>(pos) / static_cast<double>(count);
            double target_y = ratio * upper;
            if (target_y > max_val) target_y = max_val;
            gtk_adjustment_set_value(vadj, target_y);
        }
    }
#endif
}

void MainWindow::jump_to_data_row() {
    const gsize total_count = g_list_model_get_n_items(G_LIST_MODEL(model_));
    if (total_count == 0) return;

    const char* txt = gtk_editable_get_text(GTK_EDITABLE(data_jump_entry_));
    if (!txt || txt[0] == '\0') return;
    while (*txt == ' ' || *txt == '\t' || *txt == '#') ++txt;
    char* endptr = nullptr;
    const long row_1based = std::strtol(txt, &endptr, 10);
    if (endptr == txt || row_1based <= 0) return;
    const gsize target_idx = static_cast<gsize>(row_1based - 1);
    if (target_idx >= total_count) return;

    highlighted_epoch_ = target_idx;
    refresh_visible_list();
    const guint pos = static_cast<guint>(target_idx);
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_list_view_scroll_to(GTK_LIST_VIEW(list_view_), pos, GTK_LIST_SCROLL_FOCUS, nullptr);
#else
    if (!gtk_widget_activate_action(list_view_, "list.scroll-to-item", "u", pos)) {
        GtkAdjustment* vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scrolled_window_));
        if (vadj) {
            const double upper = gtk_adjustment_get_upper(vadj);
            const double page = gtk_adjustment_get_page_size(vadj);
            const double max_val = (upper > page) ? (upper - page) : 0.0;
            double target_y = (static_cast<double>(pos) / static_cast<double>(total_count)) * upper;
            if (target_y > max_val) target_y = max_val;
            gtk_adjustment_set_value(vadj, target_y);
        }
    }
#endif
}

void MainWindow::apply_diff_controls() {
    if (active_format_ != ActiveFormat::Diff || !diff_engine_) return;
    diff::DiffConfig cfg;
    cfg.explicit_pairs = interactive_pairs_;
    if (cfg.explicit_pairs.empty()) {
        cfg.columns = split_comma_tokens(gtk_editable_get_text(GTK_EDITABLE(diff_cols_entry_)));
    }

    const char* s_txt = gtk_editable_get_text(GTK_EDITABLE(diff_start_entry_));
    if (s_txt && s_txt[0] != '\0') {
        const long v = std::atol(s_txt);
        if (v >= 1) cfg.start_row = static_cast<size_t>(v - 1);
    }
    const char* e_txt = gtk_editable_get_text(GTK_EDITABLE(diff_end_entry_));
    if (e_txt && e_txt[0] != '\0') {
        const long v = std::atol(e_txt);
        if (v >= 1) cfg.end_row = static_cast<size_t>(v);
    }
    const char* tol_txt = gtk_editable_get_text(GTK_EDITABLE(diff_tol_entry_));
    if (tol_txt && tol_txt[0] != '\0') {
        cfg.numeric_tolerance = std::atof(tol_txt);
    }
    cfg.only_differences = gtk_check_button_get_active(diff_only_chk_) != FALSE;

    diff_engine_->configure(cfg);
    rebuild_diff_header_bar();
    update_stats_bar();
    gnss_epoch_list_model_set_range(model_, 0, diff_engine_->display_row_count());
}

void MainWindow::refresh_visible_list() {
    if (active_format_ == ActiveFormat::None) return;
    const gsize b = gnss_epoch_list_model_get_begin(model_);
    const gsize e = b + g_list_model_get_n_items(G_LIST_MODEL(model_));
    gnss_epoch_list_model_set_range(model_, b, e);
}

// ---- Signal Callbacks ----

void MainWindow::on_home_clicked(GtkButton*, gpointer user_data) {
    static_cast<MainWindow*>(user_data)->show_home_page();
}

void MainWindow::on_home_type_changed(GObject*, GParamSpec*, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    const guint sel = gtk_drop_down_get_selected(self->home_type_dropdown_);
    const bool is_diff = (sel == 6);
    const bool is_gnss = (sel == 0 || sel == 1 || sel == 2 || sel == 3);
    gtk_widget_set_visible(self->home_path_b_row_, is_diff ? TRUE : FALSE);
    gtk_widget_set_visible(self->home_diff_filters_box_, is_diff ? TRUE : FALSE);
    gtk_widget_set_visible(self->home_gnss_filters_box_, is_gnss ? TRUE : FALSE);
}

void MainWindow::on_home_browse_b_clicked(GtkButton*, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
#if GTK_CHECK_VERSION(4, 10, 0)
    GtkFileDialog* dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Select File B for KDiff");
    gtk_file_dialog_open(dialog, GTK_WINDOW(self->window_), nullptr, &MainWindow::on_home_browse_b_done, self);
    g_object_unref(dialog);
#else
    GtkFileChooserNative* native = gtk_file_chooser_native_new(
        "Select File B for KDiff",
        GTK_WINDOW(self->window_),
        GTK_FILE_CHOOSER_ACTION_OPEN,
        "_Select",
        "_Cancel");
    g_signal_connect(native, "response", G_CALLBACK(&MainWindow::on_home_browse_b_response), self);
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(native));
#endif
}

#if GTK_CHECK_VERSION(4, 10, 0)
void MainWindow::on_home_browse_b_done(GObject* source, GAsyncResult* res, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    GError* err = nullptr;
    GFile* file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), res, &err);
    if (err) { g_error_free(err); return; }
    if (file) {
        char* path = g_file_get_path(file);
        if (path) {
            gtk_editable_set_text(GTK_EDITABLE(self->home_path_b_entry_), path);
            g_free(path);
        }
        g_object_unref(file);
    }
}
#else
void MainWindow::on_home_browse_b_response(GtkNativeDialog* dialog, int response, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    if (response == GTK_RESPONSE_ACCEPT) {
        GFile* file = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(dialog));
        if (file) {
            char* path = g_file_get_path(file);
            if (path) {
                gtk_editable_set_text(GTK_EDITABLE(self->home_path_b_entry_), path);
                g_free(path);
            }
            g_object_unref(file);
        }
    }
    g_object_unref(dialog);
}
#endif

void MainWindow::on_home_browse_clicked(GtkButton*, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
#if GTK_CHECK_VERSION(4, 10, 0)
    GtkFileDialog* dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Select RINEX Obs or EMS File");
    gtk_file_dialog_open(dialog, GTK_WINDOW(self->window_), nullptr, &MainWindow::on_home_browse_done, self);
    g_object_unref(dialog);
#else
    GtkFileChooserNative* native = gtk_file_chooser_native_new(
        "Select RINEX Obs or EMS File",
        GTK_WINDOW(self->window_),
        GTK_FILE_CHOOSER_ACTION_OPEN,
        "_Select",
        "_Cancel");
    g_signal_connect(native, "response", G_CALLBACK(&MainWindow::on_home_browse_response), self);
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(native));
#endif
}

#if GTK_CHECK_VERSION(4, 10, 0)
void MainWindow::on_home_browse_done(GObject* source, GAsyncResult* res, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    GError* err = nullptr;
    GFile* file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), res, &err);
    if (err) { g_error_free(err); return; }
    if (file) {
        char* path = g_file_get_path(file);
        if (path) {
            gtk_editable_set_text(GTK_EDITABLE(self->home_path_entry_), path);
            g_free(path);
        }
        g_object_unref(file);
    }
}
#else
void MainWindow::on_home_browse_response(GtkNativeDialog* dialog, int response, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    if (response == GTK_RESPONSE_ACCEPT) {
        GFile* file = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(dialog));
        if (file) {
            char* path = g_file_get_path(file);
            if (path) {
                gtk_editable_set_text(GTK_EDITABLE(self->home_path_entry_), path);
                g_free(path);
            }
            g_object_unref(file);
        }
    }
    g_object_unref(dialog);
}
#endif

void MainWindow::on_home_clear_clicked(GtkButton*, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    gtk_editable_set_text(GTK_EDITABLE(self->home_start_entry_), "");
    gtk_editable_set_text(GTK_EDITABLE(self->home_end_entry_), "");
    gtk_drop_down_set_selected(self->home_constellation_dropdown_, 0);
    gtk_editable_set_text(GTK_EDITABLE(self->home_sats_entry_), "");
    gtk_editable_set_text(GTK_EDITABLE(self->home_diff_cols_entry_), "");
    gtk_editable_set_text(GTK_EDITABLE(self->home_diff_start_row_entry_), "");
    gtk_editable_set_text(GTK_EDITABLE(self->home_diff_end_row_entry_), "");
    gtk_editable_set_text(GTK_EDITABLE(self->home_diff_tol_entry_), "");
    gtk_check_button_set_active(self->home_diff_only_chk_, FALSE);
}

void MainWindow::on_home_load_clicked(GtkButton*, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    const char* path_txt = gtk_editable_get_text(GTK_EDITABLE(self->home_path_entry_));
    if (!path_txt || path_txt[0] == '\0') return;

    const guint type_sel = gtk_drop_down_get_selected(self->home_type_dropdown_);

    // KDiff Two-File Comparison Mode
    if (type_sel == 6) {
        const char* path_b_txt = gtk_editable_get_text(GTK_EDITABLE(self->home_path_b_entry_));
        if (!path_b_txt || path_b_txt[0] == '\0') return;

        diff::DiffConfig cfg;
        const char* cols_t = gtk_editable_get_text(GTK_EDITABLE(self->home_diff_cols_entry_));
        const char* sr_t = gtk_editable_get_text(GTK_EDITABLE(self->home_diff_start_row_entry_));
        const char* er_t = gtk_editable_get_text(GTK_EDITABLE(self->home_diff_end_row_entry_));
        const char* tol_t = gtk_editable_get_text(GTK_EDITABLE(self->home_diff_tol_entry_));
        const bool only_d = gtk_check_button_get_active(self->home_diff_only_chk_) != FALSE;

        gtk_editable_set_text(GTK_EDITABLE(self->diff_cols_entry_), cols_t ? cols_t : "");
        gtk_editable_set_text(GTK_EDITABLE(self->diff_start_entry_), sr_t ? sr_t : "");
        gtk_editable_set_text(GTK_EDITABLE(self->diff_end_entry_), er_t ? er_t : "");
        gtk_editable_set_text(GTK_EDITABLE(self->diff_tol_entry_), tol_t ? tol_t : "");
        gtk_check_button_set_active(self->diff_only_chk_, only_d ? TRUE : FALSE);

        cfg.columns = split_comma_tokens(cols_t);
        if (sr_t && sr_t[0] != '\0') { const long v = std::atol(sr_t); if (v >= 1) cfg.start_row = static_cast<size_t>(v - 1); }
        if (er_t && er_t[0] != '\0') { const long v = std::atol(er_t); if (v >= 1) cfg.end_row = static_cast<size_t>(v); }
        if (tol_t && tol_t[0] != '\0') cfg.numeric_tolerance = std::atof(tol_t);
        cfg.only_differences = only_d;

        self->open_diff_files(path_txt, path_b_txt, cfg);
        return;
    }

    ActiveFormat forced = ActiveFormat::None;
    if (type_sel == 1) forced = ActiveFormat::RinexObs;
    else if (type_sel == 2) forced = ActiveFormat::RinexNav;
    else if (type_sel == 3) forced = ActiveFormat::Ems;
    else if (type_sel == 4) forced = ActiveFormat::Tabular;
    else if (type_sel == 5) forced = ActiveFormat::Hdf5;

    // Pre-configured GNSS Filters
    const char* s_txt = gtk_editable_get_text(GTK_EDITABLE(self->home_start_entry_));
    const char* e_txt = gtk_editable_get_text(GTK_EDITABLE(self->home_end_entry_));
    self->pending_start_time_ = s_txt ? s_txt : "";
    self->pending_end_time_ = e_txt ? e_txt : "";

    const guint c_sel = gtk_drop_down_get_selected(self->home_constellation_dropdown_);
    gtk_drop_down_set_selected(self->constellation_dropdown_, c_sel);
    static constexpr char kMap[] = {'\0', 'G', 'R', 'E', 'C', 'J'};
    self->constellation_filter_ = (c_sel < sizeof(kMap)) ? kMap[c_sel] : '\0';

    const char* sats_txt = gtk_editable_get_text(GTK_EDITABLE(self->home_sats_entry_));
    gtk_editable_set_text(GTK_EDITABLE(self->sat_filter_entry_), sats_txt ? sats_txt : "");
    self->apply_satellite_filter_from_text(sats_txt);

    self->open_file(path_txt, forced);
}

void MainWindow::on_open_clicked(GtkButton*, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
#if GTK_CHECK_VERSION(4, 10, 0)
    GtkFileDialog* dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Open RINEX Observation File");
    gtk_file_dialog_open(dialog, GTK_WINDOW(self->window_), nullptr, &MainWindow::on_file_dialog_done, self);
    g_object_unref(dialog);
#else
    GtkFileChooserNative* native = gtk_file_chooser_native_new(
        "Open RINEX Observation File",
        GTK_WINDOW(self->window_),
        GTK_FILE_CHOOSER_ACTION_OPEN,
        "_Open",
        "_Cancel");
    g_signal_connect(native, "response", G_CALLBACK(&MainWindow::on_file_chooser_response), self);
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(native));
#endif
}

#if GTK_CHECK_VERSION(4, 10, 0)
void MainWindow::on_file_dialog_done(GObject* source, GAsyncResult* res, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    GError* err = nullptr;
    GFile* file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (file) {
        char* path = g_file_get_path(file);
        if (path) {
            self->open_file(path);
            g_free(path);
        }
        g_object_unref(file);
    }
}
#else
void MainWindow::on_file_chooser_response(GtkNativeDialog* dialog, int response, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    if (response == GTK_RESPONSE_ACCEPT) {
        GFile* file = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(dialog));
        if (file) {
            char* path = g_file_get_path(file);
            if (path) {
                self->open_file(path);
                g_free(path);
            }
            g_object_unref(file);
        }
    }
    g_object_unref(dialog);
}
#endif

void MainWindow::on_colors_toggled(GtkToggleButton* btn, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    if (gtk_toggle_button_get_active(btn)) {
        gtk_widget_add_css_class(self->content_root_, "colors-enabled");
    } else {
        gtk_widget_remove_css_class(self->content_root_, "colors-enabled");
    }
}

void MainWindow::on_hover_toggled(GtkToggleButton* btn, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    self->hover_enabled_ = gtk_toggle_button_get_active(btn) != FALSE;
}

void MainWindow::on_stats_clicked(GtkButton*, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    if (self->active_format_ == ActiveFormat::RinexObs && self->rinex_index_) {
        self->show_inspector(self->rinex_index_->describe_stats());
    } else if (self->active_format_ == ActiveFormat::RinexNav && self->rinex_nav_index_) {
        self->show_inspector(self->rinex_nav_index_->describe_stats());
    } else if (self->active_format_ == ActiveFormat::Ems && self->ems_index_) {
        self->show_inspector(self->ems_index_->describe_stats());
    } else if (self->active_format_ == ActiveFormat::Tabular && self->tabular_index_) {
        self->show_inspector(self->tabular_index_->describe_stats());
    } else if (self->active_format_ == ActiveFormat::Hdf5 && self->hdf5_reader_) {
        self->show_inspector(self->hdf5_reader_->describe_stats());
    } else if (self->active_format_ == ActiveFormat::Diff && self->diff_engine_) {
        self->show_inspector(self->diff_engine_->describe_stats());
    }
}

void MainWindow::on_data_jump_clicked(GtkButton*, gpointer user_data) {
    static_cast<MainWindow*>(user_data)->jump_to_data_row();
}

void MainWindow::on_data_jump_activate(GtkEntry*, gpointer user_data) {
    static_cast<MainWindow*>(user_data)->jump_to_data_row();
}

void MainWindow::on_hdf5_dataset_changed(GObject*, GParamSpec*, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    if (self->active_format_ != ActiveFormat::Hdf5 || !self->hdf5_reader_) return;
    const guint sel = gtk_drop_down_get_selected(self->hdf5_ds_dropdown_);
    if (self->hdf5_reader_->select_dataset(sel)) {
        self->rebuild_column_header_bar(self->hdf5_reader_->headers());
        self->update_stats_bar();
        gnss_epoch_list_model_set_range(self->model_, 0, self->hdf5_reader_->row_count());
    }
}

void MainWindow::on_diff_apply_clicked(GtkButton*, gpointer user_data) {
    static_cast<MainWindow*>(user_data)->apply_diff_controls();
}

void MainWindow::on_diff_apply_activate(GtkEntry*, gpointer user_data) {
    static_cast<MainWindow*>(user_data)->apply_diff_controls();
}

void MainWindow::on_diff_clear_pairs_clicked(GtkButton*, gpointer user_data) {
    static_cast<MainWindow*>(user_data)->clear_interactive_pairs();
}

void MainWindow::on_inspector_close_clicked(GtkButton*, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    gtk_widget_set_visible(self->inspector_pane_, FALSE);
}

void MainWindow::on_filter_clicked(GtkButton*, gpointer user_data) {
    static_cast<MainWindow*>(user_data)->apply_time_filter();
}

void MainWindow::on_filter_activate(GtkEntry*, gpointer user_data) {
    static_cast<MainWindow*>(user_data)->apply_time_filter();
}

void MainWindow::on_reset_clicked(GtkButton*, gpointer user_data) {
    static_cast<MainWindow*>(user_data)->reset_time_filter();
}

void MainWindow::on_jump_clicked(GtkButton*, gpointer user_data) {
    static_cast<MainWindow*>(user_data)->jump_to_epoch();
}

void MainWindow::on_jump_activate(GtkEntry*, gpointer user_data) {
    static_cast<MainWindow*>(user_data)->jump_to_epoch();
}

void MainWindow::on_constellation_changed(GObject*, GParamSpec*, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    static constexpr char kMap[] = {'\0', 'G', 'R', 'E', 'C', 'J'};
    const guint sel = gtk_drop_down_get_selected(self->constellation_dropdown_);
    self->constellation_filter_ = (sel < sizeof(kMap)) ? kMap[sel] : '\0';
    self->refresh_visible_list();
}

void MainWindow::on_sat_filter_activate(GtkEntry* entry, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    self->apply_satellite_filter_from_text(gtk_editable_get_text(GTK_EDITABLE(entry)));
    self->refresh_visible_list();
}

// ---- High-Speed Widget-Pooled GtkListView Factory ----

void MainWindow::on_factory_setup(GtkSignalListItemFactory*, GtkListItem* item, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);

    GtkWidget* card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_widget_add_css_class(card, "epoch-card");

    auto* state = new EpochCardWidgets{};
    state->win = self;
    state->card = card;

    // Create the epoch header label once per recycled row.
    state->ep_label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(state->ep_label), 0.0f);
    gtk_widget_add_css_class(state->ep_label, "epoch-header");
    gtk_widget_set_cursor_from_name(state->ep_label, "pointer");
    gtk_widget_set_has_tooltip(state->ep_label, TRUE);
    g_signal_connect(state->ep_label, "query-tooltip", G_CALLBACK(on_epoch_query_tooltip), state);

    GtkGesture* ep_click = gtk_gesture_click_new();
    g_signal_connect(ep_click, "pressed", G_CALLBACK(on_epoch_clicked), state);
    gtk_widget_add_controller(state->ep_label, GTK_EVENT_CONTROLLER(ep_click));

    gtk_box_append(GTK_BOX(card), state->ep_label);

    // Create pooled EMS single-line row once per recycled card.
    state->ems_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(state->ems_box, "sat-row");
    gtk_widget_set_visible(state->ems_box, FALSE);

    state->ems_prn_badge = gtk_label_new("");
    gtk_widget_add_css_class(state->ems_prn_badge, "sat-badge");
    gtk_widget_add_css_class(state->ems_prn_badge, "sat-other");

    state->ems_mt_badge = gtk_label_new("");
    gtk_widget_add_css_class(state->ems_mt_badge, "sat-badge");

    state->ems_hex_label = gtk_label_new("");
    gtk_widget_add_css_class(state->ems_hex_label, "ems-hex");
    gtk_widget_set_cursor_from_name(state->ems_hex_label, "pointer");
    gtk_widget_set_has_tooltip(state->ems_hex_label, TRUE);
    g_signal_connect(state->ems_hex_label, "query-tooltip", G_CALLBACK(on_ems_hex_query_tooltip), state);

    GtkGesture* hex_click = gtk_gesture_click_new();
    g_signal_connect(hex_click, "pressed", G_CALLBACK(on_ems_hex_clicked), state);
    gtk_widget_add_controller(state->ems_hex_label, GTK_EVENT_CONTROLLER(hex_click));

    gtk_box_append(GTK_BOX(state->ems_box), state->ems_prn_badge);
    gtk_box_append(GTK_BOX(state->ems_box), state->ems_mt_badge);
    gtk_box_append(GTK_BOX(state->ems_box), state->ems_hex_label);
    gtk_box_append(GTK_BOX(card), state->ems_box);

    // Inline drop-down drawer below the EMS row (hidden unless expanded)
    state->ems_dropdown = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_add_css_class(state->ems_dropdown, "ems-dropdown");
    gtk_widget_set_visible(state->ems_dropdown, FALSE);

    state->ems_dropdown_title = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(state->ems_dropdown_title), 0.0f);
    gtk_label_set_selectable(GTK_LABEL(state->ems_dropdown_title), TRUE);
    gtk_widget_add_css_class(state->ems_dropdown_title, "ems-dropdown-title");

    state->ems_dropdown_body = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(state->ems_dropdown_body), 0.0f);
    gtk_label_set_selectable(GTK_LABEL(state->ems_dropdown_body), TRUE);
    gtk_widget_add_css_class(state->ems_dropdown_body, "ems-dropdown-body");

    gtk_box_append(GTK_BOX(state->ems_dropdown), state->ems_dropdown_title);
    gtk_box_append(GTK_BOX(state->ems_dropdown), state->ems_dropdown_body);
    gtk_box_append(GTK_BOX(card), state->ems_dropdown);

    // Pooled Tabular / HDF5 / KDiff side-by-side single-line row (zero widget churn during scroll)
    state->tab_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_set_visible(state->tab_box, FALSE);
    state->tab_row_num = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(state->tab_row_num), 0.0f);
    gtk_widget_add_css_class(state->tab_row_num, "tab-row-num");
    gtk_box_append(GTK_BOX(state->tab_box), state->tab_row_num);

    state->tab_a_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    state->diff_divider = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(state->diff_divider, "diff-divider");
    gtk_widget_set_visible(state->diff_divider, FALSE);
    state->tab_b_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_set_visible(state->tab_b_box, FALSE);

    gtk_box_append(GTK_BOX(state->tab_box), state->tab_a_box);
    gtk_box_append(GTK_BOX(state->tab_box), state->diff_divider);
    gtk_box_append(GTK_BOX(state->tab_box), state->tab_b_box);
    gtk_box_append(GTK_BOX(card), state->tab_box);

    g_object_set_data_full(G_OBJECT(card), "card-state", state, destroy_card_widgets);
    gtk_list_item_set_child(item, card);
}

void MainWindow::on_factory_unbind(GtkSignalListItemFactory*, GtkListItem*, gpointer) {
    // Keep pooled widgets alive for instant reuse on the next bind()!
}

void MainWindow::on_factory_bind(GtkSignalListItemFactory*, GtkListItem* item, gpointer user_data) {
    auto* self = static_cast<MainWindow*>(user_data);
    if (self->active_format_ == ActiveFormat::None) return;

    auto* epoch_item = GNSS_EPOCH_ITEM(gtk_list_item_get_item(item));
    const gsize epoch_idx = gnss_epoch_item_get_index(epoch_item);

    GtkWidget* card = gtk_list_item_get_child(item);
    auto* state = static_cast<EpochCardWidgets*>(g_object_get_data(G_OBJECT(card), "card-state"));
    if (!state) return;

    state->epoch_idx = epoch_idx;

    if (self->highlighted_epoch_.has_value() && *self->highlighted_epoch_ == epoch_idx) {
        gtk_widget_add_css_class(card, "epoch-highlighted");
    } else {
        gtk_widget_remove_css_class(card, "epoch-highlighted");
    }

    // ---- Tabular / HDF5 / KDiff Modes ----
    if (self->active_format_ == ActiveFormat::Tabular ||
        self->active_format_ == ActiveFormat::Hdf5 ||
        self->active_format_ == ActiveFormat::Diff) {
        gtk_widget_set_visible(state->ep_label, FALSE);
        gtk_widget_set_visible(state->ems_box, FALSE);
        gtk_widget_set_visible(state->ems_dropdown, FALSE);
        for (auto& rw : state->sat_rows) gtk_widget_set_visible(rw.row_box, FALSE);
        gtk_widget_set_visible(state->tab_box, TRUE);

        static constexpr const char* kColTints[4] = {"col-tint-0", "col-tint-1", "col-tint-2", "col-tint-3"};

        auto ensure_pool_cell = [&](
            std::vector<std::unique_ptr<TabCellWidgets>>& pool,
            GtkWidget* parent_box,
            bool is_b,
            const char* base_css,
            size_t c) -> TabCellWidgets& {
            while (pool.size() <= c) {
                auto cell = std::make_unique<TabCellWidgets>();
                cell->card = state;
                cell->col_idx = pool.size();
                cell->is_file_b = is_b;
                cell->label = gtk_label_new("");
                gtk_label_set_xalign(GTK_LABEL(cell->label), 0.0f);
                gtk_label_set_ellipsize(GTK_LABEL(cell->label), PANGO_ELLIPSIZE_END);
                gtk_widget_add_css_class(cell->label, base_css);
                gtk_widget_set_cursor_from_name(cell->label, "pointer");
                gtk_widget_set_has_tooltip(cell->label, TRUE);
                g_signal_connect(cell->label, "query-tooltip", G_CALLBACK(on_tab_cell_query_tooltip), cell.get());

                GtkGesture* click = gtk_gesture_click_new();
                g_signal_connect(click, "pressed", G_CALLBACK(on_tab_cell_clicked), cell.get());
                gtk_widget_add_controller(cell->label, GTK_EVENT_CONTROLLER(click));

                gtk_box_append(GTK_BOX(parent_box), cell->label);
                pool.push_back(std::move(cell));
            }
            return *pool[c];
        };

        auto set_cell_class = [](TabCellWidgets& cw, const char* want_cls) {
            if (cw.color_class != want_cls) {
                if (cw.color_class[0] != '\0') gtk_widget_remove_css_class(cw.label, cw.color_class);
                if (want_cls[0] != '\0') gtk_widget_add_css_class(cw.label, want_cls);
                cw.color_class = want_cls;
            }
        };

        size_t shown_a = 0;
        size_t shown_b = 0;
        char row_num_buf[32];

        if (self->active_format_ == ActiveFormat::Tabular && self->tabular_index_) {
            gtk_widget_set_visible(state->diff_divider, FALSE);
            gtk_widget_set_visible(state->tab_b_box, FALSE);
            const auto* row = self->tabular_index_->read_row(epoch_idx);
            if (!row) return;
            std::snprintf(row_num_buf, sizeof(row_num_buf), "#%zu", row->row_index + 1);
            gtk_label_set_text(GTK_LABEL(state->tab_row_num), row_num_buf);
            shown_a = std::min<size_t>(std::max(self->tabular_index_->column_count(), row->cells.size()), 24);
            for (size_t c = 0; c < shown_a; ++c) {
                TabCellWidgets& cw = ensure_pool_cell(state->tab_cells, state->tab_a_box, false, "tab-cell", c);
                cw.col_idx = c;
                cw.is_file_b = false;
                gtk_widget_set_visible(cw.label, TRUE);
                const std::string& val = (c < row->cells.size()) ? row->cells[c] : "";
                gtk_label_set_text(GTK_LABEL(cw.label), val.empty() ? "—" : val.c_str());
                const bool is_nan = (val == "NaN" || val == "nan" || val == "Inf" || val == "-Inf");
                set_cell_class(cw, is_nan ? "obs-warning" : kColTints[c & 3U]);
            }
        } else if (self->active_format_ == ActiveFormat::Hdf5 && self->hdf5_reader_) {
            gtk_widget_set_visible(state->diff_divider, FALSE);
            gtk_widget_set_visible(state->tab_b_box, FALSE);
            const auto* row = self->hdf5_reader_->read_row(epoch_idx);
            if (!row) return;
            std::snprintf(row_num_buf, sizeof(row_num_buf), "#%zu", row->row_index + 1);
            gtk_label_set_text(GTK_LABEL(state->tab_row_num), row_num_buf);
            shown_a = std::min<size_t>(row->cells.size(), 24);
            for (size_t c = 0; c < shown_a; ++c) {
                TabCellWidgets& cw = ensure_pool_cell(state->tab_cells, state->tab_a_box, false, "tab-cell", c);
                cw.col_idx = c;
                cw.is_file_b = false;
                gtk_widget_set_visible(cw.label, TRUE);
                gtk_label_set_text(GTK_LABEL(cw.label), row->cells[c].c_str());
                set_cell_class(cw, kColTints[c & 3U]);
            }
        } else if (self->active_format_ == ActiveFormat::Diff && self->diff_engine_) {
            gtk_widget_set_visible(state->diff_divider, TRUE);
            gtk_widget_set_visible(state->tab_b_box, TRUE);
            const auto sbs = self->diff_engine_->compare_side_by_side_row(epoch_idx);
            std::snprintf(row_num_buf, sizeof(row_num_buf), "#%zu", sbs.row_index + 1);
            gtk_label_set_text(GTK_LABEL(state->tab_row_num), row_num_buf);

            auto status_cls = [](int pair_idx, diff::CellDiffStatus st) -> const char* {
                if (pair_idx < 0) return "diff-unpaired";
                if (st == diff::CellDiffStatus::Same) return "diff-same";
                if (st == diff::CellDiffStatus::Modified) return "diff-modified";
                return "diff-missing";
            };

            shown_a = std::min<size_t>(sbs.cells_a.size(), 12);
            for (size_t c = 0; c < shown_a; ++c) {
                TabCellWidgets& cw = ensure_pool_cell(state->tab_cells, state->tab_a_box, false, "tab-cell-sbs", c);
                cw.col_idx = c;
                cw.is_file_b = false;
                gtk_widget_set_visible(cw.label, TRUE);
                gtk_label_set_text(GTK_LABEL(cw.label), sbs.cells_a[c].empty() ? "—" : sbs.cells_a[c].c_str());
                set_cell_class(cw, status_cls(sbs.pair_idx_a[c], sbs.status_a[c]));
            }

            shown_b = std::min<size_t>(sbs.cells_b.size(), 12);
            for (size_t c = 0; c < shown_b; ++c) {
                TabCellWidgets& cw = ensure_pool_cell(state->tab_cells_b, state->tab_b_box, true, "tab-cell-sbs", c);
                cw.col_idx = c;
                cw.is_file_b = true;
                gtk_widget_set_visible(cw.label, TRUE);
                gtk_label_set_text(GTK_LABEL(cw.label), sbs.cells_b[c].empty() ? "—" : sbs.cells_b[c].c_str());
                set_cell_class(cw, status_cls(sbs.pair_idx_b[c], sbs.status_b[c]));
            }
        }

        for (size_t c = shown_a; c < state->tab_cells.size(); ++c) {
            gtk_widget_set_visible(state->tab_cells[c]->label, FALSE);
        }
        for (size_t c = shown_b; c < state->tab_cells_b.size(); ++c) {
            gtk_widget_set_visible(state->tab_cells_b[c]->label, FALSE);
        }
        return;
    }

    gtk_widget_set_visible(state->tab_box, FALSE);
    gtk_widget_set_visible(state->ep_label, TRUE);

    // ---- EMS Mode ----
    if (self->active_format_ == ActiveFormat::Ems && self->ems_index_) {
        const ems::ParsedEmsMessage* msg = self->ems_index_->read_message(epoch_idx);
        if (!msg) return;

        for (auto& rw : state->sat_rows) {
            gtk_widget_set_visible(rw.row_box, FALSE);
        }
        gtk_widget_set_visible(state->ems_box, TRUE);

        char hdr_buf[128];
        std::snprintf(
            hdr_buf, sizeof(hdr_buf), "> #%zu  %s   [%s]",
            msg->index + 1,
            msg->timestamp_str.c_str(),
            std::string(ems::sbas_message_type_name(msg->entry.msg_type)).c_str());
        gtk_label_set_text(GTK_LABEL(state->ep_label), hdr_buf);

        if (state->flag_warning) {
            state->flag_warning = false;
            gtk_widget_remove_css_class(state->ep_label, "flag-warning");
        }

        char prn_buf[16];
        std::snprintf(prn_buf, sizeof(prn_buf), "S%u", static_cast<unsigned>(msg->entry.prn));
        gtk_label_set_text(GTK_LABEL(state->ems_prn_badge), prn_buf);

        char mt_buf[16];
        std::snprintf(mt_buf, sizeof(mt_buf), "MT %02u", static_cast<unsigned>(msg->entry.msg_type));
        gtk_label_set_text(GTK_LABEL(state->ems_mt_badge), mt_buf);

        const char* want_mt_cls = color_tag_to_obs_css(ems::sbas_message_type_color(msg->entry.msg_type));
        if (state->ems_mt_class != want_mt_cls) {
            if (state->ems_mt_class[0] != '\0') gtk_widget_remove_css_class(state->ems_mt_badge, state->ems_mt_class);
            if (want_mt_cls[0] != '\0') gtk_widget_add_css_class(state->ems_mt_badge, want_mt_cls);
            state->ems_mt_class = want_mt_cls;
        }

        gtk_label_set_text(GTK_LABEL(state->ems_hex_label), msg->hex64.c_str());
        update_ems_dropdown_widget(state);
        return;
    }

    // ---- RINEX Nav Mode ----
    if (self->active_format_ == ActiveFormat::RinexNav && self->rinex_nav_index_) {
        const rinex::ParsedNavRecord* rec = self->rinex_nav_index_->read_record(epoch_idx);
        if (!rec) return;

        gtk_widget_set_visible(state->ems_box, FALSE);
        gtk_widget_set_visible(state->ems_dropdown, FALSE);

        // Apply constellation / satellite filter (hide body rows if filtered out)
        const bool filtered_out =
            (self->constellation_filter_ != '\0' && rec->entry.sys != self->constellation_filter_) ||
            (!self->satellite_filter_.empty() && self->satellite_filter_.count(rec->entry.sat_id) == 0);

        char hdr_buf[160];
        std::snprintf(
            hdr_buf, sizeof(hdr_buf), "> #%zu  %s (%s)  Toc: %s%s",
            rec->index + 1,
            rec->entry.sat_id.c_str(),
            std::string(rinex::constellation_name(rec->entry.sys)).c_str(),
            rec->toc_str.c_str(),
            filtered_out ? "   [filtered]" : "");
        gtk_label_set_text(GTK_LABEL(state->ep_label), hdr_buf);

        bool has_warn = false;
        for (const auto& p : rec->params) {
            if (p.warning) { has_warn = true; break; }
        }
        if (has_warn != state->flag_warning) {
            state->flag_warning = has_warn;
            if (has_warn) gtk_widget_add_css_class(state->ep_label, "flag-warning");
            else gtk_widget_remove_css_class(state->ep_label, "flag-warning");
        }

        if (filtered_out) {
            for (auto& rw : state->sat_rows) gtk_widget_set_visible(rw.row_box, FALSE);
            return;
        }

        // Display parameters in compact rows of 4 (Line 0 = Clock [3], Orbit 1..7 = [4 each])
        static constexpr const char* kLineNames[8] = {"CLK", "OR1", "OR2", "OR3", "OR4", "OR5", "OR6", "OR7"};
        size_t p_cursor = 0;
        size_t visible_row = 0;
        while (p_cursor < rec->params.size()) {
            const size_t n_in_row = (visible_row == 0) ? 3 : 4;
            const size_t row_end = std::min(rec->params.size(), p_cursor + n_in_row);

            if (visible_row >= state->sat_rows.size()) {
                SatRowWidgets rw;
                rw.row_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
                gtk_widget_add_css_class(rw.row_box, "sat-row");
                rw.badge = gtk_label_new("");
                gtk_widget_add_css_class(rw.badge, "sat-badge");
                gtk_box_append(GTK_BOX(rw.row_box), rw.badge);
                gtk_box_append(GTK_BOX(card), rw.row_box);
                state->sat_rows.push_back(std::move(rw));
            }

            SatRowWidgets& rw = state->sat_rows[visible_row];
            gtk_widget_set_visible(rw.row_box, TRUE);
            gtk_label_set_text(GTK_LABEL(rw.badge), visible_row < 8 ? kLineNames[visible_row] : "ORB");
            const char* want_bcls = constellation_css_class(rec->entry.sys);
            if (rw.badge_class != want_bcls) {
                if (rw.badge_class[0] != '\0') gtk_widget_remove_css_class(rw.badge, rw.badge_class);
                if (want_bcls[0] != '\0') gtk_widget_add_css_class(rw.badge, want_bcls);
                rw.badge_class = want_bcls;
            }

            size_t cell_pos = 0;
            for (size_t pi = p_cursor; pi < row_end; ++pi, ++cell_pos) {
                if (cell_pos >= rw.cells.size()) {
                    auto cell = std::make_unique<ObsCellWidgets>();
                    cell->card = state;
                    cell->label = gtk_label_new("");
                    gtk_widget_add_css_class(cell->label, "obs-cell");
                    gtk_widget_set_cursor_from_name(cell->label, "pointer");
                    gtk_widget_set_has_tooltip(cell->label, TRUE);
                    g_signal_connect(cell->label, "query-tooltip", G_CALLBACK(on_obs_query_tooltip), cell.get());
                    GtkGesture* cell_click = gtk_gesture_click_new();
                    g_signal_connect(cell_click, "pressed", G_CALLBACK(on_obs_clicked), cell.get());
                    gtk_widget_add_controller(cell->label, GTK_EVENT_CONTROLLER(cell_click));
                    gtk_box_append(GTK_BOX(rw.row_box), cell->label);
                    rw.cells.push_back(std::move(cell));
                }

                ObsCellWidgets& cw = *rw.cells[cell_pos];
                cw.sat_idx = 0;
                cw.slot_idx = pi;
                gtk_widget_set_visible(cw.label, TRUE);

                const auto& p = rec->params[pi];
                char vbuf[48];
                if (p.present) {
                    std::snprintf(vbuf, sizeof(vbuf), "%s: %.6g", p.name.c_str(), p.value);
                } else {
                    std::snprintf(vbuf, sizeof(vbuf), "%s: —", p.name.c_str());
                }
                gtk_label_set_text(GTK_LABEL(cw.label), vbuf);

                const char* want_cls = p.warning ? "obs-warning" :
                                       (!p.present ? "obs-muted" :
                                       (visible_row == 0 ? "obs-snr" : "obs-pseudorange"));
                if (cw.color_class != want_cls) {
                    if (cw.color_class[0] != '\0') gtk_widget_remove_css_class(cw.label, cw.color_class);
                    if (want_cls[0] != '\0') gtk_widget_add_css_class(cw.label, want_cls);
                    cw.color_class = want_cls;
                }
            }
            for (size_t c = cell_pos; c < rw.cells.size(); ++c) {
                gtk_widget_set_visible(rw.cells[c]->label, FALSE);
            }
            p_cursor = row_end;
            ++visible_row;
        }
        for (size_t r = visible_row; r < state->sat_rows.size(); ++r) {
            gtk_widget_set_visible(state->sat_rows[r].row_box, FALSE);
        }
        return;
    }

    // ---- RINEX Obs Mode ----
    if (!self->rinex_index_) return;
    const rinex::ParsedEpoch* epoch = self->rinex_index_->read_epoch(epoch_idx);
    if (!epoch) return;

    gtk_widget_set_visible(state->ems_box, FALSE);
    gtk_widget_set_visible(state->ems_dropdown, FALSE);

    // 1) Update Epoch Header text using zero-allocation stack buffer
    char hdr_buf[128];
    std::snprintf(
        hdr_buf, sizeof(hdr_buf), "> #%zu  %s   [Flag: %u]   [%zu sats]",
        epoch->index + 1,
        epoch->timestamp_str.c_str(),
        static_cast<unsigned>(epoch->entry.flag),
        epoch->satellites.size());
    gtk_label_set_text(GTK_LABEL(state->ep_label), hdr_buf);

    const bool is_warn = (epoch->entry.flag != 0);
    if (is_warn != state->flag_warning) {
        state->flag_warning = is_warn;
        if (is_warn) gtk_widget_add_css_class(state->ep_label, "flag-warning");
        else gtk_widget_remove_css_class(state->ep_label, "flag-warning");
    }

    // 2) Reuse pooled satellite rows & observable cells (zero widget creation during scroll!)
    const auto& sys_types = self->rinex_index_->header().sys_obs_types;
    size_t visible_row = 0;

    for (size_t s = 0; s < epoch->satellites.size(); ++s) {
        const auto& sat = epoch->satellites[s];
        if (self->constellation_filter_ != '\0' && sat.sys != self->constellation_filter_) {
            continue;
        }
        if (!self->satellite_filter_.empty() && self->satellite_filter_.count(sat.sat_id) == 0) {
            continue;
        }

        if (visible_row >= state->sat_rows.size()) {
            SatRowWidgets rw;
            rw.row_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
            gtk_widget_add_css_class(rw.row_box, "sat-row");
            rw.badge = gtk_label_new("");
            gtk_widget_add_css_class(rw.badge, "sat-badge");
            gtk_box_append(GTK_BOX(rw.row_box), rw.badge);
            gtk_box_append(GTK_BOX(card), rw.row_box);
            state->sat_rows.push_back(std::move(rw));
        }

        SatRowWidgets& rw = state->sat_rows[visible_row];
        gtk_widget_set_visible(rw.row_box, TRUE);
        gtk_label_set_text(GTK_LABEL(rw.badge), sat.sat_id.c_str());

        const char* want_badge_cls = constellation_css_class(sat.sys);
        if (rw.badge_class != want_badge_cls) {
            if (rw.badge_class[0] != '\0') gtk_widget_remove_css_class(rw.badge, rw.badge_class);
            if (want_badge_cls[0] != '\0') gtk_widget_add_css_class(rw.badge, want_badge_cls);
            rw.badge_class = want_badge_cls;
        }

        auto it_codes = sys_types.find(sat.sys);
        const size_t n_slots = (it_codes != sys_types.end()) ? it_codes->second.size() : sat.values.size();

        for (size_t slot = 0; slot < n_slots; ++slot) {
            if (slot >= rw.cells.size()) {
                auto cell = std::make_unique<ObsCellWidgets>();
                cell->card = state;
                cell->label = gtk_label_new("");
                gtk_widget_add_css_class(cell->label, "obs-cell");
                gtk_widget_set_cursor_from_name(cell->label, "pointer");
                gtk_widget_set_has_tooltip(cell->label, TRUE);
                g_signal_connect(cell->label, "query-tooltip", G_CALLBACK(on_obs_query_tooltip), cell.get());

                GtkGesture* cell_click = gtk_gesture_click_new();
                g_signal_connect(cell_click, "pressed", G_CALLBACK(on_obs_clicked), cell.get());
                gtk_widget_add_controller(cell->label, GTK_EVENT_CONTROLLER(cell_click));

                gtk_box_append(GTK_BOX(rw.row_box), cell->label);
                rw.cells.push_back(std::move(cell));
            }

            ObsCellWidgets& cw = *rw.cells[slot];
            cw.sat_idx = s;
            cw.slot_idx = slot;
            gtk_widget_set_visible(cw.label, TRUE);

            const bool present = (slot < sat.values.size() && sat.values[slot].present);
            const uint8_t lli = (slot < sat.values.size()) ? sat.values[slot].lli : 0;

            if (present) {
                char val_buf[24];
                std::snprintf(val_buf, sizeof(val_buf), "%14.3f", sat.values[slot].value);
                gtk_label_set_text(GTK_LABEL(cw.label), val_buf);
            } else {
                gtk_label_set_text(GTK_LABEL(cw.label), "       —      ");
            }

            const char obs_ch = (it_codes != sys_types.end() && !it_codes->second[slot].empty())
                                    ? it_codes->second[slot][0]
                                    : '\0';
            const char* want_cls = quick_obs_css_class(obs_ch, present, lli);
            if (cw.color_class != want_cls) {
                if (cw.color_class[0] != '\0') gtk_widget_remove_css_class(cw.label, cw.color_class);
                if (want_cls[0] != '\0') gtk_widget_add_css_class(cw.label, want_cls);
                cw.color_class = want_cls;
            }
        }

        for (size_t slot = n_slots; slot < rw.cells.size(); ++slot) {
            gtk_widget_set_visible(rw.cells[slot]->label, FALSE);
        }

        ++visible_row;
    }

    for (size_t r = visible_row; r < state->sat_rows.size(); ++r) {
        gtk_widget_set_visible(state->sat_rows[r].row_box, FALSE);
    }
}

} // namespace gnss::ui
