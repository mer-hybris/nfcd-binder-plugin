/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef TEST_NFC_HAL_H
#define TEST_NFC_HAL_H

#include <glib-object.h>

#include <gbinder.h>

typedef enum test_nfc_hal_flags {
    TEST_NFC_HAL_NO_FLAGS = 0,
    TEST_NFC_HAL_FLAG_OPEN_FAIL = 0x01,
    TEST_NFC_HAL_FLAG_OPEN_CPLT_FAIL = 0x02,
    TEST_NFC_HAL_FLAG_OPEN_CPLT_LATER = 0x04,
    TEST_NFC_HAL_FLAG_POWER_CYCLE_FAIL = 0x08,
    TEST_NFC_HAL_FLAG_POWER_CYCLE_CPLT_LATER = 0x10,
    TEST_NFC_HAL_FLAG_POST_INIT_CPLT_LATER = 0x20,
    TEST_NFC_HAL_FLAG_PRE_DISCOVER_FAIL = 0x40,
    TEST_NFC_HAL_FLAG_PRE_DISCOVER_CPLT_LATER = 0x80,
    TEST_NFC_HAL_FLAG_CLOSE_FAIL = 0x100,
    TEST_NFC_HAL_FLAG_CLOSE_CPLT_LATER = 0x200,
    TEST_NFC_HAL_FLAG_WRITE_FAIL = 0x400,
} TEST_NFC_HAL_FLAGS;

/* x(id,name) */
#define TEST_NFC_HAL_CALLS(x) \
    x(OPEN,open) x(POWER_CYCLE,powerCycle) \
    x(CORE_INITIALIZED,coreInitialized) x(PREDISCOVER,prediscover) \
    x(WRITE,write) x(CLOSE,close)

typedef enum test_nfc_hal_call {
    TEST_NFC_HAL_API_CALL_ANY,
    #define _TEST_NFC_HAL_CALL(id,name) TEST_NFC_HAL_API_CALL_##id,
    TEST_NFC_HAL_CALLS(_TEST_NFC_HAL_CALL)
    #undef _TEST_NFC_HAL_CALL
} TEST_NFC_HAL_CALL;

typedef struct test_nfc_hal {
    GObject object;
    TEST_NFC_HAL_FLAGS flags;
    GBinderRemoteObject* remote;
} TestNfcHal;

typedef
void
(*TestNfcHalCallFunc)(
    TestNfcHal* api,
    TEST_NFC_HAL_CALL call,
    gboolean ok,
    gpointer user_data);

typedef
void
(*TestNfcHalDataFunc)(
    TestNfcHal* api,
    GBytes* data,
    gpointer user_data);

TestNfcHal*
test_nfc_hal_aidl_new(
    void);

TestNfcHal*
test_nfc_hal_hidl_new(
    void);

gboolean
test_nfc_hal_send_data(
    TestNfcHal* hal,
    GBytes* data);

gboolean
test_nfc_hal_error_event(
    TestNfcHal* hal);

gulong
test_nfc_hal_add_data_handler(
    TestNfcHal* hal,
    TestNfcHalDataFunc func,
    void* user_data);

gulong
test_nfc_hal_add_call_handler(
    TestNfcHal* hal,
    TEST_NFC_HAL_CALL call,
    TestNfcHalCallFunc func,
    void* user_data);

const char*
test_nfc_hal_call_name(
    TEST_NFC_HAL_CALL call,
    const char* fallback);

#endif /* TEST_NFC_HAL_H */

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
