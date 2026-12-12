# MPP Display 使用例程

本目录面向使用 disp 中间件的应用开发者：每个 `.c` 文件是一个完整、可运行的场景，
演示 `mpp_disp.h` 中的一组 API。例程保持单文件自包含，可以直接拷贝到自己的工程中使用。

库的架构与线程模型见 [../CLAUDE.md](../CLAUDE.md)，内部测试体系见 [../test/README.md](../test/README.md)。
本目录只讲"怎么用"，不讲"怎么验证实现"。

## 1. 最短的一条链路

disp 中间件是三层对象模型：

```
device ──> output ──> layer
```

- **device**：一个 DRM 设备或一个服务端连接。
- **output**：绑定到一个 CRTC，也就是一块屏幕。
- **layer**：虚拟图层，描述"把哪个 buffer 的哪一部分画到屏幕的哪个位置"。

一个最小程序只有五步：

```c
dev    = mpp_disp_device_create(node);          /* 打开设备 */
output = mpp_disp_output_create(dev, MPP_DISP_FIRST_CRTC);
layer  = mpp_disp_layer_create(output);

mpp_disp_layer_configure(layer, &config);       /* buffer + 位置 + zpos */
mpp_disp_commit(output, 0);                     /* 提交，阻塞到上屏 */

/* 使用完毕后逆序销毁 */
mpp_disp_layer_destroy(layer);
mpp_disp_output_destroy(output);
mpp_disp_device_destroy(dev);
```

`node` 决定工作模式：

| 传入 `mpp_disp_device_create()` 的参数 | 模式 | 说明 |
|---|---|---|
| `NULL` | 自动检测 | 存在 `/tmp/mpp_disp_server.sock` 则走 IPC，否则 DIRECT |
| `/dev/dri/cardN` | DIRECT | 应用自己持有 DRM fd，直接原子提交 |
| 其他任意路径（如 socket） | IPC | 提交给 `mpp_disp_server`，由服务端统一提交 |

**同一份应用代码在两种模式下不需要修改**，只换 `node` 参数。

## 2. 编译

### 2.1 随 aic-mpp 一起编译

例程由 CMake 变量 `MPP_DISP_EXAMPLES` 控制，默认关闭：

```bash
cmake .. -DMPP_DISP=ON -DMPP_DISP_EXAMPLES=ON \
         -DARCH=RISCV -DCMAKE_INSTALL_PREFIX=/usr/local
make mppd_example_01_hello_layer   # 单个例程
make                               # 全部
```

生成的可执行文件安装到 `${CMAKE_INSTALL_FULL_BINDIR}`（默认 `/usr/local/bin`）。

### 2.2 单独编译一个例程

每个例程只依赖已安装的公共头文件和库：

```bash
$CC mppd_example_01_hello_layer.c -o hello_layer \
    -I<prefix>/include -L<prefix>/lib \
    -lmpp_disp -lmpp_base -lm
```

- `mpp_disp.h`、`dma_allocator.h` 由 aic-mpp 安装到 `<prefix>/include`
- `<drm/artinchip_drm.h>`、`<video/mpp_types.h>` 来自内核 UAPI 头（交叉工具链 sysroot 中已包含）

## 3. 例程索引

| 文件 | 场景 | 主要 API |
|---|---|---|
| `mppd_example_01_hello_layer.c` | 居中显示一个红色矩形，5 秒后退出 | `device_create`、`output_create`、`get_screen_size`、`layer_create`、`layer_configure`、`commit` |
| `mppd_example_02_layer_properties.c` | 用属性接口逐项配置图层，并演示隐藏/恢复 | `set_property`、`unset_property` |
| `mppd_example_03_dual_layer_blend.c` | NV12 45° 斜条纹背景 + 半透明 ARGB 窗口，图层叠加与 alpha 混合原型 | 多图层、`zpos`、像素 alpha、NV12/ARGB 格式 |
| `mppd_example_04_double_buffer.c` | 静止方块在红/绿两块 buffer 间交替（50 帧，每帧停 150 ms），演示双缓冲帧循环 | `add_mpp_buf`、`layer_configure`、`commit`、`remove_mpp_buf` |
| `mppd_example_05_async_eventfd.c` | 异步提交，用 eventfd 等待完成 | `commit_async`、`eventfd_status`、`eventfd_wait` |
| `mppd_example_06_async_callback.c` | 异步提交，用回调通知完成 | `commit_async_cb` |
| `mppd_example_07_multi_output.c` | 两块屏各显示一种颜色 | `get_crtc_id`、多个 output/layer、按 output 提交 |

建议阅读顺序就是文件编号顺序。01 → 03 覆盖"配置和显示"，04 覆盖"连续帧"，
05 → 06 覆盖"不阻塞的提交"，07 覆盖"多屏"。

## 4. 运行

所有例程接受一个可选参数：

```bash
./mppd_example_01_hello_layer                     # 自动检测模式
./mppd_example_01_hello_layer /dev/dri/card0      # DIRECT
./mppd_example_01_hello_layer /tmp/mpp_disp_server.sock   # IPC
```

IPC 模式需要先启动服务端：

```bash
mpp_disp_server &
```

运行前提：

| 依赖 | 说明 |
|---|---|
| DRM 设备 | DIRECT 模式需要 `/dev/dri/card0` |
| DMA-BUF heap | `/dev/dma_heap/mpp`，`dmabuf_device_open()` 使用 |
| 显示输出 | 对应 CRTC 已在设备树中启用并有时序 |
| 两块屏 | 仅 `07_multi_output` 需要 |

## 5. 拷贝到自己工程时注意

1. 例程只 include `mpp_disp.h`、`dma_allocator.h`（03 另需 `<drm/artinchip_drm.h>` 取像素 alpha 模式常量），不依赖本目录的其他文件。
2. `example_alloc_argb()` / `example_alloc_nv12()` 只是为了生成测试图案。
   实际应用中，你的 buffer 通常来自解码器、摄像头或 GUI 框架，只需要填好
   `struct mpp_buf` 的 `fd[]`、`size`、`format`、`stride[]`。
3. 图层配置有两种方式：
   - `mpp_disp_layer_configure()`：一次设置 buffer、几何、zpos、混合模式。
   - `mpp_disp_layer_set_property()`：逐项设置，适合只改一个字段的热路径。
   注意先设置 `MPP_BUF`，再设置 `SRC_*`，因为设置 buffer 会按 buffer 尺寸重置源裁剪。
4. 同一个 output 同时只允许一个提交在途。同步 `mpp_disp_commit()` 和两种异步提交
   共用这个限制；不同 output 互不影响。
5. 一个 output 最多 16 个虚拟图层（4 组 × 4 窗口），实际能同屏显示的层数由硬件
   分组和格式/缩放约束决定，规划失败时 `commit` 返回 `-ENOSPC`。

## 6. 常见问题

| 现象 | 可能原因 / 处理 |
|---|---|
| `failed to create device` | DRM 节点不存在或 IPC socket 不可达；确认驱动已加载 |
| `dmabuf_device_open failed` | `/dev/dma_heap/mpp` 不存在，检查内核 DMA heap 配置 |
| 提交成功但画面不出 | 屏幕时序未配置、CRTC 未绑定，或图层被其他层完全遮挡 |
| IPC 连接失败 | 先启动 `mpp_disp_server`，确认 socket 路径存在 |
| `07_multi_output` 返回 2 | 板上可用 CRTC 少于两个（`-ENOENT`） |
| `commit failed: No space left on device` | 图层组合超出硬件分组能力，减少图层或统一格式/缩放 |

## 7. 修订历史

| 版本 | 日期 | 说明 |
|---|---|---|
| V0.1 | 2026-10-29 | 初版：7 个单文件例程，覆盖对象模型、属性接口、多图层、帧循环、两种异步通知与多屏。 |
