# Android 动态注入修复

分支：`android-injection`，上游基线：v1.6.5（`main` 保持作者原版源码未修改）。
2026-12-31 已同步上游至 v1.6.5，并将 Android 动态注入兼容修复迁移到独立分支。

原版通过 `dlopen("libil2cpp.so", RTLD_NOLOAD | RTLD_NOW)` 获取 IL2CPP。
通过 ZygiskFrida 注入的库可能位于另一个 Android linker namespace，导致游戏已加载 IL2CPP 后仍找不到句柄。

修复保留原有 dlopen/dlsym 路径；获取不到句柄时，使用 `dl_iterate_phdr` 找到已加载的
libil2cpp，读取其 ELF64 动态导出表，兼容 SysV / GNU hash。成功后缓存 API，避免反复获取句柄。
该路径仅用于 Android，初始化超时会区分 API 解析失败和运行时未就绪。

## 编译

```powershell
powershell -ExecutionPolicy Bypass -File .\build_android.ps1
# 也可以指定工具链
powershell -ExecutionPolicy Bypass -File .\build_android.ps1 -LlvmDir F:\LLVM\bin
```

首次构建按 assets/fonts/README.md 准备字体。本机已准备完成。
当前产物：`out/android/libPhiMeMod.so`。动态注入使用这个文件。
`out/android/libmain.so` 是改包加载器。

## 设备回归测试

```powershell
powershell -ExecutionPolicy Bypass -File .\tests\build_android_elf_test.ps1 -Serial PJ696HEY9DNRLFFQ
```

测试需要 Android NDK；默认使用本机安装的 25.2.9519653，可通过 `-NdkDir` 指定。
测试将独立样例推送到 `/data/local/tmp/phime-elf-test`，验证三种 hash 格式、函数/数据导出、
未定义导入、缺失符号和缺失模块。

## 已连接设备验证

以下为 1.0.1 修复版的历史验证；1.3.2 构建时没有连接设备，尚未设备复测。
OPPO PGJM10，Android 13，Phigros 4.0.1.2，通过原有 ZygiskFrida 配置注入。
修复版已完成初始化，日志记录全部模块安装成功、每帧回调注册和首次欢迎界面显示。
原始注入库备份位于设备的
`/data/local/tmp/re.zyg.fri/libPhiMeMod.so.before-fix-20261105`。
