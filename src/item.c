/* item.c - list rows and column helpers (see item.h). */
#include "item.h"

#include <string.h>

G_DEFINE_FINAL_TYPE(FmItem, fm_item, G_TYPE_OBJECT)

static void fm_item_finalize(GObject *object)
{
    FmItem *self = FM_ITEM(object);
    fm_file_info_free(self->info);
    fm_bin_entry_free(self->entry);
    g_free(self->note);
    G_OBJECT_CLASS(fm_item_parent_class)->finalize(object);
}

static void fm_item_class_init(FmItemClass *klass)
{
    G_OBJECT_CLASS(klass)->finalize = fm_item_finalize;
}

static void fm_item_init(FmItem *self)
{
    (void)self;
}

FmItem *fm_item_new_info(FmFileInfo *info)
{
    FmItem *item = g_object_new(FM_TYPE_ITEM, NULL);
    item->info = info;
    return item;
}

FmItem *fm_item_new_node(FmDirNode *node)
{
    FmItem *item = g_object_new(FM_TYPE_ITEM, NULL);
    item->node = node;
    return item;
}

FmItem *fm_item_new_entry(FmBinEntry *entry)
{
    FmItem *item = g_object_new(FM_TYPE_ITEM, NULL);
    item->entry = entry;
    return item;
}

FmItem *fm_item_new_type(FmTypeTotal *type)
{
    FmItem *item = g_object_new(FM_TYPE_ITEM, NULL);
    item->type = type;
    return item;
}

const char *fm_item_name(FmItem *item)
{
    if (item->info)
        return item->info->name;
    if (item->node)
        return item->node->name;
    if (item->entry)
        return item->entry->name;
    return item->type ? item->type->ext : "";
}

const char *fm_item_path(FmItem *item)
{
    if (item->info)
        return item->info->path;
    if (item->node)
        return item->node->path;
    return item->entry ? item->entry->original_path : NULL;
}

gboolean fm_item_is_dir(FmItem *item)
{
    if (item->info)
        return item->info->is_dir;
    if (item->node)
        return item->node->is_dir;
    return item->entry ? item->entry->is_dir : FALSE;
}

const char *fm_emoji_for(const char *name, gboolean is_dir)
{
    static const struct {
        const char *exts;
        const char *emoji;
    } kinds[] = {
        {" .txt .md .log .ini .cfg .csv ", "\xF0\x9F\x93\x9D"},                 /* memo */
        {" .png .jpg .jpeg .gif .bmp .ico .webp .svg ", "\xF0\x9F\x96\xBC\xEF\xB8\x8F"}, /* picture */
        {" .mp3 .wav .flac .ogg .m4a ", "\xF0\x9F\x8E\xB5"},                     /* music note */
        {" .mp4 .mkv .avi .mov .webm ", "\xF0\x9F\x8E\xAC"},                     /* clapper */
        {" .zip .rar .7z .tar .gz ", "\xF0\x9F\x93\xA6"},                        /* package */
        {" .exe .msi .bat .cmd .ps1 ", "\xE2\x9A\x99\xEF\xB8\x8F"},              /* gear */
        {" .c .h .py .js .ts .java .cpp .html .css .json .xml ", "\xF0\x9F\x92\xBB"}, /* laptop */
        {" .pdf .doc .docx .ppt .pptx .xls .xlsx ", "\xF0\x9F\x93\x91"},         /* bookmark tabs */
    };
    const char *dot;
    char *key;
    const char *found = "\xF0\x9F\x93\x84"; /* page */

    if (is_dir)
        return "\xF0\x9F\x93\x81"; /* folder */
    dot = strrchr(name, '.');
    if (dot == NULL || dot == name)
        return found;
    key = g_strdup_printf(" %s ", dot);
    for (char *p = key; *p; p++)
        *p = g_ascii_tolower(*p);
    for (guint i = 0; i < G_N_ELEMENTS(kinds); i++)
        if (strstr(kinds[i].exts, key)) {
            found = kinds[i].emoji;
            break;
        }
    g_free(key);
    return found;
}

/* ----- columns -------------------------------------------------------------- */

typedef struct {
    FmCellText text;
    gboolean expander;
    float xalign;
} CellSpec;

FmItem *fm_item_from_object(gpointer object)
{
    if (object == NULL)
        return NULL;
    if (GTK_IS_TREE_LIST_ROW(object))
        return gtk_tree_list_row_get_item(GTK_TREE_LIST_ROW(object));
    return g_object_ref(object);
}

static void cell_setup(GtkSignalListItemFactory *f, GtkListItem *li, CellSpec *spec)
{
    GtkWidget *label = gtk_label_new(NULL);
    (void)f;
    gtk_label_set_xalign(GTK_LABEL(label), spec->xalign);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    if (spec->expander) {
        GtkWidget *exp = gtk_tree_expander_new();
        gtk_tree_expander_set_child(GTK_TREE_EXPANDER(exp), label);
        gtk_list_item_set_child(li, exp);
    } else {
        gtk_list_item_set_child(li, label);
    }
}

static void cell_bind(GtkSignalListItemFactory *f, GtkListItem *li, CellSpec *spec)
{
    GtkWidget *child = gtk_list_item_get_child(li);
    gpointer object = gtk_list_item_get_item(li);
    FmItem *item = fm_item_from_object(object);
    GtkWidget *label = child;
    char *text;
    (void)f;

    if (spec->expander) {
        gtk_tree_expander_set_list_row(GTK_TREE_EXPANDER(child), GTK_TREE_LIST_ROW(object));
        label = gtk_tree_expander_get_child(GTK_TREE_EXPANDER(child));
    }
    text = spec->text(item);
    gtk_label_set_text(GTK_LABEL(label), text);
    gtk_widget_set_tooltip_text(child, spec->xalign == 0 && fm_item_path(item) ? fm_item_path(item) : NULL);
    /* remembered so a right-click can tell which row it landed on */
    g_object_set_data(G_OBJECT(child), "fm-item", item);
    if (item->info && item->info->hidden)
        gtk_widget_add_css_class(child, "hidden-file");
    else
        gtk_widget_remove_css_class(child, "hidden-file");
    g_free(text);
    g_object_unref(item); /* the list keeps it alive while bound */
}

static void cell_unbind(GtkSignalListItemFactory *f, GtkListItem *li, CellSpec *spec)
{
    GtkWidget *child = gtk_list_item_get_child(li);
    (void)f;
    (void)spec;
    g_object_set_data(G_OBJECT(child), "fm-item", NULL);
    if (spec->expander)
        gtk_tree_expander_set_list_row(GTK_TREE_EXPANDER(child), NULL);
}

GtkColumnViewColumn *fm_column(const char *title, FmCellText text, gboolean expander, float xalign)
{
    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    CellSpec *spec = g_new0(CellSpec, 1);
    GtkColumnViewColumn *col;

    spec->text = text;
    spec->expander = expander;
    spec->xalign = xalign;
    g_object_set_data_full(G_OBJECT(factory), "spec", spec, g_free);
    g_signal_connect(factory, "setup", G_CALLBACK(cell_setup), spec);
    g_signal_connect(factory, "bind", G_CALLBACK(cell_bind), spec);
    g_signal_connect(factory, "unbind", G_CALLBACK(cell_unbind), spec);
    col = gtk_column_view_column_new(title, factory);
    gtk_column_view_column_set_resizable(col, TRUE);
    return col;
}

FmItem *fm_cell_item(GtkWidget *widget)
{
    for (; widget; widget = gtk_widget_get_parent(widget)) {
        FmItem *item = g_object_get_data(G_OBJECT(widget), "fm-item");
        if (item)
            return item;
        if (GTK_IS_COLUMN_VIEW(widget) || GTK_IS_LIST_VIEW(widget))
            break;
    }
    return NULL;
}
