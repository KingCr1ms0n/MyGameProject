# RENDER-AUDIT-FIX-001 — 修改前后材质对照截图说明

固定条件：球体网格、相机 `(0,0,-3.1)` / `LookAt(0,0,0)` / `FOV 55°`、方向光 `(-0.55,-0.62,0.56)`、HDR + ACES、Exposure=1.0、关闭阴影与后处理。  
工具：`AetherPBRMaterialCapture`（`Tools/PBRMaterialCapture/main.cpp`）。

| 用例 | 材质组合 | 修复前（`Before/`） | 修复后（`After/`） | 观察到的变化 |
|---|---|---|---|---|
| 01 | 仅 BaseColor | `01_basecolor_deferred.png` / `_forward.png` | 同名 | 棋盘格基础色保持正确，受光一致 |
| 02 | BaseColor + Normal | `02_basecolor_normal_deferred.png` | 同名 | 法线扰动生效，明暗与高光轮廓变化 |
| 03 | BaseColor + Metallic-Roughness | `03_basecolor_mr_deferred.png` | 同名 | **修复前与 01 相同**；修复后 MR.G=38 使高光收窄、镜面增强 |
| 04 | BaseColor + Normal + MR | `04_basecolor_normal_mr_deferred.png` | 同名 | **修复前与 02 相同**；修复后叠加法线扰动 + 锐利高光 |
| 05 | 完整 ORM（R=AO,G=Rough,B=Metal）+ Emissive | `05_full_orm_emissive_deferred.png` | 同名 | **修复前与 02 相同（无自发光）**；修复后呈现金色自发光 HDR 高亮与金属镜面 |
| 06 | BaseColor + Emissive | `06_emissive_deferred.png` | 同名 | **修复前与 01 相同**；修复后呈现自发光 HDR 高亮 |

## 关键对照图像

- 修复前：`Compare/Before/05_full_orm_emissive_deferred.png`（仅灰暗棋盘格，无自发光）
- 修复后：`Compare/After/05_full_orm_emissive_deferred.png`（金色自发光 + 镜面高光）
- 修复前：`Compare/Before/04_basecolor_normal_mr_deferred.png`（无 MR 高光）
- 修复后：`Compare/After/04_basecolor_normal_mr_deferred.png`（明显高光与法线扰动）

每个用例同时提供 `_forward.png` 与 `_deferred.png`，可直接目视比较两条路径一致性；数值结果见 `GPUIntegrationTestReport.md` 第 3 节（MeanAbsDiff 0.004–0.017）。
