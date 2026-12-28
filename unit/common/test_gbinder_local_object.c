/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "test_gbinder.h"

#include <gutil_strv.h>

struct gbinder_local_object {
    guint32 refcount;
    GBinderLocalTransactFunc txproc;
    void* user_data;
    GBINDER_STABILITY_LEVEL stability;
};

static
void
test_gbinder_local_object_free(
    GBinderLocalObject* self)
{
    g_free(self);
}

/*==========================================================================*
 * Internal API
 *==========================================================================*/

GBinderLocalObject*
test_gbinder_local_object_new(
    GBinderLocalTransactFunc txproc,
    void* user_data)
{
    GBinderLocalObject* self = g_new0(GBinderLocalObject, 1);

    self->txproc = txproc;
    self->user_data = user_data;
    g_atomic_int_set(&self->refcount, 1);
    return self;
}

GBinderLocalReply*
test_gbinder_local_object_handle_tx(
    GBinderLocalObject* self,
    GBinderRemoteRequest* req,
    guint code,
    guint flags,
    int* status)
{
    return (self && self->txproc) ?
        self->txproc(self, req, code, flags, status, self->user_data) :
        NULL;
}

/*==========================================================================*
 * libgbinder API
 *==========================================================================*/

GBinderLocalObject*
gbinder_local_object_new(
    GBinderIpc* ipc,
    const char* const* ifaces,
    GBinderLocalTransactFunc txproc,
    void* user_data)
{
    return test_gbinder_local_object_new(txproc, user_data);
}

GBinderLocalObject*
gbinder_local_object_ref(
    GBinderLocalObject* self)
{
    if (self) {
        g_assert_cmpint(self->refcount, > ,0);
        g_atomic_int_inc(&self->refcount);
    }
    return self;
}

void
gbinder_local_object_unref(
    GBinderLocalObject* self)
{
    if (self) {
        g_assert_cmpint(self->refcount, > ,0);
        if (g_atomic_int_dec_and_test(&self->refcount)) {
            test_gbinder_local_object_free(self);
        }
    }
}

void
gbinder_local_object_drop(
    GBinderLocalObject* self)
{
    if (self) {
        self->txproc = NULL;
        self->user_data = NULL;
        gbinder_local_object_unref(self);
    }
}

void
gbinder_local_object_set_stability(
    GBinderLocalObject* self,
    GBINDER_STABILITY_LEVEL stability)
{
    if (self) {
        self->stability = stability;
    }
}

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
