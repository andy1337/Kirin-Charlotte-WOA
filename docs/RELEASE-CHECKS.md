> 当前 GitHub 快照不包含测试、工具及本地自检实验；历史验证说明不是可运行入口。

# Source release checks

- Portable test suite: 21 methods passed under host mocks and ASan/UBSan. This is not Windows/hardware verification.
- Exporter: 8 synthetic tests passed.
- Pinned upstream patch: git apply --check passed for all 10 modified base files, retaining their original line endings.
- Source-only inventory and content/secret-pattern scan passed after removal of legacy credential-coupled PE/signing workflows. No scanner guarantees absence of every possible secret.
- No GitHub upload, commit or device operation was performed for this export.
- The repository intentionally omits proprietary firmware, Windows image/byte-window data, SDK/WDK files, original device reports, signing material and build outputs.
- Source identities in public copies are synthetic. No ready-to-flash binaries or successful Windows reinstall result is claimed.
