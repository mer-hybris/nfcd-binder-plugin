/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "test_common.h"
#include "test_core_adapter.h"
#include "test_gbinder.h"
#include "test_nfc_hal.h"

#include <gutil_log.h>
#include <gutil_misc.h>

#include "src/binder_nfc_adapter.h"
#include "src/binder_nfc_api_aidl.h"
#include "src/binder_nfc_api_hidl.h"

#include <nfc_adapter.h>

static TestOpt test_opt;

#define TEST_DATA(name,...) \
    static const guint8 name##_[] = __VA_ARGS__; \
    static const GUtilData name = { TEST_ARRAY_AND_SIZE(name##_) }

TEST_DATA(CORE_RESET_RSP, { 0x40, 0x00, 0x03, 0x00, 0x10, 0x00 });
TEST_DATA(CORE_INIT_RSP, {
    0x40, 0x01, 0x19, 0x00, 0x03, 0x0e, 0x02, 0x00,
    0x08, 0x00, 0x01, 0x02, 0x03, 0x80, 0x82, 0x83,
    0x84, 0x02, 0x5c, 0x03, 0xff, 0x02, 0x00, 0x04,
    0x41, 0x11, 0x01, 0x18
});
TEST_DATA(CORE_SET_CONFIG_RSP, { 0x40, 0x02, 0x02, 0x00, 0x00 });
TEST_DATA(CORE_GET_CONFIG_RSP_RW, {
    0x40, 0x03, 0x11, 0x00, 0x04,
    0x30, 0x01, 0x04, /* LA_SENS_RES_1 (4 bytes NFCID1) */
    0x33, 0x04, 0x08, 0x00, 0x00, 0x00, /* LA_NFCID1 (dynamic) */
    0x32, 0x01, 0x00, /* LA_SEL_INFO = 0 */
    0x50, 0x01, 0x00  /* LF_PROTOCOL_TYPE = 0 */
});
TEST_DATA(RF_DISCOVER_MAP_RSP, { 0x41, 0x00, 0x01, 0x00 });
TEST_DATA(RF_DISCOVER_RSP, { 0x41, 0x03, 0x01, 0x00 });
TEST_DATA(RF_DEACTIVATE_RSP, { 0x41, 0x06, 0x01, 0x00 });

/*
 * Responses for basic startup sequence. Starting from scratch and receiving
 * these responses, the NCI state machine (hopefully) reaches the RFST_IDLE
 * and then RFST_DISCOVERY state.
 *
 * This is a bit fragile, because it depends on the behavior of libncicore,
 * i.e. which requests it sends to NFCC and how interprets the responses.
 */
#define RESET_TO_IDLE_SEQ &CORE_RESET_RSP, &CORE_INIT_RSP, &CORE_SET_CONFIG_RSP
#define IDLE_TO_DISCOVER_SEQ &CORE_GET_CONFIG_RSP_RW, &RF_DISCOVER_MAP_RSP, \
    &RF_DISCOVER_RSP
#define RESET_TO_DISCOVER_SEQ RESET_TO_IDLE_SEQ, IDLE_TO_DISCOVER_SEQ
#define DISCOVER_TO_IDLE_SEQ &RF_DEACTIVATE_RSP

typedef struct test_api {
    TestNfcHal* (*new_hal)(void);
    BinderNfcApi* (*new_client)(GBinderRemoteObject* remote);
} TestApi;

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
test_adapter_handler_not_reached(
    NfcAdapter* adapter,
    gpointer user_data)
{
    g_assert_not_reached();
}

static
void
test_quit_on_hal_call_failure(
    TestNfcHal* api,
    TEST_NFC_HAL_CALL call,
    gboolean ok,
    gpointer loop)
{
    g_assert_false(ok);
    GDEBUG("%s failed (as expected)", test_nfc_hal_call_name(call, "call"));
    test_quit_later_n(loop, 10);
}

static
void
test_quit_on_hal_call(
    TestNfcHal* api,
    TEST_NFC_HAL_CALL call,
    gboolean ok,
    gpointer loop)
{
    g_assert_true(ok);
    GDEBUG("test done");
    test_quit_later_n(loop, 10);
}

static
void
test_call_ok_count_cb(
    TestNfcHal* api,
    TEST_NFC_HAL_CALL call,
    gboolean ok,
    gpointer counter)
{
    int* count = counter;
    g_assert_true(ok);
    (*count)++;
    GDEBUG("%s %d", test_nfc_hal_call_name(call, "call"), *count);
}

static
void
test_call_fail_count_cb(
    TestNfcHal* api,
    TEST_NFC_HAL_CALL call,
    gboolean ok,
    gpointer counter)
{
    g_assert_false(ok);
    GDEBUG("%s failed (as expected)", test_nfc_hal_call_name(call, "call"));
    (*((int*)counter))++;
}

static
void
test_adapter_power_on_count(
    NfcAdapter* adapter,
    gpointer counter)
{
    if (adapter->powered) {
        GDEBUG("powered on");
        (*((int*)counter))++;
    }
}

/*==========================================================================*
 * Test context
 *==========================================================================*/

typedef struct test_data {
    TestNfcHal* hal;
    BinderNfcApi* api;
    NfcAdapter* adapter;
    GMainLoop* loop;
    GQueue responses;
    gulong data_handler_id;
    guint wait_id;
} TestData;

static
gboolean
test_quit_when_responses_sent(
    gpointer user_data)
{
    TestData* test = user_data;

    if (g_queue_is_empty(&test->responses)) {
        GDEBUG("Response queue has been flushed, done");
        test_quit_later_n(test->loop, 10);
        test->wait_id = 0;
        return G_SOURCE_REMOVE;
    } else {
        return G_SOURCE_CONTINUE;
    }
}

static
void
test_quit_when_powered_on(
    NfcAdapter* adapter,
    gpointer user_data)
{
    TestData* test = user_data;

    GDEBUG("Power %s", adapter->powered ? "on" : "off");
    if (adapter->powered) {
        if (g_queue_is_empty(&test->responses)) {
            GDEBUG("Response queue is empty, done");
            test_quit_later_n(test->loop, 10);
        } else {
            GDEBUG("Response queue is not empty yet");
            g_assert(!test->wait_id);
            test->wait_id = g_idle_add(test_quit_when_responses_sent, test);
        }
    }
}

static
void
test_quit_when_powered_off(
    NfcAdapter* adapter,
    gpointer user_data)
{
    TestData* test = user_data;

    GDEBUG("Power %s", adapter->powered ? "on" : "off");
    if (!adapter->powered) {
        if (g_queue_is_empty(&test->responses)) {
            GDEBUG("Response queue is empty, done");
            test_quit_later_n(test->loop, 10);
        } else {
            GDEBUG("Response queue is not empty yet");
            g_assert(!test->wait_id);
            test->wait_id = g_idle_add(test_quit_when_responses_sent, test);
        }
    }
}

static
void
test_data_req(
    TestNfcHal* api,
    GBytes* data,
    gpointer user_data)
{
    TestData* test = user_data;
    GBytes* resp = g_queue_pop_head(&test->responses);

    if (resp) {
        test_nfc_hal_send_data(test->hal, resp);
        g_bytes_unref(resp);
    }
}

static
void
test_data_queue_resp_va(
    TestData* test,
    va_list args)
{
    const GUtilData* data = va_arg(args, GUtilData*);

    while (data) {
        g_queue_push_tail(&test->responses,
            g_bytes_new_static(data->bytes, data->size));
        data = va_arg(args, GUtilData*);
    }
}

static
void
test_data_init(
    TestData* test,
    const TestApi* api,
    ...)
{
    va_list args;

    memset(test, 0, sizeof(*test));
    test->hal = api->new_hal();
    test->api = api->new_client(test->hal->remote);
    test->adapter = binder_nfc_adapter_new(test->api);
    test->loop = g_main_loop_new(NULL, FALSE);
    test->data_handler_id = test_nfc_hal_add_data_handler(test->hal,
        test_data_req, test);

    g_queue_init(&test->responses);
    va_start(args, api);
    test_data_queue_resp_va(test, args);
    va_end(args);

    nfc_adapter_set_enabled(test->adapter, TRUE);
}

static
void
test_data_cleanup(
    TestData* test)
{
    GBytes* b;

    gutil_source_remove(test->wait_id);
    g_signal_handler_disconnect(test->hal, test->data_handler_id);
    nfc_adapter_unref(test->adapter);
    g_object_unref(test->api);
    g_object_unref(test->hal);
    g_main_loop_unref(test->loop);

    /* Dispose of unused responses */
    while ((b = g_queue_pop_head(&test->responses)) != NULL) {
        g_bytes_unref(b);
    }
    g_queue_clear(&test->responses);
}

static
void
test_data_queue_resp(
    TestData* test,
    ...)
{
    va_list args;

    va_start(args, test);
    test_data_queue_resp_va(test, args);
    va_end(args);
}

/*==========================================================================*
 * basic
 *==========================================================================*/

static
void
test_basic_impl(
    const TestApi* test_api,
    TEST_NFC_HAL_FLAGS flags)
{
    TestData test;
    gulong id;

    test_data_init(&test, test_api, RESET_TO_DISCOVER_SEQ, NULL);
    test.hal->flags |= flags;

    /*
     * Turn the power on and let the NCI state machine (hopefully) reach the
     * RFST_DISCOVERY state.
     */
    id = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_on, &test);
    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_true(test.adapter->powered);

    /* Switch the power off */
    nfc_adapter_remove_handler(test.adapter, id);
    id = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_off, &test);
    nfc_adapter_request_power(test.adapter, FALSE);
    test_data_queue_resp(&test, DISCOVER_TO_IDLE_SEQ, NULL);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_false(test.adapter->powered);

    nfc_adapter_remove_handler(test.adapter, id);
    test_data_cleanup(&test);
}

static
void
test_basic(
    gconstpointer test_api)
{
    test_basic_impl(test_api, TEST_NFC_HAL_NO_FLAGS);
}

/*==========================================================================*
 * late_cplt
 *==========================================================================*/

static
void
test_late_cplt(
    gconstpointer test_api)
{
    test_basic_impl(test_api,
         TEST_NFC_HAL_FLAG_OPEN_CPLT_LATER |
         TEST_NFC_HAL_FLAG_POWER_CYCLE_CPLT_LATER |
         TEST_NFC_HAL_FLAG_POST_INIT_CPLT_LATER |
         TEST_NFC_HAL_FLAG_PRE_DISCOVER_CPLT_LATER |
         TEST_NFC_HAL_FLAG_CLOSE_CPLT_LATER);
}

/*==========================================================================*
 * death
 *==========================================================================*/

static
void
test_death_handler(
    NfcAdapter* adapter,
    gpointer counter)
{
    GDEBUG("adapter is dead");
    nfc_adapter_request_power(adapter, FALSE);
    (*((int*)counter))++;
}

void
test_death(
    gconstpointer test_api)
{
    TestData test;
    gulong aid[2];
    int death_count = 0;

    test_data_init(&test, test_api, NULL);

    aid[0] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_on, &test);
    aid[1] = binder_nfc_adapter_add_death_handler(test.adapter,
        test_death_handler, &death_count);

    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_true(test.adapter->powered);
    nfc_adapter_remove_handler(test.adapter, aid[0]);

    /* Kill the hal */
    aid[0] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_off, &test);
    GDEBUG("killing the HAL");
    test_gbinder_remote_object_kill(test.hal->remote);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_cmpint(death_count, == ,1);
    g_assert_false(test.adapter->powered);

    gutil_disconnect_handlers(test.adapter, aid, G_N_ELEMENTS(aid));
    test_data_cleanup(&test);
}

/*==========================================================================*
 * tx_fail
 *==========================================================================*/

static
void
test_tx_fail(
    gconstpointer test_api)
{
    TestData test;
    gulong id;

    test_data_init(&test, test_api, NULL);
    test_gbinder_client_set_tx_fail_count(test.api->client, 1);

    nfc_adapter_request_power(test.adapter, TRUE);

    /* Power remains requested even though power on failed */
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_true(test.adapter->power_requested);
    g_assert_false(test.adapter->powered);
    g_assert_false(binder_nfc_api_is_opened(test.api));
    g_assert_true(binder_nfc_api_is_closed(test.api));

    /* Retry the request (this time it succeeds) */
    id = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_on, &test);
    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_true(test.adapter->power_requested);
    g_assert_true(test.adapter->powered);
    g_assert_true(binder_nfc_api_is_opened(test.api));
    g_assert_false(binder_nfc_api_is_closed(test.api));

    nfc_adapter_remove_handler(test.adapter, id);
    test_data_cleanup(&test);
}

/*==========================================================================*
 * open_close
 *==========================================================================*/

static
void
test_open_close(
    gconstpointer test_api)
{
    TestData test;
    gulong aid[2];
    int power_on = 0;

    test_data_init(&test, test_api, RESET_TO_IDLE_SEQ, NULL);
    aid[0] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_adapter_power_on_count, &power_on);
    aid[1] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_off, &test);

    /* Request power on and immediately off */
    nfc_adapter_request_power(test.adapter, TRUE);
    nfc_adapter_request_power(test.adapter, FALSE);
    g_assert_true(nfc_adapter_power_busy(test.adapter));

    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_false(test.adapter->powered);
    g_assert_cmpint(power_on, == ,1);

    gutil_disconnect_handlers(test.adapter, aid, G_N_ELEMENTS(aid));
    test_data_cleanup(&test);
}

/*==========================================================================*
 * open_close_fail
 *==========================================================================*/

static
void
test_open_close_fail(
    gconstpointer test_api)
{
    TestData test;
    gulong hid, aid[2];
    int power_on = 0, power_cycle_count = 0;

    test_data_init(&test, test_api, RESET_TO_DISCOVER_SEQ, NULL);
    test.hal->flags |= TEST_NFC_HAL_FLAG_CLOSE_FAIL;

    hid = test_nfc_hal_add_call_handler(test.hal,
        TEST_NFC_HAL_API_CALL_POWER_CYCLE, test_call_ok_count_cb,
        &power_cycle_count);
    aid[0] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_adapter_power_on_count, &power_on);

    /* Turn the adapter on */
    aid[1] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_on, &test);
    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_true(test.adapter->powered);
    g_assert_cmpint(power_on, == ,1);
    g_assert_cmpint(power_cycle_count, == ,1);
    power_on = 0;
    power_cycle_count = 0;

    /* Turn the adapter off (close will fail) */
    GDEBUG("Turning the adapter off");
    nfc_adapter_remove_handler(test.adapter, aid[1]);
    aid[1] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_off, &test);
    nfc_adapter_request_power(test.adapter, FALSE);
    test_data_queue_resp(&test, DISCOVER_TO_IDLE_SEQ, NULL);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_false(test.adapter->powered);

    /* Turn it back on. Power cycle will be performed again */
    GDEBUG("Turning the adapter back on");
    nfc_adapter_remove_handler(test.adapter, aid[1]);
    aid[1] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_on, &test);
    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_true(test.adapter->powered);
    g_assert_cmpint(power_on, == ,1);
    g_assert_cmpint(power_cycle_count, == ,1);

    g_signal_handler_disconnect(test.hal, hid);
    gutil_disconnect_handlers(test.adapter, aid, G_N_ELEMENTS(aid));
    test_data_cleanup(&test);
}

/*==========================================================================*
 * open_close_open
 *==========================================================================*/

static
void
test_open_close_open(
    gconstpointer test_api)
{
    TestData test;
    gulong id;

    test_data_init(&test, test_api, NULL);

    id = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_on, &test);

    nfc_adapter_request_power(test.adapter, TRUE);
    nfc_adapter_request_power(test.adapter, FALSE);
    nfc_adapter_request_power(test.adapter, TRUE);

    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));

    nfc_adapter_remove_handler(test.adapter, id);
    test_data_cleanup(&test);
}

/*==========================================================================*
 * open_cplt_fail
 *==========================================================================*/

static
void
test_open_cplt_fail(
    gconstpointer test_api)
{
    TestData test;
    gulong hid, aid;

    test_data_init(&test, test_api, NULL);
    test.hal->flags |= TEST_NFC_HAL_FLAG_OPEN_CPLT_FAIL;

    aid = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_adapter_handler_not_reached, NULL);
    hid = test_nfc_hal_add_call_handler(test.hal,
        TEST_NFC_HAL_API_CALL_OPEN, test_quit_on_hal_call, test.loop);

    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_false(test.adapter->powered);

    /* Cancel the power on request */
    nfc_adapter_request_power(test.adapter, FALSE);
    g_assert_false(test.adapter->powered);

    g_signal_handler_disconnect(test.hal, hid);
    nfc_adapter_remove_handler(test.adapter, aid);
    test_data_cleanup(&test);
}

/*==========================================================================*
 * open_fail
 *==========================================================================*/

static
void
test_open_fail(
    gconstpointer test_api)
{
    TestData test;
    gulong hid, aid;

    test_data_init(&test, test_api, NULL);
    test.hal->flags |= TEST_NFC_HAL_FLAG_OPEN_FAIL;

    aid = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_adapter_handler_not_reached, NULL);
    hid = test_nfc_hal_add_call_handler(test.hal,
        TEST_NFC_HAL_API_CALL_OPEN, test_quit_on_hal_call_failure, test.loop);

    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_false(test.adapter->powered);

    /* Cancel the power on request */
    nfc_adapter_request_power(test.adapter, FALSE);
    g_assert_false(test.adapter->powered);

    g_signal_handler_disconnect(test.hal, hid);
    nfc_adapter_remove_handler(test.adapter, aid);
    test_data_cleanup(&test);
}

/*==========================================================================*
 * reopen
 *==========================================================================*/

static
void
test_reopen(
    gconstpointer test_api)
{
    TestData test;
    gulong hid, aid[2];
    int power_on = 0, power_cycle_count = 0;

    test_data_init(&test, test_api, RESET_TO_DISCOVER_SEQ, NULL);
    test.hal->flags |= TEST_NFC_HAL_FLAG_CLOSE_FAIL;

    hid = test_nfc_hal_add_call_handler(test.hal,
        TEST_NFC_HAL_API_CALL_POWER_CYCLE, test_call_ok_count_cb,
        &power_cycle_count);
    aid[0] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_adapter_power_on_count, &power_on);

    /* Turn the adapter on */
    aid[1] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_on, &test);
    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_true(test.adapter->powered);
    g_assert_cmpint(power_on, == ,1);
    g_assert_cmpint(power_cycle_count, == ,1);
    power_on = 0;
    power_cycle_count = 0;

    /* Turn the adapter off and immediately back on */
    GDEBUG("Turning the adapter off and back on");
    nfc_adapter_remove_handler(test.adapter, aid[1]);
    aid[1] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_off, &test);
    nfc_adapter_request_power(test.adapter, FALSE);
    nfc_adapter_request_power(test.adapter, TRUE);
    g_assert_cmpint(power_on, == ,0);
    g_assert_cmpint(power_cycle_count, == ,0);
    g_assert_false(nfc_adapter_power_busy(test.adapter));

    g_signal_handler_disconnect(test.hal, hid);
    gutil_disconnect_handlers(test.adapter, aid, G_N_ELEMENTS(aid));
    test_data_cleanup(&test);
}

/*==========================================================================*
 * block_reopen
 *==========================================================================*/

static
void
test_block_reopen_open_cb(
    TestNfcHal* hal,
    TEST_NFC_HAL_CALL call,
    gboolean ok,
    gpointer user_data)
{
    TestData* test = user_data;
    NfcAdapter* adapter = test->adapter;

    g_assert_true(ok);
    g_assert_true(nfc_adapter_power_busy(adapter));

    /* A manager block disables the adapter during the reopen. */
    g_assert_false(adapter->powered);
    g_assert_true(adapter->enabled);
    g_assert_true(adapter->power_requested);
    GDEBUG("Disabling adapter during reopen");
    nfc_adapter_set_enabled(adapter, FALSE);
}

static
void
test_block_reopen_close_cb(
    TestNfcHal* hal,
    TEST_NFC_HAL_CALL call,
    gboolean ok,
    gpointer user_data)
{
    TestData* test = user_data;
    NfcAdapter* adapter = test->adapter;

    g_assert_true(ok);
    g_assert_true(nfc_adapter_power_busy(adapter));
    if (adapter->enabled) {
        /* Queue a reopen while the first close is in flight. */
        g_assert_true(adapter->powered);
        nfc_adapter_request_power(adapter, TRUE);
    }
}

static
void
test_block_reopen_busy_changed(
    NfcAdapter* adapter,
    gpointer user_data)
{
    TestData* test = user_data;

    if (!nfc_adapter_power_busy(adapter)) {
        GDEBUG("busy cleared: enabled=%d powered=%d HAL closed=%d",
            adapter->enabled, adapter->powered,
            binder_nfc_api_is_closed(test->api));
        /* The block waiter can now grant ownership if power is off. */
        if (!adapter->powered) {
            g_assert_true(binder_nfc_api_is_closed(test->api));
        }
        test_quit_later_n(test->loop, 10);
    }
}

static
void
test_block_reopen_impl(
    const TestApi* api,
    TEST_NFC_HAL_FLAGS flags)
{
    TestData test;
    gulong aid, hid[2];

    test_data_init(&test, api, RESET_TO_DISCOVER_SEQ, NULL);
    aid = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_on, &test);
    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    nfc_adapter_remove_handler(test.adapter, aid);
    g_assert_true(test.adapter->powered);
    g_assert_false(nfc_adapter_power_busy(test.adapter));

    test.hal->flags |= flags;
    hid[0] = test_nfc_hal_add_call_handler(test.hal,
        TEST_NFC_HAL_API_CALL_CLOSE, test_block_reopen_close_cb, &test);
    hid[1] = test_nfc_hal_add_call_handler(test.hal,
        TEST_NFC_HAL_API_CALL_OPEN, test_block_reopen_open_cb, &test);
    aid = nfc_adapter_add_power_busy_handler(test.adapter,
        test_block_reopen_busy_changed, &test);
    test_data_queue_resp(&test, DISCOVER_TO_IDLE_SEQ, RESET_TO_IDLE_SEQ, NULL);
    nfc_adapter_request_power(test.adapter, FALSE);
    test_run(&test_opt, test.loop);
    g_assert_false(test.adapter->enabled);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_false(test.adapter->powered);
    g_assert_true(binder_nfc_api_is_closed(test.api));

    nfc_adapter_remove_handler(test.adapter, aid);
    gutil_disconnect_handlers(test.hal, hid, G_N_ELEMENTS(hid));
    test_data_cleanup(&test);
}

static
void
test_block_reopen(
    gconstpointer test_api)
{
    test_block_reopen_impl(test_api, TEST_NFC_HAL_NO_FLAGS);
}

static
void
test_block_reopen_late(
    gconstpointer test_api)
{
    test_block_reopen_impl(test_api,
        TEST_NFC_HAL_FLAG_OPEN_CPLT_LATER |
        TEST_NFC_HAL_FLAG_CLOSE_CPLT_LATER);
}

/*==========================================================================*
 * nci_error
 *==========================================================================*/

static
void
test_nci_error_cb(
    BinderNfcApi* api,
    BINDER_NFC_EVENT event,
    gboolean ok,
    gpointer user_data)
{
    TestData* test = user_data;

    GDEBUG("Triggering NCI error");
    test_nfc_hal_error_event(test->hal);
}

static
void
test_nci_error(
    gconstpointer test_api)
{
    TestData test;
    gulong id, hid, aid[2];
    int power_cycle_count = 0;

    test_data_init(&test, test_api, RESET_TO_DISCOVER_SEQ, NULL);
    aid[0] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_on, &test);
    aid[1] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_off, &test);
    hid = test_nfc_hal_add_call_handler(test.hal,
        TEST_NFC_HAL_API_CALL_POWER_CYCLE, test_call_ok_count_cb,
        &power_cycle_count);

    /* Turn the adapter on and the off */
    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_true(test.adapter->powered);

    /* This was a power cycle always performed at startup */
    g_assert_cmpint(power_cycle_count, == ,1);
    power_cycle_count = 0;

    GDEBUG("Turning the adapter off");
    test_data_queue_resp(&test, DISCOVER_TO_IDLE_SEQ, NULL);
    nfc_adapter_request_power(test.adapter, FALSE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_false(test.adapter->powered);

    /*
     * Now do the same thing again. This time there won't be any power cycle
     * this time but since we receive error event from NFCC (triggered by
     * test_nci_error_cb), power cycle will be scheduled to happen after
     * the next open.
     */
    id = binder_nfc_api_add_event_handler(test.api,
        BINDER_NFC_EVENT_PRE_DISCOVER_CPLT, test_nci_error_cb, &test);

    GDEBUG("Turning the adapter on, not expecting power cycle");
    test_data_queue_resp(&test, RESET_TO_DISCOVER_SEQ, NULL);
    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_true(test.adapter->powered);
    g_assert_cmpint(power_cycle_count, == ,0); /* No power cycle this time */
    g_signal_handler_disconnect(test.api, id); /* No more errors */

    GDEBUG("Turning the adapter off");
    test_data_queue_resp(&test, DISCOVER_TO_IDLE_SEQ, NULL);
    nfc_adapter_request_power(test.adapter, FALSE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_false(test.adapter->powered);

    /* Observe the scheduled power cycle */
    GDEBUG("Turning the adapter on, expecting power cycle");
    test_data_queue_resp(&test, RESET_TO_DISCOVER_SEQ, NULL);
    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_true(test.adapter->powered);
    g_assert_cmpint(power_cycle_count, == ,1); /* Power cycle did happen */
    power_cycle_count = 0;

    g_signal_handler_disconnect(test.hal, hid);
    gutil_disconnect_handlers(test.adapter, aid, G_N_ELEMENTS(aid));
    test_data_cleanup(&test);
}

/*==========================================================================*
 * power_cycle_close
 *==========================================================================*/

static
void
test_power_cycle_close_cb(
    TestNfcHal* api,
    TEST_NFC_HAL_CALL call,
    gboolean ok,
    gpointer user_data)
{
    TestData* test = user_data;

    g_assert_true(ok);
    nfc_adapter_request_power(test->adapter, FALSE);
}

static
void
test_power_cycle_close(
    gconstpointer test_api)
{
    TestData test;
    gulong hid, aid[2];
    int power_on = 0;

    test_data_init(&test, test_api, RESET_TO_IDLE_SEQ, NULL);

    hid = test_nfc_hal_add_call_handler(test.hal,
        TEST_NFC_HAL_API_CALL_POWER_CYCLE, test_power_cycle_close_cb, &test);
    aid[0] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_adapter_power_on_count, &power_on);
    aid[1] = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_off, &test);

    /*
     * The adapter is first powered on (counted by test_adapter_power_on_count)
     * and then immediately powered off (detected by test_quit_when_powered_off)
     */
    nfc_adapter_request_power(test.adapter, TRUE);
    g_assert_false(test.adapter->powered);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_cmpint(power_on, == ,1);
    g_assert_false(test.adapter->powered);
    g_assert_true(binder_nfc_api_is_closed(test.api));

    g_signal_handler_disconnect(test.hal, hid);
    gutil_disconnect_handlers(test.adapter, aid, G_N_ELEMENTS(aid));
    test_data_cleanup(&test);
}

/*==========================================================================*
 * power_cycle_fail
 *==========================================================================*/

static
void
test_power_cycle_fail(
    gconstpointer test_api)
{
    TestData test;
    gulong hid, aid;
    int power_cycle_count = 0;

    test_data_init(&test, test_api, NULL);
    test.hal->flags |= TEST_NFC_HAL_FLAG_POWER_CYCLE_FAIL;

    aid = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_on, &test);
    hid = test_nfc_hal_add_call_handler(test.hal,
        TEST_NFC_HAL_API_CALL_POWER_CYCLE, test_call_fail_count_cb,
        &power_cycle_count);

    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_true(test.adapter->powered);
    g_assert_cmpint(power_cycle_count, == ,1);

    g_signal_handler_disconnect(test.hal, hid);
    nfc_adapter_remove_handler(test.adapter, aid);
    test_data_cleanup(&test);
}

/*==========================================================================*
 * prediscover_fail
 *==========================================================================*/

static
void
test_prediscover_fail(
    gconstpointer test_api)
{
    TestData test;
    gulong hid, aid;
    int prediscover_count = 0;

    test_data_init(&test, test_api, RESET_TO_DISCOVER_SEQ, NULL);
    test.hal->flags |= TEST_NFC_HAL_FLAG_PRE_DISCOVER_FAIL;

    aid = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_on, &test);
    hid = test_nfc_hal_add_call_handler(test.hal,
        TEST_NFC_HAL_API_CALL_PREDISCOVER, test_call_fail_count_cb,
        &prediscover_count);

    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_true(test.adapter->powered);
    g_assert_cmpint(prediscover_count, == ,1);

    g_signal_handler_disconnect(test.hal, hid);
    nfc_adapter_remove_handler(test.adapter, aid);
    test_data_cleanup(&test);
}

/*==========================================================================*
 * write_cancel
 *==========================================================================*/

static
void
test_write_cancel_cb(
    TestNfcHal* api,
    GBytes* data,
    gpointer user_data)
{
    TestData* test = user_data;

    GDEBUG("Deleting adapter");
    nfc_adapter_unref(test->adapter);
    test->adapter = NULL;
    test_quit_later_n(test->loop, 10);
}

static
void
test_write_cancel(
    gconstpointer test_api)
{
    TestData test;
    gulong hid;

    test_data_init(&test, test_api, NULL);
    hid = test_nfc_hal_add_data_handler(test.hal, test_write_cancel_cb, &test);

    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));

    g_signal_handler_disconnect(test.hal, hid);
    test_data_cleanup(&test);
}

/*==========================================================================*
 * write_error
 *==========================================================================*/

static
void
test_write_error_cb(
    TestNfcHal* api,
    TEST_NFC_HAL_CALL call,
    gboolean ok,
    gpointer user_data)
{
    TestData* test = user_data;

    g_assert_true(ok);
    /* next write will fail */
    test_gbinder_client_set_tx_fail_count(test->api->client, 1);
}

static
void
test_write_error(
    gconstpointer test_api)
{
    TestData test;
    gulong hid, aid;

    test_data_init(&test, test_api, NULL);
    hid = test_nfc_hal_add_call_handler(test.hal,
        TEST_NFC_HAL_API_CALL_POWER_CYCLE, test_write_error_cb, &test);
    aid = nfc_adapter_add_powered_changed_handler(test.adapter,
        test_quit_when_powered_off, &test);

    /*
     * write failure switches the NCI state machine to the ERROR state
     * and the adapter gets closed.
     */
    nfc_adapter_request_power(test.adapter, TRUE);
    test_run(&test_opt, test.loop);
    g_assert_false(nfc_adapter_power_busy(test.adapter));
    g_assert_false(test.adapter->powered);

    nfc_adapter_remove_handler(test.adapter, aid);
    g_signal_handler_disconnect(test.hal, hid);
    test_data_cleanup(&test);
}

/*==========================================================================*
 * Common
 *==========================================================================*/

#define TEST_PREFIX "/nfc_adapter/"
#define TEST_(t) TEST_PREFIX t
#define TESTS(name) (\
    g_test_add_data_func(TEST_(#name "/aidl"), &test_api_aidl, test_##name),\
    g_test_add_data_func(TEST_(#name "/hidl"), &test_api_hidl, test_##name))

int main(int argc, char* argv[])
{
    g_test_init(&argc, &argv, NULL);
    TESTS(basic);
    TESTS(late_cplt);
    TESTS(death);
    TESTS(tx_fail);
    TESTS(open_close);
    TESTS(open_close_fail);
    TESTS(open_close_open);
    TESTS(open_cplt_fail);
    TESTS(open_fail);
    TESTS(reopen);
    TESTS(block_reopen);
    TESTS(block_reopen_late);
    TESTS(nci_error);
    TESTS(power_cycle_close);
    TESTS(power_cycle_fail);
    TESTS(prediscover_fail);
    TESTS(write_cancel);
    TESTS(write_error);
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
