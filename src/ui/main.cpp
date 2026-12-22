#include "ui/window.hpp"

#include <adwaita.h>
#include <memory>

namespace {

struct AppContext {
    std::unique_ptr<gnss::ui::MainWindow> window;
};

void on_activate(GtkApplication* app, gpointer user_data) {
    auto* ctx = static_cast<AppContext*>(user_data);
    if (!ctx->window) {
        ctx->window = std::make_unique<gnss::ui::MainWindow>(ADW_APPLICATION(app));
    }
    ctx->window->present();
}

void on_open(GtkApplication* app, GFile** files, gint n_files, const gchar*, gpointer user_data) {
    auto* ctx = static_cast<AppContext*>(user_data);
    if (!ctx->window) {
        ctx->window = std::make_unique<gnss::ui::MainWindow>(ADW_APPLICATION(app));
    }
    ctx->window->present();
    if (n_files > 0 && files[0]) {
        char* path = g_file_get_path(files[0]);
        if (path) {
            ctx->window->open_file(path);
            g_free(path);
        }
    }
}

} // namespace

int main(int argc, char* argv[]) {
    g_set_prgname("org.gnss.Viewer");
    g_set_application_name("GNSS & Data Viewer");

    AdwApplication* app = adw_application_new(
        "org.gnss.Viewer",
        static_cast<GApplicationFlags>(G_APPLICATION_HANDLES_OPEN));

    AppContext ctx;
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), &ctx);
    g_signal_connect(app, "open", G_CALLBACK(on_open), &ctx);

    const int status = g_application_run(G_APPLICATION(app), argc, argv);
    ctx.window.reset();
    g_object_unref(app);
    return status;
}
