/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "test_gbinder.h"

#include <gutil_misc.h>
#include <gutil_idlepool.h>

typedef enum test_gbinder_data_type {
    DATA_TYPE_BOOLEAN,
    DATA_TYPE_INT32,
    DATA_TYPE_BUFFER,
    DATA_TYPE_BYTES,
    DATA_TYPE_LOCAL_OBJ
} DATA_TYPE;

typedef struct test_gbinder_data_item TestGBinderDataItem;
struct test_gbinder_data_item {
    TestGBinderDataItem* next;
    DATA_TYPE type;
    union {
        gboolean b;
        gint32 i32;
        struct {
            void* buf;
            gsize size;
        } blob;
        GBytes* bytes;
        GBinderLocalObject* obj;
    } data;
    const void* (*get)(TestGBinderDataItem*, gsize* size);
    void (*destroy)(TestGBinderDataItem*);
};

struct test_gbinder_data {
    guint32 refcount;
    TestGBinderDataItem* items;
    GUtilIdlePool* pool;
    char* iface;
};

typedef struct test_gbinder_reader {
    TestGBinderData* data;
    TestGBinderDataItem* item;
} TestGBinderReader;

typedef struct test_gbinder_writer {
    TestGBinderData* data;
} TestGBinderWriter;

static inline TestGBinderReader*
test_gbinder_reader_cast(const GBinderReader* reader)
    { return (TestGBinderReader*)reader; }

static inline TestGBinderWriter*
test_gbinder_writer_cast(const GBinderWriter* writer)
    { return (TestGBinderWriter*)writer; }

static
void
test_gbinder_data_item_destroy_local_obj(
    TestGBinderDataItem* item)
{
    g_assert_cmpint(item->type, == ,DATA_TYPE_LOCAL_OBJ);
    gbinder_local_object_unref(item->data.obj);
}

static
void
test_gbinder_data_item_destroy_buffer(
    TestGBinderDataItem* item)
{
    g_assert_cmpint(item->type, == ,DATA_TYPE_BUFFER);
    g_free(item->data.blob.buf);
}

static
void
test_gbinder_data_item_destroy_bytes(
    TestGBinderDataItem* item)
{
    g_assert_cmpint(item->type, == ,DATA_TYPE_BYTES);
    g_bytes_unref(item->data.bytes);
}

static
const void*
test_gbinder_data_item_get_boolean(
    TestGBinderDataItem* item,
    gsize* size)
{
    g_assert_cmpint(item->type, == ,DATA_TYPE_BOOLEAN);
    *size = sizeof(item->data.b);
    return &item->data.b;
}

static
const void*
test_gbinder_data_item_get_int32(
    TestGBinderDataItem* item,
    gsize* size)
{
    g_assert_cmpint(item->type, == ,DATA_TYPE_INT32);
    *size = sizeof(item->data.i32);
    return &item->data.i32;
}

static
const void*
test_gbinder_data_item_get_buffer(
    TestGBinderDataItem* item,
    gsize* size)
{
    g_assert_cmpint(item->type, == ,DATA_TYPE_BUFFER);
    *size = sizeof(item->data.blob);
    return &item->data.blob;
}

static
const void*
test_gbinder_data_item_get_bytes(
    TestGBinderDataItem* item,
    gsize* size)
{
    g_assert_cmpint(item->type, == ,DATA_TYPE_BYTES);
    return g_bytes_get_data(item->data.bytes, size);
}

static
const void*
test_gbinder_data_item_get_local_obj(
    TestGBinderDataItem* item,
    gsize* size)
{
    g_assert_cmpint(item->type, == ,DATA_TYPE_LOCAL_OBJ);
    *size = sizeof(item->data.obj);
    return &item->data.obj;
}

static
TestGBinderDataItem*
test_gbinder_data_item_new(
    DATA_TYPE type)
{
    TestGBinderDataItem* item = g_new0(TestGBinderDataItem, 1);

    item->type = type;
    switch (type) {
    case DATA_TYPE_BOOLEAN:
        item->get = test_gbinder_data_item_get_boolean;
        return item;
    case DATA_TYPE_INT32:
        item->get = test_gbinder_data_item_get_int32;
        return item; 
   case DATA_TYPE_BUFFER:
        item->get = test_gbinder_data_item_get_buffer;
        item->destroy = test_gbinder_data_item_destroy_buffer;
        return item;
    case DATA_TYPE_BYTES:
        item->get = test_gbinder_data_item_get_bytes;
        item->destroy = test_gbinder_data_item_destroy_bytes;
        return item;
    case DATA_TYPE_LOCAL_OBJ:
        item->get = test_gbinder_data_item_get_local_obj;
        item->destroy = test_gbinder_data_item_destroy_local_obj;
        return item;
    }
    g_assert_not_reached();
    return item;
}

static
void
test_gbinder_data_item_free(
    TestGBinderDataItem* item)
{
    if (item) {
        test_gbinder_data_item_free(item->next);
        if (item->destroy) {
            item->destroy(item);
        }
        g_free(item);
    }
}

static
void
test_gbinder_data_free(
    TestGBinderData* data)
{
    test_gbinder_data_item_free(data->items);
    gutil_idle_pool_destroy(data->pool);
    g_free(data->iface);
    g_free(data);
}

static
guint
test_gbinder_data_count_buffers(
    TestGBinderData* data)
{
    TestGBinderDataItem* item;
    guint n;

    for (n = 0, item = data->items; item; item = item->next) {
        if (item->type == DATA_TYPE_BUFFER) {
            n++;
        }
    }
    return n;
}

static
void
test_gbinder_data_append(
    TestGBinderData* data,
    TestGBinderDataItem* item)
{
    TestGBinderDataItem* last = data->items;

    if (last) {
        while (last->next) {
            last = last->next;
        }
        last->next = item;
    } else {
        data->items = item;
    }
}

static
void*
test_gbinder_data_buffer(
    TestGBinderData* data,
    gsize* out_size)
{
    gsize size = 0;
    void* ptr = NULL;

    if (data) {
        TestGBinderDataItem* item;
        GByteArray* buf = g_byte_array_new();

        if (data->iface) {
            gsize header_size = strlen(data->iface);

            g_byte_array_append(buf, (void*)data->iface, header_size);
            size += header_size;
        }
        for (item = data->items; item; item = item->next) {
            gsize item_size;
            const void* item_bytes = item->get(item, &item_size);

            g_byte_array_append(buf, item_bytes, item_size);
            size += item_size;
        }
        ptr = g_byte_array_free(buf, FALSE);
    }
    if (out_size) *out_size = size;
    return ptr;
}

static
gsize
test_gbinder_data_size(
    TestGBinderData* data)
{
    gsize size = 0;

    if (data) {
        TestGBinderDataItem* item;

        if (data->iface) size += strlen(data->iface);
        for (item = data->items; item; item = item->next) {
            gsize item_size;

            item->get(item, &item_size);
            size += item_size;
        }
    }
    return size;
}

/*==========================================================================*
 * Internal API
 *==========================================================================*/

TestGBinderData*
test_gbinder_data_new(
    const char* iface)
{
    TestGBinderData* data = g_new0(TestGBinderData, 1);

    g_atomic_int_set(&data->refcount, 1);
    data->iface = g_strdup(iface); /* Doubles as a request header */
    return data;
}

TestGBinderData*
test_gbinder_data_ref(
    TestGBinderData* data)
{
    if (data) {
        g_assert_cmpint(data->refcount, > ,0);
        g_atomic_int_inc(&data->refcount);
    }
    return data;
}

void
test_gbinder_data_unref(
    TestGBinderData* data)
{
    if (data) {
        g_assert_cmpint(data->refcount, > ,0);
        if (g_atomic_int_dec_and_test(&data->refcount)) {
            test_gbinder_data_free(data);
        }
    }
}

void
test_gbinder_data_init_reader(
    TestGBinderData* data,
    GBinderReader* reader)
{
    memset(reader, 0, sizeof(*reader));
    if (data) {
        TestGBinderReader* impl = test_gbinder_reader_cast(reader);

        impl->item = (impl->data = data)->items;
    }
}

void
test_gbinder_data_init_writer(
    TestGBinderData* data,
    GBinderWriter* writer)
{
    if (writer) {
        memset(writer, 0, sizeof(*writer));
        if (data) {
            test_gbinder_writer_cast(writer)->data = data;
        }
    }
}

/*==========================================================================*
 * libgbinder API
 *==========================================================================*/

const void*
gbinder_reader_get_data(
    const GBinderReader* reader,
    gsize* size)
{
    TestGBinderReader* self = test_gbinder_reader_cast(reader);
    TestGBinderData* data = self->data;
    void* buf = test_gbinder_data_buffer(data, size);

    if (buf) {
        if (!data->pool) {
            data->pool = gutil_idle_pool_new();
        }
        gutil_idle_pool_add(data->pool, buf, g_free);
    }
    return buf;
}

gboolean
gbinder_reader_read_uint32(
    GBinderReader* reader,
    guint32* value)
{
    TestGBinderReader* self = test_gbinder_reader_cast(reader);
    TestGBinderDataItem* item = self->item;

    if (item && item->type == DATA_TYPE_INT32) {
        if (value) {
            *value = item->data.i32;
        }
        self->item = item->next;
        return TRUE;
    }
    return FALSE;
}

gboolean
gbinder_reader_read_int32(
    GBinderReader* reader,
    gint32* value)
{
    return gbinder_reader_read_uint32(reader, (guint32*)value);
}

const void*
gbinder_reader_read_hidl_struct1(
    GBinderReader* reader,
    gsize size)
{
    TestGBinderReader* self = test_gbinder_reader_cast(reader);
    TestGBinderDataItem* item = self->item;

    if (item && item->type == DATA_TYPE_BUFFER &&
        item->data.blob.size == size) {
        self->item = item->next;
        return item->data.blob.buf;
    }
    return NULL;
}

const void*
gbinder_reader_read_byte_array(
    GBinderReader* reader,
    gsize* size)
{
    TestGBinderReader* self = test_gbinder_reader_cast(reader);
    TestGBinderDataItem* item = self->item;
    const void* data = NULL;

    if (item && item->type == DATA_TYPE_BYTES) {
        data = g_bytes_get_data(item->data.bytes, size);
        self->item = item->next;
    } else if (size) {
        *size = 0;
    }
    return data;
}

const void*
gbinder_reader_read_hidl_vec1(
    GBinderReader* reader,
    gsize* count,
    guint expected_elem_size)
{
    TestGBinderReader* self = test_gbinder_reader_cast(reader);
    TestGBinderDataItem* item = self->item;

    if (item && item->type == DATA_TYPE_BUFFER &&
        expected_elem_size && !(item->data.blob.size % expected_elem_size)) {
        self->item = item->next;
        if (count) {
            *count = item->data.blob.size / expected_elem_size;
        }
        return item->data.blob.buf;
    } else if (count) {
        *count = 0;
    }
    return gbinder_reader_read_byte_array(reader, count);
}

GBinderRemoteObject*
gbinder_reader_read_object(
    GBinderReader* reader)
{
    TestGBinderReader* self = test_gbinder_reader_cast(reader);
    TestGBinderDataItem* item = self->item;

    if (item && item->type == DATA_TYPE_LOCAL_OBJ) {
        self->item = item->next;
        return test_gbinder_remote_object_new(item->data.obj);
    }
    return NULL;
}

gboolean
gbinder_reader_at_end(
    const GBinderReader* reader)
{
    TestGBinderReader* self = test_gbinder_reader_cast(reader);

    return !self->item;
}

const void*
gbinder_writer_get_data(
    GBinderWriter* writer,
    gsize* size)
{
    TestGBinderWriter* self = test_gbinder_writer_cast(writer);
    TestGBinderData* data = self->data;
    void* buf = test_gbinder_data_buffer(data, size);

    if (buf) {
        if (!data->pool) {
            data->pool = gutil_idle_pool_new();
        }
        gutil_idle_pool_add(data->pool, buf, g_free);
    }
    return buf;
}

gsize
gbinder_writer_bytes_written(
    GBinderWriter* writer)
{
    TestGBinderWriter* self = test_gbinder_writer_cast(writer);

    return test_gbinder_data_size(self->data);
}

void
gbinder_writer_append_int32(
    GBinderWriter* writer,
    guint32 value)
{
    TestGBinderWriter* self = test_gbinder_writer_cast(writer);
    TestGBinderDataItem* item = test_gbinder_data_item_new(DATA_TYPE_INT32);

    item->data.i32 = value;
    test_gbinder_data_append(self->data, item);
}

void
gbinder_writer_append_bool(
    GBinderWriter* writer,
    gboolean value)
{
    TestGBinderWriter* self = test_gbinder_writer_cast(writer);
    TestGBinderDataItem* item = test_gbinder_data_item_new(DATA_TYPE_BOOLEAN);

    item->data.b = value;
    test_gbinder_data_append(self->data, item);
}

void
gbinder_writer_append_hidl_vec_bytes(
    GBinderWriter* writer,
    GBytes* bytes)
{
    gsize size = 0;
    const void* ptr = NULL;

    if (bytes) {
        ptr = g_bytes_get_data(bytes, &size);
    }
    gbinder_writer_append_buffer_object(writer, ptr, size);
}

void
gbinder_writer_append_byte_array(
    GBinderWriter* writer,
    const void* byte_array,
    gint32 len)
{
    TestGBinderWriter* self = test_gbinder_writer_cast(writer);
    TestGBinderDataItem* item = test_gbinder_data_item_new(DATA_TYPE_BYTES);

    item->data.bytes = g_bytes_new(byte_array, len);
    test_gbinder_data_append(self->data, item);
}

void
gbinder_writer_append_hidl_vec(
    GBinderWriter* writer,
    const void* base,
    guint count,
    guint elemsize)
{
    /* Assuming byte array */
    g_assert_cmpuint(elemsize, == ,1);
    gbinder_writer_append_buffer_object(writer, base, count);
}

guint
gbinder_writer_append_buffer_object(
    GBinderWriter* writer,
    const void* buf,
    gsize size)
{
    TestGBinderWriter* self = test_gbinder_writer_cast(writer);
    TestGBinderDataItem* item = test_gbinder_data_item_new(DATA_TYPE_BUFFER);
    const guint index = test_gbinder_data_count_buffers(self->data);

    item->data.blob.buf = gutil_memdup(buf, size);
    item->data.blob.size = size;
    test_gbinder_data_append(self->data, item);
    return index;
}

void
gbinder_writer_append_local_object(
    GBinderWriter* writer,
    GBinderLocalObject* obj)
{
    TestGBinderWriter* self = test_gbinder_writer_cast(writer);
    TestGBinderDataItem* item = test_gbinder_data_item_new(DATA_TYPE_LOCAL_OBJ);

    item->data.obj = gbinder_local_object_ref(obj);
    test_gbinder_data_append(self->data, item);
}

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
