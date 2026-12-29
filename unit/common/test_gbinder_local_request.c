/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "test_gbinder.h"

struct gbinder_local_request {
    guint32 refcount;
    TestGBinderData* data;
    char* iface;
};

static
void
test_gbinder_local_request_free(
    GBinderLocalRequest* self)
{
    test_gbinder_data_unref(self->data);
    g_free(self->iface);
    g_free(self);
}

/*==========================================================================*
 * Internal API
 *==========================================================================*/

GBinderLocalRequest*
test_gbinder_local_request_new(
    const char* iface)
{
    GBinderLocalRequest* self = g_new0(GBinderLocalRequest, 1);

    g_assert(iface);
    g_atomic_int_set(&self->refcount, 1);
    self->data = test_gbinder_data_new(iface);
    self->iface = g_strdup(iface);
    return self;
}

const char*
test_gbinder_local_request_interface(
    GBinderLocalRequest* self)
{
    return self ? self->iface : NULL;
}

TestGBinderData*
test_gbinder_local_request_data(
    GBinderLocalRequest* self)
{
    return self ? self->data : NULL;
}

/*==========================================================================*
 * libgbinder API
 *==========================================================================*/

GBinderLocalRequest*
gbinder_local_request_ref(
    GBinderLocalRequest* self)
{
    if (self) {
        g_assert_cmpint(self->refcount, > ,0);
        g_atomic_int_inc(&self->refcount);
    }
    return self;
}

void
gbinder_local_request_unref(
    GBinderLocalRequest* self)
{
    if (self) {
        g_assert_cmpint(self->refcount, > ,0);
        if (g_atomic_int_dec_and_test(&self->refcount)) {
            test_gbinder_local_request_free(self);
        }
    }
}

void
gbinder_local_request_init_writer(
    GBinderLocalRequest* self,
    GBinderWriter* writer)
{
    test_gbinder_data_init_writer(self ? self->data : NULL, writer);
}

GBinderLocalRequest*
gbinder_local_request_append_int32(
    GBinderLocalRequest* self,
    guint32 value)
{
    if (self) {
        GBinderWriter writer;

        test_gbinder_data_init_writer(self->data, &writer);
        gbinder_writer_append_int32(&writer, value);
    }
    return self;
}

GBinderLocalRequest*
gbinder_local_request_append_local_object(
    GBinderLocalRequest* self,
    GBinderLocalObject* obj)
{
    if (self) {
        GBinderWriter writer;

        test_gbinder_data_init_writer(self->data, &writer);
        gbinder_writer_append_local_object(&writer, obj);
    }
    return self;
}

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
