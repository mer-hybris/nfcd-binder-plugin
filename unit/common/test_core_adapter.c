/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#define NFCD_EXPORT
#define GLOG_MODULE_NAME test_adapter

#include "test_core_adapter.h"

#include <nfc_adapter_impl.h>

#include <gutil_log.h>
#include <gutil_misc.h>

GLOG_MODULE_DEFINE("test-adapter");

struct nfc_adapter_priv {
    guint32 pending_signals;
    NFC_MODE mode_submitted;
    gboolean mode_pending;
    gboolean power_submitted;
    gboolean power_pending;
    int ext_power_busy;
};

#define THIS(obj) NFC_ADAPTER(obj)
#define THIS_TYPE NFC_TYPE_ADAPTER
#define PARENT_CLASS nfc_adapter_parent_class
#define GET_THIS_CLASS(obj) G_TYPE_INSTANCE_GET_CLASS(obj, THIS_TYPE, \
        NfcAdapterClass)

G_DEFINE_ABSTRACT_TYPE(NfcAdapter, nfc_adapter, G_TYPE_OBJECT)

typedef enum nfc_adapter_signal {
    SIGNAL_ENABLED,
    SIGNAL_POWERED,
    SIGNAL_POWER_BUSY,
    SIGNAL_POWER_REQUESTED,
    SIGNAL_MODE,
    SIGNAL_MODE_REQUESTED,
    SIGNAL_COUNT
} NFC_ADAPTER_SIGNAL;

#define SIGNAL_BIT(name) (1 << SIGNAL_##name)

#define SIGNAL_ENABLED_NAME             "nfc-adapter-enabled"
#define SIGNAL_POWERED_NAME             "nfc-adapter-powered"
#define SIGNAL_POWER_BUSY_NAME          "nfc-adapter-power-busy"
#define SIGNAL_POWER_REQUESTED_NAME     "nfc-adapter-power-requested"
#define SIGNAL_MODE_NAME                "nfc-adapter-mode"
#define SIGNAL_MODE_REQUESTED_NAME      "nfc-adapter-mode-requested"

static guint nfc_adapter_signals[SIGNAL_COUNT] = { 0 };

#define NEW_SIGNAL(name,type) nfc_adapter_signals[SIGNAL_##name] = \
    g_signal_new(SIGNAL_##name##_NAME, type, G_SIGNAL_RUN_FIRST, \
    0, NULL, NULL, NULL, G_TYPE_NONE, 0)

static
void
nfc_adapter_queue_signal(
    NfcAdapter* self,
    NFC_ADAPTER_SIGNAL sig)
{
    NfcAdapterPriv* priv = self->priv;

    priv->pending_signals |= (1 << sig);
}

static
void
nfc_adapter_emit_pending_signals(
    NfcAdapter* self)
{
    NfcAdapterPriv* priv = self->priv;

    if (priv->pending_signals) {
        int sig;

        /* Allow derived class to react to the power switch */
        if (priv->pending_signals &
            ((1 << SIGNAL_POWERED) |
             (1 << SIGNAL_POWER_BUSY) |
             (1 << SIGNAL_POWER_REQUESTED))) {
            GET_THIS_CLASS(self)->handle_power(self);
        }

        /* Handlers could drops their references to us */
        g_object_ref(self);
        for (sig = 0; priv->pending_signals && sig < SIGNAL_COUNT; sig++) {
            const guint32 signal_bit = (1 << sig);

            if (priv->pending_signals & signal_bit) {
                priv->pending_signals &= ~signal_bit;
                g_signal_emit(self, nfc_adapter_signals[sig], 0);
            }
        }
        /* And release the temporary reference */
        g_object_unref(self);
    }
}

/*==========================================================================*
 * This must mirror the behavior of the nfcd core
 *==========================================================================*/

static
void
nfc_adapter_update_power(
    NfcAdapter* self)
{
    NfcAdapterClass* c = GET_THIS_CLASS(self);
    NfcAdapterPriv* priv = self->priv;
    const gboolean on = (self->power_requested && self->enabled);
    const gboolean was_busy = nfc_adapter_power_busy(self);

    /* Cancel mode change if we are about to power the whole thing off */
    if (!on && priv->mode_pending) {
        priv->mode_pending = FALSE;
        c->cancel_mode_request(self);
    }

    if (priv->power_pending) {
        if (priv->power_submitted != on) {
            /* Request has been submitted but it hasn't completed yet.
             * Cancel it and start a fresh new one. */
            c->cancel_power_request(self);
            priv->power_submitted = on;
            priv->power_pending = TRUE;
            if (!c->submit_power_request(self, on)) {
                priv->power_pending = FALSE;
            }
        }
    } else if (self->powered != on) {
        /* No request pending, submit one */
        priv->power_submitted = on;
        priv->power_pending = TRUE;
        if (!c->submit_power_request(self, on)) {
            priv->power_pending = FALSE;
        }
    }
    if (nfc_adapter_power_busy(self) != was_busy) {
        nfc_adapter_queue_signal(self, SIGNAL_POWER_BUSY);
    }
}

static
void
nfc_adapter_update_mode(
    NfcAdapter* self)
{
    NfcAdapterPriv* priv = self->priv;
    NfcAdapterClass* c = GET_THIS_CLASS(self);

    if (!self->powered) {
        /* Assume no polling when power is off */
        if (priv->mode_pending) {
            priv->mode_pending = FALSE;
            c->cancel_mode_request(self);
        }
        if (self->mode != NFC_MODE_NONE) {
            self->mode = NFC_MODE_NONE;
            nfc_adapter_queue_signal(self, SIGNAL_MODE);
        }
    } else if (priv->mode_pending) {
        if (priv->mode_submitted != self->mode_requested) {
            /* Request has been submitted but it hasn't completed yet.
             * Cancel it and start a fresh new one. */
            c->cancel_mode_request(self);
            priv->mode_submitted = self->mode_requested;
            if (!c->submit_mode_request(self, self->mode_requested)) {
                priv->mode_pending = FALSE;
            }
        }
    } else if (self->mode != self->mode_requested) {
        /* No request pending, submit one */
        priv->mode_submitted = self->mode_requested;
        priv->mode_pending = TRUE;
        if (!c->submit_mode_request(self, self->mode_requested)) {
            priv->mode_pending = FALSE;
        }
    }
}

/*==========================================================================*
 * nfcd core API
 *==========================================================================*/

NfcAdapter*
nfc_adapter_ref(
    NfcAdapter* self)
{
    return gutil_object_ref(self);
}

void
nfc_adapter_unref(
    NfcAdapter* self)
{
    gutil_object_unref(self);
}

gboolean
nfc_adapter_power_busy(
    NfcAdapter* self)
{
    if (self) {
        NfcAdapterPriv* priv = self->priv;

        return priv->power_pending || priv->ext_power_busy > 0;
    }
    return FALSE;
}

void
nfc_adapter_power_busy_notify(
    NfcAdapter* self,
    int change)
{
    if (self) {
        NfcAdapterPriv* priv = self->priv;
        const gboolean was_busy = nfc_adapter_power_busy(self);

        priv->ext_power_busy += change;
        GDEBUG("External power busy count %d", priv->ext_power_busy);
        if (nfc_adapter_power_busy(self) != was_busy) {
            nfc_adapter_queue_signal(self, SIGNAL_POWER_BUSY);
            nfc_adapter_emit_pending_signals(self);
        }
    }
}

void
nfc_adapter_request_power(
    NfcAdapter* self,
    gboolean on)
{
    if (self) {
        if (self->power_requested != on) {
            self->power_requested = on;
            nfc_adapter_queue_signal(self, SIGNAL_POWER_REQUESTED);
        }

        /*
         * Even if the "power requested" state didn't change, still
         * consider submitting power request in case if the previous
         * one has failed.
         */
        nfc_adapter_update_power(self);
        nfc_adapter_emit_pending_signals(self);
    }
}

void
nfc_adapter_power_notify(
    NfcAdapter* self,
    gboolean on,
    gboolean was_requested)
{
    if (self) {
        NfcAdapterPriv* priv = self->priv;

        GDEBUG("power_notify(%s,%s)", on ? "on" : "off",
            was_requested ? "true" : "false");

        if (was_requested && priv->power_pending) {
            const gboolean was_busy = nfc_adapter_power_busy(self);

            /* Request has completed */
            priv->power_pending = FALSE;
            if (nfc_adapter_power_busy(self) != was_busy) {
                nfc_adapter_queue_signal(self, SIGNAL_POWER_BUSY);
            }
        }
        if (self->powered != on) {
            self->powered = on;
            nfc_adapter_queue_signal(self, SIGNAL_POWERED);
        }
        nfc_adapter_update_mode(self);
        nfc_adapter_emit_pending_signals(self);
    }
}

gulong
nfc_adapter_add_power_busy_handler(
    NfcAdapter* self,
    NfcAdapterFunc func,
    void* user_data)
{
    return (self && func) ? g_signal_connect(self, SIGNAL_POWER_BUSY_NAME,
        G_CALLBACK(func), user_data) : 0;
}

gulong
nfc_adapter_add_powered_changed_handler(
    NfcAdapter* self,
    NfcAdapterFunc func,
    void* user_data)
{
    return (self && func) ? g_signal_connect(self, SIGNAL_POWERED_NAME,
        G_CALLBACK(func), user_data) : 0;
}

void
nfc_adapter_remove_handler(
    NfcAdapter* self,
    gulong id)
{
    if (self && id) {
        g_signal_handler_disconnect(self, id);
    }
}

void
nfc_adapter_remove_handlers(
    NfcAdapter* self,
    gulong* ids,
    guint count)
{
    gutil_disconnect_handlers(self, ids, count);
}

/*==========================================================================*
 * Internal API
 *==========================================================================*/

void
nfc_adapter_set_enabled(
    NfcAdapter* self,
    gboolean enabled)
{
    if (self && self->enabled != enabled) {
        self->enabled = enabled;
        nfc_adapter_queue_signal(self, SIGNAL_ENABLED);
        nfc_adapter_update_power(self);
        nfc_adapter_emit_pending_signals(self);
    }
}

/*==========================================================================*
 * GObject
 *==========================================================================*/

static
void
nfc_adapter_default_noop(
    NfcAdapter* self)
{
}

static
gboolean
nfc_adapter_default_submit_power_request(
    NfcAdapter* self,
    gboolean on)
{
    return FALSE;
}

static
gboolean
nfc_adapter_default_submit_mode_request(
    NfcAdapter* self,
    NFC_MODE mode)
{
    return FALSE;
}

static
NFC_TECHNOLOGY
nfc_adapter_default_get_supported_techs(
    NfcAdapter* self)
{
    return NFC_TECHNOLOGY_A | NFC_TECHNOLOGY_B;
}

static
void
nfc_adapter_default_set_allowed_techs(
    NfcAdapter* self,
    NFC_TECHNOLOGY techs)
{
}

static
const NFC_ADAPTER_PARAM*
nfc_adapter_default_list_params(
    NfcAdapter* self)
{
    static const NFC_ADAPTER_PARAM no_params[] = { NFC_ADAPTER_PARAM_NONE };

    return no_params;
}

static
NfcAdapterParamValue*
nfc_adapter_default_get_param(
    NfcAdapter* self,
    NFC_ADAPTER_PARAM id)
{
    return NULL;
}

static
void
nfc_adapter_default_set_params(
    NfcAdapter* self,
    const NfcAdapterParam* const* params,
    gboolean reset)
{
}

static
void
nfc_adapter_finalize(
    GObject* object)
{
    NfcAdapter* self = THIS(object);

    g_free(self->tags);
    G_OBJECT_CLASS(PARENT_CLASS)->finalize(object);
}

static
void
nfc_adapter_init(
    NfcAdapter* self)
{
    self->priv = G_TYPE_INSTANCE_GET_PRIVATE(self, THIS_TYPE, NfcAdapterPriv);
    self->tags = g_new0(NfcTag*, 1);
}

static
void
nfc_adapter_class_init(
    NfcAdapterClass* klass)
{
    GType type = G_OBJECT_CLASS_TYPE(klass);

    g_type_class_add_private(klass, sizeof(NfcAdapterPriv));
    klass->submit_power_request = nfc_adapter_default_submit_power_request;
    klass->cancel_power_request = nfc_adapter_default_noop;
    klass->submit_mode_request = nfc_adapter_default_submit_mode_request;
    klass->cancel_mode_request = nfc_adapter_default_noop;
    klass->get_supported_techs = nfc_adapter_default_get_supported_techs;
    klass->set_allowed_techs = nfc_adapter_default_set_allowed_techs;
    klass->list_params = nfc_adapter_default_list_params;
    klass->get_param = nfc_adapter_default_get_param;
    klass->set_params = nfc_adapter_default_set_params;
    klass->handle_power = nfc_adapter_default_noop;
    G_OBJECT_CLASS(klass)->finalize = nfc_adapter_finalize;

    NEW_SIGNAL(ENABLED, type);
    NEW_SIGNAL(POWERED, type);
    NEW_SIGNAL(POWER_BUSY, type);
    NEW_SIGNAL(POWER_REQUESTED, type);
    NEW_SIGNAL(MODE, type);
    NEW_SIGNAL(MODE_REQUESTED, type);
}

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
