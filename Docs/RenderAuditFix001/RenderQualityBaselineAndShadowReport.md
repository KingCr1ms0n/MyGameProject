# RENDER-AUDIT-FIX-001 — 中性画质基线与阴影规则核查报告

## 1. 独立中性画质配置 `RenderQualityBaseline.json`

新建 `RenderQualityBaseline.json`，**不覆盖**原有 `GameProject.json` 的 Cinematic 预设。关键参数：

| 参数 | 值 |
|---|---|
| `deferred` / `hdr` / `pbr` | `true` / `true` / `true` |
| `shadows` / `cascadeShadows` | `true` / `true` |
| `taa` | `false` |
| `ssao` | `false` |
| `bloom` | `false` |
| `volumetricFog` / `atmosphere` | `false` / `false` |
| `motionBlur` / `depthOfField` / `sunShafts` | `false` / `false` / `false` |
| `rayTracing` / `globalIllumination` | `false` / `false` |
| `colorGrading`（`contrast` / `saturation` / `temperature` / `filmicContrast`） | `1.0` / `1.0` / `0.0` / `0.0` |
| `toneMapping` / `toneMappingMode` | `true` / `1`（ACES） |
| `exposure` | `0.85`（中性基准，通过 GPU 测试确定） |
| `gamma` | `2.2` |
| `ambientFillStrength` | `0.0` |

`Runtime/Game/RenderConfig`、`Runtime/Game/GameConfig.cpp`、`Runtime/Main/main.cpp`、`Demo001/Source/Main/main.cpp` 增加 `pbr` 开关与 `--pbr=0/1` 命令行支持，并把 `SetPBREnabled` / `SetDirectionalLightCastsShadow` 接入渲染配置链。

## 2. 阴影配置冲突核查

### 2.1 原冲突

- `Content/Scenes/ManorEstate.scene.json` 中 `SunLight.light.castShadow = false`
- `GameProject.json` 中 `render.cascadeShadows = true`（`RenderQualityBaseline.json` 亦为 `true`）

修复前 `SceneRenderer::BuildFrame` 未按主方向光选择规则控制 `PrepareShadowPass` / `RenderShadowPass`，导致 CSM 配置与场景主太阳光不一致。

### 2.2 修复

1. **场景配置**：`ManorEstate.scene.json` 中 `SunLight.light.castShadow` 改为 `true`。
2. **主方向光选择规则**（`SceneRenderer::BuildFrame`）：
   - 优先选择场景中第一个 `LightType == Directional && CastShadow == true` 的光源作为主方向光，`PrimaryDirectionalCastsShadow = true`。
   - 若不存在投射阴影的方向光，则退回第一个方向光，并设 `PrimaryDirectionalCastsShadow = false`，同时禁用方向光阴影通道（避免误投阴影）。
   - 没有方向光时 `PrimaryDirectionalCastsShadow = false`。
3. **阴影投射规则**：`MeshRendererComponent::CastShadow` 写入 `RenderItem::CastShadow`（默认 `true`）；`Renderer::RenderShadowPass::drawCasters` 跳过 `!item.CastShadow` 的物体。
4. **Shadow Pass 调用链**：
   ```
   main.cpp / Demo001 main.cpp
     → m_renderer.SetDirectionalLightCastsShadow(frame.PrimaryDirectionalCastsShadow)
     → SceneRenderer::BuildFrame(world, frame)
     → Renderer::RenderFrameToTarget / Render
        → PrepareShadowPass（m_directionalLightCastsShadow 门控 CSM / 单方向光阴影）
        → RenderShadowPass（m_directionalLightCastsShadow 门控 + item.CastShadow 过滤）
   ```

### 2.3 测试

`PBRTextureChainShadow.ManorEstateSunLightMatchesCascadeShadowConfig` 验证：

- `GameProject.json` 的 `cascadeShadows == true`
- `SceneSerializer::LoadFromFile` 加载 `ManorEstate.scene.json` 后 `SunLight.CastShadow == true`
- `SceneRenderer::BuildFrame` 输出 `frame.PrimaryDirectionalCastsShadow == true`
- `frame.Items.front().CastShadow == true`
