/*
 * Copyright (C) 2026 Jolla Mobile Ltd
 * Copyright (C) 2025-2026 Slava Monich <slava@monich.com>
 *
 * You may use this file under the terms of the BSD license as follows:
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 *  1. Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 *
 *  2. Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer
 *     in the documentation and/or other materials provided with the
 *     distribution.
 *
 *  3. Neither the names of the copyright holders nor the names of its
 *     contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDERS OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * The views and conclusions contained in the software and documentation
 * are those of the authors and should not be interpreted as representing
 * any official policies, either expressed or implied.
 */

#include "binder_nfc_api_aidl.h"
#include "binder_nfc_api_impl.h"

#include <gbinder.h>

typedef BinderNfcApi BinderNfcApiAidl;
typedef BinderNfcApiClass BinderNfcApiAidlClass;

#define PARENT_CLASS binder_nfc_api_aidl_parent_class
#define PARENT_TYPE BINDER_NFC_TYPE_API
#define THIS_TYPE binder_nfc_api_aidl_get_type()
#define THIS(obj) G_TYPE_CHECK_INSTANCE_CAST(obj,THIS_TYPE,BinderNfcApiAidl)

GType THIS_TYPE G_GNUC_INTERNAL;
G_DEFINE_TYPE(BinderNfcApiAidl, binder_nfc_api_aidl, PARENT_TYPE)

/* android.hardware.nfc.INfc */
typedef enum binder_nfc_aidl_req {
    BINDER_NFC_AIDL_REQ_OPEN = 1,         /* open */
    BINDER_NFC_AIDL_REQ_CLOSE,            /* close */
    BINDER_NFC_AIDL_REQ_CORE_INITIALIZED, /* coreInitialized */
    BINDER_NFC_AIDL_REQ_FACTORY_RESET,    /* factoryReset */
    BINDER_NFC_AIDL_REQ_GET_CONFIG,       /* getConfig */
    BINDER_NFC_AIDL_REQ_POWER_CYCLE,      /* powerCycle */
    BINDER_NFC_AIDL_REQ_PREDISCOVER,      /* preDiscover */
    BINDER_NFC_AIDL_REQ_WRITE,            /* write */
    BINDER_NFC_AIDL_REQ_SET_ENABLE_VERBOSE_LOGGING,/* setEnableVerboseLogging */
    BINDER_NFC_AIDL_REQ_IS_VERBOSE_LOGGING_ENABLED,/* isVerboseLoggingEnabled */
    BINDER_NFC_AIDL_REQ_CONTROL_GRANTED   /* controlGranted */
} BINDER_NFC_AIDL_REQ;

/* android.hardware.nfc.INfcClientCallback */
#define BINDER_NFC_AIDL_CALLBACK_IFACE \
    BINDER_NFC_AIDL_IFACE_("INfcClientCallback")
typedef enum binder_nfc_aidl_callback_req {
    BINDER_NFC_AIDL_CALLBACK_REQ_SEND_DATA = 1, /* sendData */
    BINDER_NFC_AIDL_CALLBACK_REQ_SEND_EVENT     /* sendEvent */
} BINDER_NFC_AIDL_CALLBACK_REQ;

enum binder_nfc_aidl_close_type {
    BINDER_NFC_AIDL_CLOSE_DISABLE,
    BINDER_NFC_AIDL_CLOSE_HOST_SWITCHED_OFF
};

#define BINDER_NFC_AIDL_EVENTS_HANDLED(e) \
    e(OPEN_CPLT,0) \
    e(CLOSE_CPLT,1) \
    e(POST_INIT_CPLT,2) \
    e(PRE_DISCOVER_CPLT,3) \
    e(HCI_NETWORK_RESET,4) \
    e(ERROR,5)

#define BINDER_NFC_AIDL_EVENTS_UNHANDLED(e) \
    e(REQUEST_CONTROL,6) \
    e(RELEASE_CONTROL,7)

/* NfcEvent */
enum binder_nfc_api_aidl_event {
#define NFC_AIDL_EVT(x,v) NFC_AIDL_EVT_##x = v,
    BINDER_NFC_AIDL_EVENTS_HANDLED(NFC_AIDL_EVT)
    BINDER_NFC_AIDL_EVENTS_UNHANDLED(NFC_AIDL_EVT)
    #undef NFC_AIDL_EVT
};

/* NfcStatus */
enum binder_nfc_api_aidl_status {
    BINDER_NFC_AIDL_STATUS_OK = 0,
    BINDER_NFC_AIDL_STATUS_FAILED = 1,
    BINDER_NFC_AIDL_STATUS_ERR_TRANSPORT = 2,
    BINDER_NFC_AIDL_STATUS_ERR_CMD_TIMEOUT = 3,
    BINDER_NFC_AIDL_STATUS_REFUSED = 4
};

/* Map HCI_NETWORK_RESET => ERROR */
#define BINDER_NFC_EVENT_HCI_NETWORK_RESET BINDER_NFC_EVENT_ERROR

/*==========================================================================*
 * API for BinderNfcPlugin
 *==========================================================================*/

BinderNfcApi*
binder_nfc_api_aidl_new(
    GBinderRemoteObject* remote)
{
    BinderNfcApiAidl* self = g_object_new(THIS_TYPE, NULL);
    GBinderClient* client = gbinder_client_new(remote, BINDER_NFC_AIDL_IFACE);

    binder_nfc_api_init_base(self, client, remote);
    gbinder_client_unref(client);
    return self;
}

/*==========================================================================*
 * Implementation
 *==========================================================================*/

static
int
binder_nfc_api_aidl_handle_event(
    BinderNfcApiAidl* self,
    GBinderReader* reader)
{
    guint32 event, status;

    if (gbinder_reader_read_uint32(reader, &event) &&
        gbinder_reader_read_uint32(reader, &status) &&
        gbinder_reader_at_end(reader)) {
        gboolean ok = (status == BINDER_NFC_AIDL_STATUS_OK);

        switch (event) {
        case NFC_AIDL_EVT_OPEN_CPLT:
            GDEBUG("> OPEN_CPLT %d", status);
            binder_nfc_api_update_open_state(self, ok ?
                BINDER_NFC_CALL_STATE_EVT_OK :
                BINDER_NFC_CALL_STATE_EVT_ERR);
            binder_nfc_api_emit_event(self, BINDER_NFC_EVENT_OPEN_CPLT, ok);
            return GBINDER_STATUS_OK;

        case NFC_AIDL_EVT_CLOSE_CPLT:
            GDEBUG("> CLOSE_CPLT %d", status);
            binder_nfc_api_update_close_state(self, ok ?
                BINDER_NFC_CALL_STATE_EVT_OK :
                BINDER_NFC_CALL_STATE_EVT_ERR);
            binder_nfc_api_emit_event(self, BINDER_NFC_EVENT_CLOSE_CPLT, ok);
            return GBINDER_STATUS_OK;

        case NFC_AIDL_EVT_POST_INIT_CPLT:
            GDEBUG("> POST_INIT_CPLT %d", status);
            binder_nfc_api_emit_event(self, BINDER_NFC_EVENT_POST_INIT_CPLT, ok);
            return GBINDER_STATUS_OK;

        case NFC_AIDL_EVT_PRE_DISCOVER_CPLT:
            GDEBUG("> PRE_DISCOVER_CPLT %d", status);
            binder_nfc_api_emit_event(self, BINDER_NFC_EVENT_PRE_DISCOVER_CPLT,
                ok);
            return GBINDER_STATUS_OK;

        case NFC_AIDL_EVT_HCI_NETWORK_RESET:
            GDEBUG("> HCI_NETWORK_RESET %d", status);
            binder_nfc_api_emit_event(self, BINDER_NFC_EVENT_HCI_NETWORK_RESET,
                ok);
            return GBINDER_STATUS_OK;

        case NFC_AIDL_EVT_ERROR:
            GDEBUG("> ERROR %d", status);
            binder_nfc_api_emit_event(self, BINDER_NFC_EVENT_ERROR, ok);
            return GBINDER_STATUS_OK;

        #define REFUSE_EVENT(x,v) case NFC_AIDL_EVT_##x: \
            GDEBUG("> " #x "(unhandled) %d", status); \
            return GBINDER_STATUS_FAILED;
        BINDER_NFC_AIDL_EVENTS_UNHANDLED(REFUSE_EVENT)
        #undef REFUSE_EVENT
        }

        /* Unexpected event */
        GDEBUG("> event %u", event);
    } else {
        GWARN("Failed to parse INfcClientCallback::sendEvent payload");
    }
    return GBINDER_STATUS_FAILED;
}

static
int
binder_nfc_api_aidl_handle_data(
    BinderNfcApiAidl* self,
    GBinderReader* reader)
{
    gsize len;
    const guint8* data = gbinder_reader_read_byte_array(reader, &len);

    if (data && gbinder_reader_at_end(reader)) {
        binder_nfc_api_emit_data(self, data, len);
        return GBINDER_STATUS_OK;
    } else {
        GWARN("Failed to parse INfcClientCallback::sendData payload");
        return GBINDER_STATUS_FAILED;
    }
}

static
GBinderLocalReply*
binder_nfc_api_aidl_callback_handler(
    GBinderLocalObject* obj,
    GBinderRemoteRequest* req,
    guint code,
    guint flags,
    int* status,
    void* user_data)
{
    BinderNfcApiAidl* self = THIS(user_data);
    const char* iface = gbinder_remote_request_interface(req);

    if (!g_strcmp0(iface, BINDER_NFC_AIDL_CALLBACK_IFACE)) {
        GBinderReader reader;

        gbinder_remote_request_init_reader(req, &reader);
        switch (code) {
        case BINDER_NFC_AIDL_CALLBACK_REQ_SEND_EVENT:
            GDEBUG("%s %u sendEvent", iface, code);
            *status = binder_nfc_api_aidl_handle_event(self, &reader);
            break;
        case BINDER_NFC_AIDL_CALLBACK_REQ_SEND_DATA:
            GDEBUG("%s %u sendData", iface, code);
            *status = binder_nfc_api_aidl_handle_data(self, &reader);
            break;
        default:
            GDEBUG("%s %u", iface, code);
            *status = GBINDER_STATUS_FAILED;
            break;
        }
    } else {
        GDEBUG("%s %u", iface, code);
        *status = GBINDER_STATUS_FAILED;
    }
    return (*status == GBINDER_STATUS_OK) ? gbinder_local_reply_append_int32
        (gbinder_local_object_new_reply(obj), 0) : NULL;
}

static
gboolean
binder_nfc_api_aidl_reply_ok(
    GBinderRemoteReply* reply,
    int status)
{
    int result = -1;

    return status == GBINDER_STATUS_OK &&
        gbinder_remote_reply_read_int32(reply, &result) &&
        result == 0;
}

static
void
binder_nfc_api_aidl_complete(
    GBinderClient* client,
    GBinderRemoteReply* reply,
    int status,
    void* call)
{
    /* Generic completion */
    binder_nfc_api_call_complete(call,
        binder_nfc_api_aidl_reply_ok(reply, status));
}

static
gulong
binder_nfc_api_aidl_call(
    BinderNfcApi* self,
    BINDER_NFC_AIDL_REQ code,
    GBinderLocalRequest* req,  /* gets unref'd */
    BinderNfcApiCompleteFunc complete,
    GDestroyNotify destroy,
    gpointer user_data)
{
    BinderNfcApiCall* call = binder_nfc_api_call_new(self, complete, destroy,
        user_data);
    gulong id = gbinder_client_transact(self->client, code, 0, req,
        binder_nfc_api_aidl_complete, binder_nfc_api_call_destroy, call);

    gbinder_local_request_unref(req);
    if (!id) {
        binder_nfc_api_call_drop(call);
    }
    return id;
}

static
void
binder_nfc_api_aidl_open_complete(
    GBinderClient* client,
    GBinderRemoteReply* reply,
    int status,
    void* user_data)
{
    BinderNfcApiCall* call = user_data;
    gboolean ok = binder_nfc_api_aidl_reply_ok(reply, status);

    binder_nfc_api_update_open_state(call->api, ok ?
        BINDER_NFC_CALL_STATE_RET_OK :
        BINDER_NFC_CALL_STATE_RET_ERR);
    binder_nfc_api_call_complete(call, ok);
}

static
void
binder_nfc_api_aidl_close_complete(
    GBinderClient* client,
    GBinderRemoteReply* reply,
    int status,
    void* user_data)
{
    BinderNfcApiCall* call = user_data;
    gboolean ok = binder_nfc_api_aidl_reply_ok(reply, status);

    binder_nfc_api_update_close_state(call->api, ok ?
        BINDER_NFC_CALL_STATE_RET_OK :
        BINDER_NFC_CALL_STATE_RET_ERR);
    binder_nfc_api_call_complete(call, ok);
}

/*==========================================================================*
 * Methods
 *==========================================================================*/

static
gulong
binder_nfc_api_aidl_open(
    BinderNfcApi* self,
    BinderNfcApiCompleteFunc complete,
    GDestroyNotify destroy,
    gpointer user_data)
{
    gulong id;
    GBinderLocalRequest* req = gbinder_client_new_request(self->client);
    BinderNfcApiCall* call = binder_nfc_api_call_new(self, complete, destroy,
        user_data);

    if (!self->callback) {
        GBinderIpc* ipc = gbinder_remote_object_ipc(self->remote);
        static const char* ifaces[] = { BINDER_NFC_AIDL_CALLBACK_IFACE, NULL };

        self->callback = gbinder_local_object_new(ipc, ifaces,
            binder_nfc_api_aidl_callback_handler, self);
        gbinder_local_object_set_stability(self->callback,
            GBINDER_STABILITY_VINTF);
    }

    /* void open(in INfcClientCallback clientCallback); */
    gbinder_local_request_append_local_object(req, self->callback);

    id = gbinder_client_transact(self->client,
        BINDER_NFC_AIDL_REQ_OPEN, 0, req,
        binder_nfc_api_aidl_open_complete,
        binder_nfc_api_call_destroy, call);

    gbinder_local_request_unref(req);
    if (!id) {
        binder_nfc_api_call_drop(call);
    }
    return id;
}

static
gulong
binder_nfc_api_aidl_close(
    BinderNfcApi* self,
    BinderNfcApiCompleteFunc complete,
    GDestroyNotify destroy,
    gpointer user_data)
{
    gulong id;
    GBinderLocalRequest* req = gbinder_client_new_request(self->client);
    BinderNfcApiCall* call = binder_nfc_api_call_new(self, complete, destroy,
        user_data);

    gbinder_local_request_append_int32(req, BINDER_NFC_AIDL_CLOSE_DISABLE);

    id = gbinder_client_transact(self->client,
        BINDER_NFC_AIDL_REQ_CLOSE, 0, req,
        binder_nfc_api_aidl_close_complete,
        binder_nfc_api_call_destroy, call);

    gbinder_local_request_unref(req);
    if (!id) {
        binder_nfc_api_call_drop(call);
    }
    return id;
}

static
gulong
binder_nfc_api_aidl_power_cycle(
    BinderNfcApi* self,
    BinderNfcApiCompleteFunc complete,
    GDestroyNotify destroy,
    gpointer user_data)
{
    return binder_nfc_api_aidl_call(self,
        BINDER_NFC_AIDL_REQ_POWER_CYCLE, NULL,
        complete, destroy, user_data);
}

static
gulong
binder_nfc_api_aidl_core_initialized(
    BinderNfcApi* self,
    GBytes* core_init_rsp,
    BinderNfcApiCompleteFunc complete,
    GDestroyNotify destroy,
    gpointer user_data)
{
    return binder_nfc_api_aidl_call(self,
        BINDER_NFC_AIDL_REQ_CORE_INITIALIZED, NULL,
        complete, destroy, user_data);
}

static
gulong
binder_nfc_api_aidl_prediscover(
    BinderNfcApi* self,
    BinderNfcApiCompleteFunc complete,
    GDestroyNotify destroy,
    gpointer user_data)
{
    return binder_nfc_api_aidl_call(self,
        BINDER_NFC_AIDL_REQ_PREDISCOVER, NULL,
        complete, destroy, user_data);
}

static
gulong
binder_nfc_api_aidl_write(
    BinderNfcApi* self,
    const void* data,
    gsize len,
    BinderNfcApiCompleteFunc complete,
    GDestroyNotify destroy,
    gpointer user_data)
{
    GBinderLocalRequest* req = gbinder_client_new_request(self->client);
    GBinderWriter writer;

    /* int write(in byte[] data); */
    gbinder_local_request_init_writer(req, &writer);
    gbinder_writer_append_byte_array(&writer, data, len);

    /* binder_nfc_api_aidl_call unrefs the request */
    return binder_nfc_api_aidl_call(self,
        BINDER_NFC_AIDL_REQ_WRITE, req,
        complete, destroy, user_data);
}

/*==========================================================================*
 * Internals
 *==========================================================================*/

static
void
binder_nfc_api_aidl_init(
    BinderNfcApiAidl* self)
{
    BINDER_NFC_EVENT* e = self->wait_events;

    /* All known AIDL HALs send all events */
    e[BINDER_NFC_WAIT_EVENT_OPEN_CPLT] = BINDER_NFC_EVENT_OPEN_CPLT;
    e[BINDER_NFC_WAIT_EVENT_CLOSE_CPLT] = BINDER_NFC_EVENT_CLOSE_CPLT;
    e[BINDER_NFC_WAIT_EVENT_POST_INIT_CPLT] = BINDER_NFC_EVENT_POST_INIT_CPLT;
    e[BINDER_NFC_WAIT_EVENT_PRE_DISCOVER_CPLT] =
        BINDER_NFC_EVENT_PRE_DISCOVER_CPLT;
}

static
void
binder_nfc_api_aidl_finalize(
    GObject* object)
{
    BinderNfcApiAidl* self = THIS(object);

    gbinder_local_object_drop(self->callback);
    G_OBJECT_CLASS(PARENT_CLASS)->finalize(object);
}

static
void
binder_nfc_api_aidl_class_init(
    BinderNfcApiAidlClass* klass)
{
    BinderNfcApiClass* client = BINDER_NFC_API_CLASS(klass);

    client->open = binder_nfc_api_aidl_open;
    client->close = binder_nfc_api_aidl_close;
    client->power_cycle = binder_nfc_api_aidl_power_cycle;
    client->core_initialized = binder_nfc_api_aidl_core_initialized;
    client->prediscover = binder_nfc_api_aidl_prediscover;
    client->write = binder_nfc_api_aidl_write;
    G_OBJECT_CLASS(klass)->finalize = binder_nfc_api_aidl_finalize;
}

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
