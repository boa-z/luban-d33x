# aic_screen_ctl — 屏幕 ESD 监控模块

## 一、概述

`aic_screen_ctl` 是一个基于 LVGL 定时器的屏幕 ESD（静电放电）监控模块。它通过 sysfs 节点周期性读取 DSI 面板状态，检测到异常值时触发显示复位，实现 ESD 导致屏幕异常的自动恢复。

### 核心特点

- 乒乓状态机，适配 DSI 异步读操作的硬件特性
- 宏驱动配置，无运行时解析开销
- LVGL 定时器集成，周期可配
- 通过 `LV_AIC_SCREEN_CTL` 宏实现编译期开关

### 需要的文件

| 文件                | 说明                       |
|---------------------|----------------------------|
| `aic_screen_ctl.h`  | 头文件，含所有配置宏及 API 声明 |
| `aic_screen_ctl.c`  | 源文件，含状态机及 sysfs 操作实现 |

### 接入方式

将两个文件复制到工程对应目录并加入编译，在主 UI 初始化函数中调用 `screen_ctl_init()`：

```c
#include "aic_screen_ctl.h"

void your_ui_init(void)
{
    // ... 其他 UI 初始化 ...

#ifdef LV_AIC_SCREEN_CTL
    screen_ctl_init();
#endif
}
```

**编译开关**：`aic_screen_ctl.h` 中定义 `LV_AIC_SCREEN_CTL` 即启用；注释掉则所有 API 退化为空函数，零开销。

### 驱动依赖

| sysfs 节点                                                 | 操作        | 用途             |
|------------------------------------------------------------|-------------|------------------|
| `/sys/devices/platform/soc/18a00000.de/debug/dsi_read`     | 先写后读    | 触发并获取 DCS 读结果 |
| `/sys/devices/platform/soc/soc:display-fb/debug/reset`     | 写 `"1\n"`  | 触发屏幕复位       |

---

## 二、配置指南

### 2.1 参数一览

所有可配参数集中在 `aic_screen_ctl.h`，

**面板参数：**

| 宏                    | 示例   | 说明                                                         |
|------------------------|--------|--------------------------------------------------------------|
| `ESD_CHECK_PERIOD_MS`  | `100`  | 定时器回调周期（毫秒），实际检测间隔 = 2×。建议范围 100~500。     |
| `DSI_DCS_CMD_VAL`      | `0xc`  | 发给面板的 DCS 读命令。`0x0c`(扫描线)、`0x0a`(电源模式)、`0x04`(显示ID) 或面板自定义。 |
| `DSI_EXPECTED_VAL`     | `0x0`  | 面板对该 DCS 命令的正常回读值，由面板 datasheet 确定。              |

### 2.3 新面板移植步骤

1. **确定 DCS 读命令**：查阅面板数据手册，确认可读寄存器和返回值，常见寄存器如下：

   | DCS 命令            | Hex 值  | 返回内容                  |
   |---------------------|---------|---------------------------|
   | `READ_DDB_START`    | `0xA1`  | MIPI DDB 起始地址          |
   | `GET_POWER_MODE`    | `0x0A`  | 电源模式（1 字节）          |
   | `GET_DISPLAY_ID`    | `0x04`  | 显示 ID（3 字节）          |
   | 面板自定义          | 视情况  | 查阅数据手册                |

2. **修改配置**：
   ```c
   #define DSI_DCS_CMD_VAL     0x??   // DCS 命令
   #define DSI_EXPECTED_VAL     ???    // 实测正常值
   #define ESD_CHECK_PERIOD_MS  200   // 按需调整
   ```
3. **编译验证**：编译烧录，shell 测试 + ESD 注入验证

### 2.2 选择 DSI_EXPECTED_VAL 的注意事项

- **静态寄存器**（如电源模式）：值固定，直接填入
- **动态寄存器**（如扫描线）：值持续变化，不适合精确比对，建议在 `screen_monitor_cb()` 中改用范围判断或掩码匹配
- **偶发抖动**：增加连续异常计数器，连续 N 次才触发复位，避免误报

---

## 三、调试指南

### 3.1 Shell 手动测试

在使能监控模块前，先在目标板验证 DCS 命令是否正常工作：

```sh
# 1. 触发 DCS 读
echo 0xc > /sys/devices/platform/soc/18a00000.de/debug/dsi_read

# 2. 回读结果（需等待至少 1 帧，60Hz 下约 17ms）
cat /sys/devices/platform/soc/18a00000.de/debug/dsi_read
# 示例输出: 156  (十进制)

# 3. 测试复位（仅屏幕卡死时使用）
echo 1 > /sys/devices/platform/soc/soc:display-fb/debug/reset
```

将步骤 2 的输出填入 `DSI_EXPECTED_VAL`。

---

## 四、设计说明

### 4.1 乒乓状态机

DSI 读操作是异步的：`write()` sysfs 仅在内核驱动中设置标志位，实际的 MIPI DCS 读命令由 DE 驱动在**下一个 V_BLANK 中断**中发出。因此需要两拍完成一次检测：

```
第 N 拍:   TRIGGER → write(DSI_DCS_CMD_STR) → 切到 READ
第 N+1 拍: READ    → read() → 与预期值比对   → 切回 TRIGGER
                       │
                       └── 异常 → write(reset 节点)
```

实际检测间隔 = `ESD_CHECK_PERIOD_MS × 2`。

### 4.2 内核驱动调用链

```
用户态 write ──→ dsi_read_store()              (aic_de.c)
                  └→ spin_lock → 存值 → spin_unlock

V_BLANK ISR  ──→ aic_de_handler()              (aic_de.c)
                  └→ aic_dsi_write()            (aic_dsi.c)
                       └→ dsi_cmd_wr()          (dsi_hw_v1.0.c)
                            └→ 寄存器写入 DSI 控制器 → 面板

用户态 read  ──→ dsi_read_show()               (aic_de.c)
                  └→ aic_dsi_read()             (aic_dsi.c)
                       └→ readl(DSI_GEN_PD_CFG) → 返回结果
```

### 4.3 模块结构

```
aic_screen_ctl.h      宏配置 + API 声明
aic_screen_ctl.c
  ├── sysfs_write()         通用 sysfs 写入 helper
  ├── sysfs_read_int()      通用 sysfs 读整数 helper（单值）
  ├── sysfs_read_ints()     通用 sysfs 读多整数 helper（多值）
  ├── screen_monitor_cb()   乒乓状态机定时器回调
  └── screen_ctl_init()     初始化入口（创建 lv_timer）
```

---

## 五、扩展指南：读取多个寄存器值

当单个 DCS 寄存器不足以判断屏幕状态时（例如需要同时检查电源模式 + 错误标志 + 显示 ID），需要读取多个值。本章介绍驱动和用户态如何配合实现多值读取。

### 5.1 适用场景

| 场景 | 说明 |
|------|------|
| 单次 DCS 读返回多字节 | 如 `GET_DISPLAY_ID`(0x04) 返回 3 字节，驱动需将各 byte 分别上报 |

### 5.2 用户态 API

`sysfs_read_ints()` 已内置在 `aic_screen_ctl.c` 中，无需额外引入：

```c
static int sysfs_read_ints(const char *path, long *vals, int max_n);
```

- **`path`**：sysfs 节点路径
- **`vals`**：输出数组，调用者分配
- **`max_n`**：`vals` 的最大容量
- **返回值**：实际解析到的数值个数，失败返回 -1

**解析规则**：以空格为分隔符，自动跳过连续空格，支持十进制（`156`）和十六进制（`0x9c`）。

### 5.3 驱动配合修改

驱动侧    `linux-5.10/drivers/video/artinchip/disp/aic_dsi.c` 的 `dsi_read_show()` 需要将多个值以空格分隔输出。以同时上报电源模式和错误状态为例：

**修改前**（单值）：

```c
// aic_de.c — dsi_read_show()
static ssize_t dsi_read_show(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    u32 val;
    val = aic_dsi_read();
    return sprintf(buf, "%d\n", val);
}
```

**修改后**（多值，空格分隔）：

```c
static ssize_t dsi_read_show(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    u32 raw[2];
    int i;

    for (i = 0; i < 2; i++)
        raw[i] = aic_dsi_read();

    return sprintf(buf, "%d %d\n", raw[0], raw[1]);
}
```

**关键原则**：

1. 上报的数据始终以空格分隔，`\n` 结尾

### 5.4 用户态使用示例

在 `screen_monitor_cb()` 中使用 `sysfs_read_ints()` 替代 `sysfs_read_int()`：

```c
#define DSI_VAL_COUNT        2
#define DSI_EXPECTED_POWER   0x9c
#define DSI_EXPECTED_ERR     0x00

static void screen_monitor_cb(lv_timer_t *timer)
{
    static int state = ESD_STATE_TRIGGER;
    long vals[DSI_VAL_COUNT] = {0};

    switch (state) {

    case ESD_STATE_TRIGGER:
        if (sysfs_write(DSI_READ_PATH, DSI_DCS_CMD_STR) == 0)
            state = ESD_STATE_READ;
        break;

    case ESD_STATE_READ:
        if (sysfs_read_ints(DSI_READ_PATH, vals, DSI_VAL_COUNT) != DSI_VAL_COUNT)
            break;

        if (vals[0] != DSI_EXPECTED_POWER || vals[1] != DSI_EXPECTED_ERR) {
            LV_LOG_WARN("ESD: abnormal power=%ld err=%ld, reset", vals[0], vals[1]);
            sysfs_write(DISP_RESET_PATH, "1\n");
        }
        state = ESD_STATE_TRIGGER;
        break;
    }
}
```

### 5.5 验证

驱动修改后，在 shell 中确认多值输出：

```sh
echo 0x0a > /sys/devices/platform/soc/18a00000.de/debug/dsi_read
cat /sys/devices/platform/soc/18a00000.de/debug/dsi_read
# 期望输出: 156 0
#           ↑   ↑
#       val0  val1
```

---

## 六、FAQ

**Q1: 如何禁用 ESD 监控？**

注释 `aic_screen_ctl.h` 中的 `#define LV_AIC_SCREEN_CTL`，重新编译即可。所有 API 退化为空函数，不影响固件行为。

**Q2: 检测周期设多少合适？**

建议 200ms（有效间隔 400ms）。ESD 恢复不需要毫秒级响应，周期过短只会增加系统调用频率。

**Q3: 回读数据为 0 并且报错**

提高 LP 速率，增加接口内部采样频率，推荐 18000000，在 board.dts 中配置

```
&dsi0 {
	lp-clock-rates = <18000000>;
};
```

**Q4: DSI_DCS_CMD_VAL 可以写十进制吗？**

可以，但建议保持 `0x` 十六进制格式，与面板数据手册一致，便于对照。`STR()` 宏会原样保留 `0x` 前缀。

**Q5: 复位后需要重新初始化 LVGL 画面吗？**

不需要。`echo 1 > .../reset` 触发的是显示控制器硬件复位，LVGL 帧缓冲内容不受影响，下一帧会自动刷新到屏幕。

**Q6: 多个 DCS 寄存器需要读取怎么办？**

使用 `sysfs_read_ints()` 配合驱动空格分隔多值输出，详见「五、扩展指南」。

**Q7: boot 阶段调用 screen_ctl_init() 会导致 panic 吗？**

不会。`screen_ctl_init()` 仅创建 LVGL 定时器，定时器回调中的 sysfs 操作不会在中断上下文中休眠。如遇 kernel panic，通常为驱动侧中断上下文 bug（参考 §4.2 中 V_BLANK ISR 调用链），需检查 DSI/DE 驱动。
