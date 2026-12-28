/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "test_gbinder.h"

#include <glib-object.h>

struct gbinder_remote_object {
    GObject parent;
    GBinderLocalObject* local;
    gboolean dead;
};

typedef GObjectClass GBinderRemoteObjectClass;
G_DEFINE_TYPE(GBinderRemoteObject, gbinder_remote_object, G_TYPE_OBJECT)

#define PARENT_CLASS gbinder_remote_object_parent_class
#define THIS_TYPE gbinder_remote_object_get_type()
#define THIS(obj) G_TYPE_CHECK_INSTANCE_CAST(obj,THIS_TYPE,GBinderRemoteObject)

enum gbinder_remote_object_signal {
    SIGNAL_DEATH,
    SIGNAL_COUNT
};

#define SIGNAL_DEATH_NAME "death"

static guint remote_object_signals[SIGNAL_COUNT] = { 0 };

static
void
gbinder_remote_object_init(
    GBinderRemoteObject* self)
{
}

static
void
gbinder_remote_object_finalize(
    GObject* object)
{
    GBinderRemoteObject* self = THIS(object);

    gbinder_local_object_unref(self->local);
    G_OBJECT_CLASS(PARENT_CLASS)->finalize(object);
}

static
void
gbinder_remote_object_class_init(
    GBinderRemoteObjectClass* klass)
{
    G_OBJECT_CLASS(klass)->finalize = gbinder_remote_object_finalize;
    remote_object_signals[SIGNAL_DEATH] =
        g_signal_new(SIGNAL_DEATH_NAME, G_OBJECT_CLASS_TYPE(klass),
            G_SIGNAL_RUN_FIRST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

/*==========================================================================*
 * Internal API
 *==========================================================================*/

GBinderRemoteObject*
test_gbinder_remote_object_new(
    GBinderLocalObject* local)
{
    GBinderRemoteObject* self = g_object_new(THIS_TYPE, NULL);

    g_assert(local);
    self->local = gbinder_local_object_ref(local);
    return self;
}

void
test_gbinder_remote_object_kill(
    GBinderRemoteObject* self)
{
    if (self && !self->dead) {
        self->dead = TRUE;
        g_signal_emit(self, remote_object_signals[SIGNAL_DEATH], 0);
    }
}

GBinderLocalObject*
test_gbinder_remote_object_to_local(
    GBinderRemoteObject* self)
{
    return self ? self->local : NULL;
}

/*==========================================================================*
 * libgbinder API
 *==========================================================================*/

GBinderRemoteObject*
gbinder_remote_object_ref(
    GBinderRemoteObject* self)
{
    if (self) {
        g_object_ref(THIS(self));
    }
    return self;
}

GBinderLocalReply*
gbinder_local_object_new_reply(
    GBinderLocalObject* self)
{
    if (self) {
        return test_gbinder_local_reply_new();
    }
    return NULL;
}

void
gbinder_remote_object_unref(
    GBinderRemoteObject* self)
{
    if (self) {
        g_object_unref(THIS(self));
    }
}

GBinderIpc*
gbinder_remote_object_ipc(
    GBinderRemoteObject* obj)
{
    /*
     * GBinderIpc isn't used by this gbinder API simulation, returning
     * an arbitrary non-null pointer.
     */
    return (GBinderIpc*) obj;
}

gboolean
gbinder_remote_object_is_dead(
    GBinderRemoteObject* self)
{
    return !self || self->dead;
}

gulong
gbinder_remote_object_add_death_handler(
    GBinderRemoteObject* self,
    GBinderRemoteObjectNotifyFunc fn,
    void* data)
{
    return (self && fn) ? g_signal_connect(self, SIGNAL_DEATH_NAME,
        G_CALLBACK(fn), data) : 0;
}

void
gbinder_remote_object_remove_handler(
    GBinderRemoteObject* self,
    gulong id)
{
    if (self && id) {
        g_signal_handler_disconnect(self, id);
    }
}

/*
 * Remote Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
