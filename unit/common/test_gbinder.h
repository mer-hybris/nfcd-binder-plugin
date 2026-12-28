/*
 * SPDX-FileCopyrightText: 2026 Jolla Mobile Ltd
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef TEST_GBINDER_H
#define TEST_GBINDER_H

#include <gbinder.h>

typedef struct test_gbinder_data TestGBinderData;

/* test_gbinder_reader_writer.c */

TestGBinderData*
test_gbinder_data_new(
    const char* iface);

TestGBinderData*
test_gbinder_data_ref(
    TestGBinderData* data);

void
test_gbinder_data_unref(
    TestGBinderData* data);

void
test_gbinder_data_add_int32(
    TestGBinderData* data,
    guint32 value);

void
test_gbinder_data_add_hidl_struct(
    TestGBinderData* data,
    const void* buf,
    gsize size);

void
test_gbinder_data_init_reader(
    TestGBinderData* data,
    GBinderReader* reader);

void
test_gbinder_data_init_writer(
    TestGBinderData* data,
    GBinderWriter* writer);

/* test_gbinder_local_request.c */

GBinderLocalRequest*
test_gbinder_local_request_new(
    const char* iface);

const char*
test_gbinder_local_request_interface(
    GBinderLocalRequest* local);

TestGBinderData*
test_gbinder_local_request_data(
    GBinderLocalRequest* local);

/* test_gbinder_local_reply.c */

GBinderLocalReply*
test_gbinder_local_reply_new(
    void);

TestGBinderData*
test_gbinder_local_reply_data(
    GBinderLocalReply* reply);

/* test_gbinder_remote_request.c */

GBinderRemoteRequest*
test_gbinder_remote_request_new(
    GBinderLocalRequest* req);

/* test_gbinder_remote_reply.c */

GBinderRemoteReply*
test_gbinder_remote_reply_new(
    GBinderLocalReply* reply);

/* test_gbinder_local_object.c */

GBinderLocalObject*
test_gbinder_local_object_new(
    GBinderLocalTransactFunc txproc,
    void* user_data);

GBinderLocalReply*
test_gbinder_local_object_handle_tx(
    GBinderLocalObject* self,
    GBinderRemoteRequest* req,
    guint code,
    guint flags,
    int* status);

/* test_gbinder_remote_object.c */

GBinderRemoteObject*
test_gbinder_remote_object_new(
    GBinderLocalObject* local);

void
test_gbinder_remote_object_kill(
    GBinderRemoteObject* remote);

GBinderLocalObject*
test_gbinder_remote_object_to_local(
    GBinderRemoteObject* remote);

/* test_gbinder_client.c */

void
test_gbinder_client_set_tx_fail_count(
    GBinderClient* self,
    int count);

/* test_gbinder_servicemanager.c */

GBinderRemoteObject*
test_gbinder_servicemanager_new_service(
    GBinderServiceManager* manager,
    const char* name,
    GBinderLocalObject* local);

#endif /* TEST_GBINDER_H */

/*
 * Local Variables:
 * mode: C
 * c-basic-offset: 4
 * indent-tabs-mode: nil
 * End:
 */
