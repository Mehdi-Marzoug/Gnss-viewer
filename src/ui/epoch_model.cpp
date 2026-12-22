#include "ui/epoch_model.hpp"

// ---------------- GnssEpochItem ----------------

struct _GnssEpochItem {
    GObject parent_instance;
    gsize epoch_index;
};

G_DEFINE_FINAL_TYPE(GnssEpochItem, gnss_epoch_item, G_TYPE_OBJECT)

static void gnss_epoch_item_class_init(GnssEpochItemClass*) {}
static void gnss_epoch_item_init(GnssEpochItem* self) { self->epoch_index = 0; }

GnssEpochItem* gnss_epoch_item_new(gsize epoch_index) {
    auto* item = static_cast<GnssEpochItem*>(g_object_new(GNSS_TYPE_EPOCH_ITEM, nullptr));
    item->epoch_index = epoch_index;
    return item;
}

gsize gnss_epoch_item_get_index(GnssEpochItem* self) {
    g_return_val_if_fail(GNSS_IS_EPOCH_ITEM(self), 0);
    return self->epoch_index;
}

// ---------------- GnssEpochListModel ----------------

struct _GnssEpochListModel {
    GObject parent_instance;
    gsize begin_idx;
    gsize end_idx;
};

static void gnss_epoch_list_model_iface_init(GListModelInterface* iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(
    GnssEpochListModel,
    gnss_epoch_list_model,
    G_TYPE_OBJECT,
    G_IMPLEMENT_INTERFACE(G_TYPE_LIST_MODEL, gnss_epoch_list_model_iface_init))

static GType gnss_epoch_list_model_get_item_type(GListModel*) {
    return GNSS_TYPE_EPOCH_ITEM;
}

static guint gnss_epoch_list_model_get_n_items(GListModel* model) {
    auto* self = GNSS_EPOCH_LIST_MODEL(model);
    if (self->end_idx <= self->begin_idx) return 0;
    return static_cast<guint>(self->end_idx - self->begin_idx);
}

static gpointer gnss_epoch_list_model_get_item(GListModel* model, guint position) {
    auto* self = GNSS_EPOCH_LIST_MODEL(model);
    const gsize count = (self->end_idx > self->begin_idx) ? (self->end_idx - self->begin_idx) : 0;
    if (position >= count) return nullptr;
    return gnss_epoch_item_new(self->begin_idx + position);
}

static void gnss_epoch_list_model_iface_init(GListModelInterface* iface) {
    iface->get_item_type = gnss_epoch_list_model_get_item_type;
    iface->get_n_items = gnss_epoch_list_model_get_n_items;
    iface->get_item = gnss_epoch_list_model_get_item;
}

static void gnss_epoch_list_model_class_init(GnssEpochListModelClass*) {}
static void gnss_epoch_list_model_init(GnssEpochListModel* self) {
    self->begin_idx = 0;
    self->end_idx = 0;
}

GnssEpochListModel* gnss_epoch_list_model_new(void) {
    return static_cast<GnssEpochListModel*>(g_object_new(GNSS_TYPE_EPOCH_LIST_MODEL, nullptr));
}

void gnss_epoch_list_model_set_range(GnssEpochListModel* self, gsize begin_idx, gsize end_idx) {
    g_return_if_fail(GNSS_IS_EPOCH_LIST_MODEL(self));
    const guint old_n = gnss_epoch_list_model_get_n_items(G_LIST_MODEL(self));
    self->begin_idx = begin_idx;
    self->end_idx = (end_idx >= begin_idx) ? end_idx : begin_idx;
    const guint new_n = gnss_epoch_list_model_get_n_items(G_LIST_MODEL(self));
    g_list_model_items_changed(G_LIST_MODEL(self), 0, old_n, new_n);
}

gsize gnss_epoch_list_model_get_begin(GnssEpochListModel* self) {
    g_return_val_if_fail(GNSS_IS_EPOCH_LIST_MODEL(self), 0);
    return self->begin_idx;
}
