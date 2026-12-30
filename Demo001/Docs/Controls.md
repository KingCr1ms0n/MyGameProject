# AetherEngine Demo 001 — 操作说明（Controls）

> 适用版本：`AetherDemo001`（M5 Runtime 集成，`feature/demo001`）
> 按键映射真源：`Demo001/GameProject.json` → `input`；输入处理真源：`Demo001/Source/Main/main.cpp`、`Demo001/Source/UI/*`、`Engine/Gameplay/Character/CharacterInputMapper.cpp`。
> 场景与资产路径真源：`AgentAssignments.md` §2、`Architecture.md`。

## 1. 基本操作

| 按键 / 输入 | 功能 | 实现依据 |
|---|---|---|
| `W` / `A` / `S` / `D` | 第三人称角色前后左右移动（`MoveForward` / `MoveBackward` / `MoveLeft` / `MoveRight`） | `Demo001/GameProject.json` `input`；`CharacterController` |
| `Left Shift` | 按住奔跑（`Sprint`）；奔跑消耗体力，松开后恢复。M8-04：体力归零后设置 `SprintExhausted` 并**强制步行**，需恢复至 25 点（25%）后方可再次奔跑 | `Sprint=LeftShift`；`CharacterStatsSystem`、`CharacterController::SetSprintAllowed` |
| `Space` | 跳跃（`Jump`）；受重力、地面检测与地形高度场约束 | `Jump=Space`；`CharacterController` + `PhysicsWorld` |
| 鼠标移动 | 控制相机偏航 / 俯仰（`CameraLookSpeed = 0.003`）。注入 `CharacterController` 后跟随角色；自由飞行模式下由 `Camera::ApplyInput` 直接控制 | `BuildCharacterInput`、`OnRender` |
| 鼠标滚轮 | 调整第三人称镜头距离，`WheelStep = 0.45`，钳制在 `[1.2, 8.0]` m；场景初始值为 `4.2` m | `Demo001Config`、`CharacterController::SetCameraDistance`、`OnRender` |
| `E` | 交互（`Interact=E`）：面对并靠近可交互目标时执行开关庄园正门、采集药草/浆果/苹果/木柴/石块、溪边饮水、查看餐桌/石井或拾取地面物品 | `InteractionSystem::Execute`、`OnUpdate` |
| `Tab` 或 `I` | 打开 / 关闭背包与角色状态面板；打开时屏蔽鼠标视角与滚轮输入 | `OnUpdate`、`DemoUI::ToggleInventory` |
| `Esc` | 打开 / 关闭暂停菜单；暂停时冻结游戏时间、物理、角色更新与交互，HUD 时间旁显示「(暂停)」，可点击「继续游戏」或再按 `Esc` 恢复 | `OnUpdate`、`DemoUI::TogglePause`、`GameTimeComponent::Paused` |
| `V` | 切换第三人称角色控制 / 自由飞行模式（`ToggleCharacterMode`） | `OnUpdate`、`WasToggleCharacterModePressed` |
| `F5` | 手动保存当前进度（含四项状态、体力耗尽标记、背包与门/采集点状态） | `OnUpdate`、`UiDataBinding::SaveProgress`、`SaveCurrentProgress` |
| `R`（死亡时） | 触发「回到庄园起点重置」；也可点击死亡弹窗按钮 | `OnUpdate`、`DeathOverlay`、`ResetAfterDeath` |
| 关闭窗口 | 点击窗口右上角 `×` 或 `Alt+F4`（`WM_CLOSE`）退出程序；若未指定 `--no-save`，退出时自动保存当前进度 | `Win32Window`、`Application::Run`、`OnShutdown` |

> 说明：为避免与任务书要求的 `E=交互` 冲突，`Demo001/GameProject.json` 将默认 `MoveUp=E` 调整为 `MoveUp=Q`、`MoveDown=Q`，`Interact=E`（`Architecture.md` AD-05）。

## 2. 交互与 UI

- **交互提示**：靠近可交互实体（默认距离 2.8–4.0 m，并以相机中心射线优先命中）时，屏幕底部显示 `InteractionComponent::Prompt`（如「E: 开关庄园正门」「E: 查看庭院餐桌」「E: 采摘药草」「E: 溪边饮水」）。按 `E` 执行；门开关同步 `DoorOpen` 与旋转 ±90°，采集成功后写入背包并进入 12–20 秒冷却（冷却结束自动刷新），溪边饮水恢复口渴度 +35，地面拾取成功后将物品写入 20 槽背包、置 `Consumed=true` 并移除地面实体；餐桌/石井仅显示提示、不消耗。交互成功触发上半身 `Interact` 动画并在底部显示操作反馈。
- **HUD**：左上角显示生命值、体力、饥饿度、口渴度、移动速度、负重以及游戏时间（年-月-日 时:分:秒）；底部显示交互提示与操作反馈。M8-04 起，体力耗尽、负重超过上限 70%、饥饿/口渴归零时在 HUD 显示 `[警告]` 提示。
- **背包（Tab / I）**：20 槽物品栏，逐槽显示编号、数量、名称、类别，点击物品可查看详情（描述、类别、数量、单件重量、`IconPath`），食物类物品显示「使用」按钮（扣除 1 个并恢复饥饿度，草药饮品同时恢复口渴），另有「丢弃」生成地面拾取实体。下方「制作配方」区列出 3 条配方并消耗材料产出物品，与背包共享 20 槽和 60 kg 负重上限（制作前原子校验，失败不消耗材料）。当前版本槽位图标以**分类色块 + 类别字形**（食/具/钥/任等）呈现，不创建自定义 ImGui 纹理，以规避 OW-026 的用户纹理断言；`IconPath` 字段仍随物品完整保存。
- **暂停菜单（Esc）**：显示「游戏已暂停」与「Esc 继续 | Tab / I 背包」，提供「继续游戏」「保存进度 (F5)」「开始新游戏」按钮；「开始新游戏」删除存档槽并重置状态、背包、门/采集点与游戏时间。
- **生存闭环（M8-04）**：奔跑耗体力（18/s）、静止/步行恢复（12/s），体力归零后强制步行直至恢复至 25 点；负重超过 60 kg 上限的 70%（42 kg）起线性降速，到上限时速度系数为 0.55；饥饿（0.6/s）与口渴（0.9/s）随游戏时间衰减，任一归零后持续扣生命（每项 2.5/s），两者均归零为 5/s；生命归零显示死亡弹窗，按 `R` 或点击「回到庄园起点重置」后**生命/体力/饥饿/口渴恢复满值、`SprintExhausted` 清零、背包 20 槽清空且负重归零**，门与采集点状态及游戏时间保留，并立即写入存档避免再次读取时复活；死亡期间不自动保存、不覆盖原有存档。
- **制作配方（M8-04）**：`浆果 x2 + 药草 x1 → 行路口粮`（饥饿 +45，0.15 kg）、`木材 x2 + 石块 x1 → 简易工具`（Tool，1.20 kg）、`药草 x2 + 浆果 x1 → 草药饮品`（口渴 +35、饥饿 +10，0.20 kg）；产出与材料均受 20 槽与 `MaxCarryWeight` 约束。

## 3. 存档行为

- 默认每 **5 秒**自动保存一次，并在窗口关闭退出时保存（`Demo001/Source/Main/main.cpp` `kAutoSaveIntervalSeconds = 5.0f`）。
- 存档文件位于 `<ContentRoot>/../Demo001/Saves/<save-slot>.json`，默认槽位 `default`，可用 `--save-slot=<name>` 指定。
- **首次新建游戏**才读取 Windows 系统本地时间初始化游戏时间；**继续游戏**恢复存档中的时间与 Gameplay 数据，不会重置为系统时间。
- M8-03 起存档（schema `1.1`，向后兼容旧 `1.0` 存档）额外保存门的开关状态、采集点剩余冷却与已拾取消耗状态；M8-04 升至 schema `1.2`（继续兼容 `1.0` / `1.1`），额外保存 `SprintExhausted` 体力耗尽标记，并完整保存 Health / Stamina / Hunger / Thirst / CarryWeight、20 槽背包与门/采集点状态。
- 使用 `--no-save` 时既不读取也不写入任何存档槽位。

## 4. 命令行参数（QA / 独立运行）

```bat
AetherDemo001.exe
AetherDemo001.exe --project=Demo001/GameProject.json
AetherDemo001.exe --scene=Demo001/Scenes/Demo001Manor.scene.json
AetherDemo001.exe --spawn=10.0,0.5,12.0 --no-save
AetherDemo001.exe --save-slot=qa_slot --width=1280 --height=720
AetherDemo001.exe --hour=10 --no-save --screenshot=Demo001/Docs/Demo001Final.png
```

| 参数 | 说明 |
|---|---|
| `--project=<GameProject.json>` | 显式指定项目描述文件；缺省时自动向上查找 `Demo001/GameProject.json` |
| `--scene=<path>` | 覆盖场景路径；相对路径基于 `ContentRoot` 解析，支持 `Content/...` 前缀 |
| `--spawn=x,y,z` | 覆盖角色出生脚底坐标（三个逗号分隔浮点数） |
| `--character[=0\|1]`、`--character` | 启动控制模式，默认第三人称角色模式 |
| `--save-slot=<name>` | 指定存档槽位名（仅 `[A-Za-z0-9_-]` 保留，其余字符替换为 `_`） |
| `--no-save` | 禁用存档读写 |
| `--content=<dir>`、`--shaders=<dir>` | 覆盖内容与着色器根目录（打包目录重定位使用） |
| `--width=N`、`--height=N` | 覆盖窗口分辨率 |
| `--hour=0..23` | 仅用于新建游戏 / QA 演示：覆盖初始游戏小时（分钟与秒置 0）；**存档恢复时无效**，默认仍严格使用 Windows 本地时间 |
| `--screenshot=<path.png>` | 离屏渲染 8 帧预热后回读首帧为 PNG（不含 ImGui overlay），用于自动化演示截图 |

### M6 画质与渲染调试参数

```bat
AetherDemo001.exe --quality=low --no-save
AetherDemo001.exe --quality=cinematic --no-fog --no-save
AetherDemo001.exe --debugView=albedo --hour=10 --no-save --screenshot=albedo.png
AetherDemo001.exe --debugView=9 --hour=10 --no-save --screenshot=tonemap_compare.png
```

| 参数 | 说明 |
|---|---|
| `--quality=low\|medium\|high\|cinematic` | 画质档位（默认由 `GameProject.json` 的 `render.quality` 指定，High）；只调整效果开关与 CSM/雾步数，不改变曝光/色彩基准 |
| `--debugView=<name\|0..10>` | M6-01 渲染调试视图：`normal`、`albedo`、`normalws`、`roughness`、`metallic`、`ao`、`shadow`、`depth`、`hdr`、`tonemap`、`fog`；`0/normal` 为正常渲染 |
| `--bloomFallbackWhiteVeil=0\|1` | TAA 路径下是否保留 `PostFinal` 白色 fallback bloom 叠加（引擎默认 1，Demo001 显式 0） |
| `--ssao=`、`--bloom=`、`--taa=`、`--toneMappingEnabled=`、`--atmosphere=`、`--volumetricFog=`、`--motionBlur=`、`--dof=`、`--sunShafts=`、`--volumetricShafts=`、`--contactShadows=`、`--pointLightShadows=` | 独立效果开关（A/B 调试用，覆盖项目与画质预设） |
| `--fog=0\|1`、`--no-fog` | 同时开关大气/体积雾/光柱 |

> 端到端冒烟脚本用法见 `Build/smoke_demo001.py` 与 `Demo001/Docs/TestReport.md`。

## 5. 操作验收状态

- M0–M4 契约单测与 UI 数据绑定测试：已验收（见 `M1M2Report.md`、`M3Report.md`、`M4Report.md`）。
- M5 `AetherDemo001` 独立窗口启动、键鼠输入映射（WASD/Shift/Space/滚轮/E/Tab/I/Esc/V/WM_CLOSE）、存档新建与继续、打包目录独立运行：已由 `Build/smoke_demo001.py` 20 项冒烟与 CTest 471/471 覆盖验证；详见 `TestReport.md`。
