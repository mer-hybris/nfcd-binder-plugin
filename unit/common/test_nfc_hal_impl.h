/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef TEST_NFC_HAL_IMPL_H
#define TEST_NFC_HAL_IMPL_H

#include "test_nfc_hal.h"

typedef struct test_nfc_hal_class {
    GObjectClass parent;
    gboolean (*send_data)(TestNfcHal* hal, GBytes* data);
    gboolean (*error_event)(TestNfcHal* hal);
} TestNfcHalClass;

GType test_nfc_hal_get_type(void);
#define TEST_NFC_TYPE_HAL test_nfc_hal_get_type()
#define TEST_NFC_HAL(obj) G_TYPE_CHECK_INSTANCE_CAST(obj, \
        TEST_NFC_TYPE_HAL, TestNfcHal)
#define TEST_NFC_API_CLASS(klass) G_TYPE_CHECK_CLASS_CAST(klass, \
        TEST_NFC_TYPE_HAL, TestNfcHalClass)

void
test_nfc_hal_emit_call(
    TestNfcHal* hal,
    TEST_NFC_HAL_CALL call,
    gboolean ok);

void
test_nfc_hal_emit_data(
    TestNfcHal* hal,
    GBytes* bytes);

#endif /* TEST_NFC_HAL_IMPL_H */

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
