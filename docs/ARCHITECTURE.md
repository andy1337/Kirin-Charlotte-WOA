# 架构与源码布局

## 平台范围

目标设备为 Huawei MatePad Air 2024（BKY，Kirin T90）。本仓库保留适配源码与可审查的接口边界，不把私有工作目录、设备镜像或某次运行日志作为公共架构的一部分。

```text
固定 Mu-Silicium 上游 + patches/ + uefi/overlay/
                     │
             UEFI 平台初始化/引导交接
                     │
                ACPI ASL 描述
                     │
           Windows ARM64 开发/测试驱动
                     │
       组件协议、状态机与宿主合成回归测试
```

此图描述预期集成关系，不表示这些层已在 Windows 或真实设备端到端连通。

## 规范驱动组

| 目录 | 源码关注点（非功能完成声明） |
| --- | --- |
| `drivers/bky-audio/` | 音频适配、认证/安全世界接口、TEE 队列与 Windows 调度/泵送开发 |
| `drivers/bky-battery/` | 电池状态、测量与 Windows 电池接口适配 |
| `drivers/bky-bluetooth/` | 蓝牙传输与协议适配 |
| `drivers/bky-charger/` | 充电器、协议、供电状态和相关硬件接口 |
| `drivers/bky-connectivity/` | 平台连接、共享传输及相关基础逻辑 |
| `drivers/bky-display/` | 基础显示驱动适配、资源解析及像素处理 |
| `drivers/bky-sensors/` | 传感器/平台接口适配 |
| `drivers/bky-touch/` | 触摸采集、追踪与输入适配 |
| `drivers/bky-ufs/` | 存储传输、请求与策略适配 |
| `drivers/bky-wifi/` | Wi-Fi 协议、状态机与驱动适配 |

上述是公开树的十个规范分组。阶段源码合并不增加“已完成设备”的计数，也不把实验产物当作规范驱动的稳定发布。

## UEFI、补丁与 ACPI

- `uefi/overlay/` 保存相对于上游源码根目录的 Huawei 平台和 Kirin Silicon 适配源码。
- `patches/` 保存固定 Mu-Silicium 基线上的修改，特别包括已跟踪的 Samsung USB 与 Silicium SEC 修复。这些文件虽然不在 Huawei 目录，也属于适配闭包，不能遗漏。
- Huawei 覆盖层原本位于上游工作树的未跟踪目录，必须单独纳入源码清单；单独的已跟踪 diff 不完整。
- `acpi/` 保存 ASL。ACPI 负责固件/OS 的资源与设备描述；ASL 静态检查不是 Windows 枚举、驱动绑定或电源管理验证。
- 固件数组不在公开树中。生成的头文件中若包含固件字节载荷，仍作为外部依赖排除；只保留可公开的接口、加载逻辑或生成器源码（如具备明确许可）。

固定上游为 `https://github.com/Project-Silicium/Mu-Silicium.git` 的 `8471e47f5248ebbffc2e6196b683204163efe155`。具体准备步骤见 [REPRODUCE.md](../REPRODUCE.md)。

## 音频阶段边界

音频 TEE 相关代码分层处理协议/消息、队列/池、通知/事件、调度器和 Windows pump。宿主 mock 允许检查状态推进、失败退出、记账及线程寿命等逻辑；它不建立真实安全世界传输，也不证明 Windows 内核同步契约。

`experiments/audio-local-thread/` 保留隔离的本地线程实验，不作为正式音频端点、设备服务或生产驱动发布。TEE/scheduler/pump 的阶段端点尚不具备完整音频功能；没有由这些宿主测试证明的 DSP、SmartPA、播放或录音闭环。

## 内核兼容配置

`profiles/kernel3231/` 隔离 3231 的 RAM/CPU 七指令字兼容实验及其守卫，避免把版本专用机制误认为通用内核适配。严格身份匹配、指令窗口检查、内存映射范围及拒绝混合/未知状态是安全边界，不应为追求启动而绕过。

2307 为独立的历史路径。其既有硬件测试不能迁移为 3231 的启动证据；3231 阶段性宿主测试和指令仿真仍不替代 Windows 启动验证。

## 工具与测试

`tools/` 和 `tests/` 的公开集合应可在无设备访问的环境下进行源码审查与选定宿主回归。`verify-source-tree.py` 和 `run-public-tests.py` 是统一检查入口，不承担安装、刷写或恢复设备功能。

公开测试使用合成输入或明确可再分发输入；需要专有固件、stock kernel/PDB 或 WDK 的检查必须显式区分外部依赖，不能依赖隐含个人路径。组件许可随源码保留；对显示样例及派生代码尤其不可把现有 MS-PL 误改为 MIT。
