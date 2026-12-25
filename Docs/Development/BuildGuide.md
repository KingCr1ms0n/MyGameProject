# Build guide

所有构建目录、CMake 下载缓存与临时文件都限制在 `F:\SmartCpp\AetherEngine\Build`。
`CMakePresets.json` 已把 `TMP`/`TEMP` 指向 `${sourceDir}/Build/Temp`。

## 配置

```powershell
cd F:\SmartCpp\AetherEngine
cmake --preset vs2026-debug
```

生成 Visual Studio 2026 工程：`Build/vs2026-debug/AetherEngine.sln`。

## 编译

```powershell
cmake --build --preset vs2026-debug
```

## 测试

```powershell
ctest --preset vs2026-debug --output-on-failure
```

## 运行

```powershell
.\Build\vs2026-debug\Debug\AetherEditor.exe
.\Build\vs2026-debug\Debug\AetherRuntime.exe
```

Esc 或关闭窗口退出；Resize、最小化/恢复应无异常。

## 依赖更新

GoogleTest 以源码形式固定在 `ThirdParty/googletest-1.17.0`。升级版本时需同步更新本目录、
`CMakeLists.txt` 与 `README.md` 的依赖表。
