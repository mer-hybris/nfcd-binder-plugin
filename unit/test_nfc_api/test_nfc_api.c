/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "test_common.h"
#include "test_gbinder.h"
#include "test_nfc_hal.h"

#include <gutil_log.h>
#include <gutil_misc.h>

#include "src/binder_nfc_api_impl.h"
#include "src/binder_nfc_api_aidl.h"
#include "src/binder_nfc_api_hidl.h"

static TestOpt test_opt;

typedef struct test_api {
    TestNfcHal* (*new_hal)(void);
    BinderNfcApi* (*new_client)(GBinderRemoteObject* remote);
} TestApi;

static const guint8 CORE_INIT_RSP[] = {
    0x40, 0x01, 0x19, 0x00, 0x03, 0x0e, 0x02, 0x00,
    0x08, 0x00, 0x01, 0x02, 0x03, 0x80, 0x82, 0x83,
    0x84, 0x02, 0x5c, 0x03, 0xff, 0x02, 0x00, 0x04,
    0x41, 0x11, 0x01, 0x18
};

static const TestApi test_api_aidl = {
    test_nfc_hal_aidl_new,
    binder_nfc_api_aidl_new
};

static const TestApi test_api_hidl = {
    test_nfc_hal_hidl_new,
    binder_nfc_api_hidl_new
};

static
void
test_inc_cb(
    gpointer counter)
{
    (*((int*)counter))++;
}

static
void
test_event_cb_not_reached(
    BinderNfcApi* api,
    BINDER_NFC_EVENT event,
    gboolean ok,
    gpointer user_data)
{
    g_assert_not_reached();
}

static
void
test_event_cb_ok_count(
    BinderNfcApi* api,
    BINDER_NFC_EVENT event,
    gboolean ok,
    gpointer counter)
{
    int* count = counter;
    const char* name = NULL;

    g_assert_true(ok);
    (*count)++;
    switch (event) {
    case BINDER_NFC_EVENT_ANY: break;
    #define EVENT_(x) case BINDER_NFC_EVENT_##x: name = #x; break;
    EVENT_(OPEN_CPLT);
    EVENT_(CLOSE_CPLT);
    EVENT_(POST_INIT_CPLT);
    EVENT_(PRE_DISCOVER_CPLT);
    EVENT_(ERROR);
    #undef EVENT_
    }
    GDEBUG("%s ok #%d", name, *count);
}

static
void
test_data_cb_not_reached(
    BinderNfcApi* api,
    const void* data,
    gsize size,
    gpointer user_data)
{
    g_assert_not_reached();
}

static
void
test_call_error_expected(
    BinderNfcApi* api,
    gboolean ok,
    gpointer unused)
{
    g_assert_false(ok);
}

static
void
test_call_not_completed(
    BinderNfcApi* api,
    gboolean ok,
    gpointer unused)
{
    g_assert_not_reached();
}

/*==========================================================================*
 * null
 *==========================================================================*/

static
void
test_null(
    void)
{
    int destroyed = 0;

    /* Make sure that the optional destroy callback is invoked on failure */
    g_assert(!binder_nfc_api_open(NULL, NULL, NULL, NULL));
    g_assert(!binder_nfc_api_open(NULL, NULL, test_inc_cb, &destroyed));
    g_assert_cmpint(destroyed, == ,1);
    destroyed = 0;

    g_assert(!binder_nfc_api_close(NULL, NULL, NULL, NULL));
    g_assert(!binder_nfc_api_close(NULL, NULL, test_inc_cb, &destroyed));
    g_assert_cmpint(destroyed, == ,1);
    destroyed = 0;

    g_assert(!binder_nfc_api_power_cycle(NULL, NULL, NULL, NULL));
    g_assert(!binder_nfc_api_power_cycle(NULL, NULL, test_inc_cb, &destroyed));
    g_assert_cmpint(destroyed, == ,1);
    destroyed = 0;

    g_assert(!binder_nfc_api_core_initialized(NULL, NULL, NULL, NULL, NULL));
    g_assert(!binder_nfc_api_core_initialized(NULL, NULL, NULL, test_inc_cb,
        &destroyed));
    g_assert_cmpint(destroyed, == ,1);
    destroyed = 0;

    g_assert(!binder_nfc_api_prediscover(NULL, NULL, NULL, NULL));
    g_assert(!binder_nfc_api_prediscover(NULL, NULL, test_inc_cb, &destroyed));
    g_assert_cmpint(destroyed, == ,1);
    destroyed = 0;

    g_assert(!binder_nfc_api_write(NULL, NULL, 0, NULL, NULL, NULL));
    g_assert(!binder_nfc_api_write(NULL, NULL, 0, NULL, test_inc_cb,
        &destroyed));
    g_assert_cmpint(destroyed, == ,1);
    destroyed = 0;

    g_assert(!binder_nfc_api_add_event_handler(NULL, 0, NULL, NULL));
    g_assert(!binder_nfc_api_add_data_handler(NULL, NULL, NULL));

    g_assert(!binder_nfc_api_is_opened(NULL));
    g_assert(!binder_nfc_api_is_closed(NULL));
}

/*==========================================================================*
 * base
 *==========================================================================*/

static
void
test_base(
    void)
{
    /*
     * BinderNfcApi itself can be instantiated but doesn't really work.
     * It's not particularly useful but that's how it currently is.
     */
    BinderNfcApi* api = g_object_new(BINDER_NFC_TYPE_API, NULL);
    gulong id;

    g_assert(!binder_nfc_api_open(api, NULL, NULL, NULL));
    g_assert(!binder_nfc_api_close(api, NULL, NULL, NULL));
    g_assert(!binder_nfc_api_power_cycle(api, NULL, NULL, NULL));
    g_assert(!binder_nfc_api_core_initialized(api, NULL, NULL, NULL, NULL));
    g_assert(!binder_nfc_api_prediscover(api, NULL, NULL, NULL));
    g_assert(!binder_nfc_api_write(api, NULL, 0, NULL, NULL, NULL));
    g_assert(!binder_nfc_api_add_event_handler(api, 0, NULL, NULL));
    g_assert(!binder_nfc_api_add_data_handler(api, NULL, NULL));
    g_assert(!binder_nfc_api_is_opened(api));
    g_assert(binder_nfc_api_is_closed(api));

    id = binder_nfc_api_add_event_handler(api, BINDER_NFC_EVENT_ANY,
        test_event_cb_not_reached, NULL);
    g_assert_cmpint(id, != ,0);
    g_signal_handler_disconnect(api, id);

    /* Unknown/invalid event id */
    id = binder_nfc_api_add_event_handler(api, BINDER_NFC_EVENT_ERROR + 1,
        test_event_cb_not_reached, NULL);
    g_assert_cmpint(id, != ,0);
    g_signal_handler_disconnect(api, id);

    id = binder_nfc_api_add_data_handler(api, test_data_cb_not_reached, NULL);
    g_assert_cmpint(id, != ,0);
    g_signal_handler_disconnect(api, id);

    g_object_unref(api);
}

/*==========================================================================*
 * basic
 *==========================================================================*/

static const guchar test_basic_data[] = { 'd', 'a', 't', 'a' };

static
void
test_basic_call_ok_done(
    BinderNfcApi* api,
    gboolean ok,
    gpointer loop)
{
    g_assert_true(ok);
    test_quit_later(loop);
}

static
void
test_basic_error_done(
    BinderNfcApi* api,
    BINDER_NFC_EVENT event,
    gboolean ok,
    gpointer loop)
{
    test_quit_later(loop);
}

static
void
test_basic_done(
    gpointer loop)
{
    test_quit_later(loop);
}

static
void
test_basic_write_done(
    BinderNfcApi* api,
    gboolean ok,
    gpointer user_data)
{
    int* count = user_data;

    g_assert_true(ok);
    g_assert_cmpint(*count, == ,0);
    (*count)++;
}

static
void
test_basic_data_sent(
    TestNfcHal* api,
    GBytes* bytes,
    gpointer loop)
{
    gsize size;
    const void* data = g_bytes_get_data(bytes, &size);

    GDEBUG_DUMP(data, size);
    g_assert_cmpmem(data, size, test_basic_data, sizeof(test_basic_data));
    test_quit_later(loop);
}

static
void
test_basic_data_received(
    BinderNfcApi* api,
    const void* data,
    gsize size,
    gpointer loop)
{
    GDEBUG_DUMP(data, size);
    g_assert_cmpmem(data, size, test_basic_data, sizeof(test_basic_data));
    test_quit_later(loop);
}

static
void
test_basic(
    gconstpointer test_data)
{
    const TestApi* test_api = test_data;
    GMainLoop* loop = g_main_loop_new(NULL, FALSE);
    gulong call, api_id[5], hal_id[1];
    int open_cplt = 0, close_cplt = 0;
    int post_init_cplt = 0, pre_discover_cplt = 0, write_done = 0;
    GBytes* init_rsp = g_bytes_new_static(TEST_ARRAY_AND_SIZE(CORE_INIT_RSP));
    GBytes* data = g_bytes_new_static(TEST_ARRAY_AND_SIZE(test_basic_data));
    TestNfcHal* hal = test_api->new_hal();
    BinderNfcApi* api = test_api->new_client(hal->remote);

    api_id[0] = binder_nfc_api_add_event_handler(api,
        BINDER_NFC_EVENT_OPEN_CPLT,
        test_event_cb_ok_count, &open_cplt);
    api_id[1] = binder_nfc_api_add_event_handler(api,
        BINDER_NFC_EVENT_CLOSE_CPLT,
        test_event_cb_ok_count, &close_cplt);
    api_id[2] = binder_nfc_api_add_event_handler(api,
        BINDER_NFC_EVENT_POST_INIT_CPLT,
        test_event_cb_ok_count, &post_init_cplt);
    api_id[3] = binder_nfc_api_add_event_handler(api,
        BINDER_NFC_EVENT_PRE_DISCOVER_CPLT,
        test_event_cb_ok_count, &pre_discover_cplt);
    api_id[3] = binder_nfc_api_add_event_handler(api,
        BINDER_NFC_EVENT_ERROR, test_basic_error_done, loop);
    api_id[4] = binder_nfc_api_add_data_handler(api,
        test_basic_data_received, loop);

    hal_id[0] = test_nfc_hal_add_data_handler(hal, test_basic_data_sent, loop);

    /* open() */
    call = binder_nfc_api_open(api, test_basic_call_ok_done, NULL, loop);
    g_assert_cmpuint(call, != ,0);
    g_assert_false(binder_nfc_api_is_opened(api)); /* neither opened */
    g_assert_false(binder_nfc_api_is_closed(api)); /* nor closed */
    test_run(&test_opt, loop);
    g_assert_true(binder_nfc_api_is_opened(api));
    g_assert_false(binder_nfc_api_is_closed(api));
    g_assert_cmpint(open_cplt, == ,1);
    open_cplt = 0;

    /* powerCycle() */
    call = binder_nfc_api_power_cycle(api, test_basic_call_ok_done, NULL, loop);
    g_assert_cmpuint(call, != ,0);
    test_run(&test_opt, loop);
    g_assert_false(binder_nfc_api_is_closed(api));
    g_assert_cmpint(open_cplt, == ,1);
    open_cplt = 0;

    /* coreInitialized() */
    call = binder_nfc_api_core_initialized(api, init_rsp,
        test_basic_call_ok_done, NULL, loop);
    g_assert_cmpuint(call, != ,0);
    test_run(&test_opt, loop);
    g_assert_cmpint(post_init_cplt, == ,1);
    post_init_cplt = 0;

    /* preDiscover() */
    call = binder_nfc_api_prediscover(api, test_basic_call_ok_done, NULL, loop);
    g_assert_cmpuint(call, != ,0);
    test_run(&test_opt, loop);
    g_assert_cmpint(pre_discover_cplt, == ,1);
    pre_discover_cplt = 0;

    /* send data to the hal */
    call = binder_nfc_api_write(api, test_basic_data, sizeof(test_basic_data),
        test_basic_write_done, NULL, &write_done);
    test_run(&test_opt, loop);

    /* receive data from the hal */
    test_nfc_hal_send_data(hal, data);
    test_run(&test_opt, loop);
    g_assert_cmpint(write_done, == ,1);
    write_done = 0;

    /* receive error event */
    test_nfc_hal_error_event(hal);
    test_run(&test_opt, loop);

    /* close() */
    call = binder_nfc_api_close(api, test_basic_call_ok_done, NULL, loop);
    g_assert_cmpuint(call, != ,0);
    g_assert_true(binder_nfc_api_is_opened(api));  /* still opened */
    g_assert_false(binder_nfc_api_is_closed(api)); /* and not closed yet */
    test_run(&test_opt, loop);
    g_assert_false(binder_nfc_api_is_opened(api));
    g_assert_true(binder_nfc_api_is_closed(api));
    g_assert_cmpint(open_cplt, == ,0);
    g_assert_cmpint(post_init_cplt, == ,0);
    g_assert_cmpint(pre_discover_cplt, == ,0);
    g_assert_cmpint(close_cplt, == ,1);
    close_cplt = 0;

    /* Second close() fails */
    call = binder_nfc_api_close(api, test_call_error_expected,
        test_basic_done, loop);
    g_assert_cmpuint(call, != ,0);
    g_assert_false(binder_nfc_api_is_opened(api));
    g_assert_false(binder_nfc_api_is_closed(api)); /* closing, not closed */
    test_run(&test_opt, loop);
    g_assert_false(binder_nfc_api_is_opened(api));
    g_assert_true(binder_nfc_api_is_closed(api));
    g_assert_cmpint(close_cplt, == ,0);

    gutil_disconnect_handlers(api, api_id, G_N_ELEMENTS(api_id));
    gutil_disconnect_handlers(hal, hal_id, G_N_ELEMENTS(hal_id));
    g_bytes_unref(init_rsp);
    g_bytes_unref(data);
    g_object_unref(api);
    g_object_unref(hal);
    g_main_loop_unref(loop);
}

/*==========================================================================*
 * open_fail
 *==========================================================================*/

static
void
test_open_fail_done(
    BinderNfcApi* api,
    gboolean ok,
    gpointer loop)
{
    g_assert_false(ok);
    test_quit_later(loop);
}

static
void
test_open_fail(
    gconstpointer user_data)
{
    const TestApi* test_api = user_data;
    GMainLoop* loop = g_main_loop_new(NULL, FALSE);
    TestNfcHal* hal = test_api->new_hal();
    BinderNfcApi* api = test_api->new_client(hal->remote);
    gulong api_id;
    int open_cplt = 0;

    hal->flags |= TEST_NFC_HAL_FLAG_OPEN_FAIL;
    api_id = binder_nfc_api_add_event_handler(api,
        BINDER_NFC_EVENT_OPEN_CPLT, test_event_cb_ok_count, &open_cplt);

    binder_nfc_api_open(api, test_open_fail_done, NULL, loop);
    g_assert_false(binder_nfc_api_is_opened(api)); /* neither opened */
    g_assert_false(binder_nfc_api_is_closed(api)); /* nor closed */
    test_run(&test_opt, loop);
    g_assert_false(binder_nfc_api_is_opened(api)); /* still not opened */
    g_assert_true(binder_nfc_api_is_closed(api));  /* and definitely closed */
    g_assert_cmpint(open_cplt, == ,0);

    g_signal_handler_disconnect(api, api_id);
    g_object_unref(api);
    g_object_unref(hal);
    g_main_loop_unref(loop);
}

/*==========================================================================*
 * tx_fail
 *==========================================================================*/

static
void
test_tx_fail(
    gconstpointer user_data)
{
    const TestApi* test_api = user_data;
    TestNfcHal* hal = test_api->new_hal();
    BinderNfcApi* api = test_api->new_client(hal->remote);
    GBytes* init_rsp = g_bytes_new_static(TEST_ARRAY_AND_SIZE(CORE_INIT_RSP));
    int dispose_count = 0;

    test_gbinder_client_set_tx_fail_count(api->client, -1);

    g_assert(!binder_nfc_api_open(api, test_call_not_completed,
        test_inc_cb, &dispose_count));
    g_assert_false(binder_nfc_api_is_opened(api));
    g_assert_true(binder_nfc_api_is_closed(api));
    g_assert_cmpint(dispose_count, == ,1);
    dispose_count = 0;

    g_assert(!binder_nfc_api_power_cycle(api, test_call_not_completed,
        test_inc_cb, &dispose_count));
    g_assert_cmpint(dispose_count, == ,1);
    dispose_count = 0;

    g_assert(!binder_nfc_api_core_initialized(api, init_rsp,
        test_call_not_completed, test_inc_cb, &dispose_count));
    g_assert_cmpint(dispose_count, == ,1);
    dispose_count = 0;

    g_assert(!binder_nfc_api_write(api, test_basic_data,
        sizeof(test_basic_data), test_call_not_completed,
        test_inc_cb, &dispose_count));
    g_assert_cmpint(dispose_count, == ,1);
    dispose_count = 0;

    g_assert(!binder_nfc_api_close(api, test_call_not_completed,
        test_inc_cb, &dispose_count));
    g_assert_cmpint(dispose_count, == ,1);
    dispose_count = 0;

    g_bytes_unref(init_rsp);
    g_object_unref(api);
    g_object_unref(hal);
}

/*==========================================================================*
 * Common
 *==========================================================================*/

#define TEST_PREFIX "/nfc_api/"
#define TEST_(t) TEST_PREFIX t
#define TEST(name) g_test_add_func(TEST_(#name), test_##name)
#define TESTS(name) (\
    g_test_add_data_func(TEST_(#name "/aidl"), &test_api_aidl, test_##name),\
    g_test_add_data_func(TEST_(#name "/hidl"), &test_api_hidl, test_##name))

int main(int argc, char* argv[])
{
    g_test_init(&argc, &argv, NULL);
    TEST(null);
    TEST(base);
    TESTS(basic);
    TESTS(open_fail);
    TESTS(tx_fail);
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
