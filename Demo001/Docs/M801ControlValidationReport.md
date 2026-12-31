# M8-01 角色控制专项实测报告（坡度 / 相机碰撞 / 全庄园行走）

日期：2026-12-30
依据：`V2TaskSpec.md` M8-01（WASD、Shift、Space、鼠标相机、滚轮缩放、重力、地面检测、碰撞、斜坡适应、相机碰撞、角色转向 11 项）及 M7 验收「全庄园正常行走、无穿模/浮空/地形碰撞」。

## 一、实测口径与配置

| 项目 | 值 | 来源 |
|---|---|---|
| 场景 | `Content/Demo001/Scenes/Demo001Manor.scene.json`（138 entities / 23 physics bodies） | 真实交付场景 |
| 地形查询 | `SceneTerrainBridge` 同构实现 `ManorTerrainQuery`（129×129、150m×150m、spacing 1.171875m） | `main.cpp:77` / 测试镜像 |
| 角色坡度上限 | **48°** | `PlayerCharacter.character.maxSlopeDegrees` |
| 相机基准距离 / 缩放范围 | 4.2m / [1.2, 8.0]m | `CharacterComponent` / `SetCameraDistance()` |
| 相机碰撞留白 / 最小距离 | 0.25m / 0.3m | `CameraCollisionPadding` / `UpdateCamera()` |
| 地形遮挡最小离地 | 0.25m | `UpdateCamera()` 地形 clamp |

> 说明：此前 `M8Report.md` 误将 `main.cpp:1398` 的 `VegetationSpecies::MaxSlopeDegrees = 32.0f`（植被散布坡度上限）记为角色坡度上限；角色实际采用场景配置的 **48°**，本报告已更正。

## 二、自动化测试与实测数据

新增 `Demo001/Tests/Demo001ControlValidationTests.cpp`（8 项，CMake 注入 `AETHER_DEMO001_SCENE_PATH`），直接加载真实场景地形、静态碰撞体与角色配置，不依赖渲染，结果与运行时同源。

| 用例 | 实测结果 | 判定 |
|---|---|---|
| `ManorTerrainSlopeSurvey` | 4096 网格采样，高度 `[-2.87227, 1.17978]m`；坡度 p50 `1.83888°`、p90 `7.82797°`、p99 `22.2613°`、max `30.1194°`；>48° 为 0 点、>32° 为 0 点 | 全地形自然坡度均在角色上限内 |
| `WalkableSlopeFollowsTerrainWithoutFloating` | 沿南入口→道路 3 段行走 269 帧 / `31.4489m`；最大贴地误差 `0m`、最大坡度 `9.56055°`、相机最小离地 `1.86755m`；穿地/浮空/超坡/相机穿地均 0 | PASS |
| `SteepSlopeBlocksUphillAndAllowsSlideDown` | 合成 60° 陡坡（1.732 坡度）：上坡 60 帧后 `x=0`、`grounded=0`、坡度 `59.9993°`，不越界；转向下坡后 `x=-5.57, y=-1.35384m`，不穿地 | PASS |
| `CameraCollisionRetractsAgainstWallAndRestores` | 角色后方 1.89m 处插入静态石墙：相机距离 `4.20743m → 1.49308m`（留白 0.25m），`pivot→camera` 射线无遮挡；移除墙后恢复 `4.20743m` | PASS |
| `CameraZoomBoundsAndTerrainOcclusion` | 缩放 0.5m→`1.2m`、100m→`8.0m`；庄园 484 组位置×朝向采样，最小相机离地 `1.66658m`，地形 clamp 触发 0 次（地势平缓） | PASS |
| `CameraTerrainClampLiftsCameraAboveSlope` | 45° 合成坡上朝上坡方向：相机被抬至 `(4.2, 4.45, 0)`，高于地面 4.2m 恰好 `0.25m` | PASS（地形遮挡分支实测） |
| `JumpGravityGroundDetectionAndLookFollow` | 起点 `0.521491m` → 跳跃峰值 `1.45482m`（+0.933m）→ 落地回 `0.521491m` 且 `Grounded=1`；`SetLook(+90°)` 后相机落在角色后方 `X < pivot.X - 3.0` | PASS |
| `ManorWalkthroughNoClippingOrFloating` | 沿 8 个道路控制点走完南入口→庭院 668 帧 / `78.0699m`；最大贴地误差 `0m`、最大坡度 `10.8902°`、相机最小离地 `1.86755m`；穿地 0、浮空 0、超坡 0、相机穿地 0；终点 `(0.0029, 0.7543, -1.6739)` | PASS |

## 三、专项实测发现的缺陷与修复

**缺陷**：Demo001 地形由 `ITerrainQuery` 提供、场景中没有对应的 Jolt 静态地形刚体（23 个 physics bodies 仅含建筑/道具），因此 `CharacterController::Update()` 用于判定跳跃的 `PhysicsWorld::GetCharacterState().Grounded` 始终为 `false`。专项实测发现按 `Space` 后 `State` 仍为 `Idle`、角色完全无法起跳（修复前峰值 `0.521491m == 起点`）。

**修复**（`Engine/Gameplay/Character/CharacterController.cpp`）：
- 引入 `wasGrounded = m_snapshot.Grounded || previous.Grounded`，将上一帧经 `SnapToTerrain()` 确认的贴地状态纳入跳跃与地面吸附判定，同时兼容有 Jolt 地面刚体的场景。
- 跳跃首帧置 `jumpedThisFrame = true` 并跳过 grounded 速度清零，避免有静态地面时起跳速度被同帧抹除。

**复验**：跳跃峰值 `1.45482m`、正常落地 `Grounded=1`；既有 `Demo001CharacterTests` 4/4、`Stage12CharacterTests` 13/13 全部通过。

**补充缺陷（高帧率实机复现）**：上述专项测试使用 `dt = 1/30s`，首帧上升 `5.5 × 1/30 ≈ 0.183m > 0.12m`，绕过了 `SnapToTerrain()` 的贴地吸附阈值；但 Release 实机约 140 fps（`dt ≈ 0.007s`），首帧上升仅 `≈ 0.038m < 0.12m`，`SnapToTerrain()` 把脚底重新吸附回地形并置 `grounded = true`，随后 `if (grounded && !jumpedThisFrame)` 立刻把 `m_verticalVelocity` 清零，导致按空格完全起不来。实机日志证据：`JumpInput wasGrounded=1 jumpSpeed=5.5 velY=0` → `JumpRise feetY=0.646754 velY=5.5 grounded=1`，之后无上升帧。

**补充修复**（`Engine/Gameplay/Character/CharacterController.h/.cpp`）：
- `SnapToTerrain()` 增加 `allowGroundSnap` 参数；跳跃上升阶段（`!swimming && m_verticalVelocity > 0`）只更新地形法线/坡度，不做 0.12m 贴地吸附。
- 落地速度清零条件从 `grounded && !jumpedThisFrame` 改为 `grounded && !ascending`，确保上升速度不会被任何帧抹除。
- 新增 `Demo001ControlValidationTests.JumpWorksAtHighFrameRatesOnTerrainOnlyWorld`（240 Hz、默认出生点、地形-only 世界），实测起跳峰值超过起点 0.6m 并正常落地。

## 四、实机与交付验证

- Debug / Release `/W4` 全量编译零警告零错误；CTest（`-j 4`）Debug **499/499 PASS**、Release **499/499 PASS**（新增 8 项专项测试）。
- `smoke_ow026.py` **18/18 PASS**、`smoke_demo001.py` **20/20 PASS**。
- Release 实机四出生点截图（`--no-save --hour=14`）：`Compare/M8/10_m801_road.png`、`10_m801_creek.png`、`10_m801_courtyard.png`、`10_m801_hillside.png`，均为角色贴地、相机位于后上方，无穿模/浮空/相机穿地，0 `[ERROR]` / 0 `[WARNING]`。
- 独立包 `Build/Packages/Demo001-Release` 重打包 **104 files / 62,335,157 bytes `VERIFIED`**，独立包截图 `Compare/M8/11_m801_packaged.png` 与源运行一致。

## 五、结论

M8-01 的 11 项控制能力与 M7「全庄园行走」验收均已完成专项实测并通过，坡度、相机碰撞与全庄园行走不再仅停留在代码审查层面；同时修复了真实存在的跳跃失效缺陷。M8 其余待办为 M8-04 生存闭环（体力耗尽强制步行、负重降速、低状态扣血、死亡重置、制作配方）与 M8-05 通知/动画状态调试可视化。
