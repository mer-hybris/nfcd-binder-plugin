/*
 * Copyright (C) 2026 Jolla Mobile Ltd
 * Copyright (C) 2018-2026 Slava Monich <slava@monich.com>
 * Copyright (C) 2018-2021 Jolla Ltd.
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

#include "binder_nfc_adapter.h"
#include "binder_nfc_api.h"

#include <nci_adapter_impl.h>

#include <nci_core.h>
#include <nci_hal.h>

#include <gbinder.h>

#include <gutil_misc.h>
#include <gutil_macros.h>

/* binder_hexdump_log is a sub-module, just to turn prefix off */
GLogModule binder_hexdump_log = {
    .name = "binder-hexdump",
    .parent = &GLOG_MODULE_NAME,
    .max_level = GLOG_LEVEL_MAX,
    .level = GLOG_LEVEL_INHERIT,
    .flags = GLOG_FLAG_HIDE_NAME
};

enum {
    CORE_EVENT_CURRENT_STATE,
    CORE_EVENT_NEXT_STATE,
    CORE_EVENT_BUSY,
    CORE_EVENT_INITIALIZED,
    CORE_EVENT_PREDISCOVER,
    CORE_EVENT_COUNT
};

typedef struct binder_nfc_adapter BinderNfcAdapter;
typedef NciAdapterClass BinderNfcAdapterClass;

typedef struct binder_nfc_adapter_op BinderNfcAdapterOp;
typedef struct binder_nfc_adapter_op_type BinderNfcAdapterOpType;

struct binder_nfc_adapter {
    NciAdapter parent;
    BinderNfcApi* api;
    NciHalIo hal_io;
    NciHalClient* hal_client;
    gulong nci_write_id;
    gulong death_id;
    gulong event_id;
    gulong data_id;
    gulong nci_core_event_id[CORE_EVENT_COUNT];
    BinderNfcAdapterOp* op;
    GQueue opq;
    gboolean need_power_cycle;
    gboolean need_power;
    gboolean power_on;
    gboolean power_switch_pending;
    gboolean power_req_pending;
};

#define PARENT_CLASS binder_nfc_adapter_parent_class
#define PARENT_TYPE NCI_TYPE_ADAPTER
#define THIS_TYPE binder_nfc_adapter_get_type()
#define THIS(obj) G_TYPE_CHECK_INSTANCE_CAST(obj, THIS_TYPE, BinderNfcAdapter)

GType THIS_TYPE G_GNUC_INTERNAL;
G_DEFINE_TYPE(BinderNfcAdapter, binder_nfc_adapter, PARENT_TYPE)

enum binder_nfc_adapter_signal {
    SIGNAL_DEATH,
    SIGNAL_COUNT
};

#define SIGNAL_DEATH_NAME "binder-nfc-adapter-death"

static guint binder_nfc_adapter_signals[SIGNAL_COUNT] = { 0 };

typedef enum binder_nfc_adapter_op_flags {
    OP_NO_FLAGS = 0,
    OP_FLAG_POWER = 0x01,
    OP_FLAG_TX_ERROR_OK = 0x02
} OP_FLAGS;

typedef enum op_event {
    OP_EVENT_NONE,
    OP_EVENT_SUCCESS,
    OP_EVENT_ERROR
} OP_EVENT;

typedef enum op_status {
    OP_STATUS_SKIP,
    OP_STATUS_SUCCESS,
    OP_STATUS_ERROR
} OP_STATUS;

struct binder_nfc_adapter_op_type {
    const char* name;
    OP_FLAGS flags;
    BINDER_NFC_WAIT_EVENT wait_event;
    gboolean (*can_start)(BinderNfcAdapterOp* op);
    gboolean (*can_postpone)(BinderNfcAdapterOp* op);
    gulong (*start)(BinderNfcAdapterOp* op);
    void (*done)(BinderNfcAdapterOp* op, OP_STATUS status);
    void (*free)(BinderNfcAdapterOp* op);
};

struct binder_nfc_adapter_op {
    const BinderNfcAdapterOpType* type;
    BinderNfcAdapter* adapter;
    OP_EVENT event_state;
    gulong tx;
};

typedef struct binder_nfc_adapter_op_core_initialized {
    BinderNfcAdapterOp op;
    NciCorePause* pause;
    GBytes* core_init_rsp;
} BinderNfcAdapterOpCoreInitialiazed;

typedef struct binder_nfc_adapter_op_prediscover {
    BinderNfcAdapterOp op;
    NciCorePause* pause;
} BinderNfcAdapterOpPreDiscover;

static
void
binder_nfc_adapter_set_power(
    BinderNfcAdapter* self,
    gboolean on);

/*==========================================================================*
 *  Trace
 *==========================================================================*/

#define DIR_IN  '>'
#define DIR_OUT '<'

#ifndef DISABLE_HEXDUMP
static
void
binder_hexdump(
    GLogModule* log,
    int level,
    char dir,
    const void* data,
    int len)
{
    const guint8* ptr = data;

    while (len > 0) {
        char buf[GUTIL_HEXDUMP_BUFSIZE];

        guint consumed = gutil_hexdump(buf, ptr, len);
        len -= consumed;
        ptr += consumed;
        gutil_log(log, level, "%c %s", dir, buf);
        dir = ' ';
    }
}

static
void
binder_dump_data(
    char dir,
    const void* data,
    guint len)
{
    const int level = GLOG_LEVEL_VERBOSE;
    GLogModule* log = &binder_hexdump_log;

    if (gutil_log_enabled(log, level)) {
        binder_hexdump(log, level, dir, data, len);
    }
}

    #define BINDER_DUMP(dir, data, len)  binder_dump_data(dir, data, len)
    #define DUMP(f,args...)  gutil_log(&binder_hexdump_log, \
       GLOG_LEVEL_VERBOSE, f, ##args)
#else
    #define BINDER_DUMP(dir, data, len)
    #define DUMP(f,args...)
#endif /* !DISABLE_HEXDUMP */

/*==========================================================================*
 *  Operations
 *==========================================================================*/

static
void
binder_nfc_adapter_op_init(
    BinderNfcAdapterOp* op,
    BinderNfcAdapter* adapter,
    const BinderNfcAdapterOpType* type)
{
    op->adapter = adapter;
    op->type = type;
}

static
BinderNfcAdapterOp*
binder_nfc_adapter_op_new(
    BinderNfcAdapter* self,
    const BinderNfcAdapterOpType* type)
{
    BinderNfcAdapterOp* op = g_slice_new0(BinderNfcAdapterOp);

    binder_nfc_adapter_op_init(op, self, type);
    return op;
}

static
void
binder_nfc_adapter_op_free(
    BinderNfcAdapterOp* op)
{
    if (op) {
        op->type->free(op);
    }
}

static
void
binder_nfc_adapter_op_free_cb(
    gpointer op,
    gpointer user_data)
{
    binder_nfc_adapter_op_free(op);
}

static
void
binder_nfc_adapter_opq_clear(
   BinderNfcAdapter* self)
{
    g_queue_foreach(&self->opq, binder_nfc_adapter_op_free_cb, NULL);
    g_queue_clear(&self->opq);
}

static
void
binder_nfc_adapter_op_cleanup(
    BinderNfcAdapterOp* op)
{
    /* Clean up common part of BinderNfcAdapterOp */
    gbinder_client_cancel(op->adapter->api->client, op->tx);
}

static
void
binder_nfc_adapter_request_power_cycle(
    BinderNfcAdapter* self)
{
    if (!self->need_power_cycle) {
        self->need_power_cycle = TRUE;
        GDEBUG("Need power cycle");
    }
}

static
gboolean
binder_nfc_adapter_has_power_op(
    BinderNfcAdapter* self)
{
    if (self->op && self->op->type->flags & OP_FLAG_POWER) {
        return TRUE;
    } else {
        GList* l;

        for (l = self->opq.head; l; l = l->next) {
            BinderNfcAdapterOp* op = l->data;

            if (op->type->flags & OP_FLAG_POWER) {
                return TRUE;
            }
        }
        return FALSE;
    }
}

static
void
binder_nfc_adapter_update_power_busy(
    BinderNfcAdapter* self)
{
    const gboolean pending = binder_nfc_adapter_has_power_op(self);

    if (self->power_req_pending != pending) {
        self->power_req_pending = pending;
        nfc_adapter_power_busy_notify(NFC_ADAPTER(self), pending ? 1 : -1);
    }
}

static
void
binder_nfc_adapter_start_next_op(
    BinderNfcAdapter* self)
{
    if (!self->op) {
        while (!g_queue_is_empty(&self->opq)) {
            BinderNfcAdapterOp* op = g_queue_peek_head(&self->opq);
            OP_STATUS status = OP_STATUS_ERROR;

            if (op->type->can_start(op)) {
                op->tx = op->type->start(op);
                if (op->tx) {
                    GDEBUG("%s()", op->type->name);
                    g_queue_pop_head(&self->opq);
                    self->op = op;
                    break;
                } else {
                    GWARN("%s() failed", op->type->name);
                }
            } else if (op->type->can_postpone(op)) {
                /* Leave it in the queue */
                break;
            } else {
                GDEBUG("%s() skipped", op->type->name);
                status = OP_STATUS_SKIP;
            }
            g_queue_pop_head(&self->opq);
            op->type->done(op, status);
            op->type->free(op);
        }
    }
    binder_nfc_adapter_update_power_busy(self);
}

static
void
binder_nfc_adapter_op_done(
    BinderNfcAdapterOp* op,
    gboolean success)
{
    BinderNfcAdapter* self = op->adapter;

    GASSERT(self->op == op);
    self->op = NULL;
    op->type->done(op, success ? OP_STATUS_SUCCESS : OP_STATUS_ERROR);
    GDEBUG("%s done", op->type->name);
    binder_nfc_adapter_start_next_op(self);
    op->type->free(op);
}

static
void
binder_nfc_adapter_op_tx_complete(
    BinderNfcApi* api,
    gboolean success,
    void* user_data)
{
    BinderNfcAdapterOp* op = user_data;

    op->tx = 0;
    if (success) {
        GDEBUG("%s() ok", op->type->name);
        if (op->event_state != OP_EVENT_NONE ||
            !api->wait_events[op->type->wait_event]) {
            /* The event either has been received or isn't expected */
            binder_nfc_adapter_op_done(op, op->event_state != OP_EVENT_ERROR);
        }
    } else {
        if (op->type->flags & OP_FLAG_TX_ERROR_OK) {
            GDEBUG("%s() failed (that's ok)", op->type->name);
            binder_nfc_adapter_op_done(op, TRUE);
        } else {
            GERR("%s() failed", op->type->name);
            binder_nfc_adapter_op_done(op, FALSE);
        }
    }
}

/* Reusable callbacks */

static
void
binder_nfc_adapter_default_op_free(
    BinderNfcAdapterOp* op)
{
    /* Good enough for a plain BinderNfcAdapterOp */
    binder_nfc_adapter_op_cleanup(op);
    gutil_slice_free(op);
}

static
void
binder_nfc_adapter_default_op_done(
    BinderNfcAdapterOp* op,
    OP_STATUS status)
{
    if (status == OP_STATUS_ERROR) {
        binder_nfc_adapter_request_power_cycle(op->adapter);
    }
}

static
gboolean
binder_nfc_adapter_op_always(
    BinderNfcAdapterOp* op)
{
    return TRUE;
}

static
gboolean
binder_nfc_adapter_op_never(
    BinderNfcAdapterOp* op)
{
    return FALSE;
}

/*==========================================================================*
 *  PowerCycle operation
 *==========================================================================*/

static
gboolean
binder_nfc_adapter_power_cycle_op_can_start(
    BinderNfcAdapterOp* op)
{
    return binder_nfc_api_is_opened(op->adapter->api);
}

static
gulong
binder_nfc_adapter_power_cycle_op_start(
    BinderNfcAdapterOp* op)
{
    return binder_nfc_api_power_cycle(op->adapter->api,
        binder_nfc_adapter_op_tx_complete, NULL, op);
}

static
void
binder_nfc_adapter_power_cycle_op_done(
    BinderNfcAdapterOp* op,
    OP_STATUS status)
{
    BinderNfcAdapter* self = op->adapter;

    if (status == OP_STATUS_SUCCESS) {
        self->need_power_cycle = FALSE;
    } else if (status == OP_STATUS_ERROR) {
        GWARN("Power cycle failed");
    }
    binder_nfc_adapter_set_power(self, TRUE);
}

static
BinderNfcAdapterOp*
binder_nfc_adapter_power_cycle_op_new(
    BinderNfcAdapter* self)
{
    static const BinderNfcAdapterOpType power_cycle_op = {
        "powerCycle",
        OP_FLAG_POWER,
        BINDER_NFC_WAIT_EVENT_OPEN_CPLT,
        binder_nfc_adapter_power_cycle_op_can_start,
        binder_nfc_adapter_op_never, /* postpone */
        binder_nfc_adapter_power_cycle_op_start,
        binder_nfc_adapter_power_cycle_op_done,
        binder_nfc_adapter_default_op_free
    };

    return binder_nfc_adapter_op_new(self, &power_cycle_op);
};

/*==========================================================================*
 *  Close operation
 *==========================================================================*/

static
gboolean
binder_nfc_adapter_close_op_can_start(
    BinderNfcAdapterOp* op)
{
    if (!binder_nfc_api_is_closed(op->adapter->api)) {
        NciCore* nci = op->adapter->parent.nci;

        /*
         * Make sure that the NCI state machine stays in the IDLE state
         * while we are closing the adapter.
         */
        if (nci->current_state >= NCI_RFST_IDLE) {
            nci_core_set_state(nci, NCI_RFST_IDLE);
        }

        /* Don't close during NCI transition */
        if (nci->current_state <= NCI_RFST_IDLE &&
            nci->next_state == nci->current_state &&
            !nci->busy) {
            return TRUE;
        }
    }
    return FALSE;
}

static
gboolean
binder_nfc_adapter_close_op_can_postpone(
    BinderNfcAdapterOp* op)
{
    BinderNfcApi* api = op->adapter->api;
    if (!gbinder_remote_object_is_dead(api->remote) &&
        !binder_nfc_api_is_closed(api)) {
        GDEBUG("Waiting for NCI state machine to become idle");
        return TRUE;
    }
    return FALSE;
}

static
gulong
binder_nfc_adapter_close_op_start(
    BinderNfcAdapterOp* op)
{
    return binder_nfc_api_close(op->adapter->api,
        binder_nfc_adapter_op_tx_complete, NULL, op);
}

static
void
binder_nfc_adapter_close_op_done(
    BinderNfcAdapterOp* op,
    OP_STATUS status)
{
    BinderNfcAdapter* self = op->adapter;

    if (status == OP_STATUS_ERROR) {
        binder_nfc_adapter_request_power_cycle(self);
    }
    binder_nfc_adapter_set_power(self, FALSE);
}

static
BinderNfcAdapterOp*
binder_nfc_adapter_close_op_new(
    BinderNfcAdapter* self)
{
    static const BinderNfcAdapterOpType close_op = {
        "close",
        OP_FLAG_POWER,
        BINDER_NFC_WAIT_EVENT_CLOSE_CPLT,
        binder_nfc_adapter_close_op_can_start,
        binder_nfc_adapter_close_op_can_postpone,
        binder_nfc_adapter_close_op_start,
        binder_nfc_adapter_close_op_done,
        binder_nfc_adapter_default_op_free
    };

    return binder_nfc_adapter_op_new(self, &close_op);
}

/*==========================================================================*
 *  Open operation
 *==========================================================================*/

static
gboolean
binder_nfc_adapter_open_op_can_start(
    BinderNfcAdapterOp* op)
{
    return !binder_nfc_api_is_opened(op->adapter->api);
}

static
gulong
binder_nfc_adapter_open_op_start(
    BinderNfcAdapterOp* op)
{
    return binder_nfc_api_open(op->adapter->api,
        binder_nfc_adapter_op_tx_complete, NULL, op);
}

static
void
binder_nfc_adapter_open_op_done(
    BinderNfcAdapterOp* op,
    OP_STATUS status)
{
    BinderNfcAdapter* self = op->adapter;

    switch (status) {
    case OP_STATUS_SKIP:
        /* open is skipped it power is already on, confirm that */
        binder_nfc_adapter_set_power(self, TRUE);
        break;
    case OP_STATUS_SUCCESS:
        /* open is followed by power cycle, if requested */
        if (self->need_power && self->need_power_cycle) {
            /*
             * Push the power cycle op to the head of the queue
             * to make sure that it gets executed ASAP.
             */
            g_queue_push_head(&self->opq,
                binder_nfc_adapter_power_cycle_op_new(self));
        } else {
            binder_nfc_adapter_set_power(self, TRUE);
        }
        break;
    case OP_STATUS_ERROR:
        /* No need to close what wasn't opened */
        binder_nfc_adapter_request_power_cycle(self);
        binder_nfc_adapter_set_power(self, FALSE);
        break;
    }
}

static
BinderNfcAdapterOp*
binder_nfc_adapter_open_op_new(
    BinderNfcAdapter* self)
{
    static const BinderNfcAdapterOpType open_op = {
        "open",
        OP_FLAG_POWER,
        BINDER_NFC_WAIT_EVENT_OPEN_CPLT,
        binder_nfc_adapter_open_op_can_start,
        binder_nfc_adapter_op_never, /* postpone */
        binder_nfc_adapter_open_op_start,
        binder_nfc_adapter_open_op_done,
        binder_nfc_adapter_default_op_free
    };

    return binder_nfc_adapter_op_new(self, &open_op);
}

/*==========================================================================*
 *  CoreInitialized operation
 *==========================================================================*/

static
gulong
binder_nfc_adapter_core_initialized_op_start(
    BinderNfcAdapterOp* op)
{
    BinderNfcAdapterOpCoreInitialiazed* core_initialized =
        G_CAST(op, BinderNfcAdapterOpCoreInitialiazed, op);

    return binder_nfc_api_core_initialized(op->adapter->api,
        core_initialized->core_init_rsp,
        binder_nfc_adapter_op_tx_complete, NULL, op);
}

static
void
binder_nfc_adapter_core_initialized_op_free(
    BinderNfcAdapterOp* op)
{
    BinderNfcAdapterOpCoreInitialiazed* core_initialized =
        G_CAST(op, BinderNfcAdapterOpCoreInitialiazed, op);

    binder_nfc_adapter_op_cleanup(&core_initialized->op);
    nci_core_pause_unref(core_initialized->pause);
    g_bytes_unref(core_initialized->core_init_rsp);
    gutil_slice_free(core_initialized);
}

static
BinderNfcAdapterOp*
binder_nfc_adapter_core_initialized_op_new(
    BinderNfcAdapter* self,
    NciCorePause* pause,
    GBytes* core_init_rsp)
{
    static const BinderNfcAdapterOpType core_initialized_op = {
        "coreInitialized",
        OP_FLAG_TX_ERROR_OK,
        BINDER_NFC_WAIT_EVENT_POST_INIT_CPLT,
        binder_nfc_adapter_op_always, /* start */
        binder_nfc_adapter_op_never, /* postpone */
        binder_nfc_adapter_core_initialized_op_start,
        binder_nfc_adapter_default_op_done,
        binder_nfc_adapter_core_initialized_op_free,
    };

    BinderNfcAdapterOpCoreInitialiazed* core_initialized =
        g_slice_new0(BinderNfcAdapterOpCoreInitialiazed);

    binder_nfc_adapter_op_init(&core_initialized->op, self,
        &core_initialized_op);
    core_initialized->pause = nci_core_pause_ref(pause);
    core_initialized->core_init_rsp = g_bytes_ref(core_init_rsp);
    return &core_initialized->op;
}

/*==========================================================================*
 *  PreDiscover operation
 *==========================================================================*/

static
gulong
binder_nfc_adapter_prediscover_op_start(
    BinderNfcAdapterOp* op)
{
    return binder_nfc_api_prediscover(op->adapter->api,
        binder_nfc_adapter_op_tx_complete, NULL, op);
}

static
void
binder_nfc_adapter_prediscover_op_free(
    BinderNfcAdapterOp* op)
{
    BinderNfcAdapterOpPreDiscover* prediscover =
        G_CAST(op, BinderNfcAdapterOpPreDiscover, op);

    binder_nfc_adapter_op_cleanup(&prediscover->op);
    nci_core_pause_unref(prediscover->pause);
    gutil_slice_free(prediscover);
}

static
BinderNfcAdapterOp*
binder_nfc_adapter_prediscover_op_new(
    BinderNfcAdapter* self,
    NciCorePause* pause)
{
    static const BinderNfcAdapterOpType prediscover_op = {
        "preDiscover",
        OP_FLAG_TX_ERROR_OK,
        BINDER_NFC_WAIT_EVENT_PRE_DISCOVER_CPLT,
        binder_nfc_adapter_op_always, /* start */
        binder_nfc_adapter_op_never, /* postpone */
        binder_nfc_adapter_prediscover_op_start,
        binder_nfc_adapter_default_op_done,
        binder_nfc_adapter_prediscover_op_free
    };

    BinderNfcAdapterOpPreDiscover* prediscover =
        g_slice_new0(BinderNfcAdapterOpPreDiscover);

    binder_nfc_adapter_op_init(&prediscover->op, self, &prediscover_op);
    prediscover->pause = nci_core_pause_ref(pause);
    return &prediscover->op;
}

/*==========================================================================*
 *  Implementation
 *==========================================================================*/

static
void
binder_nfc_adapter_handle_event(
    BinderNfcApi* api,
    BINDER_NFC_EVENT event,
    gboolean success,
    gpointer user_data)
{
    BinderNfcAdapter* self = THIS(user_data);

    if (event == BINDER_NFC_EVENT_ERROR) {
        binder_nfc_adapter_request_power_cycle(self);
    } else if (self->op) {
        BinderNfcAdapterOp* op = self->op;

        if (event == api->wait_events[op->type->wait_event]) {
            op->event_state = success ? OP_EVENT_SUCCESS : OP_EVENT_ERROR;
            if (!op->tx) {
                /* Transaction has already completed */
                binder_nfc_adapter_op_done(op, success);
            }
        }
    }
}

static
void
binder_nfc_adapter_handle_data(
    BinderNfcApi* api,
    const void* data,
    gsize size,
    gpointer user_data)
{
    BinderNfcAdapter* self = THIS(user_data);
    NciHalClient* hal_client = self->hal_client;

    DUMP("%c data, %u byte(s)", DIR_IN, (guint) size);
    BINDER_DUMP(DIR_IN, data, size);
    if (hal_client) {
        hal_client->fn->read(hal_client, data, size);
    }
}

static
void
binder_nfc_adapter_set_power(
    BinderNfcAdapter* self,
    gboolean on)
{
    NciCore* nci = self->parent.nci;
    const gboolean was_on = self->power_on;
    /* Consider it a spontaneous change if a power request is still pending */
    const gboolean was_requested = self->power_switch_pending &&
        !binder_nfc_adapter_has_power_op(self);

    self->power_on = on;
    if (was_requested) {
        self->power_switch_pending = FALSE;
    }

    if (on && !was_on) {
        nci_core_restart(nci);
    }

    if (on != was_on || was_requested) {
        /*
         * If needed, NciAdapter (the base class) will push the NCI state
         * machine towards NCI_RFST_DISCOVERY.
         */
        GDEBUG("Power %s%s", on ? "on" : "off",
            was_requested ? "" : " (spontaneously)");
        nfc_adapter_power_notify(NFC_ADAPTER(self), on, was_requested);
    }
}

static
void
binder_nfc_adapter_death(
    GBinderRemoteObject* remote,
    void* self)
{
    g_signal_emit(THIS(self), binder_nfc_adapter_signals
        [SIGNAL_DEATH], 0);
}

static
void
binder_nfc_adapter_nci_state_changed(
    NciCore* nci,
    void* user_data)
{
    BinderNfcAdapter* self = THIS(user_data);

    if (nci->current_state == NCI_STATE_ERROR &&
        nci->next_state == NCI_STATE_ERROR &&
        !nci->busy) {
        /* NCI state machine is sitting in the ERROR state */
        binder_nfc_adapter_request_power_cycle(self);
        binder_nfc_adapter_opq_clear(self);
        if (self->op) {
            binder_nfc_adapter_op_free(self->op);
            self->op = NULL;
        }
        binder_nfc_adapter_opq_clear(self);
        g_queue_push_tail(&self->opq, binder_nfc_adapter_close_op_new(self));
    }
    /* Kick the op queue */
    binder_nfc_adapter_start_next_op(self);
}

static
void
binder_nfc_adapter_nci_initialized(
    NciCore* nci,
    NciCorePause* pause,
    GBytes* core_init_rsp, /* Includes the NCI packet header */
    void* user_data)
{
    BinderNfcAdapter* self = THIS(user_data);

    /*
     * Push it to the head of the queue, in front of close() if it's there */
    g_queue_push_head(&self->opq,
        binder_nfc_adapter_core_initialized_op_new(self, pause, core_init_rsp));
    binder_nfc_adapter_start_next_op(self);
}

static
void
binder_nfc_adapter_nci_prediscover(
    NciCore* nci,
    NciCorePause* pause,
    void* user_data)
{
    BinderNfcAdapter* self = THIS(user_data);

    /* Push it to the head of the queue, in front of close() if it's there */
    g_queue_push_head(&self->opq,
        binder_nfc_adapter_prediscover_op_new(self, pause));
    binder_nfc_adapter_start_next_op(self);
}

/*==========================================================================*
 * Internal API
 *==========================================================================*/

NfcAdapter*
binder_nfc_adapter_new(
    BinderNfcApi* api)
{
    BinderNfcAdapter* self = g_object_new(THIS_TYPE, NULL);

    g_object_ref(self->api = api);
    self->event_id = binder_nfc_api_add_event_handler(api,
        BINDER_NFC_EVENT_ANY, binder_nfc_adapter_handle_event, self);
    self->data_id = binder_nfc_api_add_data_handler(api,
        binder_nfc_adapter_handle_data, self);
    self->death_id = gbinder_remote_object_add_death_handler(api->remote,
        binder_nfc_adapter_death, self);
    return NFC_ADAPTER(self);
}

gulong
binder_nfc_adapter_add_death_handler(
    NfcAdapter* adapter,
    NfcAdapterFunc fn,
    void* data)
{
    return g_signal_connect(adapter, SIGNAL_DEATH_NAME, G_CALLBACK(fn), data);
}

/*==========================================================================*
 * Methods
 *==========================================================================*/

static
gboolean
binder_nfc_adapter_submit_power_request(
    NfcAdapter* adapter,
    gboolean on)
{
    BinderNfcAdapter* self = THIS(adapter);

    GDEBUG("Request to power %s", on ? "on" : "off");
    self->need_power = on;
    self->power_switch_pending = TRUE;
    g_queue_push_tail(&self->opq, on ?
         binder_nfc_adapter_open_op_new(self) :
         binder_nfc_adapter_close_op_new(self));
    binder_nfc_adapter_start_next_op(self);
    return TRUE;
}

static
void
binder_nfc_adapter_cancel_power_request(
    NfcAdapter* adapter)
{
    BinderNfcAdapter* self = THIS(adapter);
    GList* l = self->opq.head;

    /* Drop queued power requests */
    while (l) {
        GList* next = l->next;
        BinderNfcAdapterOp* op = l->data;

        if (op->type->flags & OP_FLAG_POWER) {
            binder_nfc_adapter_op_free(op);
            g_queue_delete_link(&self->opq, l);
        }
        l = next;
    }

    self->need_power = self->power_on;
    self->power_switch_pending = FALSE;
}

/*==========================================================================*
 * NFC HAL I/O
 *==========================================================================*/

typedef struct binder_nci_write_data {
    BinderNfcAdapter* self;
    NciHalClientFunc complete;
} BinderNciWriteData;

static
BinderNfcAdapter*
binder_nfc_adapter_from_nci_hal_io(
    NciHalIo* hal_io)
{
    return G_CAST(hal_io, BinderNfcAdapter, hal_io);
}

static
void
binder_nci_adapter_hal_io_write_data_free(
    gpointer data)
{
    g_slice_free1(sizeof(BinderNciWriteData), data);
}

static
void
binder_nfc_adapter_hal_io_write_complete(
    BinderNfcApi* api,
    gboolean success,
    void* user_data)
{
    BinderNciWriteData* write_data = user_data;
    BinderNfcAdapter* self = write_data->self;

    self->nci_write_id = 0;
    if (write_data->complete) {
        write_data->complete(self->hal_client, success);
    }
}

static
gboolean
binder_nfc_adapter_hal_io_start(
    NciHalIo* hal_io,
    NciHalClient* hal_client)
{
    BinderNfcAdapter* self = binder_nfc_adapter_from_nci_hal_io(hal_io);

    self->hal_client = hal_client;
    return TRUE;
}

static
void
binder_nfc_adapter_hal_io_stop(
    NciHalIo* hal_io)
{
    BinderNfcAdapter* self = binder_nfc_adapter_from_nci_hal_io(hal_io);

    if (self->nci_write_id) {
        gbinder_client_cancel(self->api->client, self->nci_write_id);
        self->nci_write_id = 0;
    }
    self->hal_client = NULL;
}

static
gboolean
binder_nfc_adapter_hal_io_write(
    NciHalIo* hal_io,
    const GUtilData* chunks,
    guint count,
    NciHalClientFunc complete)
{
    BinderNfcAdapter* self = binder_nfc_adapter_from_nci_hal_io(hal_io);
    guint len = 0;
    const guint8* data = NULL;
    guint8* tmp_buf = NULL;

#pragma message("Add gbinder API to concatenate multiple buffers into one?")

    if (count == 1) {
        data = chunks->bytes;
        len = chunks->size;
    } else {
        guint i;

        for (i = 0; i < count; i++) {
            len += chunks[i].size;
        }

        if (len > 0) {
            guint off = 0;

            data = tmp_buf = g_malloc(len);
            for (i = 0; i < count; i++) {
                memcpy(tmp_buf + off, chunks[i].bytes, chunks[i].size);
                off += chunks[i].size;
            }
        }
    }

    GASSERT(!self->nci_write_id);
    if (data) {
        BinderNciWriteData* write_data = g_slice_new(BinderNciWriteData);

        write_data->self = self;
        write_data->complete = complete;

        BINDER_DUMP(DIR_OUT, data, len);
        self->nci_write_id = binder_nfc_api_write(self->api, data, len,
            binder_nfc_adapter_hal_io_write_complete,
            binder_nci_adapter_hal_io_write_data_free, write_data);
    }

    g_free(tmp_buf);
    return (self->nci_write_id != 0);
}

static
void
binder_nfc_adapter_hal_io_cancel_write(
    NciHalIo* hal_io)
{
    BinderNfcAdapter* self = binder_nfc_adapter_from_nci_hal_io(hal_io);

    GASSERT(self->nci_write_id);
    gbinder_client_cancel(self->api->client, self->nci_write_id);
    self->nci_write_id = 0;
}

/*==========================================================================*
 * Internals
 *==========================================================================*/

static
void
binder_nfc_adapter_init(
    BinderNfcAdapter* self)
{
    static const NciHalIoFunctions hal_io_functions = {
        .start = binder_nfc_adapter_hal_io_start,
        .stop = binder_nfc_adapter_hal_io_stop,
        .write = binder_nfc_adapter_hal_io_write,
        .cancel_write = binder_nfc_adapter_hal_io_cancel_write
    };

    NciCore* nci;

    /* Do a power cycle at startup */
    self->need_power_cycle = TRUE;
    self->hal_io.fn = &hal_io_functions;
    g_queue_init(&self->opq);
    nci_adapter_init_base(&self->parent, &self->hal_io);

    /* nci_adapter_init_base() creates the NciCore */
    nci = self->parent.nci;
    GASSERT(nci);

    self->nci_core_event_id[CORE_EVENT_CURRENT_STATE] =
        nci_core_add_current_state_changed_handler(nci,
            binder_nfc_adapter_nci_state_changed, self);
    self->nci_core_event_id[CORE_EVENT_NEXT_STATE] =
        nci_core_add_next_state_changed_handler(nci,
            binder_nfc_adapter_nci_state_changed, self);
    self->nci_core_event_id[CORE_EVENT_BUSY] =
        nci_core_add_busy_changed_handler(nci,
            binder_nfc_adapter_nci_state_changed, self);
    self->nci_core_event_id[CORE_EVENT_INITIALIZED] =
        nci_core_add_initialized_handler(nci,
            binder_nfc_adapter_nci_initialized, self);
    self->nci_core_event_id[CORE_EVENT_PREDISCOVER] =
        nci_core_add_prediscover_handler(nci,
            binder_nfc_adapter_nci_prediscover, self);
}

static
void
binder_nfc_adapter_finalize(
    GObject* object)
{
    BinderNfcAdapter* self = THIS(object);
    BinderNfcApi* api = self->api;

    binder_nfc_adapter_op_free(self->op);
    binder_nfc_adapter_opq_clear(self);
    nci_core_remove_all_handlers(self->parent.nci, self->nci_core_event_id);
    nci_adapter_finalize_core(&self->parent);
    gbinder_remote_object_remove_handler(api->remote, self->death_id);
    gbinder_client_cancel(api->client, self->nci_write_id);
    g_signal_handler_disconnect(api, self->event_id);
    g_signal_handler_disconnect(api, self->data_id);
    g_object_unref(api);
    G_OBJECT_CLASS(PARENT_CLASS)->finalize(object);
}

static
void
binder_nfc_adapter_class_init(
    BinderNfcAdapterClass* klass)
{
    GObjectClass* object_class = G_OBJECT_CLASS(klass);
    NfcAdapterClass* nfc_adapter_class = NFC_ADAPTER_CLASS(klass);

    nfc_adapter_class->submit_power_request =
        binder_nfc_adapter_submit_power_request;
    nfc_adapter_class->cancel_power_request =
        binder_nfc_adapter_cancel_power_request;
    object_class->finalize = binder_nfc_adapter_finalize;
    binder_nfc_adapter_signals[SIGNAL_DEATH] =
        g_signal_new(SIGNAL_DEATH_NAME, G_OBJECT_CLASS_TYPE(klass),
            G_SIGNAL_RUN_FIRST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
