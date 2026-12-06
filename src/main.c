/* main.c - starts File Manager Pro.
 *
 *     filemanager.exe                 opens the last folder used (or your home folder)
 *     filemanager.exe "D:\Projects"   opens a specific folder
 */
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef G_OS_WIN32
#include <windows.h>
#endif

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

/* ----- log file and safe start ----------------------------------------------
 * The app has no console window, so on another PC a problem would be invisible.
 * Warnings and errors are also written to   %LOCALAPPDATA%\FileManagerC\app.log
 *
 * If the app crashes or fails before its window has appeared, the cause is almost
 * always the graphics driver. The app then starts itself again with GTK's software
 * drawing (GSK_RENDERER=cairo, which works on every PC) and leaves a note called
 * "software-drawing" next to the log, so later starts use it straight away.
 * Only if that fails too does it show a message box. */

static char *log_path;         /* UTF-8 */
static gunichar2 *log_path_w;  /* the same in UTF-16, for the crash handler (it must not allocate) */
static gunichar2 *safe_path_w; /* the "software-drawing" note */
static volatile gboolean window_shown;

static void log_line(const char *text)
{
    GDateTime *now = g_date_time_new_now_local();
    char *stamp = g_date_time_format(now, "%Y-%m-%d %H:%M:%S");
    FILE *f = g_fopen(log_path, "a");
    if (f) {
        fprintf(f, "%s  %s\n", stamp, text);
        fclose(f);
    }
    g_free(stamp);
    g_date_time_unref(now);
}

static void show_problem(const char *text)
{
#ifdef G_OS_WIN32
    char *msg = g_strdup_printf("%s\n\nDetails are saved in:\n%s", text, log_path);
    gunichar2 *w = g_utf8_to_utf16(msg, -1, NULL, NULL, NULL);
    MessageBoxW(NULL, (const wchar_t *)w, L"File Manager Pro", MB_OK | MB_ICONERROR);
    g_free(w);
    g_free(msg);
#else
    g_printerr("%s\n", text);
#endif
}

#ifdef G_OS_WIN32
static void log_line_raw(const char *text) /* no allocation, safe inside the crash handler */
{
    FILE *f;
    if (log_path_w && (f = _wfopen((const wchar_t *)log_path_w, L"a")) != NULL) {
        fprintf(f, "%s\n", text);
        fclose(f);
    }
}

/* Starts a new copy of the app with software drawing, if the window never appeared
 * and software drawing was not already in use. TRUE = the new copy is running. */
static gboolean restart_with_software_drawing(void)
{
    static wchar_t exe[MAX_PATH], cmd[4096], current[16];
    STARTUPINFOW si = {0};
    PROCESS_INFORMATION pi;
    FILE *f;

    if (window_shown)
        return FALSE;
    if (GetEnvironmentVariableW(L"GSK_RENDERER", current, 16) && wcscmp(current, L"cairo") == 0)
        return FALSE;
    if (GetModuleFileNameW(NULL, exe, MAX_PATH) == 0)
        return FALSE;
    wcsncpy(cmd, GetCommandLineW(), 4095);
    SetEnvironmentVariableW(L"GSK_RENDERER", L"cairo"); /* the new copy inherits it */
    if (safe_path_w && (f = _wfopen((const wchar_t *)safe_path_w, L"w")) != NULL) {
        fputs("The graphics driver failed when the app started, so it uses software drawing.\n"
              "Delete this file to try the graphics card again.\n", f);
        fclose(f);
    }
    si.cb = sizeof si;
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        return FALSE;
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    log_line_raw("Restarted the app with software drawing (GSK_RENDERER=cairo).");
    return TRUE;
}

static LONG WINAPI on_crash(EXCEPTION_POINTERS *e)
{
    /* Only fixed buffers here: memory may be in a bad state after a crash. */
    static wchar_t msg[512];
    static char line[160];
    unsigned long code = (unsigned long)e->ExceptionRecord->ExceptionCode;

    _snprintf(line, sizeof line, "CRASH: exception 0x%08lx at address %p", code,
              e->ExceptionRecord->ExceptionAddress);
    log_line_raw(line);
    if (restart_with_software_drawing())
        return EXCEPTION_EXECUTE_HANDLER; /* this copy ends quietly, the new one takes over */
    _snwprintf(msg, 511, L"Sorry, the app crashed (error 0x%08lx).\n\nDetails are saved in:\n%ls", code,
               log_path_w ? (const wchar_t *)log_path_w : L"(no log file)");
    MessageBoxW(NULL, msg, L"File Manager Pro", MB_OK | MB_ICONERROR);
    return EXCEPTION_EXECUTE_HANDLER;
}
#else
static gboolean restart_with_software_drawing(void)
{
    return FALSE;
}
#endif

static GLogWriterOutput log_writer(GLogLevelFlags level, const GLogField *fields, gsize n, gpointer data)
{
    if (level & (G_LOG_LEVEL_ERROR | G_LOG_LEVEL_CRITICAL | G_LOG_LEVEL_WARNING)) {
        char *text = g_strstrip(g_log_writer_format_fields(level, fields, n, FALSE));
        /* GLib looks for D-Bus on every start; Windows has none and nothing needs it */
        if (strstr(text, "dbus binary not found") == NULL)
            log_line(text);
        if (level & G_LOG_LEVEL_ERROR) { /* GLib stops the program right after this */
            if (restart_with_software_drawing())
                _exit(1);
            show_problem(text);
        }
        g_free(text);
    }
    return g_log_writer_default(level, fields, n, data);
}

static void setup_log(void)
{
    char *dir = g_build_filename(g_get_user_data_dir(), "FileManagerC", NULL);
    char *safe = g_build_filename(dir, "software-drawing", NULL);
    char *cwd = g_get_current_dir();
    GStatBuf st;
    char *start;

    g_mkdir_with_parents(dir, 0700);
    log_path = g_build_filename(dir, "app.log", NULL);
    log_path_w = g_utf8_to_utf16(log_path, -1, NULL, NULL, NULL);
    safe_path_w = g_utf8_to_utf16(safe, -1, NULL, NULL, NULL);
    if (g_stat(log_path, &st) == 0 && st.st_size > 512 * 1024) /* keep it small */
        g_remove(log_path);

    /* This PC needed software drawing before: use it from the start. */
    if (g_file_test(safe, G_FILE_TEST_EXISTS))
        g_setenv("GSK_RENDERER", "cairo", FALSE);

    g_log_set_writer_func(log_writer, NULL, NULL);
#ifdef G_OS_WIN32
    SetUnhandledExceptionFilter(on_crash);
#endif
    start = g_strdup_printf("Starting. GTK %u.%u.%u, GSK_RENDERER=%s, folder %s", gtk_get_major_version(),
                            gtk_get_minor_version(), gtk_get_micro_version(),
                            g_getenv("GSK_RENDERER") ? g_getenv("GSK_RENDERER") : "(default)", cwd);
    log_line(start);
    g_free(start);
    g_free(cwd);
    g_free(safe);
    g_free(dir);
}

/* Writes which renderer GTK picked (GL, Vulkan or Cairo) once the window is on screen. */
static void window_mapped(GtkWidget *w, gpointer data)
{
    GskRenderer *r = gtk_native_get_renderer(GTK_NATIVE(w));
    char *text = g_strdup_printf("Window shown, drawing with %s", r ? G_OBJECT_TYPE_NAME(r) : "?");
    window_shown = TRUE;
    log_line(text);
    g_free(text);
}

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
#ifdef FM_TEST_CRASH
    if (g_strcmp0(g_getenv("GSK_RENDERER"), "cairo") != 0)
        *(volatile int *)NULL = 0; /* pretend the graphics driver crashed */
#endif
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
    g_signal_connect(win->window, "map", G_CALLBACK(window_mapped), NULL);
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
    setup_log();
    gapp = gtk_application_new("com.example.FileManagerPro", G_APPLICATION_HANDLES_COMMAND_LINE);
    g_signal_connect(gapp, "activate", G_CALLBACK(activate), &app);
    g_signal_connect(gapp, "command-line", G_CALLBACK(command_line), &app);
    status = g_application_run(G_APPLICATION(gapp), argc, argv);
    g_object_unref(gapp);
    {
        char *end = g_strdup_printf("Closed (status %d)", status);
        log_line(end);
        g_free(end);
    }
    if (!window_shown && status != 0 && !restart_with_software_drawing())
        show_problem("File Manager Pro could not start.");
    if (app.ops)
        fm_ops_free(app.ops);
    fm_bin_free(app.bin);
    g_free(app.start);
    return status;
}
