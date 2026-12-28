/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "test_nfc_hal_impl.h"

#include <gutil_log.h>

#define PARENT_CLASS test_nfc_hal_parent_class
#define PARENT_TYPE G_TYPE_OBJECT
#define THIS(obj) TEST_NFC_HAL(obj)
#define THIS_TYPE TEST_NFC_TYPE_HAL
#define GET_THIS_CLASS(obj) G_TYPE_INSTANCE_GET_CLASS(obj, THIS_TYPE, \
        TestNfcHalClass)

G_DEFINE_ABSTRACT_TYPE(TestNfcHal, test_nfc_hal, PARENT_TYPE)

enum binder_nfc_api_signal {
    SIGNAL_CALL,
    SIGNAL_DATA,
    SIGNAL_COUNT
};

#define SIGNAL_CALL_NAME    "test-nfc-hal-call"
#define SIGNAL_DATA_NAME    "test-nfc-hal-data"

static guint test_nfc_hal_signals[SIGNAL_COUNT] = { 0 };

static
void
test_nfc_hal_init(
    TestNfcHal* self)
{
}

static
void
test_nfc_hal_finalize(
    GObject* object)
{
    gbinder_remote_object_unref(THIS(object)->remote);
    G_OBJECT_CLASS(PARENT_CLASS)->finalize(object);
}

static
void
test_nfc_hal_class_init(
    TestNfcHalClass* klass)
{
    GType type = G_OBJECT_CLASS_TYPE(klass);

    G_OBJECT_CLASS(klass)->finalize = test_nfc_hal_finalize;
    test_nfc_hal_signals[SIGNAL_CALL] =
        g_signal_new(SIGNAL_CALL_NAME, type,
            G_SIGNAL_RUN_FIRST | G_SIGNAL_DETAILED, 0, NULL, NULL, NULL,
            G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_BOOLEAN);
    test_nfc_hal_signals[SIGNAL_DATA] =
        g_signal_new(SIGNAL_DATA_NAME, type,
            G_SIGNAL_RUN_FIRST, 0, NULL, NULL, NULL,
            G_TYPE_NONE, 1, G_TYPE_BYTES);
}

static
GQuark
test_nfc_hal_call_quark(
    TEST_NFC_HAL_CALL call)
{
    static const char* const known_calls[] = {
        NULL,  /* TEST_NFC_HAL_API_CALL_ANY */
        #define _TEST_NFC_HAL_CALL(id,name) #name,
        TEST_NFC_HAL_CALLS(_TEST_NFC_HAL_CALL)
        #undef _TEST_NFC_HAL_CALL
    };

    GQuark q;

    if (call >= 0 && call < G_N_ELEMENTS(known_calls)) {
        q = g_quark_from_static_string(known_calls[call]);
    } else {
        gchar* str = g_strdup_printf("%d", call);

        q = g_quark_from_string(str);
        g_free(str);
    }
    return q;
}

gboolean
test_nfc_hal_send_data(
    TestNfcHal* self,
    GBytes* data)
{
    return self && GET_THIS_CLASS(self)->send_data(self, data);
}

gboolean
test_nfc_hal_error_event(
    TestNfcHal* self)
{
    return self && GET_THIS_CLASS(self)->error_event(self);
}

gulong
test_nfc_hal_add_data_handler(
    TestNfcHal* self,
    TestNfcHalDataFunc func,
    void* user_data)
{
    return self && func ? g_signal_connect(self, SIGNAL_DATA_NAME,
        G_CALLBACK(func), user_data) : 0;
}

gulong
test_nfc_hal_add_call_handler(
    TestNfcHal* self,
    TEST_NFC_HAL_CALL call,
    TestNfcHalCallFunc func,
    void* user_data)
{
    return (self && func) ? g_signal_connect_closure_by_id(self,
        test_nfc_hal_signals[SIGNAL_CALL], test_nfc_hal_call_quark(call),
        g_cclosure_new(G_CALLBACK(func), user_data, NULL), FALSE) : 0;
}

void
test_nfc_hal_emit_call(
    TestNfcHal* self,
    TEST_NFC_HAL_CALL call,
    gboolean ok)
{
    g_signal_emit(self, test_nfc_hal_signals
        [SIGNAL_CALL], test_nfc_hal_call_quark(call), call, ok);
}

void
test_nfc_hal_emit_data(
    TestNfcHal* self,
    GBytes* bytes)
{
    g_signal_emit(self, test_nfc_hal_signals
        [SIGNAL_DATA], 0, bytes);
}

const char*
test_nfc_hal_call_name(
    TEST_NFC_HAL_CALL call,
    const char* fallback)
{
    switch (call) {
    case TEST_NFC_HAL_API_CALL_ANY: break;
    #define _TEST_NFC_HAL_CALL(id,name) \
    case TEST_NFC_HAL_API_CALL_##id: return #name "()";
    TEST_NFC_HAL_CALLS(_TEST_NFC_HAL_CALL)
    #undef _TEST_NFC_HAL_CALL
    }
    return fallback;
}

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
