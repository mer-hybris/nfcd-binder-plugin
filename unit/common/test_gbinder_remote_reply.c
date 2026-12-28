/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "test_gbinder.h"

struct gbinder_remote_reply {
    guint32 refcount;
    TestGBinderData* data;
};

static
void
test_gbinder_remote_reply_free(
    GBinderRemoteReply* self)
{
    test_gbinder_data_unref(self->data);
    g_free(self);
}

/*==========================================================================*
 * Internal API
 *==========================================================================*/

GBinderRemoteReply*
test_gbinder_remote_reply_new(
    GBinderLocalReply* reply)
{
    if (reply) {
        GBinderRemoteReply* self = g_new0(GBinderRemoteReply, 1);
        TestGBinderData* data = test_gbinder_local_reply_data(reply);

        g_atomic_int_set(&self->refcount, 1);
        self->data = test_gbinder_data_ref(data);
        return self;
    } else {
        return NULL;
    }
}

/*==========================================================================*
 * libgbinder API
 *==========================================================================*/

GBinderRemoteReply*
gbinder_remote_reply_ref(
    GBinderRemoteReply* self)
{
    if (self) {
        g_assert_cmpint(self->refcount, > ,0);
        g_atomic_int_inc(&self->refcount);
    }
    return self;
}

void
gbinder_remote_reply_unref(
    GBinderRemoteReply* self)
{
    if (self) {
        g_assert_cmpint(self->refcount, > ,0);
        if (g_atomic_int_dec_and_test(&self->refcount)) {
            test_gbinder_remote_reply_free(self);
        }
    }
}

void
gbinder_remote_reply_init_reader(
    GBinderRemoteReply* self,
    GBinderReader* reader)
{
    test_gbinder_data_init_reader(self ? self->data : NULL, reader);
}

gboolean
gbinder_remote_reply_read_int32(
    GBinderRemoteReply* self,
    gint32* value)
{
    if (G_LIKELY(self)) {
        GBinderReader reader;

        test_gbinder_data_init_reader(self->data, &reader);
        return gbinder_reader_read_int32(&reader, value);
    }
    return FALSE;
}

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
