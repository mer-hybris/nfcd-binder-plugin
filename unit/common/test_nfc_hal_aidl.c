/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#define GLOG_MODULE_NAME test_hal_aidl_log_module

#include "test_nfc_hal_impl.h"

#include "test_gbinder.h"

#include <gutil_idlequeue.h>
#include <gutil_log.h>

GLOG_MODULE_DEFINE("aidl-hal");

typedef TestNfcHalClass TestNfcHalAidlClass;
typedef struct test_nfc_hal_aidl {
    TestNfcHal hal;
    GUtilIdleQueue* iq;
    GBinderServiceManager* sm;
    GBinderLocalObject* local;  /* INfc */
    GBinderClient* callback;    /* INfcClientCallback */
} TestNfcHalAidl;

#define PARENT_CLASS test_nfc_hal_aidl_parent_class
#define PARENT_TYPE TEST_NFC_TYPE_HAL
#define THIS_TYPE test_nfc_hal_aidl_get_type()
#define THIS(obj) G_TYPE_CHECK_INSTANCE_CAST(obj, THIS_TYPE, TestNfcHalAidl)

G_DEFINE_TYPE(TestNfcHalAidl, test_nfc_hal_aidl, PARENT_TYPE)

#define NFC_AIDL_IFACE_(x)   "android.hardware.nfc." x
#define NFC_AIDL_CLIENT_INTERFACE NFC_AIDL_IFACE_("INfc")
#define NFC_AIDL_CALLBACK_INTERFACE NFC_AIDL_IFACE_("INfcClientCallback")
#define NFC_AIDL_FQNAME NFC_AIDL_CLIENT_INTERFACE "/default"

/* android.hardware.nfc.INfc */
typedef enum nfc_hal_aidl_req {
    NFC_HAL_AIDL_REQ_OPEN = 1,         /* open */
    NFC_HAL_AIDL_REQ_CLOSE,            /* close */
    NFC_HAL_AIDL_REQ_CORE_INITIALIZED, /* coreInitialized */
    NFC_HAL_AIDL_REQ_FACTORY_RESET,    /* factoryReset */
    NFC_HAL_AIDL_REQ_GET_CONFIG,       /* getConfig */
    NFC_HAL_AIDL_REQ_POWER_CYCLE,      /* powerCycle */
    NFC_HAL_AIDL_REQ_PREDISCOVER,      /* preDiscover */
    NFC_HAL_AIDL_REQ_WRITE,            /* write */
    NFC_HAL_AIDL_REQ_SET_ENABLE_VERBOSE_LOGGING,/* setEnableVerboseLogging */
    NFC_HAL_AIDL_REQ_IS_VERBOSE_LOGGING_ENABLED,/* isVerboseLoggingEnabled */
    NFC_HAL_AIDL_REQ_CONTROL_GRANTED   /* controlGranted */
} NFC_HAL_AIDL_REQ;

/* android.hardware.nfc.INfcClientCallback */
typedef enum nfc_hal_aidl_callback_req {
    NFC_HAL_AIDL_CALLBACK_REQ_SEND_DATA = 1,  /* sendData */
    NFC_HAL_AIDL_CALLBACK_REQ_SEND_EVENT,     /* sendEvent */
} NFC_HAL_AIDL_CALLBACK_REQ;

typedef enum nfc_hal_aidl_event {
    NFC_HAL_AIDL_EVENT_OPEN_CPLT,
    NFC_HAL_AIDL_EVENT_CLOSE_CPLT,
    NFC_HAL_AIDL_EVENT_POST_INIT_CPLT,
    NFC_HAL_AIDL_EVENT_PRE_DISCOVER_CPLT,
    NFC_HAL_AIDL_EVENT_HCI_NETWORK_RESET4,
    NFC_HAL_AIDL_EVENT_ERROR,
    NFC_HAL_AIDL_EVENT_REQUEST_CONTROL,
    NFC_HAL_AIDL_EVENT_RELEASE_CONTROL
} NFC_HAL_AIDL_EVENT;

typedef enum nfc_hal_aidl_status {
    NFC_HAL_AIDL_STATUS_OK,
    NFC_HAL_AIDL_STATUS_FAILED,
    NFC_HAL_AIDL_STATUS_ERR_TRANSPORT,
    NFC_HAL_AIDL_STATUS_ERR_CMD_TIMEOUT,
    NFC_HAL_AIDL_STATUS_REFUSED
} NFC_HAL_AIDL_STATUS;

static
gboolean
test_nfc_hal_aidl_send_event(
    TestNfcHalAidl* self,
    NFC_HAL_AIDL_EVENT event,
    NFC_HAL_AIDL_STATUS status)
{
    GBinderLocalRequest* req = gbinder_client_new_request(self->callback);

    if (req) {
        GBinderWriter writer;

        /* sendEvent(NfcEvent event, NfcStatus status) */
        gbinder_local_request_init_writer(req, &writer);
        gbinder_writer_append_int32(&writer, event);
        gbinder_writer_append_int32(&writer, status);
        gbinder_client_transact(self->callback,
            NFC_HAL_AIDL_CALLBACK_REQ_SEND_EVENT, 0, req,
            NULL, NULL, NULL);
        gbinder_local_request_unref(req);
        return TRUE;
    }
    return FALSE;
}

static
GBinderLocalReply*
test_nfc_hal_aidl_reply(
    TestNfcHalAidl* self,
    TEST_NFC_HAL_CALL call,
    GBINDER_STATUS status)
{
    test_nfc_hal_emit_call(&self->hal, call, status == GBINDER_STATUS_OK);
    return gbinder_local_reply_append_int32(test_gbinder_local_reply_new(),
        status);
}

static
void
test_nfc_hal_aidl_open_cplt(
    TestNfcHalAidl* self)
{
    test_nfc_hal_aidl_send_event(self, NFC_HAL_AIDL_EVENT_OPEN_CPLT,
        (self->hal.flags & TEST_NFC_HAL_FLAG_OPEN_CPLT_FAIL) ?
        NFC_HAL_AIDL_STATUS_FAILED : NFC_HAL_AIDL_STATUS_OK);
}

static
void
test_nfc_hal_aidl_post_init_cplt(
    TestNfcHalAidl* self)
{
    test_nfc_hal_aidl_send_event(self,
        NFC_HAL_AIDL_EVENT_POST_INIT_CPLT,
        NFC_HAL_AIDL_STATUS_OK);
}

static
void
test_nfc_hal_aidl_pre_discover_cplt(
    TestNfcHalAidl* self)
{
    test_nfc_hal_aidl_send_event(self,
        NFC_HAL_AIDL_EVENT_PRE_DISCOVER_CPLT,
        NFC_HAL_AIDL_STATUS_OK);
}

static
void
test_nfc_hal_aidl_close_cplt(
    TestNfcHalAidl* self)
{
    test_nfc_hal_aidl_send_event(self,
        NFC_HAL_AIDL_EVENT_CLOSE_CPLT,
        NFC_HAL_AIDL_STATUS_OK);
    gbinder_client_unref(self->callback);
    self->callback = NULL;
}

static
GBinderLocalReply*
test_nfc_hal_aidl_handle_open(
    TestNfcHalAidl* self,
    GBinderReader* reader)
{
    /* void open(in INfcClientCallback clientCallback) */
    const TEST_NFC_HAL_CALL call = TEST_NFC_HAL_API_CALL_OPEN;
    GBinderRemoteObject* obj = gbinder_reader_read_object(reader);

    if (obj) {
        GBINDER_STATUS status = GBINDER_STATUS_FAILED;

        if (gbinder_reader_at_end(reader)) {
            gbinder_client_unref(self->callback);
            if (self->hal.flags & TEST_NFC_HAL_FLAG_OPEN_FAIL) {
                GDEBUG("open() - simulating failure");
                self->callback = NULL;
            } else {
                GDEBUG("open()");
                status = GBINDER_STATUS_OK;
                self->callback = gbinder_client_new(obj,
                    NFC_AIDL_CALLBACK_INTERFACE);

                if (self->hal.flags & TEST_NFC_HAL_FLAG_OPEN_CPLT_LATER) {
                    gutil_idle_queue_add_tag(self->iq,
                        NFC_HAL_AIDL_REQ_OPEN, (GUtilIdleFunc)
                        test_nfc_hal_aidl_open_cplt, self);
                } else {
                    test_nfc_hal_aidl_open_cplt(self);
                }
            }
        }
        gbinder_remote_object_unref(obj);
        return test_nfc_hal_aidl_reply(self, call, status);
    } else {
        test_nfc_hal_emit_call(&self->hal, call, FALSE);
        return NULL;
    }
}

static
GBinderLocalReply*
test_nfc_hal_aidl_handle_power_cycle(
    TestNfcHalAidl* self,
    GBinderReader* reader)
{
    /* void powerCycle() */
    const TEST_NFC_HAL_CALL call = TEST_NFC_HAL_API_CALL_POWER_CYCLE;

    if (self->callback && gbinder_reader_at_end(reader)) {
        GBINDER_STATUS status = GBINDER_STATUS_FAILED;

        if (self->hal.flags & TEST_NFC_HAL_FLAG_POWER_CYCLE_FAIL) {
            GDEBUG("powerCycle() - simulating failure");
        } else {
            GDEBUG("powerCycle()");
            status = GBINDER_STATUS_OK;
            if (self->hal.flags & TEST_NFC_HAL_FLAG_POWER_CYCLE_CPLT_LATER) {
                gutil_idle_queue_add_tag(self->iq,
                    NFC_HAL_AIDL_REQ_POWER_CYCLE, (GUtilIdleFunc)
                    test_nfc_hal_aidl_open_cplt, self);
            } else {
                test_nfc_hal_aidl_open_cplt(self);
            }
        }
        return test_nfc_hal_aidl_reply(self, call, status);
    } else {
        test_nfc_hal_emit_call(&self->hal, call, FALSE);
        return NULL;
    }
}

static
GBinderLocalReply*
test_nfc_hal_aidl_handle_core_initialized(
    TestNfcHalAidl* self,
    GBinderReader* reader)
{
    /* void coreInitialized() */
    const TEST_NFC_HAL_CALL call = TEST_NFC_HAL_API_CALL_CORE_INITIALIZED;

    if (self->callback && gbinder_reader_at_end(reader)) {
        GDEBUG("coreInitialized()");
        if (self->hal.flags & TEST_NFC_HAL_FLAG_POST_INIT_CPLT_LATER) {
            gutil_idle_queue_add_tag(self->iq,
                NFC_HAL_AIDL_REQ_CORE_INITIALIZED, (GUtilIdleFunc)
                test_nfc_hal_aidl_post_init_cplt, self);
        } else {
            test_nfc_hal_aidl_post_init_cplt(self);
        }
        return test_nfc_hal_aidl_reply(self, call, GBINDER_STATUS_OK);
    } else {
        test_nfc_hal_emit_call(&self->hal, call, FALSE);
        return NULL;
    }
}

static
GBinderLocalReply*
test_nfc_hal_aidl_handle_prediscover(
    TestNfcHalAidl* self,
    GBinderReader* reader)
{
    /* void preDiscover() */
    const TEST_NFC_HAL_CALL call = TEST_NFC_HAL_API_CALL_PREDISCOVER;

    if (self->callback && gbinder_reader_at_end(reader)) {
        GBINDER_STATUS status = GBINDER_STATUS_FAILED;

        if (self->hal.flags & TEST_NFC_HAL_FLAG_PRE_DISCOVER_FAIL) {
            GDEBUG("preDiscover() - simulating failure");
        } else {
            GDEBUG("preDiscover()");
            status = GBINDER_STATUS_OK;
            if (self->hal.flags & TEST_NFC_HAL_FLAG_PRE_DISCOVER_CPLT_LATER) {
                gutil_idle_queue_add_tag(self->iq,
                    NFC_HAL_AIDL_REQ_PREDISCOVER, (GUtilIdleFunc)
                    test_nfc_hal_aidl_pre_discover_cplt, self);
            } else {
                test_nfc_hal_aidl_pre_discover_cplt(self);
            }
        }
        return test_nfc_hal_aidl_reply(self, call, status);
    } else {
        test_nfc_hal_emit_call(&self->hal, call, FALSE);
        return NULL;
    }
}

static
GBinderLocalReply*
test_nfc_hal_aidl_handle_write(
    TestNfcHalAidl* self,
    GBinderReader* reader)
{
    /* int write(in byte[] data) */
    const TEST_NFC_HAL_CALL call = TEST_NFC_HAL_API_CALL_WRITE;
    gsize size;
    const guint8* data;

    if (self->callback &&
       (data = gbinder_reader_read_byte_array(reader, &size)) &&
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
        gbinder_writer_append_int32(&writer, (guint) size);
        return reply;
    } else {
        test_nfc_hal_emit_call(&self->hal, call, FALSE);
        return NULL;
    }
}

static
GBinderLocalReply*
test_nfc_hal_aidl_handle_close(
    TestNfcHalAidl* self,
    GBinderReader* reader)
{
    /* void close(in NfcCloseType type) */
    const TEST_NFC_HAL_CALL call = TEST_NFC_HAL_API_CALL_CLOSE;
    gint32 type = 0;

    if (gbinder_reader_read_int32(reader, &type) &&
        gbinder_reader_at_end(reader)) {
        if (self->callback) {
            GBINDER_STATUS status = GBINDER_STATUS_FAILED;

            if (self->hal.flags & TEST_NFC_HAL_FLAG_CLOSE_FAIL) {
                GDEBUG("close(%d) - simulating failure", type);
            } else {
                GDEBUG("close(%d)", type);
                status = GBINDER_STATUS_OK;
                if (self->hal.flags & TEST_NFC_HAL_FLAG_CLOSE_CPLT_LATER) {
                    gutil_idle_queue_add_tag(self->iq,
                        NFC_HAL_AIDL_REQ_CLOSE, (GUtilIdleFunc)
                        test_nfc_hal_aidl_close_cplt, self);
                } else {
                    test_nfc_hal_aidl_close_cplt(self);
                }
            }
            return test_nfc_hal_aidl_reply(self, call, status);
        } else {
            GDEBUG("close(%d) not expected", type);
            return test_nfc_hal_aidl_reply(self, call, GBINDER_STATUS_FAILED);
        }
    } else {
        test_nfc_hal_emit_call(&self->hal, call, FALSE);
        return NULL;
    }
}

static
GBinderLocalReply*
test_nfc_hal_aidl_proc(
    GBinderLocalObject* obj,
    GBinderRemoteRequest* req,
    guint code,
    guint flags,
    int* status,
    void* user_data)
{
    TestNfcHalAidl* self = THIS(user_data);
    const char* iface = gbinder_remote_request_interface(req);

    if (!g_strcmp0(iface, NFC_AIDL_CLIENT_INTERFACE)) {
        GBinderLocalReply* (*handler)(
            TestNfcHalAidl* self,
            GBinderReader* reader) = NULL;

        switch (code) {
        case NFC_HAL_AIDL_REQ_OPEN:
            handler = test_nfc_hal_aidl_handle_open;
            break;
        case NFC_HAL_AIDL_REQ_POWER_CYCLE:
            handler = test_nfc_hal_aidl_handle_power_cycle;
            break;
        case NFC_HAL_AIDL_REQ_CORE_INITIALIZED:
            handler = test_nfc_hal_aidl_handle_core_initialized;
            break;
        case NFC_HAL_AIDL_REQ_PREDISCOVER:
            handler = test_nfc_hal_aidl_handle_prediscover;
            break;
        case NFC_HAL_AIDL_REQ_WRITE:
            handler = test_nfc_hal_aidl_handle_write;
            break;
        case NFC_HAL_AIDL_REQ_CLOSE:
            handler = test_nfc_hal_aidl_handle_close;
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
test_nfc_hal_aidl_send_data(
    TestNfcHal* hal,
    GBytes* data)
{
    TestNfcHalAidl* self = THIS(hal);
    GBinderLocalRequest* req = gbinder_client_new_request(self->callback);

    if (req) {
        GBinderWriter writer;
        gsize size;
        const void* bytes = g_bytes_get_data(data, &size);

        /* void sendData(in byte[] data) */
        gbinder_local_request_init_writer(req, &writer);
        gbinder_writer_append_byte_array(&writer, bytes, (guint) size);
        gbinder_client_transact(self->callback,
            NFC_HAL_AIDL_CALLBACK_REQ_SEND_DATA, 0, req,
            NULL, NULL, NULL);
        gbinder_local_request_unref(req);
        return TRUE;
    }
    return FALSE;
}

static
gboolean
test_nfc_hal_aidl_error_event(
    TestNfcHal* hal)
{
    return test_nfc_hal_aidl_send_event(THIS(hal),
        NFC_HAL_AIDL_EVENT_ERROR,
        NFC_HAL_AIDL_STATUS_FAILED);
}

static
void
test_nfc_hal_aidl_init(
    TestNfcHalAidl* self)
{
}

static
void
test_nfc_hal_aidl_finalize(
    GObject* object)
{
    TestNfcHalAidl* self = THIS(object);

    gutil_idle_queue_free(self->iq);
    gbinder_client_unref(self->callback);
    gbinder_local_object_unref(self->local);
    gbinder_servicemanager_unref(self->sm);
    G_OBJECT_CLASS(PARENT_CLASS)->finalize(object);
}

static
void
test_nfc_hal_aidl_class_init(
    TestNfcHalAidlClass* klass)
{
    klass->send_data = test_nfc_hal_aidl_send_data;
    klass->error_event = test_nfc_hal_aidl_error_event;
    G_OBJECT_CLASS(klass)->finalize = test_nfc_hal_aidl_finalize;
}

/*==========================================================================*
 * API
 *==========================================================================*/

TestNfcHal*
test_nfc_hal_aidl_new()
{
    TestNfcHalAidl* self = g_object_new(THIS_TYPE, NULL);
    TestNfcHal* hal = &self->hal;

    self->iq = gutil_idle_queue_new();
    self->sm = gbinder_servicemanager_new(GBINDER_DEFAULT_BINDER);
    self->local = test_gbinder_local_object_new(test_nfc_hal_aidl_proc, self);

    hal->remote = test_gbinder_servicemanager_new_service(self->sm,
        NFC_AIDL_FQNAME, self->local);
    return hal;
}

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
