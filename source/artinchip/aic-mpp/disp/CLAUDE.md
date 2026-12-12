# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## IPC 协议约定

适用于 `disp/ipc/client/`（libmpp_disp.so）与 `disp/ipc/server/`（mpp_disp_server）。

前提：客户端与服务端由同一份 aic-mpp 源码、同一次构建产出，并随同一固件同时部署，不存在独立升级或新旧版本混跑。

约定：修改 IPC 协议（消息头、SHM 布局、注册响应等）时，直接同步修改两端结构；不引入协议版本号、不做版本握手、不写"版本不匹配拒绝连接"之类的兼容分支。

不适用：第三方客户端、跨固件版本升级、服务端独立发布等场景。

## Public API

The public header is at `../include/mpp_disp.h` (relative to this directory).
It contains the full threading model documentation, API usage constraints,
and all public type, enum, and function declarations.

## Build

This is a CMake subproject of `aic-mpp`. The parent CMakeLists.txt conditionally includes it via `-DMPP_DISP=ON`.

```bash
# From the aic-mpp build directory:
cmake .. -DMPP_DISP=ON -DMPP_DISP_TEST=ON -DARCH=RISCV -DCMAKE_INSTALL_PREFIX=/usr/local
make mpp_disp           # Build shared library
make mpp_disp_server    # Build IPC daemon
make mppd_unit_planner # Build unit test (requires -DMPP_DISP_UNIT_TEST=ON)
```

### Build variables

| CMake variable | Effect |
|---|---|
| `MPP_DISP=ON` | Include disp subproject in the build |
| `MPP_DISP_TEST=ON` | Build the `test/api/`, `test/int/` and `test/view/` cases |
| `MPP_DISP_UNIT_TEST=ON` | Build cmocka unit tests from `test/unit/` (requires cmocka) |

Build artifacts:
- `libmpp_disp.so` — shared library (links `drm mpp_ge pthread rt`)
- `mpp_disp_server` — IPC daemon (links `mpp_disp drm pthread`)
- Test binaries auto-generated from `test/{api,int,view}/{single,multi}_crtc/mppd_*.c`
  (links `mpp_disp mpp_base m`)
- `test/unit/mppd_unit_*.c` — cmocka unit tests (optional, requires cmocka)

Compile flags: `-Wall -Werror -fPIC -O0 -g -DDEBUG`.

### Test programs

| Binary | Layer | What it tests |
|---|---|---|
| `mppd_api_invalid_args` | api | API misuse must fail cleanly and recover |
| `mppd_api_lifecycle` | api | Create/destroy churn and the 16-layer limit |
| `mppd_api_buffer_cache` | api | DMA-BUF pre-import / eviction contract |
| `mppd_api_plane_transition` | api | Enable/disable, pin/unpin and z-order changes |
| `mppd_api_pin_capacity_over` | api | Fifth window pinned to one group returns `-ENOSPC` |
| `mppd_int_layer_basic_nv12` | int | Minimal end-to-end NV12 rectangle |
| `mppd_int_layer_basic_argb` | int | Single ARGB layer display |
| `mppd_int_layer_zorder2` | int | Two-layer compositing and z-order |
| `mppd_int_commit_sync` | int | Synchronous commit path |
| `mppd_int_commit_async_eventfd` | int | Async commit with eventfd notification |
| `mppd_int_commit_async_cb` | int | Async commit with callback notification |
| `mppd_int_commit_property` | int | Property API and state synchronization |
| `mppd_int_shared_buffer_split4` | int | One DMA-BUF shared by four windows |
| `mppd2_int_commit_sync` | int | Two CRTCs, static red rectangles, synchronous commit latency |
| `mppd2_int_commit_async` | int | Two CRTCs, static red rectangles, overlapping async commits |
| `mppd2_api_async_inflight` | api | Per-output async in-flight contract: same output `-EBUSY`, different outputs allowed |
| `mppd_view_*` | view | 22 single-CRTC manual visual cases; see `test/view/README.md` |
| `mppd2_view_ui_video_bounce` | view | Two CRTCs, ARGB pattern (pixel alpha 128) plus a resizing 50% NV12 overlay; per-screen worker and FPS every 200 frames |
| `mppd_unit_planner` | unit | Planner algorithm and DSS boundaries (cmocka) |
| `mppd_unit_format` | unit | Format table, fourcc and stride math (cmocka) |
| `mppd_unit_layer_props` | unit | Layer property/state boundaries (cmocka) |
| `mppd_unit_pin_capacity` | unit | Single-group pin capacity (cmocka) |

The binary name encodes the layer: `mppd_<unit|api|int|view>_<subject>_<behavior>`
for single-CRTC cases and `mppd2_<unit|api|int|view>_<subject>_<behavior>` for
multi-CRTC cases.  `test/mppd_test.sh` runs the single-CRTC `api/`, `int/` and
`unit/` cases; `test/mppd2_test.sh` runs the self-judging multi-CRTC cases;
`test/mppd_view_test.sh` runs the single-CRTC visual suite and
`test/mppd2_view_test.sh` the multi-CRTC one.  All scripts select
IPC automatically when `/tmp/mpp_disp_server.sock` exists, unless
`-m direct|ipc` is given.  `test/README.md` is the authoritative layout and
naming document.

## Architecture

### Three-tier object model (Device → Output → Layer)

```
mpp_disp_device  ─── owns ──→  mpp_disp_output[]  ─── owns ──→  mpp_disp_layer[]
    │                              │                                │
    │ crtc_ids[]                   │ crtc_id                        │ pending / committed
    │ planes[]                     │ planner*                       │   (double-buffered state)
    │ prop_cache[]                 │ layers[]                       │
    │ commit_mode                  │                                │
    │ executor*                    │                                │
    │ async state                  │                                │
```

- **Device** (`mpp_disp_device`): DRM fd, plane probing, prop_cache, commit mode selection, async state. Created with `mpp_disp_device_create(path)` — path determines mode (see below).
- **Output** (`mpp_disp_output`): Bound to one CRTC. Owns a planner (DIRECT mode) that maps virtual layers to hardware planes. Created with `mpp_disp_output_create(dev, crtc_id)`.
- **Layer** (`mpp_disp_layer`): A virtual overlay (like DRM plane, but not 1:1). Uses a Wayland-inspired double-buffered state model: `pending` (being configured) → `committed` (on screen). Created with `mpp_disp_layer_create(output)`. State promotion (`pending` → `committed`) happens via `mpp_disp_output_swap_state()` after a successful commit.

Layer configuration offers two interfaces:
- **`set_property(prop, value)`** / **`unset_property(prop)`** — O(1) per-field access via `enum mpp_disp_layer_prop`; writes directly to `pending` state.
- **`configure(&config)`** — Convenience function that sets all common properties (src, dst, zpos, buf, blend) in one call.

Buffer pre-import (`add_mpp_buf` / `remove_mpp_buf`) warms the FB cache before commit, keeping expensive GEM import (`PRIME_FD_TO_HANDLE` + `AddFB2`) off the critical path. Idempotent and safe to call from the configuration thread.

Hardware limits: 4 groups × 4 windows = 16 virtual layers max per output.

### Two commit modes

Mode is auto-detected or explicitly chosen at `mpp_disp_device_create(path)`:

| path arg | Mode | Description |
|---|---|---|
| `NULL` | auto-detect | Check `/tmp/mpp_disp_server.sock` existence |
| `/dev/dri/cardN` | DIRECT | In-process DRM atomic commit |
| anything else | IPC | Client-server via Unix Domain Socket |

**DIRECT mode**: The library opens DRM fd, probes planes, builds a per-plane property ID cache (`prop_cache`) at init to avoid per-frame `GetProperty` ioctls. Commit uses `drmModeAtomicCommit` with `DRM_MODE_PAGE_FLIP_EVENT` for async.

**IPC mode**: Client connects to `mpp_disp_server` via `AF_UNIX SOCK_SEQPACKET`. Layer state is transferred via shared memory (`shm_open`, zero-copy). The server owns the DRM fd and handles atomic commits. Protocol messages (registration, doorbell, buffer add/remove) go over the socket with SCM_RIGHTS for fd passing.

Both modes share the same commit interface through a `commit_executor` vtable (`direct_executor` / `ipc_executor`). The vtable provides `init`, `execute`, `execute_async`, and `destroy`. Mode selection happens once at device creation; the rest of the codebase operates through the vtable without conditional branches on mode.

### Planner (DIRECT mode only)

`planner/mpp_disp_planner.c` — greedy segment-building algorithm that maps virtual layers to hardware plane groups:

1. Collect enabled layers, sort by zpos ascending
2. Detect segment boundaries (format mismatch, scale mismatch, alpha blend requirement)
3. Build segments, split overflow segments into multiple groups
4. Map segments to hardware groups, write back `assigned_plane_id` to each layer
5. After successful DRM commit, `commit()` promotes configs → prev_configs as baseline

In IPC mode, the server runs its own internal planner — client-side planner is NULL.

### Async commit

Two notification mechanisms sharing one in-flight slot **per output** (mutually exclusive within that output). Different outputs can be committed concurrently:

- **Eventfd mode** (`mpp_disp_commit_async`): Returns an eventfd signaled on completion. Client polls/waits on it.
- **Callback mode** (`mpp_disp_commit_async_cb`): Invokes a user callback from the internal completion thread.

**Direct mode** lazily creates a completion thread on first async commit. The thread runs an epoll loop: watches `drm_fd` for page-flip events, dispatches via `drmHandleEvent()`. Each commit carries a per-commit context as `user_data`, so `_page_flip_handler` → `mpp_disp_async_slot_complete()` completes the correct output and frees its request.

**IPC mode**: the server signals the per-commit eventfd and writes `result`/`ack_seq` into the CRTC's SHM slot. Eventfd mode reads the result in `mpp_disp_eventfd_wait()`; callback mode reads it in the completion thread.

`mpp_disp_commit()` (sync) returns `-EBUSY` if **that output** already has a commit in-flight.

### IPC server

```
mpp_disp_server_daemon.c (main entry)
  └── mpp_disp_server.c (lifecycle)
        ├── mpp_disp_server_socket.c (Unix socket accept/dispatch)
        ├── mpp_disp_server_batch.c (per-frame batch commit, VSYNC-driven)
        └── mpp_disp_client_mgr.c (per-client state: devices, FDs, SHM regions)
```

The server opens DRM once, accepts multiple clients, and batches their commits into a single atomic request per VSYNC cycle.

### Key data structures

- `mpp_disp_layer_state` — Unified layer state (geometry, buffer metadata, zpos, flags, blend_mode). Used as runtime state, IPC wire format, and SHM format. Naturally aligned for `memcmp` diff.
- `mpp_disp_plane_prop_cache` — Per-plane DRM property ID cache. Built once at device init; used by both DIRECT and IPC server commit paths to avoid per-frame `GetProperty` ioctls.
- `util_fb_cache_entry` — DMA-BUF → DRM FB cache entry. Compound key: (dma_ino, width, height, format). Avoids re-import/re-AddFB2 for repeated buffer use. Shared by both DIRECT and IPC mode commit paths.
- `util_format_info` — Unified MPP↔DRM format descriptor. Single static table drives fourcc conversion, plane count, and stride computation — no duplicated switch statements across the codebase.

### Threading model

Three phases defined in `mpp_disp.h`:
1. **Init** (single-threaded): create device, outputs, layers
2. **Frame loop**: Single writer thread configures layer `pending` state (lock-free). Commit APIs are mutex-protected, safe from any thread. At most 1 commit in-flight per output (sync or async); different outputs are independent.
3. **Cleanup** (single-threaded, no in-flight commits): destroy layers, outputs, device

### Directory layout

```
disp/
├── mpp_disp_device.c          # Device lifecycle, DRM resource init, plane probing
├── mpp_disp_commit.c          # Public sync/async commit API (dispatch to executor)
├── mpp_disp_output.c          # Output lifecycle, state swap
├── mpp_disp_layer.c           # Layer lifecycle, property set/unset, configure, buffer cache
├── mpp_disp_layer.h           # Layer state definition, inlines (included by protocol.h)
├── mpp_disp_internal.h        # All internal structs, constants, forward declarations
├── commit/
│   ├── mpp_disp_commit.h      # commit_executor vtable + commit mode enum
│   ├── mpp_disp_commit_direct.c  # DIRECT executor (drmModeAtomicReq)
│   ├── mpp_disp_commit_ipc.c  # IPC executor (SHM write + UDS doorbell)
│   ├── mpp_disp_async.h       # Async commit helpers
│   └── mpp_disp_async.c       # Completion thread, eventfd helpers, on_complete handler
├── ipc/
│   ├── mpp_disp_protocol.h    # Message types, SHM layout, wire structs
│   ├── mpp_disp_transport.h/c # sendmsg/recvmsg with SCM_RIGHTS
│   ├── client/mpp_disp_client.h/c    # Client registration/unregistration
│   └── server/               # Server-side: daemon, socket, batch, client_mgr
├── planner/
│   └── mpp_disp_planner.h/c   # Greedy layer-to-plane allocation algorithm
├── util/
│   ├── print.h               # Logging macros (DISP_ERR/WARN/INFO/DBG/TRACE)
│   ├── format.h/c            # MPP↔DRM fourcc conversion, format metadata lookup
│   └── buffer.h/c            # DMA-BUF→DRM FB cache (import, acquire, release)
├── test/
│   ├── README.md              # Layout, naming rules and case index
│   ├── mppd_test.sh           # single-CRTC api/ + int/ + unit/ runner
│   ├── mppd2_test.sh          # multi-CRTC self-judging cases
│   ├── mppd_view_test.sh      # single-CRTC visual runner
│   ├── mppd2_view_test.sh     # multi-CRTC visual runner
│   ├── common/                # Shared harness (CLI parser, pattern, view loop)
│   ├── api/{single,multi}_crtc/mppd_api_*.c   # API contract cases
│   ├── int/{single,multi}_crtc/mppd_int_*.c   # Single-CRTC integration cases
│   ├── int/multi_crtc/mppd2_*.c               # Multi-CRTC integration cases
│   ├── view/single_crtc/mppd_view_*.c         # Single-CRTC visual cases
│   ├── view/multi_crtc/mppd2_view_*.c         # Multi-CRTC visual cases
│   └── unit/mppd_unit_*.c     # cmocka unit tests
└── CMakeLists.txt
```

### Logging

Five log levels controllable via `MPP_DISP_LOG_LEVEL` compile definition:
`DISP_ERR` (0) → `DISP_WARN` (1) → `DISP_INFO` (2) → `DISP_DBG` (3) → `DISP_TRACE` (4).
Default level is `DISP_LOG_WARN` (1); override with `-DMPP_DISP_LOG_LEVEL=<n>`.

All output goes to stderr with ANSI color and `[MPP_DISP]` prefix.

### Error conventions

All public and internal functions return `0` on success, negative errno on failure:

| Return value | Meaning |
|---|---|
| `0` | Success |
| `-EBUSY` | Async commit already in-flight; retry later |
| `-EAGAIN` | IPC ring buffer full; retry later |
| `-ENOSPC` | Planner cannot fit layers into hardware groups |
| `-EINVAL` | Invalid parameters |
| `-ENOENT` | Resource not found (e.g., buffer to remove not in cache) |
| `-ETIMEDOUT` | Operation timed out (e.g., eventfd wait) |
