/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#define GLOG_MODULE_NAME test_hal_hidl_log_module

#include "test_nfc_hal_impl.h"

#include "test_gbinder.h"

#include <gutil_idlequeue.h>
#include <gutil_log.h>
#include <gutil_macros.h>

GLOG_MODULE_DEFINE("hidl-hal");

typedef TestNfcHalClass TestNfcHalHidlClass;
typedef struct test_nfc_hal_hidl {
    TestNfcHal hal;
    GUtilIdleQueue* iq;
    GBinderServiceManager* sm;
    GBinderLocalObject* local;  /* INfc */
    GBinderClient* callback;    /* INfcClientCallback */
} TestNfcHalHidl;

#define PARENT_CLASS test_nfc_hal_hidl_parent_class
#define PARENT_TYPE TEST_NFC_TYPE_HAL
#define THIS_TYPE test_nfc_hal_hidl_get_type()
#define THIS(obj) G_TYPE_CHECK_INSTANCE_CAST(obj, THIS_TYPE, TestNfcHalHidl)

G_DEFINE_TYPE(TestNfcHalHidl, test_nfc_hal_hidl, PARENT_TYPE)

#define NFC_HIDL_IFACE_(x)  "android.hardware.nfc@1.0::" x
#define NFC_HIDL_CLIENT_INTERFACE NFC_HIDL_IFACE_("INfc")
#define NFC_HIDL_CALLBACK_INTERFACE NFC_HIDL_IFACE_("INfcClientCallback")
#define NFC_HIDL_FQNAME NFC_HIDL_CLIENT_INTERFACE "/default"

/* android.hardware.nfc@1.0::INfc */
typedef enum nfc_hal_hidl_req {
    NFC_HAL_HIDL_REQ_OPEN = 1,          /* open */
    NFC_HAL_HIDL_REQ_WRITE,             /* write */
    NFC_HAL_HIDL_REQ_CORE_INITIALIZED,  /* coreInitialized */
    NFC_HAL_HIDL_REQ_PREDISCOVER,       /* prediscover */
    NFC_HAL_HIDL_REQ_CLOSE,             /* close */
    NFC_HAL_HIDL_REQ_CONTROL_GRANTED,   /* controlGranted */
    NFC_HAL_HIDL_REQ_POWER_CYCLE        /* powerCycle */
} NFC_HAL_HIDL_REQ;

/* android.hardware.nfc@1.0::INfcClientCallback */
typedef enum nfc_hal_hidl_callback_req {
    NFC_HAL_HIDL_CALLBACK_REQ_SEND_EVENT = 1, /* sendEvent */
    NFC_HAL_HIDL_CALLBACK_REQ_SEND_DATA,      /* sendData */
} NFC_HAL_HIDL_CALLBACK_REQ;

typedef enum nfc_hal_hidl_event {
    NFC_HAL_HIDL_EVENT_OPEN_CPLT,
    NFC_HAL_HIDL_EVENT_CLOSE_CPLT,
    NFC_HAL_HIDL_EVENT_POST_INIT_CPLT,
    NFC_HAL_HIDL_EVENT_PRE_DISCOVER_CPLT,
    NFC_HAL_HIDL_EVENT_REQUEST_CONTROL,
    NFC_HAL_HIDL_EVENT_RELEASE_CONTROL,
    NFC_HAL_HIDL_EVENT_ERROR
} NFC_HAL_HIDL_EVENT;

typedef enum nfc_hal_hidl_status {
    NFC_HAL_HIDL_STATUS_OK,
    NFC_HAL_HIDL_STATUS_FAILED,
    NFC_HAL_HIDL_STATUS_ERR_TRANSPORT,
    NFC_HAL_HIDL_STATUS_ERR_CMD_TIMEOUT,
    NFC_HAL_HIDL_STATUS_REFUSED
} NFC_HAL_HIDL_STATUS;

static
gboolean
test_nfc_hal_hidl_send_event(
    TestNfcHalHidl* self,
    NFC_HAL_HIDL_EVENT event,
    NFC_HAL_HIDL_STATUS status)
{
    GBinderLocalRequest* req = gbinder_client_new_request(self->callback);

    if (req) {
        GBinderWriter writer;

        gbinder_local_request_init_writer(req, &writer);
        gbinder_writer_append_int32(&writer, event);
        gbinder_writer_append_int32(&writer, status);
        gbinder_client_transact(self->callback,
            NFC_HAL_HIDL_CALLBACK_REQ_SEND_EVENT, 0, req,
            NULL, NULL, NULL);
        gbinder_local_request_unref(req);
        return TRUE;
    }
    return FALSE;
}

static
GBinderLocalReply*
test_nfc_hal_hidl_reply(
    TestNfcHalHidl* self,
    TEST_NFC_HAL_CALL call,
    NFC_HAL_HIDL_STATUS status)
{
    GBinderLocalReply* reply = test_gbinder_local_reply_new();
    GBinderWriter writer;

    test_nfc_hal_emit_call(&self->hal, call, status == NFC_HAL_HIDL_STATUS_OK);
    gbinder_local_reply_init_writer(reply, &writer);
    gbinder_writer_append_int32(&writer, GBINDER_STATUS_OK);
    gbinder_writer_append_int32(&writer, status);
    return reply;
}

static
void
test_nfc_hal_hidl_open_cplt(
    TestNfcHalHidl* self)
{
    test_nfc_hal_hidl_send_event(self, NFC_HAL_HIDL_EVENT_OPEN_CPLT,
        (self->hal.flags & TEST_NFC_HAL_FLAG_OPEN_CPLT_FAIL) ?
        NFC_HAL_HIDL_STATUS_FAILED : NFC_HAL_HIDL_STATUS_OK);
}

static
void
test_nfc_hal_hidl_post_init_cplt(
    TestNfcHalHidl* self)
{
    test_nfc_hal_hidl_send_event(self,
        NFC_HAL_HIDL_EVENT_POST_INIT_CPLT,
        NFC_HAL_HIDL_STATUS_OK);
}

static
void
test_nfc_hal_hidl_prediscover_cplt(
    TestNfcHalHidl* self)
{
    test_nfc_hal_hidl_send_event(self,
        NFC_HAL_HIDL_EVENT_PRE_DISCOVER_CPLT,
        NFC_HAL_HIDL_STATUS_OK);
}

static
void
test_nfc_hal_hidl_close_cplt(
    TestNfcHalHidl* self)
{
    test_nfc_hal_hidl_send_event(self,
        NFC_HAL_HIDL_EVENT_CLOSE_CPLT,
        NFC_HAL_HIDL_STATUS_OK);
    gbinder_client_unref(self->callback);
    self->callback = NULL;
}

static
GBinderLocalReply*
test_nfc_hal_hidl_handle_open(
    TestNfcHalHidl* self,
    GBinderReader* reader)
{
    /* open(INfcClientCallback clientCallback) generates (NfcStatus status) */
    const TEST_NFC_HAL_CALL call = TEST_NFC_HAL_API_CALL_OPEN;
    GBinderRemoteObject* obj = gbinder_reader_read_object(reader);

    if (obj) {
        NFC_HAL_HIDL_STATUS status = NFC_HAL_HIDL_STATUS_FAILED;

        if (gbinder_reader_at_end(reader)) {
            gbinder_client_unref(self->callback);
            if (self->hal.flags & TEST_NFC_HAL_FLAG_OPEN_FAIL) {
                GDEBUG("open() - simulating failure");
                self->callback = NULL;
            } else {
                GDEBUG("open()");
                status = NFC_HAL_HIDL_STATUS_OK;
                self->callback = gbinder_client_new(obj,
                    NFC_HIDL_CALLBACK_INTERFACE);

                if (self->hal.flags & TEST_NFC_HAL_FLAG_OPEN_CPLT_LATER) {
                    gutil_idle_queue_add_tag(self->iq,
                        NFC_HAL_HIDL_REQ_OPEN, (GUtilIdleFunc)
                        test_nfc_hal_hidl_open_cplt, self);
                } else {
                    test_nfc_hal_hidl_open_cplt(self);
                }
            }
        }
        gbinder_remote_object_unref(obj);
        return test_nfc_hal_hidl_reply(self, call, status);
    } else {
        test_nfc_hal_emit_call(&self->hal, call, FALSE);
        return NULL;
    }
}

static
GBinderLocalReply*
test_nfc_hal_hidl_handle_power_cycle(
    TestNfcHalHidl* self,
    GBinderReader* reader)
{
    /* powerCycle() generates (NfcStatus status) */
    const TEST_NFC_HAL_CALL call = TEST_NFC_HAL_API_CALL_POWER_CYCLE;

    if (self->callback && gbinder_reader_at_end(reader)) {
        NFC_HAL_HIDL_STATUS status = NFC_HAL_HIDL_STATUS_FAILED;

        if (self->hal.flags & TEST_NFC_HAL_FLAG_POWER_CYCLE_FAIL) {
            GDEBUG("powerCycle() - simulating failure");
        } else {
            GDEBUG("powerCycle()");
            status = NFC_HAL_HIDL_STATUS_OK;
            if (self->hal.flags & TEST_NFC_HAL_FLAG_POWER_CYCLE_CPLT_LATER) {
                gutil_idle_queue_add_tag(self->iq,
                    NFC_HAL_HIDL_REQ_POWER_CYCLE, (GUtilIdleFunc)
                    test_nfc_hal_hidl_open_cplt, self);
            } else {
                test_nfc_hal_hidl_open_cplt(self);
            }
        }
        return test_nfc_hal_hidl_reply(self, call, status);
    } else {
        test_nfc_hal_emit_call(&self->hal, call, FALSE);
        return NULL;
    }
}

static
GBinderLocalReply*
test_nfc_hal_hidl_handle_core_initialized(
    TestNfcHalHidl* self,
    GBinderReader* reader)
{
    /* coreInitialized(NfcData data) generates (NfcStatus status) */
    const TEST_NFC_HAL_CALL call = TEST_NFC_HAL_API_CALL_CORE_INITIALIZED;
    gsize size;
    const void* data;

    if (self->callback &&
        (data = gbinder_reader_read_hidl_type_vec(reader, guchar, &size)) &&
        gbinder_reader_at_end(reader) &&
        size > 3) {
        GDEBUG("coreInitialized()");
        GDEBUG_DUMP(data, size);
        if (self->hal.flags & TEST_NFC_HAL_FLAG_POST_INIT_CPLT_LATER) {
            gutil_idle_queue_add_tag(self->iq,
                NFC_HAL_HIDL_REQ_CORE_INITIALIZED, (GUtilIdleFunc)
                test_nfc_hal_hidl_post_init_cplt, self);
        } else {
            test_nfc_hal_hidl_post_init_cplt(self);
        }

        return test_nfc_hal_hidl_reply(self, call, NFC_HAL_HIDL_STATUS_OK);
    } else {
        test_nfc_hal_emit_call(&self->hal, call, FALSE);
        return NULL;
    }
}

static
GBinderLocalReply*
test_nfc_hal_hidl_handle_prediscover(
    TestNfcHalHidl* self,
    GBinderReader* reader)
{
    /* powerCycle() generates (NfcStatus status) */
    const TEST_NFC_HAL_CALL call = TEST_NFC_HAL_API_CALL_PREDISCOVER;

    if (self->callback && gbinder_reader_at_end(reader)) {
        NFC_HAL_HIDL_STATUS status = NFC_HAL_HIDL_STATUS_FAILED;

        if (self->hal.flags & TEST_NFC_HAL_FLAG_PRE_DISCOVER_FAIL) {
            GDEBUG("prediscover() - simulating failure");
        } else {
            GDEBUG("prediscover()");
            status = NFC_HAL_HIDL_STATUS_OK;
            if (self->hal.flags & TEST_NFC_HAL_FLAG_PRE_DISCOVER_CPLT_LATER) {
                gutil_idle_queue_add_tag(self->iq,
                    NFC_HAL_HIDL_REQ_PREDISCOVER, (GUtilIdleFunc)
                    test_nfc_hal_hidl_prediscover_cplt, self);
            } else {
                test_nfc_hal_hidl_prediscover_cplt(self);
            }
        }
        return test_nfc_hal_hidl_reply(self, call, status);
    } else {
        test_nfc_hal_emit_call(&self->hal, call, FALSE);
        return NULL;
    }
}

static
GBinderLocalReply*
test_nfc_hal_hidl_handle_write(
    TestNfcHalHidl* self,
    GBinderReader* reader)
{
    /* write(NfcData data) generates (uint32_t retval) */
    const TEST_NFC_HAL_CALL call = TEST_NFC_HAL_API_CALL_WRITE;
    gsize size;
    const void* data;

    if (self->callback &&
        (data = gbinder_reader_read_hidl_type_vec(reader, guchar, &size)) &&
        gbinder_reader_at_end(reader)) {
        GBytes* bytes = g_bytes_new(data, size);
        GBinderLocalReply* reply = test_gbinder_local_reply_new();
        GBinderWriter writer;

        GDEBUG("write()");
        GDEBUG_DUMP(data, size);
        test_nfc_hal_emit_call(&self->hal, call, TRUE);
        test_nfc_hal_emit_data(&self->hal, bytes);
        g_bytes_unref(bytes);

        gbinder_local_reply_init_writer(reply, &writer);
        gbinder_writer_append_int32(&writer, GBINDER_STATUS_OK);
        gbinder_writer_append_int32(&writer, size);
        return reply;
    } else {
        test_nfc_hal_emit_call(&self->hal, call, FALSE);
        return NULL;
    }
}

static
GBinderLocalReply*
test_nfc_hal_hidl_handle_close(
    TestNfcHalHidl* self,
    GBinderReader* reader)
{
    /* close() generates (NfcStatus status) */
    const TEST_NFC_HAL_CALL call = TEST_NFC_HAL_API_CALL_CLOSE;

    if (gbinder_reader_at_end(reader)) {
        if (self->callback) {
            NFC_HAL_HIDL_STATUS status = NFC_HAL_HIDL_STATUS_FAILED;

            if (self->hal.flags & TEST_NFC_HAL_FLAG_CLOSE_FAIL) {
                GDEBUG("close() - simulating failure");
            } else {
                GDEBUG("close()");
                status = NFC_HAL_HIDL_STATUS_OK;
                if (self->hal.flags & TEST_NFC_HAL_FLAG_CLOSE_CPLT_LATER) {
                    gutil_idle_queue_add_tag(self->iq,
                        NFC_HAL_HIDL_REQ_CLOSE, (GUtilIdleFunc)
                        test_nfc_hal_hidl_close_cplt, self);
                } else {
                    test_nfc_hal_hidl_close_cplt(self);
                }
            }
            return test_nfc_hal_hidl_reply(self, call, status);
        } else {
            GDEBUG("close() not expected");
            return test_nfc_hal_hidl_reply(self, call,
                NFC_HAL_HIDL_STATUS_FAILED);
       }
    } else {
        test_nfc_hal_emit_call(&self->hal, call, FALSE);
        return NULL;
    }
}

static
GBinderLocalReply*
test_nfc_hal_hidl_proc(
    GBinderLocalObject* obj,
    GBinderRemoteRequest* req,
    guint code,
    guint flags,
    int* status,
    void* user_data)
{
    TestNfcHalHidl* self = THIS(user_data);
    const char* iface = gbinder_remote_request_interface(req);

    if (!g_strcmp0(iface, NFC_HIDL_CLIENT_INTERFACE)) {
        GBinderLocalReply* (*handler)(
            TestNfcHalHidl* self,
            GBinderReader* reader) = NULL;

        switch (code) {
        case NFC_HAL_HIDL_REQ_OPEN:
            handler = test_nfc_hal_hidl_handle_open;
            break;
        case NFC_HAL_HIDL_REQ_POWER_CYCLE:
            handler = test_nfc_hal_hidl_handle_power_cycle;
            break;
        case NFC_HAL_HIDL_REQ_CORE_INITIALIZED:
            handler = test_nfc_hal_hidl_handle_core_initialized;
            break;
        case NFC_HAL_HIDL_REQ_PREDISCOVER:
            handler = test_nfc_hal_hidl_handle_prediscover;
            break;
        case NFC_HAL_HIDL_REQ_WRITE:
            handler = test_nfc_hal_hidl_handle_write;
            break;
        case NFC_HAL_HIDL_REQ_CLOSE:
            handler = test_nfc_hal_hidl_handle_close;
            break;
        }

        if (handler) {
            GBinderReader reader;
            GBinderLocalReply* reply;

            gbinder_remote_request_init_reader(req, &reader);
            reply = handler(self, &reader);
            if (reply) {
                *status = GBINDER_STATUS_OK;
                return reply;
            }
        }
    }

    GDEBUG("%s %u", iface, code);
    *status = GBINDER_STATUS_FAILED;
    return NULL;
}

static
gboolean
test_nfc_hal_hidl_send_data(
    TestNfcHal* hal,
    GBytes* data)
{
    TestNfcHalHidl* self = THIS(hal);
    GBinderLocalRequest* req = gbinder_client_new_request(self->callback);

    if (req) {
        GBinderWriter writer;

        /* sendData(NfcData data) */
        gbinder_local_request_init_writer(req, &writer);
        gbinder_writer_append_hidl_vec_bytes(&writer, data);
        gbinder_client_transact(self->callback,
            NFC_HAL_HIDL_CALLBACK_REQ_SEND_DATA, 0, req,
            NULL, NULL, NULL);
        gbinder_local_request_unref(req);
        return TRUE;
    }
    return FALSE;
}

static
gboolean
test_nfc_hal_hidl_error_event(
    TestNfcHal* hal)
{
    return test_nfc_hal_hidl_send_event(THIS(hal),
        NFC_HAL_HIDL_EVENT_ERROR,
        NFC_HAL_HIDL_STATUS_FAILED);
}

static
void
test_nfc_hal_hidl_init(
    TestNfcHalHidl* self)
{
}

static
void
test_nfc_hal_hidl_finalize(
    GObject* object)
{
    TestNfcHalHidl* self = THIS(object);

    gutil_idle_queue_free(self->iq);
    gbinder_client_unref(self->callback);
    gbinder_local_object_unref(self->local);
    gbinder_servicemanager_unref(self->sm);
    G_OBJECT_CLASS(PARENT_CLASS)->finalize(object);
}

static
void
test_nfc_hal_hidl_class_init(
    TestNfcHalHidlClass* klass)
{
    klass->send_data = test_nfc_hal_hidl_send_data;
    klass->error_event = test_nfc_hal_hidl_error_event;
    G_OBJECT_CLASS(klass)->finalize = test_nfc_hal_hidl_finalize;
}

/*==========================================================================*
 * API
 *==========================================================================*/

TestNfcHal*
test_nfc_hal_hidl_new()
{
    TestNfcHalHidl* self = g_object_new(THIS_TYPE, NULL);
    TestNfcHal* hal = &self->hal;

    self->iq = gutil_idle_queue_new();
    self->sm = gbinder_servicemanager_new(GBINDER_DEFAULT_HWBINDER);
    self->local = test_gbinder_local_object_new(test_nfc_hal_hidl_proc, self);

    hal->remote = test_gbinder_servicemanager_new_service(self->sm,
        NFC_HIDL_FQNAME, self->local);
    return hal;
}

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
