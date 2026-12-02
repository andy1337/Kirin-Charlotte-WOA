# 源码集成与外部依赖

本次 GitHub 快照按维护者要求不分发测试和工具，包括构建辅助脚本、本地自检实验、刷写与安装工具。
历史归档中的测试结果不等于本仓库具备可直接运行的测试入口。

## UEFI / ACPI

固定上游与依赖提交见 `uefi/UPSTREAM.json`。使用干净的固定上游，检查并应用
`patches/mu-silicium-bky.patch`，再按相对路径复制 `uefi/overlay/Platforms/Huawei` 和
`uefi/overlay/Silicon/Huawei`。按上游规定初始化依赖并构建。
ACPI AML 需由 ASL 重新生成；生成工具不在本快照中。

## Windows 驱动

ARM64 驱动需要合法取得的 Windows SDK / WDK 和相应编译器、导入库。
保留的项目与 INF 不代表已经签名、可加载或实机验证；本仓库不提供安装流程。

## 未分发输入

无线固件、厂商初始化/校准及 SmartPA ODM 调音表、Windows 原始内核/PDB/指令窗口、
SDK/WDK、私钥和设备日志不分发。对应加载及守卫逻辑保留，但部分构建依赖仍需自行准备。
公开配置为合成标识，须按设备重新核验，不能放宽失败关闭保护。
