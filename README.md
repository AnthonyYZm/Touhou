# TouhouOOP — 东方Project风格弹幕射击游戏与 AI / RL 控制框架

[![Platform](https://img.shields.io/badge/platform-Windows-lightgrey.svg)](https://www.microsoft.com/windows)
[![C++](https://img.shields.io/badge/C++-17-00599C.svg?logo=c%2B%2B)](https://isocpp.org/)
[![License](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

一款基于 **C++17** 与 **EasyX** 图形库开发的东方 Project 风格弹幕射击游戏（STG），在保留面向对象结构的同时吸收东方永夜抄（th08）的核心数据驱动机制，支持 **普通游玩**、**AI 自动避障演示** 与 **Gymnasium 强化学习（PPO）无菌室训练** 三种模式。

## 游戏演示

[![东方弹幕原作与 TouhouOOP 实机对比，点击查看完整视频](docs/media/preview.gif)](https://raw.githubusercontent.com/AnthonyYZm/Touhou/master/docs/media/DEMO.mp4)

[▶ 完整演示（MP4 · 3 分 31 秒 · 720p60 · 81 MiB）](https://raw.githubusercontent.com/AnthonyYZm/Touhou/master/docs/media/DEMO.mp4) · [Bilibili 演示视频](https://www.bilibili.com/video/BV19pZ9BJEii/?share_source=copy_web&vd_source=74410e72b595e63dc542c701a4166982)

---

## 核心特性

- **三种运行模式**
  - **普通模式（`NORMAL_PLAY`）**：60 FPS 帧驱动战斗流程，包含道中时间轴波次与早苗（Sanae）9 阶段完整 Boss 战（含 5 张符卡）。
  - **AI 演示模式（`AI_DEMO`）**：通过 UDP 9090 端口与 `ai_server.py` 通信，结合人工势场（APF）斥力与策略意图进行实时自动避障。
  - **RL 训练模式（`RL_TRAINING`）**：内置无菌室训练环境 `RLEnvironment` + `RLTrainingServer`（UDP 9090），配合 `touhou_env.py` 与 `train_sterile.py` 使用 Stable-Baselines3 PPO 训练躲弹智能体。

- **统一逻辑帧时基（`FrameClock`）**
  - 战斗层（弹幕轨迹、发射器节拍、Boss 阶段计时、特效插值、自机无敌帧）统一按 `60Hz` 逻辑帧推进，不受系统调度抖动影响，保障回放与 RL 训练序列的确定性。

- **解耦弹幕与轨迹指令机（`BulletProgram` + `Barrage`）**
  - 将“发射形状（`ShotPattern` / `SpawnDesc`）”与“飞行行为（`BulletProgram` = 定长 8 条 `Xform` 指令程序）”解耦，支持加速、制动刹停、曲线偏转、瞄准快照（`AimAt`）、环绕释放（`Orbit` + `Release`）、正弦墙（`Sine`）、边界反弹/穿屏（`Bounce` / `Wrap`）以及子弹出射（`SpawnChild` + `ChildPattern`）。
  - 通过 `freeList` 对象池与 `warmPool` 预热复用子弹对象，避免高频堆分配。

- **关卡时间轴与回调式 Boss 阶段（`StageTimeline` + `BossController` + `StageConfig`）**
  - `StageTimeline` 支持 `SpawnWave`、`RetreatNonBossEnemies`、`WaitForEnemiesClear`、`WaitForBossDefeat`（按槽位等待 Boss）、`PublishEvent` / `WaitForEvent`（4 槽位事件总线）以及 `SuppressSpawns`（Boss 战期间自动抑制普通生成）。
  - `BossController` 支持最多 4 个阶段内血量阈值回调 `PhaseTrigger`（如 50% 血量追加额外弹幕而不切阶段、不重置血量），Boss 击破后发布事件解除时间轴阻塞。
  - 全部关卡波次、时间轴事件与 Boss 阶段参数独立收拢在 `StageConfig.h` / `StageConfig.cpp`，无需修改主循环即可调整弹幕和波次。

- **数据表驱动特效与独立演出通道（`EffectManager` + `Spellcard` + `ScreenEffect`）**
  - **瞬时特效池**：256 槽定长轮转池 + `kEffectTemplates` 纯数据表 + `Interp`（smoothstep）插值 + 3 层绘制分组（敌人下层 / 弹幕下层 / 最上层）。
  - **符卡演出（`Spellcard`）**：独立管理符卡名称、双方立绘与丝带平滑动画，以及随剩余时间递减的收卡 `Bonus` 计分（中弹或放 Bomb 会判定 `FailBonus`）。
  - **全屏演出（`ScreenEffect`）**：独立通道提供全屏淡入淡出、短促闪白与确定性 LCG 震屏（仅平移最终输出缓冲，不影响任何碰撞判定坐标）。

- **实时性能监控**
  - 控制台每 `500ms` 输出一次实时 FPS、CPU 帧工作耗时（均值/峰值）、分阶段耗时（`bg` / `barr` / `enemy` / `fx` / `present`）及实体数量，支持按 `F3` 随时开关。

---

## 按键操作

| 按键 | 功能 |
| :--- | :--- |
| **↑ ↓ ← →** | 移动自机 |
| **左 Shift** | 低速精确移动并显示判定点 |
| **Z** | 自机射击 |
| **X** | 释放自机符卡（Bomb） |
| **F3** | 开关控制台实时帧率与耗时输出 |
| **TAB（按住）** | 显示敌人中心点与判定圈（调试用） |
| **ESC** | 在 AI 演示 / RL 训练模式下返回主菜单 |

---

## 系统架构与项目结构

### 模块关系图

```mermaid
flowchart TD
    Main["Main.cpp (程序入口)"] --> Game["Game (60Hz 主循环与模式状态机)"]
    Game --> Clock["FrameClock.h (统一帧时钟)"]
    Game --> StageCfg["StageConfig (关卡与 Boss 配置)"]
    StageCfg --> Timeline["StageTimeline.h (时间轴与 4 槽事件总线)"]
    Game --> EnemyMgr["EnemyManager (敌人列表 / bosses[4] / EXITING 回收)"]
    EnemyMgr --> Enemy["Enemy & BossController (MoveStrategy / PhaseTrigger)"]
    Game --> Barrage["Barrage (对象池 / 调度 / 渲染)"]
    Barrage --> BulletProg["BulletProgram (ShotPattern / SpawnDesc / Xform[8])"]
    Game --> Hero["Hero & Bullet (自机控制与射击)"]
    Game --> Effects["EffectManager (256 槽池 / kEffectTemplates / 3 绘制组)"]
    Game --> Spell["Spellcard (符卡立绘 / Bonus 计分)"]
    Game --> Screen["ScreenEffect (震屏 / 淡入淡出 / 闪白)"]
    Game --> AI["AIController (UDP 9090)"]
    Game --> RL["RLTrainingServer & RLEnvironment (UDP 9090)"]
    AI -.->|"状态 / 指令"| AIServer["ai_server.py"]
    RL -.->|"reset / step"| PyEnv["touhou_env.py & train_sterile.py"]
```

### 核心主循环抽象

当前游戏的核心主循环与单帧战斗流程（`Game::Touhou` 与 `Game::HandleRound`）可以抽象为如下 C++ 结构：

```cpp
// 1. 外层 60Hz 主循环（Game::Touhou）
void MainLoop() {
    Barr.warmPool(512); // 预热弹幕对象池

    while (IsWindow(hwnd)) {
        auto frameStart = clock::now();
        cleardevice();

        switch (currentState) {
        case GameState::MAIN_MENU:
            HandleMenuInput();
            DrawMainMenu();
            break;

        case GameState::NORMAL_PLAY:
            BG.update();
            BG.draw();
            Effects.drawGroup(EFFECT_GROUP_BELOW_ENEMIES); // 层 0：背景之上、敌人之下
            HandleRound();                                 // 核心战斗逻辑帧
            Effects.drawGroup(EFFECT_GROUP_BELOW_BULLETS); // 层 1：敌人之上、弹幕之下
            Effects.drawGroup(EFFECT_GROUP_TOP);           // 层 2：最上层
            Spell.draw();                                  // 符卡立绘 / 名称 / Bonus
            HeroControl();                                 // 自机绘制、移动、Bomb
            Bullets();                                     // 自机子弹
            drawUI();                                      // 残机与符卡 UI
            break;

        case GameState::AI_DEMO:     HandleAIDemo();     break; // 复用 HandleRound() + AI 接管 Hero
        case GameState::RL_TRAINING: HandleRLTraining(); break; // 由 UDP 外部 step 驱动无菌室环境
        }

        presentScaled(); // 应用 ScreenEffect 震屏偏移与淡入淡出/闪白，再 FlushBatchDraw
        ReportFpsEvery500ms();
        WaitUntilNext60HzTick(frameStart); // Sleep(1) + yield 稳帧 16.67ms
    }
}

// 2. 单帧战斗核心（Game::HandleRound）
void HandleRound() {
    const int64_t now = worldFrame;

    // [1] 关卡时间轴：按脚本帧推进；遇 WaitForEnemiesClear / WaitForBossDefeat / WaitForEvent
    //     不满足时原地踏步（冻结脚本帧），worldFrame 仍持续推进
    stageTimeline.Tick(
        [&]() { return E.checkEnemyClear(); },
        [&](int slot) { return E.isBossDefeated(slot); },
        [&](const StageEvent& ev) { DispatchStageEvent(ev, now); });

    // [2] 发射器调度与弹幕轨迹机
    StepEnemyBarrageTasks(now);            // 就绪任务展开 ShotPattern -> freeList 对象池
    Barr.update(now);                      // 推进 Xform[8] -> 收集分裂 -> 组锁定解锁 -> 回收 -> 绘制

    // [3] 敌人与 Boss 阶段机
    E.pruneDeadEnemies();                  // 清理死敌并注销 bosses[4]，防悬空指针
    E.moveEnemy(now, stageTimeline.IsSpawnsSuppressed());
    //   - 到期排程生成（SuppressSpawns / Boss 在场时跳过普通怪）
    //   - Boss：BossController::update -> 锚定帧 -> 检查最多 4 个 PhaseTrigger 血量阈值
    //           -> 执行移动策略 -> durationFrames/hp<=0 切换阶段或触发 Defeated 发布事件
    //   - 普通敌：执行 MoveStrategy；EXITING 持续满 180 帧自动置死
    E.drawAll();
    E.outBound();                          // 回收越界或 EXITING 到期的非 Boss 敌人

    // [4] 道具、Bomb、碰撞、Boss HUD、BGM 与演出推进
    UpdateItems();
    UpdateSpellCard();
    CheckCollision();                      // 中弹触发 Spell.FailBonus + 短震屏
    updateBoss();
    handleBGM();
    Effects.update(now);
    Spell.update();                        // 推进 Interp 立绘/横幅与递减 Bonus
    Screen.update();                       // 推进震屏/淡入淡出/闪白状态

    ++worldFrame;
}
```

主循环内部采用 **双时钟设计**：
- `worldFrame`（`FrameClock` 概念下的逻辑帧）：每帧恒定 `+1`，驱动所有战斗对象（弹幕、发射器、Boss 阶段、特效、无敌时间）。
- `StageTimeline::frame`：关卡剧本时间，仅在时间轴未被阻塞门拦住时 `+1`，从而把“等待清场 / 等待 Boss 击败 / 等待事件槽同步”与正在运行的战斗世界解耦。

### 核心文件一览

```text
TouhouOOP/
├── requirements.txt                # Python RL/AI 依赖 (gymnasium, stable-baselines3, tensorboard, numpy)
└── TouhouOOP/
    ├── Main.cpp                    # 程序入口
    ├── Library.h                   # 窗口/玩法区常量 (750x900 游戏区, 1280x960 窗口) 与基础头文件
    ├── FrameClock.h                # 逻辑帧时钟 (60Hz) 与毫秒/帧换算辅助函数
    ├── Role.h                      # Role 基类、BarrageTask 调度状态、Alpha 混合绘制 putimagePNG
    ├── Game.h / Game.cpp           # 主循环、HandleRound、碰撞检测、HUD、控制台 FPS 监控
    ├── StageTimeline.h             # 关卡事件时间轴、阻塞等待门与 4 槽位事件总线
    ├── StageConfig.h / .cpp        # 独立纯 C++ 关卡波次与早苗 Boss 9 阶段配置
    ├── EnemyManager.h / .cpp       # 敌人波次排程、Boss 槽位 bosses[4]、生成抑制与 EXITING 到期回收
    ├── Enemy.h / Enemy.cpp         # 敌人实体、策略版本追踪与 BossController 转发
    ├── Boss.h / Boss.cpp           # BossPhase 阶段定义、最多 4 项血量阈值 PhaseTrigger 与阶段切换
    ├── Movement.h                  # 敌人移动策略库 (BezierPass, EnterHoldExit, FigureEight, FlowerPath 等)
    ├── BulletProgram.h / .cpp      # ShotPattern、SpawnDesc 与 8 条定长 Xform 轨迹指令虚拟机
    ├── Barrage.h / Barrage.cpp     # 弹幕对象池 (freeList)、米弹旋转缓存与组锁定回收
    ├── Effect.h / Effect.cpp       # kEffectTemplates 数据表、256 特效池、Interp、Spellcard、ScreenEffect
    ├── Background.h / .cpp         # 普通背景与符卡双层滚动背景
    ├── Audio.h / Audio.cpp         # BGM 与音效管理
    ├── Hero.h / Hero.cpp           # 自机移动、判定点、受击无敌与 Bomb 计数
    ├── Bullet.h / Bullet.cpp       # 自机子弹发射与追踪弹逻辑
    ├── Item.h / Item.cpp           # 掉落道具与磁吸拾取
    ├── AIController.h / .cpp       # AI 演示模式网络通信与混合避障控制
    ├── RLEnvironment.h / .cpp      # 无菌室 RL 环境 (状态观测、动作执行、奖励函数)
    ├── RLTrainingServer.h / .cpp   # UDP 9090 RL 训练服务端
    ├── RLstate.h / RLState.cpp     # RL 状态结构与序列化
    ├── ai_server.py                # AI 演示模式 Python 服务端
    ├── touhou_env.py               # Gymnasium 环境封装 (TouhouSterileEnv)
    └── train_sterile.py            # Stable-Baselines3 PPO 训练脚本
```

---

## 快速开始

### 环境要求

- **操作系统**：Windows 10 / 11
- **编译环境**：Visual Studio 2022（或更高版本，MSVC 工具集，C++17）
- **图形库**：[EasyX 图形库](https://easyx.cn/)（需安装对应 Visual Studio 的 `x64` 库）
- **Python（仅 AI / RL 模式需要）**：Python 3.8+

### 编译项目

使用 Visual Studio 打开 [TouhouOOP.sln](file:///d:/A_college/Project/TouhouOOP/TouhouOOP/TouhouOOP.sln)，选择 **`Debug | x64`** 配置生成，或使用 MSBuild 命令行构建：

```powershell
msbuild TouhouOOP\TouhouOOP.vcxproj /p:Configuration=Debug /p:Platform=x64 /m
```

> 提示：当前工程的 `/utf-8` 编译选项仅在 `Debug|x64` 配置中启用；如需使用 `Release|x64` 编译，请在项目属性 `C/C++ -> 命令行` 中补充 `/utf-8`。

### 运行三种模式

1. **普通游玩**
   - 直接运行编译生成的 `TouhouOOP\x64\Debug\TouhouOOP.exe`，在主菜单点击 **「普通模式」**。
2. **AI 演示模式**
   - 确保 `python` 在系统 `PATH` 中，主菜单点击 **「AI 演示」**，游戏会自动拉起 `ai_server.py` 并通过 UDP `9090` 通信。
3. **RL 强化学习训练**
   - 在仓库根目录安装 Python 依赖：
     ```bash
     python -m pip install -r requirements.txt
     ```
   - 运行游戏并在主菜单点击 **「RL 训练」**（监听 UDP `9090`）。
   - 在 `TouhouOOP\TouhouOOP\` 目录下启动训练脚本：
     ```bash
     python train_sterile.py
     ```

---

## 扩展与自定义指南

### 1. 修改关卡波次与 Boss 阶段（无需改动主循环）

全部波次与 Boss 配置位于 [StageConfig.cpp](file:///d:/A_college/Project/TouhouOOP/TouhouOOP/StageConfig.cpp)：

```cpp
// 在 StageConfig.cpp 中新增一组波次
events.push_back(MakeStageSpawn(
    /* startTimeMs */ 3000,
    /* count       */ 6,
    /* intervalMs  */ 450,
    /* type        */ eType::normal,
    /* hp          */ 5,
    /* startX/Y    */ LeftEdge - 40.0f, TopEdge + 120.0f,
    Moves::Linear(3.0f, 0.5f),
    { BarrageTask(BulletPatterns::Aimed(3.2f, 20, 1, BulletStyle::RED_), 1400) }
));

// 为 Boss 阶段添加血量阈值回调（最多 4 个，不切阶段、不重置血量）
BossPhase p1(600, 30000, Moves::bossEnter(80.0f), false, 1, 2000);
p1.addTrigger(0.5f, [](Enemy& boss) {
    boss.AddTask(BarrageTask(BulletPatterns::Ring(2.6f, 0, 16, BulletStyle::RED_), 2200));
});
```

### 2. 新增弹幕轨迹

无需新建派生类或改动 `switch`，直接在 [BulletProgram.h](file:///d:/A_college/Project/TouhouOOP/TouhouOOP/BulletProgram.h) / [BulletProgram.cpp](file:///d:/A_college/Project/TouhouOOP/TouhouOOP/BulletProgram.cpp) 中用 `SpawnDesc` 组合最多 8 条 `Xform` 指令即可（例如：直线飞 40 帧 -> 刹停 30 帧 -> 朝自机快照转向 -> 加速 -> 60 帧后分裂）：

```cpp
SpawnDesc d;
d.style = BulletStyle::BLUE_;
d.speed = 3.0f;
d.count = 12;
d.aim = AimMode::Circle;
d.program = {
    Xform::Wait(40),
    Xform::Hold(30),
    Xform::AimAt(),
    Xform::SetSpeed(4.5f),
    Xform::Wait(60),
    Xform::SpawnChild(BulletStyle::RED_, 8, 2.5f),
    Xform::ChildPattern(AimMode::Circle),
    Xform::Despawn()
};
```

### 3. 新增瞬时特效

1. 在 [Effect.h](file:///d:/A_college/Project/TouhouOOP/TouhouOOP/Effect.h) 的 `EffectId` 枚举中增加新 ID（放在 `Count` 之前）。
2. 在 [Effect.cpp](file:///d:/A_college/Project/TouhouOOP/TouhouOOP/Effect.cpp) 的 `kEffectTemplates` 数据表中补充一行模板参数（图集、源矩形、帧数、帧间隔、绘制分组 `drawGroup`、缩放与透明度插值范围），无需修改 `spawn` / `update` / `drawGroup`。

---

## AI 混合避障算法（APF 斥力场）

AI 演示模式采用 **人工势场法（Artificial Potential Field, APF）** 的局部斥力场与策略意图加权融合：

- 对安全半径 `safeRadius` 内的每颗弹幕计算平方反比排斥力 $\vec{F}_i$：

$$\vec{F}_i = k \left(\frac{1}{|\vec{d}_i|} - \frac{1}{\text{safeRadius}}\right) \frac{\vec{d}_i}{|\vec{d}_i|^2}, \quad |\vec{d}_i| \le \text{safeRadius}$$

- 将所有威胁弹幕的斥力矢量叠加得到 $\vec{F}_{\text{repulsion}}$，再与策略层意图方向 $\vec{F}_{\text{intent}}$ 融合：

$$\vec{F}_{\text{final}} = w_{\text{repulsion}} \cdot \text{normalize}(\vec{F}_{\text{repulsion}}) + w_{\text{intent}} \cdot \vec{F}_{\text{intent}}$$

可在 [Game.cpp](file:///d:/A_college/Project/TouhouOOP/TouhouOOP/Game.cpp) 的 `InitAIDemo()` 中调节默认参数：

```cpp
aiController->SetAvoidanceParams(80.0f, 0.8f, 0.2f); // 危险半径(px)、斥力权重、意图权重
```

---

## 常见问题

1. **编译报 `fatal error C1083: 无法打开包括文件: "graphics.h"` 或链接缺少 `EasyXw.lib`**
   - 请确认已安装 [EasyX](https://easyx.cn/) 并勾选对应版本的 Visual Studio；若仍找不到，在项目属性中检查 `C/C++ -> 附加包含目录` 与 `链接器 -> 附加库目录` 是否包含 EasyX 的 `include` 和 `lib\x64`。
2. **RL / AI 模式提示端口绑定失败**
   - 检查本机 UDP `9090` 端口是否被之前的后台 `python` 或残留游戏进程占用。
3. **运行时感觉掉帧或波动**
   - 查看控制台 `[FPS]` 输出（按 `F3` 开关），通过 `bg / barr / enemy / fx / present` 各栏耗时定位瓶颈；Debug 模式受 STL 迭代器检查与 GDI 影响会显著慢于开启优化的构建。

---

## 许可证与致谢

- 本项目采用 **MIT License** 开源。
- 致谢：[EasyX 图形库](https://easyx.cn/)、[nlohmann/json](https://github.com/nlohmann/json)、[Gymnasium](https://gymnasium.farama.org/)、[Stable-Baselines3](https://stable-baselines3.readthedocs.io/) 以及东方 Project 原作团队（上海アリス幻樂団 / ZUN）。
- **声明**：本项目仅用于学习与技术交流，请勿用于商业用途，游戏内美工与音频素材版权归原作者所有。
