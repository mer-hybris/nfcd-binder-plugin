/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "test_gbinder.h"

struct gbinder_local_reply {
    guint32 refcount;
    TestGBinderData* data;
    char* iface;
};

static
void
test_gbinder_local_reply_free(
    GBinderLocalReply* self)
{
    test_gbinder_data_unref(self->data);
    g_free(self->iface);
    g_free(self);
}

/*==========================================================================*
 * Internal API
 *==========================================================================*/

GBinderLocalReply*
test_gbinder_local_reply_new(
    void)
{
    GBinderLocalReply* self = g_new0(GBinderLocalReply, 1);

    g_atomic_int_set(&self->refcount, 1);
    self->data = test_gbinder_data_new(NULL);
    return self;
}

TestGBinderData*
test_gbinder_local_reply_data(
    GBinderLocalReply* self)
{
    return self ? self->data : NULL;
}

/*==========================================================================*
 * libgbinder API
 *==========================================================================*/

GBinderLocalReply*
gbinder_local_reply_ref(
    GBinderLocalReply* self)
{
    if (self) {
        g_assert_cmpint(self->refcount, > ,0);
        g_atomic_int_inc(&self->refcount);
    }
    return self;
}

void
gbinder_local_reply_unref(
    GBinderLocalReply* self)
{
    if (self) {
        g_assert_cmpint(self->refcount, > ,0);
        if (g_atomic_int_dec_and_test(&self->refcount)) {
            test_gbinder_local_reply_free(self);
        }
    }
}

void
gbinder_local_reply_init_writer(
    GBinderLocalReply* self,
    GBinderWriter* writer)
{
    test_gbinder_data_init_writer(self->data, writer);
}

GBinderLocalReply*
gbinder_local_reply_append_int32(
    GBinderLocalReply* self,
    guint32 value)
{
    if (self) {
        GBinderWriter writer;

        test_gbinder_data_init_writer(self->data, &writer);
        gbinder_writer_append_int32(&writer, value);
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
