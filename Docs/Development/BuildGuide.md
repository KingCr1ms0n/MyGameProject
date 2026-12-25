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

WASD/方向键移动相机，Q/E 升降，按住鼠标左键或右键拖动转视角；关闭窗口退出。Resize、最小化/恢复应无异常。

## 依赖更新

GoogleTest 以源码形式固定在 `ThirdParty/googletest-1.17.0`。升级版本时需同步更新本目录、
`CMakeLists.txt` 与 `README.md` 的依赖表。

Stage 3 的集成测试使用 Windows SDK 自带的 `dxc.exe`（自动查找 `D:\Windows Kits\10\bin\10.0.26100.0\x64`）
编译 `Tests/IntegrationTests/Shaders/RHIStage3Test.hlsl`，产物写入 `Build/vs2026-debug/Generated/`。
该着色器仅用于测试 PSO 创建。

引擎着色器 `Engine/Renderer/Shaders/Basic.hlsl` 与 `PBR.hlsl` 在构建时复制到 `Build/<preset>/Shaders/`，
运行时由 `ShaderCompiler` 通过 `dxcompiler.dll`（优先 CMake 探测到的 Windows SDK 路径，回退 `LoadLibrary("dxcompiler.dll")`）动态编译。
`Renderer::Initialize()` 默认使用 `AETHER_BASIC_SHADER_PATH` 与 `AETHER_PBR_SHADER_PATH`，可在调用时显式覆盖。
