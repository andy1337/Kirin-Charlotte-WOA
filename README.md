# BKY · Huawei MatePad Air 2024 / Kirin T90 · Windows on ARM

面向 BKY 平台的 **source-only 适配与研究仓库**：整理 Windows 驱动、UEFI/Mu 适配、ACPI ASL、宿主测试及隔离实验。不是官方产品，不是可直接安装的系统，也不是可用音频或完整 Windows 支持的承诺。

> **当前边界**：Windows 驱动为测试/开发用途，不适用于生产。宿主测试（包括 ASan、模拟调度器与指令仿真）不等于真实硬件验证。最新重装流程尚未完成验证，没有 OOBE 完成证据。请勿据此推断设备已完成 Windows 部署。

## 内容

```text
 drivers/                       十个规范驱动组（含开发阶段源码）
 tools/                         经筛选的源码工具与公开检查入口
 tests/                         宿主回归与合成夹具
 uefi/overlay/                  Huawei 平台与 Kirin UEFI 源码覆盖层
 patches/                       固定上游基线上的补丁，包括 Samsung USB / SEC 修复
 acpi/                          ACPI ASL 源码
 experiments/audio-local-thread/ 隔离的音频本地线程实验
 profiles/kernel3231/           3231 内核兼容实验与保护逻辑
 docs/                          架构、状态、发布边界
```

十个规范驱动目录是 `bky-audio`、`bky-battery`、`bky-bluetooth`、`bky-charger`、`bky-connectivity`、`bky-display`、`bky-sensors`、`bky-touch`、`bky-ufs`、`bky-wifi`。目录存在不代表相应设备功能已完成。阶段性音频 TEE、scheduler、pump 源码纳入对应开发范围，但端点尚不构成功能音频链路。

## 快速开始：只检查源码

从仓库根目录运行以下公开入口；它们不是安装器或刷写器。

```sh
python3 tools/verify-source-tree.py
python3 tools/run-public-tests.py
```

以脚本的实际输出区分通过、失败和外部依赖缺失导致的跳过。此 README 不声称这次公开整理已经执行或通过了全部测试。依赖与手工准备见 [REPRODUCE.md](REPRODUCE.md)。

## UEFI 基线与可复现性

上游为 <https://github.com/Project-Silicium/Mu-Silicium.git>，固定提交为 `8471e47f5248ebbffc2e6196b683204163efe155`。发布不仅包含对上游已跟踪文件的 Samsung USB / SEC 补丁，也包含原工作树未跟踪的 Huawei 平台与 Silicon 覆盖层；只做 `git diff` 无法完整获取适配。

固件字节数组即使以 `.h` / `.inc` 表示，仍是固件内容，不因扩展名变成可公开源码。这些数组和原始固件不随仓库发布。专有固件、Windows SDK/WDK、stock kernel/PDB 等需由使用者在合法授权下自行准备；**没有这些外部依赖，不能声称完整构建可复现**。本仓库不提供自动刷写流程。

## 阅读顺序

- [架构](docs/ARCHITECTURE.md)：组件边界、数据流与覆盖层关系。
- [状态](docs/STATUS.md)：宿主验证、历史硬件记录和未完成事项。
- [公开边界](docs/PUBLICATION-BOUNDARY.md)：遗漏项、隐私、许可与贡献规则。
- [LICENSE](LICENSE)：混合许可说明；不是全仓统一授权。

## 贡献与安全

优先提交可审查的源码补丁和不包含设备信息的合成回归测试。保留现有版权、SPDX、组件许可与失败关闭保护，不以跳过保护或放宽测试来宣称功能完成。不要提交序列号、用户名路径、密码、KDNET 密钥、私钥/证书材料、固件二进制或原始设备日志。

涉及安全问题时，不在公开 issue 中粘贴密钥、个人数据或可直接触发危险设备操作的材料。优先通过托管平台提供的私密安全渠道联系维护者；若无该渠道，先提交不含敏感细节的联系请求。本地源码整理不代表已经上传 GitHub，也不保证后续仓库存在某种托管服务。

## Brief English summary

This is a source-only research and development repository for Windows on ARM on the Huawei MatePad Air 2024 (BKY / Kirin T90). It includes ten driver groups, a pinned Mu-Silicium UEFI overlay and patch set, ACPI ASL, host tests, and isolated audio/kernel experiments. Audio endpoints are not functional audio; host/ASan tests do not establish Windows or hardware correctness. Kernel 3231 seven-word RAM/CPU compatibility guards are experimental and host-tested, not proven Windows boot support. Historical 2307 hardware results are narrow, and the latest reinstall has no completed OOBE verification. Proprietary firmware, SDK/WDK and stock kernel/PDB inputs are not distributed; full reproduction requires externally obtained inputs. Licenses remain component-specific, and this source release is not a legal redistribution guarantee.
