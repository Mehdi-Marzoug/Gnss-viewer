#pragma once

#include <gio/gio.h>
#include <cstddef>

G_BEGIN_DECLS

/// Lightweight GObject representing a single epoch index in the virtualized list.
/// Only instantiated for rows currently visible in GtkListView (O(1) memory).
#define GNSS_TYPE_EPOCH_ITEM (gnss_epoch_item_get_type())
G_DECLARE_FINAL_TYPE(GnssEpochItem, gnss_epoch_item, GNSS, EPOCH_ITEM, GObject)

GnssEpochItem* gnss_epoch_item_new(gsize epoch_index);
gsize gnss_epoch_item_get_index(GnssEpochItem* self);

/// Virtualized GListModel over a half-open epoch range [begin_idx, end_idx).
/// Supports millions of epochs without allocating per-row GObjects upfront.
#define GNSS_TYPE_EPOCH_LIST_MODEL (gnss_epoch_list_model_get_type())
G_DECLARE_FINAL_TYPE(GnssEpochListModel, gnss_epoch_list_model, GNSS, EPOCH_LIST_MODEL, GObject)

GnssEpochListModel* gnss_epoch_list_model_new(void);
void gnss_epoch_list_model_set_range(GnssEpochListModel* self, gsize begin_idx, gsize end_idx);
gsize gnss_epoch_list_model_get_begin(GnssEpochListModel* self);

G_END_DECLS
