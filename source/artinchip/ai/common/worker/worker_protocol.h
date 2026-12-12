// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef AI_WORKER_PROTOCOL_H
#define AI_WORKER_PROTOCOL_H
#include <stdint.h>
/* AI model worker protocol v1, used by persistent_client.c and by the
 * request-scoped pose-estimation client: little endian, float32 IPC (NOT
 * model precision). Request 24 bytes; response 32 bytes; each output has
 * uint32 byte length. */
#define PW_REQ_MAGIC "FRQ0001\0"
#define PW_RESP_MAGIC "FRS0001\0"
#define PW_PROTOCOL_VERSION 1u
#define PW_STATUS_OK 0u
struct pw_request_header { char magic[8]; uint32_t version,input_bytes; uint64_t request_id; };
struct pw_response_header { char magic[8]; uint32_t version,status; uint64_t request_id; uint32_t output_count,payload_bytes; };
_Static_assert(sizeof(struct pw_request_header)==24,"request ABI");
_Static_assert(sizeof(struct pw_response_header)==32,"response ABI");
#endif
