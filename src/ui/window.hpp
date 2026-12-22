#pragma once

#include "formats/diff/tabular_diff.hpp"
#include "formats/ems/ems_index.hpp"
#include "formats/hdf5/hdf5_reader.hpp"
#include "formats/rinex/rinex_nav.hpp"
#include "formats/rinex/rinex_obs.hpp"
#include "formats/tabular/tabular_index.hpp"
#include "ui/epoch_model.hpp"

#include <adwaita.h>
#include <gtk/gtk.h>

#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <unordered_set>

namespace gnss::ui {

enum class ActiveFormat : uint8_t {
    None = 0,
    RinexObs,
    RinexNav,
    Ems,
    Tabular,
    Hdf5,
    Diff,
};

class MainWindow {
public:
    explicit MainWindow(AdwApplication* app);
    ~MainWindow();

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    void present();
    void open_file(const std::filesystem::path& path, ActiveFormat forced_format = ActiveFormat::None);
    void open_diff_files(
        const std::filesystem::path& path_a,
        const std::filesystem::path& path_b,
        const diff::DiffConfig& initial_cfg);
    void show_home_page();
    void show_inspector(const core::HoverInfo& info);
    void on_diff_header_clicked(bool is_file_b, int col_idx);
    bool toggle_ems_row_expanded(gsize idx);
    [[nodiscard]] bool is_ems_row_expanded(gsize idx) const noexcept;
    [[nodiscard]] ActiveFormat active_format() const noexcept { return active_format_; }
    [[nodiscard]] rinex::RinexObsIndex* rinex_index() noexcept { return rinex_index_.get(); }
    [[nodiscard]] rinex::RinexNavIndex* rinex_nav_index() noexcept { return rinex_nav_index_.get(); }
    [[nodiscard]] ems::EmsIndex* ems_index() noexcept { return ems_index_.get(); }
    [[nodiscard]] tabular::TabularIndex* tabular_index() noexcept { return tabular_index_.get(); }
    [[nodiscard]] hdf5::Hdf5Reader* hdf5_reader() noexcept { return hdf5_reader_.get(); }
    [[nodiscard]] diff::TabularDiff* diff_engine() noexcept { return diff_engine_.get(); }
    [[nodiscard]] bool hover_enabled() const noexcept { return hover_enabled_; }

private:
    void build_ui();
    GtkWidget* build_home_page();
    void apply_time_filter();
    void reset_time_filter();
    void apply_satellite_filter_from_text(const char* text);
    void apply_diff_controls();
    void clear_interactive_pairs();
    void jump_to_epoch();
    void jump_to_data_row();
    void refresh_visible_list();
    void update_stats_bar();
    void rebuild_column_header_bar(const std::vector<std::string>& cols);
    void rebuild_diff_header_bar();
    void set_indexing_state(bool indexing, double fraction = 0.0, const char* status = nullptr);

    static void on_home_clicked(GtkButton*, gpointer user_data);
    static void on_open_clicked(GtkButton*, gpointer user_data);
    static void on_home_type_changed(GObject*, GParamSpec*, gpointer user_data);
    static void on_home_browse_clicked(GtkButton*, gpointer user_data);
    static void on_home_browse_b_clicked(GtkButton*, gpointer user_data);
    static void on_home_load_clicked(GtkButton*, gpointer user_data);
    static void on_home_clear_clicked(GtkButton*, gpointer user_data);
#if GTK_CHECK_VERSION(4, 10, 0)
    static void on_file_dialog_done(GObject* source, GAsyncResult* res, gpointer user_data);
    static void on_home_browse_done(GObject* source, GAsyncResult* res, gpointer user_data);
    static void on_home_browse_b_done(GObject* source, GAsyncResult* res, gpointer user_data);
#else
    static void on_file_chooser_response(GtkNativeDialog* dialog, int response, gpointer user_data);
    static void on_home_browse_response(GtkNativeDialog* dialog, int response, gpointer user_data);
    static void on_home_browse_b_response(GtkNativeDialog* dialog, int response, gpointer user_data);
#endif
    static void on_colors_toggled(GtkToggleButton* btn, gpointer user_data);
    static void on_hover_toggled(GtkToggleButton* btn, gpointer user_data);
    static void on_stats_clicked(GtkButton*, gpointer user_data);
    static void on_inspector_close_clicked(GtkButton*, gpointer user_data);
    static void on_filter_clicked(GtkButton*, gpointer user_data);
    static void on_filter_activate(GtkEntry*, gpointer user_data);
    static void on_reset_clicked(GtkButton*, gpointer user_data);
    static void on_jump_clicked(GtkButton*, gpointer user_data);
    static void on_jump_activate(GtkEntry*, gpointer user_data);
    static void on_data_jump_clicked(GtkButton*, gpointer user_data);
    static void on_data_jump_activate(GtkEntry*, gpointer user_data);
    static void on_hdf5_dataset_changed(GObject*, GParamSpec*, gpointer user_data);
    static void on_diff_apply_clicked(GtkButton*, gpointer user_data);
    static void on_diff_apply_activate(GtkEntry*, gpointer user_data);
    static void on_diff_clear_pairs_clicked(GtkButton*, gpointer user_data);
    static void on_constellation_changed(GObject*, GParamSpec*, gpointer user_data);
    static void on_sat_filter_activate(GtkEntry*, gpointer user_data);

    static void on_factory_setup(GtkSignalListItemFactory*, GtkListItem* item, gpointer user_data);
    static void on_factory_bind(GtkSignalListItemFactory*, GtkListItem* item, gpointer user_data);
    static void on_factory_unbind(GtkSignalListItemFactory*, GtkListItem* item, gpointer user_data);

    AdwApplicationWindow* window_ = nullptr;
    AdwWindowTitle* title_widget_ = nullptr;
    GtkProgressBar* progress_bar_ = nullptr;
    GtkWidget* content_root_ = nullptr;
    GtkWidget* page_stack_ = nullptr;
    GtkWidget* viewer_page_ = nullptr;
    GtkWidget* tf_bar_ = nullptr;
    GtkWidget* data_bar_ = nullptr;
    GtkWidget* col_header_bar_ = nullptr;
    GtkWidget* list_view_ = nullptr;
    GtkWidget* scrolled_window_ = nullptr;

    // Home Page widgets
    GtkDropDown* home_type_dropdown_ = nullptr;
    GtkEntry* home_path_entry_ = nullptr;
    GtkWidget* home_path_b_row_ = nullptr;
    GtkEntry* home_path_b_entry_ = nullptr;
    GtkWidget* home_gnss_filters_box_ = nullptr;
    GtkEntry* home_start_entry_ = nullptr;
    GtkEntry* home_end_entry_ = nullptr;
    GtkDropDown* home_constellation_dropdown_ = nullptr;
    GtkEntry* home_sats_entry_ = nullptr;
    GtkWidget* home_diff_filters_box_ = nullptr;
    GtkEntry* home_diff_cols_entry_ = nullptr;
    GtkEntry* home_diff_start_row_entry_ = nullptr;
    GtkEntry* home_diff_end_row_entry_ = nullptr;
    GtkEntry* home_diff_tol_entry_ = nullptr;
    GtkCheckButton* home_diff_only_chk_ = nullptr;

    // Data / HDF5 / KDiff Toolbar widgets
    GtkDropDown* hdf5_ds_dropdown_ = nullptr;
    GtkEntry* data_jump_entry_ = nullptr;
    GtkWidget* diff_controls_box_ = nullptr;
    GtkEntry* diff_cols_entry_ = nullptr;
    GtkEntry* diff_start_entry_ = nullptr;
    GtkEntry* diff_end_entry_ = nullptr;
    GtkEntry* diff_tol_entry_ = nullptr;
    GtkCheckButton* diff_only_chk_ = nullptr;
    GtkLabel* diff_pair_hint_lbl_ = nullptr;

    // Top Stats Summary Bar
    GtkWidget* stats_bar_ = nullptr;
    GtkLabel* stats_first_lbl_ = nullptr;
    GtkLabel* stats_last_lbl_ = nullptr;
    GtkLabel* stats_rate_lbl_ = nullptr;
    GtkLabel* stats_missing_lbl_ = nullptr;
    GtkButton* stats_sats_btn_ = nullptr;

    // Right-hand Click-to-Inspect panel (resizable via GtkPaned)
    GtkWidget* workspace_paned_ = nullptr;
    GtkWidget* inspector_pane_ = nullptr;
    GtkLabel* inspector_title_ = nullptr;
    GtkLabel* inspector_subtitle_ = nullptr;
    GtkLabel* inspector_details_ = nullptr;

    GtkEntry* start_time_entry_ = nullptr;
    GtkEntry* end_time_entry_ = nullptr;
    GtkEntry* jump_epoch_entry_ = nullptr;
    GtkDropDown* constellation_dropdown_ = nullptr;
    GtkEntry* sat_filter_entry_ = nullptr;

    GnssEpochListModel* model_ = nullptr;
    ActiveFormat active_format_ = ActiveFormat::None;
    std::unique_ptr<rinex::RinexObsIndex> rinex_index_;
    std::unique_ptr<rinex::RinexNavIndex> rinex_nav_index_;
    std::unique_ptr<ems::EmsIndex> ems_index_;
    std::unique_ptr<tabular::TabularIndex> tabular_index_;
    std::unique_ptr<hdf5::Hdf5Reader> hdf5_reader_;
    std::unique_ptr<diff::TabularDiff> diff_engine_;
    int pending_pair_col_a_ = -1;
    std::vector<std::pair<int, int>> interactive_pairs_;
    char constellation_filter_ = '\0'; // '\0' = All
    std::unordered_set<std::string> satellite_filter_; // Empty = All
    std::string pending_start_time_;
    std::string pending_end_time_;
    bool hover_enabled_ = true;
    std::optional<gsize> highlighted_epoch_;
    std::unordered_set<gsize> expanded_ems_rows_;

    std::atomic<bool> cancel_indexing_{false};
    std::jthread index_thread_;
};

} // namespace gnss::ui
