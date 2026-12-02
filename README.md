# Huawei MatePad Air 2024 / Kirin 9000s家族Windows on ARM

Huawei MatePad Air 2024 / BKY（Kirin T90 / Charlotte）Windows on ARM 适配源码。
本仓库仅收录驱动、UEFI 平台覆盖层、ACPI、上游补丁和技术文档；**不包含测试、工具、安装器或可刷写二进制**。

## 目录

- `drivers/`：音频、电池、蓝牙、充电、连接性、显示、传感器、触控、UFS、Wi-Fi 源码。
- `uefi/overlay/`：BKY 平台、BootShim 和 Kirin UEFI 适配。
- `acpi/`：七份 ACPI ASL。
- `patches/`：固定 Mu-Silicium 上游版本的 USB / SEC 修改。
- `profiles/`：精确内核版本的兼容源码及限制。
- `docs/`、`LICENSES/`：架构、状态、依赖、来源和混合许可证说明。
- `SOURCE-MANIFEST.json`：本次源码快照逐文件 SHA256。

## UEFI 集成

上游：<https://github.com/Project-Silicium/Mu-Silicium.git>，固定提交
`8471e47f5248ebbffc2e6196b683204163efe155`。

在干净的对应上游源码中先检查并应用 `patches/mu-silicium-bky.patch`，再按相对路径合入
`uefi/overlay/Platforms/Huawei` 与 `uefi/overlay/Silicon/Huawei`。
覆盖层同时保留了补丁涉及文件的快照；不要重复应用同一修改。
构建依照上游约定，外部依赖见 [REPRODUCE.md](REPRODUCE.md)。

## 状态与边界

这是开发研究源码，不是官方支持或即装即用的 WOA 发行版。组件存在不代表功能完成。
音频 TEE / 队列 / scheduler / pump 实现仍缺真实平台所有权交接、DSP 可信加载和完整 ACX 音频端点；
不能据此声称扬声器、麦克风可用。3231 内核兼容源码为实验候选，主机验证不等于实机成功。
历史测试及工具不随本仓库分发，重装完成或 OOBE 成功也未在此声明。

私有设备标识已在公开副本中替换为合成配置，必须按目标设备重新核验，不能直接刷入。
固件、Windows 镜像/原始指令窗口、WDK/SDK、签名私钥、密码和设备日志不在仓库中。
缺失的原厂参数表和生成输入必须由使用者合法取得，不得用空数组冒充。

## 许可

保留每个组件的 SPDX 与版权信息；本仓库不是统一许可。
显示驱动保留 MS-PL，其余按文件的 GPL-2.0-only、MIT、BSD 等声明处理。
发布前仍需阅读 [公开边界](docs/PUBLICATION-BOUNDARY.md) 和
[来源许可复核](LICENSES/PROVENANCE-REVIEW.md)。

Source-only WOA adaptation repository. Tests, tools, private material and binaries are intentionally excluded.
