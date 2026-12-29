/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "test_common.h"
#include "test_gbinder.h"
#include "test_nfc_hal.h"

#include <gutil_log.h>

#include "src/binder_nfc_watcher.h"
#include "src/binder_nfc_api_aidl.h"

static TestOpt test_opt;

static const BinderNfcBackend test_backend = {
    "aidl",
    GBINDER_DEFAULT_BINDER,
    BINDER_NFC_AIDL_IFACE "/default",
    binder_nfc_api_aidl_new
};

/*==========================================================================*
 * exist
 *==========================================================================*/

static
void
test_exist_done(
    BinderNfcWatcher* watcher,
    GBinderRemoteObject* remote,
    const char* fqname,
    gpointer loop)
{
    GDEBUG("%s appeared", fqname);
    test_quit_later(loop);
}

static
void
test_exist(
    void)
{
    GMainLoop* loop = g_main_loop_new(NULL, FALSE);
    GBinderServiceManager* sm = gbinder_servicemanager_new(test_backend.dev);
    TestNfcHal* hal = test_nfc_hal_aidl_new();
    BinderNfcWatcher* watcher = binder_nfc_watcher_new(&test_backend);
    gulong id = binder_nfc_watcher_add_handler(watcher, test_exist_done, loop);

    test_run(&test_opt, loop);

    g_signal_handler_disconnect(watcher, id);
    g_object_unref(watcher);
    g_object_unref(hal);
    gbinder_servicemanager_unref(sm);
    g_main_loop_unref(loop);
}

/*==========================================================================*
 * appear
 *==========================================================================*/

typedef struct test_appear_data {
    GBinderRemoteObject* remote;
    GMainLoop* loop;
} TestAppearData;

static
void
test_appear_free(
    gpointer data)
{
    TestAppearData* test = data;

    gbinder_remote_object_unref(test->remote);
    g_main_loop_unref(test->loop);
    g_free(test);
}

static
gboolean
test_appear_done(
    gpointer data)
{
    TestAppearData* test = data;

    GDEBUG("Killing remote object");
    test_gbinder_remote_object_kill(test->remote);
    test_quit_later(test->loop);
    return G_SOURCE_REMOVE;
}

static
void
test_appear_watch_cb(
    BinderNfcWatcher* watcher,
    GBinderRemoteObject* remote,
    const char* fqname,
    gpointer loop)
{
    TestAppearData* test = g_new0(TestAppearData, 1);

    GDEBUG("%s appeared", fqname);
    test->remote = gbinder_remote_object_ref(remote);
    test->loop = g_main_loop_ref(loop);
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, test_appear_done, test,
        test_appear_free);
}

static
gboolean
test_appear_cb(
    gpointer user_data)
{
    TestNfcHal** hal = user_data;

    GDEBUG("Registering AIDL HAL");
    *hal = test_nfc_hal_aidl_new();
    return G_SOURCE_REMOVE;
}

static
void
test_appear(
    void)
{
    GMainLoop* loop = g_main_loop_new(NULL, FALSE);
    GBinderServiceManager* sm = gbinder_servicemanager_new(test_backend.dev);
    BinderNfcWatcher* watcher = binder_nfc_watcher_new(&test_backend);
    gulong id = binder_nfc_watcher_add_handler(watcher,
        test_appear_watch_cb, loop);
    TestNfcHal* hal = NULL;

    g_idle_add(test_appear_cb, &hal);
    test_run(&test_opt, loop);
    g_assert_nonnull(hal);

    g_signal_handler_disconnect(watcher, id);
    g_object_unref(watcher);
    g_object_unref(hal);
    gbinder_servicemanager_unref(sm);
    g_main_loop_unref(loop);
}

/*==========================================================================*
 * Common
 *==========================================================================*/

#define TEST_PREFIX "/nfc_watcher/"
#define TEST_(t) TEST_PREFIX t

int main(int argc, char* argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func(TEST_("exist"), test_exist);
    g_test_add_func(TEST_("appear"), test_appear);
    test_init(&test_opt, argc, argv);
    return g_test_run();
}

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
