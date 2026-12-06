/* main.c - starts File Manager Pro.
 *
 *     filemanager.exe                 opens the last folder used (or your home folder)
 *     filemanager.exe "D:\Projects"   opens a specific folder
 */
#include <gtk/gtk.h>

#include "dialogs.h"
#include "fsops.h"
#include "recyclebin.h"
#include "theme.h"
#include "window.h"

typedef struct {
    FmRecycleBin *bin;
    FmOps *ops;
    char *start; /* folder from the command line, or NULL */
} App;

static void activate(GtkApplication *gapp, gpointer data)
{
    App *app = data;
    GError *err = NULL;
    FmWindow *win;

    /* a second launch just brings the existing window forward */
    if (gtk_application_get_active_window(gapp)) {
        gtk_window_present(gtk_application_get_active_window(gapp));
        return;
    }
    fm_theme_apply();
    app->bin = fm_bin_open(NULL, &err);
    if (app->bin == NULL) {
        GtkWidget *w = gtk_application_window_new(gapp);
        gtk_window_present(GTK_WINDOW(w));
        fm_alert(GTK_WINDOW(w), "Could not set up the Recycle Bin folder", err->message);
        g_error_free(err);
        return;
    }
    app->ops = fm_ops_new(app->bin);
    win = fm_window_new(gapp, app->ops, app->start);
    gtk_window_present(win->window);
}

static int command_line(GApplication *gapp, GApplicationCommandLine *cmd, gpointer data)
{
    App *app = data;
    int argc;
    char **argv = g_application_command_line_get_arguments(cmd, &argc);
    if (argc > 1 && g_file_test(argv[1], G_FILE_TEST_IS_DIR))
        app->start = g_strdup(argv[1]);
    g_strfreev(argv);
    g_application_activate(gapp);
    return 0;
}

int main(int argc, char **argv)
{
    App app = {0};
    GtkApplication *gapp;
    int status;

    /* Draw text through fontconfig instead of the Windows font backend: the Windows one
     * cannot find a font for the emoji icons ("All font fallbacks failed"). */
    g_setenv("PANGOCAIRO_BACKEND", "fc", FALSE);
    gapp = gtk_application_new("com.example.FileManagerPro", G_APPLICATION_HANDLES_COMMAND_LINE);
    g_signal_connect(gapp, "activate", G_CALLBACK(activate), &app);
    g_signal_connect(gapp, "command-line", G_CALLBACK(command_line), &app);
    status = g_application_run(G_APPLICATION(gapp), argc, argv);
    g_object_unref(gapp);
    if (app.ops)
        fm_ops_free(app.ops);
    fm_bin_free(app.bin);
    g_free(app.start);
    return status;
}
