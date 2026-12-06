/* util.c - small helpers used everywhere: sizes, dates, names, paths. */
#include "util.h"

#include <string.h>

G_DEFINE_QUARK(fm-error-quark, fm_error)

char *fm_format_size(gint64 bytes)
{
    static const char *units[] = {"B", "KB", "MB", "GB", "TB"};
    double value = (double)bytes;
    int unit = 0;

    if (bytes < 1024)
        return g_strdup_printf("%" G_GINT64_FORMAT " B", bytes);
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        unit++;
    }
    return g_strdup_printf("%.1f %s", value, units[unit]);
}

char *fm_format_time(gint64 unix_seconds)
{
    GDateTime *dt;
    char *text;

    if (unix_seconds <= 0)
        return g_strdup("");
    dt = g_date_time_new_from_unix_local(unix_seconds);
    if (dt == NULL)
        return g_strdup("");
    text = g_date_time_format(dt, "%d-%m-%Y %H:%M");
    g_date_time_unref(dt);
    return text;
}

gboolean fm_validate_name(const char *name, char **why)
{
    /* Device names Windows reserves in every folder, with or without an extension. */
    static const char *reserved[] = {
        "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8",
        "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9", NULL,
    };
    const char *bad = "<>:\"/\\|?*";
    size_t len;
    char *stem, *dot;
    int i;

    if (name == NULL) {
        *why = g_strdup("The name cannot be empty.");
        return FALSE;
    }
    {
        char *trimmed = g_strstrip(g_strdup(name));
        gboolean empty = (*trimmed == '\0');
        g_free(trimmed);
        if (empty) {
            *why = g_strdup("The name cannot be empty.");
            return FALSE;
        }
    }
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        *why = g_strdup("'.' and '..' are not allowed as names.");
        return FALSE;
    }
    for (const char *p = name; *p; p++) {
        if (strchr(bad, *p) != NULL || (unsigned char)*p < 32) {
            *why = g_strdup_printf("A name cannot contain any of these characters:  %s", bad);
            return FALSE;
        }
    }
    len = strlen(name);
    if (name[len - 1] == '.' || name[len - 1] == ' ') {
        *why = g_strdup("A name cannot end with a dot or a space.");
        return FALSE;
    }
    if (len > 255) {
        *why = g_strdup("The name is too long (255 characters at most).");
        return FALSE;
    }
    stem = g_ascii_strup(name, -1);
    dot = strchr(stem, '.');
    if (dot)
        *dot = '\0';
    for (i = 0; reserved[i]; i++) {
        if (strcmp(stem, reserved[i]) == 0) {
            *why = g_strdup_printf("'%s' is a name Windows reserves for devices.", reserved[i]);
            g_free(stem);
            return FALSE;
        }
    }
    g_free(stem);
    return TRUE;
}

char *fm_unique_path(const char *folder, const char *name)
{
    char *path = g_build_filename(folder, name, NULL);
    const char *dot;
    char *stem, *ext;
    int n;

    if (!g_file_test(path, G_FILE_TEST_EXISTS))
        return path;
    g_free(path);

    /* "report.txt" -> "report" + ".txt"; a leading dot (".gitignore") is not an extension. */
    dot = strrchr(name, '.');
    if (dot && dot != name) {
        stem = g_strndup(name, dot - name);
        ext = g_strdup(dot);
    } else {
        stem = g_strdup(name);
        ext = g_strdup("");
    }
    for (n = 2;; n++) {
        char *candidate = g_strdup_printf("%s (%d)%s", stem, n, ext);
        path = g_build_filename(folder, candidate, NULL);
        g_free(candidate);
        if (!g_file_test(path, G_FILE_TEST_EXISTS))
            break;
        g_free(path);
    }
    g_free(stem);
    g_free(ext);
    return path;
}

char *fm_normalize(const char *path)
{
    char *copy = g_strdup(path), *clean;
    size_t len;

    g_strdelimit(copy, "/", G_DIR_SEPARATOR);
    /* "C:" alone would mean "the current folder on drive C"; treat it as the drive root. */
    if (strlen(copy) == 2 && copy[1] == ':') {
        char *root = g_strconcat(copy, G_DIR_SEPARATOR_S, NULL);
        g_free(copy);
        copy = root;
    }
    clean = g_canonicalize_filename(copy, NULL);
    g_free(copy);
    len = strlen(clean);
    while (len > 1 && G_IS_DIR_SEPARATOR(clean[len - 1]) && !fm_is_root(clean))
        clean[--len] = '\0';
    return clean;
}

static char *folded(const char *path)
{
    char *norm = fm_normalize(path);
    char *fold = g_utf8_casefold(norm, -1);
    g_free(norm);
    return fold;
}

gboolean fm_same_path(const char *a, const char *b)
{
    char *fa = folded(a), *fb = folded(b);
    gboolean same = strcmp(fa, fb) == 0;
    g_free(fa);
    g_free(fb);
    return same;
}

gboolean fm_path_is_inside(const char *path, const char *parent)
{
    char *fp = folded(path), *fparent = folded(parent);
    size_t n = strlen(fparent);
    gboolean inside = FALSE;

    if (strncmp(fp, fparent, n) == 0) {
        /* "C:\a\b" is inside "C:\a", but "C:\ab" is not. */
        inside = fp[n] == '\0' || G_IS_DIR_SEPARATOR(fp[n]) || G_IS_DIR_SEPARATOR(fparent[n - 1]);
    }
    g_free(fp);
    g_free(fparent);
    return inside;
}

char *fm_extension(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (dot == NULL || dot == name)
        return g_strdup("");
    return g_utf8_strdown(dot, -1);
}

gboolean fm_is_root(const char *path)
{
    const char *rest = g_path_skip_root(path);
    return rest != NULL && *rest == '\0';
}
