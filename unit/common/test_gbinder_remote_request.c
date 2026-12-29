/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "test_gbinder.h"

struct gbinder_remote_request {
    guint32 refcount;
    TestGBinderData* data;
    char* iface;
};

static
void
test_gbinder_remote_request_free(
    GBinderRemoteRequest* self)
{
    test_gbinder_data_unref(self->data);
    g_free(self->iface);
    g_free(self);
}

/*==========================================================================*
 * Internal API
 *==========================================================================*/

GBinderRemoteRequest*
test_gbinder_remote_request_new(
    GBinderLocalRequest* req)
{
    GBinderRemoteRequest* self = g_new0(GBinderRemoteRequest, 1);

    g_atomic_int_set(&self->refcount, 1);
    self->data = test_gbinder_data_ref(test_gbinder_local_request_data(req));
    self->iface = g_strdup(test_gbinder_local_request_interface(req));
    return self;
}

/*==========================================================================*
 * libgbinder API
 *==========================================================================*/

GBinderRemoteRequest*
gbinder_remote_request_ref(
    GBinderRemoteRequest* self)
{
    if (self) {
        g_assert_cmpint(self->refcount, > ,0);
        g_atomic_int_inc(&self->refcount);
    }
    return self;
}

void
gbinder_remote_request_unref(
    GBinderRemoteRequest* self)
{
    if (self) {
        g_assert_cmpint(self->refcount, > ,0);
        if (g_atomic_int_dec_and_test(&self->refcount)) {
            test_gbinder_remote_request_free(self);
        }
    }
}

const char*
gbinder_remote_request_interface(
    GBinderRemoteRequest* self)
{
    return self ? self->iface : NULL;
}

void
gbinder_remote_request_init_reader(
    GBinderRemoteRequest* self,
    GBinderReader* reader)
{
    test_gbinder_data_init_reader(self->data, reader);
}

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
