> 当前 GitHub 快照不包含测试、工具及本地自检实验；历史验证说明不是可运行入口。

# External inputs not distributed

- Obtain the pinned Mu-Silicium modules separately. No upstream checkout or Git history is embedded.
- Obtain Windows SDK/WDK using their original distribution terms. Tool paths in historical build scripts need local provisioning.
- Radio payloads, cold-init/customization tables and SmartPA ODM tuning are omitted; their algorithm/loader source remains.
- ACPI AML includes are regenerated from the seven ASL sources with iasl and the existing host build logic.
- Windows kernel guard includes must be generated from your own exact licensed kernel and matching symbols; the original instruction-window arrays are excluded.
- Public device identities are synthetic and fail closed against a real target. Provision a reviewed device configuration before building or deploying.
- Vendor-oracle tests require separately obtained matching GPL reference sources and are not part of the portable test entry.

This is a source adaptation archive, not an installable firmware/driver package or a claim that every historical script is turnkey. No automatic device writes are part of the supported public workflow.
