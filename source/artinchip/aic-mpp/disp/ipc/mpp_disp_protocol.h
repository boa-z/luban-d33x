/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef __MPP_DISP_IPC_PROTOCOL_H__
#define __MPP_DISP_IPC_PROTOCOL_H__

#include <stdint.h>
#include "mpp_disp_layer.h"

/**
 * DOC: overview
 *
 * MPP Display - IPC Protocol Definition
 *
 * Defines the communication protocol between Client and Server.
 * Layer state is transferred via shared memory (zero-copy);
 * Unix socket is used for registration, doorbell, FD passing, and responses.
 */

/* Message types */
enum mpp_disp_msg_type {
	MPP_DISP_MSG_CLIENT_REGISTER      = 1,  /* Client -> Server: register */
	MPP_DISP_MSG_CLIENT_UNREGISTER    = 2,  /* Client -> Server: unregister */
	MPP_DISP_MSG_COMMIT_REQUEST       = 3,  /* Client -> Server: sync doorbell (state in shm) */
	MPP_DISP_MSG_COMMIT_RESPONSE      = 4,  /* Server -> Client: sync commit result */
	MPP_DISP_MSG_COMMIT_ASYNC_REQUEST = 5,  /* Client -> Server: async doorbell + event_fd */
	MPP_DISP_MSG_MPP_BUF_ADD          = 6,  /* Client -> Server: async, pre-import buffer */
	MPP_DISP_MSG_MPP_BUF_REMOVE       = 7,  /* Client -> Server: async, evict buffer from cache */
};

/* Message header */
struct mpp_disp_msg_header {
	uint32_t magic;           /* Magic number: 0x4D505044 ('MPPD') */
	uint16_t type;            /* Message type (enum mpp_disp_msg_type) */
	uint16_t flags;           /* DRM atomic commit flags (e.g. DRM_MODE_ATOMIC_ALLOW_MODESET) */
	uint32_t seq_num;         /* Sequence number (monotonically increasing) */
	uint32_t payload_size;    /* Payload size in bytes (0 for doorbell) */
	uint32_t crtc_id;         /* COMMIT_* target CRTC; 0 for other messages */
};

#define MPP_DISP_MSG_MAGIC	0x4D505044    /* 'MPPD' */

/*
 * Shared Memory Layout (per-client region, created by server at registration)
 */
#define MPP_DISP_SHM_MAGIC        0x4D505053  /* 'MPPS' */
#define MPP_DISP_SHM_NAME_MAX     64
#define MPP_DISP_MAX_BUF_REQS     8

/**
 * struct mpp_disp_shm_slot - Per-CRTC submission slot
 *
 * One slot per CRTC.  The client fills the slot of the output it commits,
 * then rings the doorbell carrying crtc_id.  The server consumes the slot
 * and writes back result/ack_seq.  req_seq/ack_seq pair the completion
 * with the submitting request.
 */
struct mpp_disp_shm_slot {
	uint32_t    crtc_id;
	uint32_t    num_layers;
	uint32_t    req_seq;        /* client: sequence of this submission */
	uint32_t    ack_seq;        /* server: sequence of the completed submission */
	int32_t     result;         /* server: 0 or negative errno */
	struct mpp_disp_layer_state layers[MPP_DISP_MAX_LAYERS_PER_OUTPUT];
};

/**
 * struct mpp_disp_shm_header - Per-client shared memory (one slot per CRTC)
 *
 * Each CRTC owns an independent slot and back-pressure eventfd, so two
 * outputs can be committed concurrently without sharing state.
 */
struct mpp_disp_shm_header {
	uint32_t    magic;          /* MPP_DISP_SHM_MAGIC */
	uint32_t    client_id;
	uint32_t    num_slots;      /* == num_crtcs */
	struct mpp_disp_shm_slot slots[MPP_DISP_MAX_CRTCS];

	/* Buffer management ring buffer (shared, single config thread) */
	uint32_t    buf_req_wr;     /* Client write cursor (monotonic increment) */
	uint32_t    buf_req_rd;     /* Server read cursor (monotonic increment) */
	struct {
		uint32_t width;
		uint32_t height;
		uint32_t format;        /* DRM fourcc */
		uint32_t stride[4];
		uint32_t num_planes;
	} buf_reqs[MPP_DISP_MAX_BUF_REQS];
};

/*
 * Client registration request: no payload needed.
 * Server identifies the client by its socket fd.
 */

/* Client registration response (eventfd sent via SCM_RIGHTS alongside) */
struct mpp_disp_client_register_resp {
	uint32_t client_id;            /* Assigned client ID */
	int32_t  result;               /* 0 on success, negative errno */
	char     shm_name[MPP_DISP_SHM_NAME_MAX];  /* Shared memory region name */

	/* CRTC list (client does not open DRM; server provides available CRTCs) */
	uint32_t num_crtcs;
	uint32_t crtc_ids[MPP_DISP_MAX_CRTCS];
	struct mpp_size crtc_sizes[MPP_DISP_MAX_CRTCS];
};

/* Commit response payload */
struct mpp_disp_commit_resp {
	uint32_t seq_num;              /* Matching request sequence number */
	int32_t  result;               /* 0 on success, negative errno on failure */
};

/* IPC timeout constants (milliseconds) */
#define MPP_DISP_REGISTER_TIMEOUT_MS  3000   /* one-time registration */
#define MPP_DISP_SHM_SLOT_TIMEOUT_MS  1000   /* SHM slot release, > 60 frames @60fps */
#define MPP_DISP_COMMIT_TIMEOUT_MS     500   /* DRM commit, ~30 frames @60fps */

#endif /* __MPP_DISP_IPC_PROTOCOL_H__ */
