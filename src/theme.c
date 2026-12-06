/* theme.c - the app's look: a plain light theme with a blue header bar,
 * flat buttons and a bit of colour. Loaded on top of GTK's default theme. */
#include "theme.h"

static const char *APP_CSS =
    /* every widget, popups included: Segoe UI for text, Segoe UI Emoji for the icons */
    "* { font-family: 'Segoe UI', 'Segoe UI Emoji'; }"
    "window, .main-box {"
    "  background-color: #f4f6fb;"
    "  font-size: 10pt;"
    "  color: #222831;"
    "}"
    /* header bar at the top */
    ".banner {"
    "  background-color: #2f6fd6;"
    "  color: white; font-size: 15pt; font-weight: bold;"
    "  padding: 8px 14px;"
    "}"
    ".tagline { color: #d6e4ff; font-size: 9pt; font-weight: normal; }"
    /* menu bar */
    "popovermenubar { background-color: #ffffff; border-bottom: 1px solid #d5dbe7; }"
    "popovermenubar > item { padding: 4px 10px; }"
    "popovermenubar > item:selected { background-color: #e3ecfc; color: #1d4fa3; }"
    /* buttons */
    "button {"
    "  background-image: none; background-color: #ffffff;"
    "  border: 1px solid #c3cad8; border-radius: 4px; color: #222831;"
    "  padding: 4px 10px; box-shadow: none;"
    "}"
    "button:hover { background-color: #e8effc; border-color: #8fb0ea; }"
    "button:active { background-color: #d3e1fa; }"
    "button:disabled { background-color: #f1f3f7; color: #a3aab8; border-color: #dde1e9; }"
    "button.fancy { background-color: #2f6fd6; color: white; border-color: #2a62bf; font-weight: bold; }"
    "button.fancy:hover { background-color: #275fbd; }"
    "button.fancy:disabled { background-color: #a9c3ee; border-color: #a9c3ee; color: #ffffff; }"
    "button.danger { color: #c62828; }"
    "button.danger:hover { background-color: #fdecec; border-color: #e7a3a3; }"
    "button.danger:disabled { color: #e6b3b3; }"
    "button.nav { font-size: 12pt; padding: 0 8px; }"
    /* text boxes */
    "entry, spinbutton {"
    "  background-color: #ffffff; border: 1px solid #c3cad8; border-radius: 4px;"
    "}"
    "entry:focus-within { border-color: #2f6fd6; }"
    /* a text view takes its font from the view itself, so set it there too */
    "textview, textview text { font-family: Consolas, 'Courier New', 'Segoe UI Emoji', monospace; font-size: 10.5pt; }"
    "textview text { background-color: #ffffff; }"
    /* labels */
    ".heading { font-weight: bold; color: #1d4fa3; padding: 4px 2px 2px 2px; }"
    ".error-text { color: #c62828; }"
    ".muted { color: #6b7385; }"
    ".empty-label { font-size: 12pt; color: #8a93a6; }"
    ".big-number { font-size: 18pt; font-weight: bold; color: #1d4fa3; }"
    /* lists and tables */
    /* the border goes on the scrolled frame, not the list: GTK does not count a list's
     * own border when it measures the columns */
    "columnview, listview, .side-list { background-color: #ffffff; }"
    "scrolledwindow.frame { border: 1px solid #d5dbe7; border-radius: 0; }"
    "columnview > header > button {"
    "  background-color: #eef2f9; border: none; border-right: 1px solid #d5dbe7; border-bottom: 1px solid #d5dbe7;"
    "  border-radius: 0; font-weight: bold; color: #3b4458; padding: 3px 6px;"
    "}"
    "columnview row:nth-child(even) { background-color: #f8faff; }"
    "columnview row:hover, listview row:hover { background-color: #eef3fd; }"
    "columnview row:selected, listview row:selected, list.side-list row:selected { background-color: #cfe0fb; color: #10203f; }"
    ".hidden-file label, label.hidden-file { color: #9aa1b0; }"
    "list.side-list row { padding: 3px 6px; }"
    /* tabs */
    "notebook > header { background-color: #eef2f9; }"
    "notebook > header tab { padding: 4px 12px; }"
    "notebook > header tab:checked { color: #1d4fa3; border-bottom: 2px solid #2f6fd6; }"
    /* status bar */
    ".statusbar { background-color: #e3e8f2; border-top: 1px solid #cfd6e4; padding: 3px 10px; }"
    ".statusbar label { color: #3b4458; }"
    ".footer { font-size: 8pt; color: #8a93a6; padding: 2px 10px; }"
    "paned > separator { background-color: #d5dbe7; min-width: 1px; }";

void fm_theme_apply(void)
{
    GtkCssProvider *css = gtk_css_provider_new();
    GtkSettings *settings = gtk_settings_get_default();

    /* light theme even when Windows is in dark mode, so the colours above look right */
    g_object_set(settings, "gtk-interface-color-scheme", GTK_INTERFACE_COLOR_SCHEME_LIGHT, NULL);
    g_object_set(settings, "gtk-font-name", "Segoe UI 10", NULL);
    gtk_css_provider_load_from_string(css, APP_CSS);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
}
