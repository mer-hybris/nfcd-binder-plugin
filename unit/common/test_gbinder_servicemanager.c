/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#define GLOG_MODULE_NAME GBINDER_LOG_MODULE

#include "test_gbinder.h"

#include <glib-object.h>

#include <gutil_idlepool.h>
#include <gutil_log.h>
#include <gutil_misc.h>
#include <gutil_strv.h>

struct gbinder_servicemanager {
    GObject parent;
    GHashTable* services;
    GUtilIdlePool* pool;
    char* dev;
};

typedef GObjectClass GBinderServiceManagerClass;
G_DEFINE_TYPE(GBinderServiceManager, test_gbinder_servicemanager, \
        G_TYPE_OBJECT)

#define PARENT_CLASS test_gbinder_servicemanager_parent_class
#define THIS_TYPE test_gbinder_servicemanager_get_type()
#define THIS(obj) G_TYPE_CHECK_INSTANCE_CAST(obj, \
        THIS_TYPE, GBinderServiceManager)

enum gbinder_servicemanager_signal {
    SIGNAL_REGISTRATION,
    SIGNAL_COUNT
};

#define SIGNAL_REGISTRATION_NAME "servicemanager-registration"

static guint test_gbinder_servicemanager_signals[SIGNAL_COUNT] = { 0 };

static GHashTable* test_servermanagers = NULL;

static
void
test_gbinder_servicemanager_init(
    GBinderServiceManager* self)
{
    self->pool = gutil_idle_pool_new();
    self->services = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
        (GDestroyNotify) gbinder_remote_object_unref);
}

static
void
test_gbinder_servicemanager_finalize(
    GObject* object)
{
    GBinderServiceManager* self = THIS(object);

    /* Update the global table */
    g_assert(test_servermanagers);
    g_assert(g_hash_table_contains(test_servermanagers, self->dev));
    g_hash_table_remove(test_servermanagers, self->dev);
    if (g_hash_table_size(test_servermanagers) == 0) {
        g_hash_table_unref(test_servermanagers);
        test_servermanagers = NULL;
    }

    gutil_idle_pool_destroy(self->pool);
    g_hash_table_destroy(self->services);
    g_free(self->dev);
    G_OBJECT_CLASS(PARENT_CLASS)->finalize(object);
}

static
void
test_gbinder_servicemanager_class_init(
    GBinderServiceManagerClass* klass)
{
    G_OBJECT_CLASS(klass)->finalize = test_gbinder_servicemanager_finalize;
    test_gbinder_servicemanager_signals[SIGNAL_REGISTRATION] =
        g_signal_new(SIGNAL_REGISTRATION_NAME, G_OBJECT_CLASS_TYPE(klass),
            G_SIGNAL_RUN_FIRST | G_SIGNAL_DETAILED, 0, NULL, NULL, NULL,
            G_TYPE_NONE, 1, G_TYPE_STRING);
}

/*==========================================================================*
 * getService()
 *==========================================================================*/

typedef struct test_gbinder_servicemanager_get_service_call {
    GBinderServiceManager* self;
    char* name;
    GBinderServiceManagerGetServiceFunc func;
    void* user_data;
} TestBinderServiceManagerGetServiceCall;

static
gboolean
test_gbinder_servicemanager_get_service_call_complete(
    gpointer user_data)
{
    TestBinderServiceManagerGetServiceCall* call = user_data;
    GBinderServiceManager* self = call->self;

    call->func(self, g_hash_table_lookup(self->services, call->name),
        GBINDER_STATUS_OK, call->user_data);
    return G_SOURCE_REMOVE;
}

static
void
test_gbinder_servicemanager_get_service_call_destroy(
    gpointer user_data)
{
    TestBinderServiceManagerGetServiceCall* call = user_data;

    gbinder_servicemanager_unref(call->self);
    g_free(call->name);
    g_free(call);
}

/*==========================================================================*
 * listServices()
 *==========================================================================*/

typedef struct test_gbinder_servicemanager_list_services_call {
    GBinderServiceManager* self;
    GBinderServiceManagerListFunc func;
    void* user_data;
} TestBinderServiceManagerListServicesCall;

static
gboolean
test_gbinder_servicemanager_list_services_call_complete(
    gpointer user_data)
{
    TestBinderServiceManagerListServicesCall* call = user_data;
    GBinderServiceManager* self = call->self;
    GHashTableIter it;
    char** list = NULL;
    gpointer key;

    g_hash_table_iter_init(&it, self->services);
    while (g_hash_table_iter_next(&it, &key, NULL)) {
        list = gutil_strv_add(list, key);
    }

    if (!list) {
        list = g_new0(char*, 1);
    }

    if (!call->func(self, list, call->user_data)) {
        g_strfreev(list);
    }
    return G_SOURCE_REMOVE;
}

static
void
test_gbinder_servicemanager_list_services_call_destroy(
    gpointer user_data)
{
    TestBinderServiceManagerListServicesCall* call = user_data;

    gbinder_servicemanager_unref(call->self);
    g_free(call);
}

/*==========================================================================*
 * Internal API
 *==========================================================================*/

GBinderRemoteObject*
test_gbinder_servicemanager_new_service(
    GBinderServiceManager* self,
    const char* name,
    GBinderLocalObject* local)
{
    GBinderRemoteObject* remote = test_gbinder_remote_object_new(local);

    GDEBUG("Registered service '%s'", name);
    g_hash_table_replace(self->services, g_strdup(name), remote);
    g_signal_emit(self, test_gbinder_servicemanager_signals
        [SIGNAL_REGISTRATION], g_quark_from_string(name), name);
    return gbinder_remote_object_ref(remote);
}

/*==========================================================================*
 * libgbinder API
 *==========================================================================*/

GBinderServiceManager*
gbinder_servicemanager_new(
    const char* dev)
{
    GBinderServiceManager* self = NULL;

    g_assert(dev && dev[0]);
    if (test_servermanagers) {
        self = g_hash_table_lookup(test_servermanagers, dev);
    }

    if (self) {
        gbinder_servicemanager_ref(self);
    } else {
        self = g_object_new(THIS_TYPE, NULL);
        self->dev = g_strdup(dev);

        /* Update the global table */
        if (!test_servermanagers) {
            test_servermanagers = g_hash_table_new_full(g_str_hash, g_str_equal,
                g_free, NULL);
        }
        g_hash_table_replace(test_servermanagers, g_strdup(dev), self);
    }
    return self;
}

GBinderServiceManager*
gbinder_servicemanager_ref(
    GBinderServiceManager* self)
{
    return gutil_object_ref(self);
}

void
gbinder_servicemanager_unref(
    GBinderServiceManager* self)
{
    gutil_object_unref(self);
}

gulong
gbinder_servicemanager_get_service(
    GBinderServiceManager* self,
    const char* name,
    GBinderServiceManagerGetServiceFunc func,
    void* user_data)
{
    if (self) {
        TestBinderServiceManagerGetServiceCall* call =
            g_new0(TestBinderServiceManagerGetServiceCall, 1);

        call->self = gbinder_servicemanager_ref(self);
        call->name = g_strdup(name);
        call->func = func;
        call->user_data = user_data;
        return g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,
            test_gbinder_servicemanager_get_service_call_complete, call,
            test_gbinder_servicemanager_get_service_call_destroy);
    }
    return 0;
}

gulong
gbinder_servicemanager_list(
    GBinderServiceManager* self,
    GBinderServiceManagerListFunc func,
    void* user_data)
{
    if (self) {
        TestBinderServiceManagerListServicesCall* call =
            g_new0(TestBinderServiceManagerListServicesCall, 1);

        call->self = gbinder_servicemanager_ref(self);
        call->func = func;
        call->user_data = user_data;
        return g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,
            test_gbinder_servicemanager_list_services_call_complete, call,
            test_gbinder_servicemanager_list_services_call_destroy);
    }
    return 0;
}

void
gbinder_servicemanager_cancel(
    GBinderServiceManager* self,
    gulong id)
{
    gutil_source_remove((guint) id);
}

GBinderRemoteObject* /* autoreleased */
gbinder_servicemanager_get_service_sync(
    GBinderServiceManager* self,
    const char* name,
    int* status)
{
    if (self && name) {
        GBinderRemoteObject* obj = g_hash_table_lookup(self->services, name);

        if (obj) {
            gutil_idle_pool_add(self->pool, gbinder_remote_object_ref(obj),
                (GDestroyNotify) gbinder_remote_object_unref);
            return obj;
        } else {
            GDEBUG("Name %s not found", name);
        }
    }
    return NULL;
}

GBinderLocalObject*
gbinder_servicemanager_new_local_object2(
    GBinderServiceManager* self,
    const char* const* ifaces,
    GBinderLocalTransactFunc fn,
    void* user_data)
{
    return self ? test_gbinder_local_object_new(fn, user_data) : NULL;
}

gulong
gbinder_servicemanager_add_registration_handler(
    GBinderServiceManager* self,
    const char* name,
    GBinderServiceManagerRegistrationFunc func,
    void* data)
{
    if (self && func) {
        return g_signal_connect_closure_by_id(self,
            test_gbinder_servicemanager_signals[SIGNAL_REGISTRATION],
                g_quark_from_string(name),
                g_cclosure_new(G_CALLBACK(func), data, NULL),
                FALSE);
    }
    return 0;
}

void
gbinder_servicemanager_remove_handler(
    GBinderServiceManager* self,
    gulong id)
{
    if (self && id) {
        g_signal_handler_disconnect(self, id);
    }
}

void
gbinder_servicemanager_remove_handlers(
    GBinderServiceManager* self,
    gulong* ids,
    guint count)
{
    gutil_disconnect_handlers(self, ids, count);
}

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
