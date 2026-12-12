# fr-face-recognition

面向兼容 C907 Linux 媒体平台的 NV16 VIN/DRM 人脸检测与识别应用，参考输入为 1280x720。`fr-face-recognition` 运行实时显示、YuNet FD 和 SFace FR；`frctl` 操作本地控制接口。

## 构建

源码按职责组织：`app/` 为应用入口（摄像头采集、显示和主流程使用 `ai/common/video` 的公共框架，本应用只提供回调），`inference/` 为推理调度与 worker 通信，`recognition/` 为跟踪和身份队列，`control/` 为控制接口，`storage/` 为 Gallery 持久化，`display/` 为 OSD，`include/` 为共享接口，`assets/` 为模型和 worker。

本 SDK 中先启用 AIC MPP 的 `BR2_PACKAGE_AIC_MPP_ARTVG`，使其向 staging 提供 `artvg.h` 和 `libartvg.so`。该开关在 AIC MPP prebuilt 模式不可用；FR 包不通过 select 绕过该约束，也不改写公共库实现。不满足 ArtVG 或 RV64 LP64D/RVV/T-Head 条件时，FR 菜单不可启用。

沿用接收方已有的兼容 C907 Linux 板级环境，在菜单中启用应用后，按该 SDK 的包构建入口执行。包不依赖具体芯片或板型宏，并要求工具链支持线程：

```sh
make fr-face-recognition
```

本应用调用目标 SDK 已提供的 ArtVG 公共接口，不修改 ArtVG 实现或构建配置。构建前须确保目标 SDK 的 staging 中已有 `artvg.h` 和 `libartvg.so`，且目标 rootfs 会安装运行库。

## 安装布局

- `/usr/local/bin/fr-face-recognition`：主程序
- `/usr/local/bin/frctl`：控制客户端
- `/usr/local/share/fr-face-recognition/`：只读模型、worker 和许可证
- `/tmp/fr-face-recognition/`：socket、推理中间文件和诊断文件
- `/mnt/user/fr-face-recognition/gallery.bin`：存在已挂载的独立用户数据区时的默认 Gallery 状态
- `/var/lib/fr-face-recognition/gallery.bin`：目标系统没有 `/mnt/user` 时的兼容保存位置

应用自动优先使用 `/mnt/user`。该目录一旦存在，就必须是独立、可写且受支持的持久文件系统挂载点，否则应用拒绝启动，绝不把数据误写到同名 rootfs 目录。未提供该目录的通用目标才使用 `/var/lib` 兼容路径。

### 显式独立保存区

通常无需设置 `FR_PERSIST_ROOT`：应用会自动使用已挂载的 `/mnt/user`。该变量仅用于产品定制或测试，设置时只接受**已挂载**的数据区挂载点，例如：

```sh
FR_PERSIST_ROOT=/mnt/user fr-face-recognition -f nv16 -c 1000
```

应用在该挂载点下创建 `0700` 的 `fr-face-recognition` 目录，使用其中的 `gallery.bin`；启动只加载，不覆盖已有库，也不自动迁移默认位置的库。已有子目录必须为 `0700`；损坏或模型指纹不匹配的库仍进入恢复只读模式。

显式模式要求绝对规范路径，不接受 `/`、空值、尾部斜杠、`.`/`..` 或任意路径组件符号链接。通过 `/proc/self/mountinfo`（支持内核路径转义）和 FD 的 mount ID 确认精确独立挂载点；文件系统仅允许 ext2/ext3/ext4、ubifs、jffs2、f2fs、xfs、btrfs，拒绝 tmpfs/ramfs/overlay、网络和其他伪文件系统、只读或不可写目录。保存区还必须与系统根目录具有不同的文件系统设备号；系统目录的 bind mount 不作为独立保存区。文件系统类型校验并不保证介质本身断电可靠。

找不到挂载点或验证失败即拒绝 FR 初始化，**绝不回退到 rootfs 创建保存目录**。应用不负责挂载、分区、格式化、自启动或升级时的数据保留策略，这些由接收方负责。不要以 camera-only 降级运行视为 FR 持久化成功。

运行期间保留挂载点/库目录 FD，保存仍走现有临时文件、fsync、rename、目录 fsync 原子保存流程，使用 FD 锚定路径，避免路径重定向后写入 rootfs。每次控制事务保存前重新检查 mount ID、设备/inode、子目录身份及可写性，失败不发布内存修改；目录 flock 阻止第二个应用实例同时写库。检查后立即发生的卸载竞争不能等同于成功跨重启持久化，但 FD 固定可阻止写入卸载后露出的系统目录。管理员需先停止应用再卸载或替换保存区。

文件替换前失败返回 `SAVE_FAILED`，旧库保持不变。rename 成功后目录 fsync 失败则返回 `SAVE_UNCERTAIN`：文件可能已更新，不能当作回滚。此时内存库转为 `RECOVERY_READ_ONLY`，`STATUS` 的 `gallery_mode` 会明确报告该状态，后续修改返回 `READ_ONLY`。停止应用并排查存储故障后，重新启动加载磁盘库，再用 `LIST` 核对实际身份及 generation；不要直接重试原修改。底层原子保存 API 对此返回 `FR_GALLERY_ERR_UNCERTAIN`。

## 运行

默认通过 `fr-start` 启动（由 `ai/common/scripts/ai-start.in` 生成）：自动向 `test_lvgl`、`mpp_disp_server` 和其他 AI 应用发送 TERM，最多等待 5 秒；未退出则报错，不启动 FR。不强制 KILL。已有 FR 时拒绝重复启动。摄像头默认参数（UYVY8 传感器输出、NV16、1280x720）内置在程序中，无参数即可运行；显式参数原样透传。FR 收到 TERM 或 Ctrl+C 后停止 worker 并退出。启动器使用 `/usr/local/bin/fr-face-recognition`，不依赖调用环境的 `PATH`。退出 FR 不自动恢复演示；直接调用底层 `fr-face-recognition` 不处理显示进程。注册接口不变。

默认参数即参考输入（1280x720）：

```sh
fr-start
fr-start -f nv16 -c 1000
frctl STATUS
frctl LIST
```

FD/FR 初始化失败时主程序默认返回失败，不会把仅摄像头显示当作成功。以下诊断变量只在以 `-DAI_DEBUG=ON` 编译的版本中生效。仅排查摄像头时可显式允许降级：

```sh
FR_ALLOW_CAMERA_ONLY=1 fr-face-recognition -f nv16 -c 1000
```

固定 NV16 回放：

```sh
FR_REPLAY_NV16=/tmp/input.nv16 FR_REPLAY_LOOP=1 fr-face-recognition -f nv16 -c 100
```

成功日志至少应包括 `YuNet/SFace parallel workers enabled`，并且不应出现 `FD/FR initialization failed`。逐帧检测耗时日志默认关闭；仅诊断时设置 `FR_DIAG_FRAME_LOG=1`，日志才持续输出 `faces=`。

## 运行资源

应用的源码、模型、配套 worker、许可证和安装规则均位于本目录及对应 Buildroot 包目录内。CMake 将模型、worker 和许可证统一安装到 `/usr/local/share/fr-face-recognition`；Buildroot 包规则将两个 worker 排除在自动 strip 之外。

当前 FR 输入为单路 NV16，分辨率使用摄像头协商结果（`-w`、`-h` 指定，默认 1280x720）。只在 1280x720 上实测过，其他分辨率未验证。不因媒体拓扑枚举能力而宣称多路或跨格式支持。包安装不改变板级 defconfig、当前 `.config`、设备树、分区或自启动策略。

采集使用 5 个 VIN 缓冲。不旋转时采集缓冲直接交给 DRM 扫描输出（零拷贝），下一帧提交成功后才把上一帧归还 VIN；旋转时由 GE 旋转到两个独立显示缓冲。推理在画框之前先把帧复制到自己的缓冲。正常退出时先停止采集，再关闭显示层，最后释放缓冲；关闭显示层失败时保留缓冲到进程退出。

## HHB 向量运行条件

配套 YuNet/SFace worker 包含实际 RVV 指令，ELF 属性声明 RVV 1.0 及 T-Head 扩展。包使用 SDK 已有的 `BR2_RISCV_ISA_RVV` 和 `BR2_RISCV_ISA_RVXTHEAD` 能力条件，不依赖芯片型号。架构菜单 `RV64GC + V + X` 对应这些能力，但不能凭软件开关让不支持的硬件具备向量能力。

目标 CPU/运行库必须与交付 ELF 的实际执行指令兼容，Linux 必须支持相应向量上下文。只有 V 字母或 LP64D ABI 不足以证明 RVV 版本兼容。主程序 CLI 预筛不代替 worker 推理验证。

## 拓扑和协议

当前 DRM 路径沿用固定的 CRTC、connector、mode 和 plane 枚举选择；未做通用的 connected、encoder/CRTC 路由、possible_crtcs 或 format/modifier 能力筛选。V4L2 stride/sizeimage 与 framebuffer layout 仍需在目标驱动上确认，不能据此声称支持任意 DRM/V4L2 拓扑。

当前设备节点为 `/dev/dri/card0`、`/dev/dma_heap/mpp`，`/dev/media0` 可由已有参数选择。worker 协议为 little-endian 目标原生结构体，头文件用编译期断言固定 24/32 字节头部及 float32。
