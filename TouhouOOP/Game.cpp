#include "Game.h"
#include <chrono>
#include <thread>
#include <mmsystem.h>
#include <iostream>
#include <utility>
#pragma comment(lib, "winmm.lib")


int Game::bulletLevel = 1;
AudioManager Game::Audio;
EffectManager Game::Effects;
BackgroundManager Game::BG;
const int sanaePlaying = 1;

Game::Game() {

	SetConsoleOutputCP(CP_UTF8);

	enemyFire = false;
	bulletLevel = 1;
	isSpellActive = false;
	spellAngle = 0.0f;
	spellRadius = 10.0f;
	Audio.init();
	Effects.init();
	BG.init();

	// 初始化状态为主菜单
	currentState = GameState::MAIN_MENU;

	// 初始化 AI 控制器为空指针
	aiController = nullptr;
	rlTrainingServer = nullptr;
}


Game::~Game() {
	ClearSpellBarrages();

	// 清理 AI 控制器
	if (aiController) {
		delete aiController;
		aiController = nullptr;
	}

	if (rlTrainingServer) {
		delete rlTrainingServer;
		rlTrainingServer = nullptr;
	}

	if (aiProcessHandle != NULL) {
		TerminateProcess(aiProcessHandle, 0);
		CloseHandle(aiProcessHandle);
		aiProcessHandle = NULL;
	}
}

void Game::Touhou() {
	initgraph(screenWidth, screenHeight);
	adjustWindow();
	setbkcolor(WHITE);
	BeginBatchDraw();

	// 创建离屏缓冲区（固定游戏分辨率）
	HDC easxDC = GetImageHDC();
	offDC  = CreateCompatibleDC(easxDC);
	offBmp = CreateCompatibleBitmap(easxDC, screenWidth, screenHeight);
	offOld = (HBITMAP)SelectObject(offDC, offBmp);

	// 图形环境就绪后再预热弹幕池：构造函数会加载子弹纹理，必须在 initgraph 之后。
	// 放在这里只执行一次，避免在 Boss 换阶段或刷波时触发分配尖峰。
	Barr.warmPool(512);

	using clock = std::chrono::high_resolution_clock;
	constexpr auto TARGET_FRAME_TIME = std::chrono::microseconds(1000000 / 60);
	constexpr auto SLEEP_THRESHOLD = std::chrono::microseconds(2000);

	timeBeginPeriod(1);
	while (IsWindow(GetHWnd())) {
		const auto frameStart = clock::now();
		cleardevice();

		// 根据当前状态执行不同逻辑
		switch (currentState) {
		case GameState::MAIN_MENU:
			HandleMenuInput();
			DrawMainMenu();
			break;

		case GameState::NORMAL_PLAY:
			BG.update();
			BG.draw();
			HandleRound();
			Effects.update(static_cast<std::int64_t>(worldFrame));
			Effects.draw(static_cast<std::int64_t>(worldFrame));
			HeroControl();
			Bullets();
			drawUI();
			break;

		case GameState::AI_DEMO:
			HandleAIDemo();
			break;

		case GameState::RL_TRAINING:
			HandleRLTraining();
			break;
		}

		// 先把 EasyX 批绘制内容刷到 EasyX 内部 DC，再缩放输出到窗口
		FlushBatchDraw();

		while (true) {
			const auto now = clock::now();
			const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(now - frameStart);
			const auto remain = TARGET_FRAME_TIME - elapsed;
			if (remain <= std::chrono::microseconds(0)) break;
			if (remain > SLEEP_THRESHOLD) {
				Sleep(1);
			}
			else {
				break;
			}
		}

		while (std::chrono::duration_cast<std::chrono::microseconds>(clock::now() - frameStart) < TARGET_FRAME_TIME) {
			std::this_thread::yield();
		}
	}
	timeEndPeriod(1);

	// 释放离屏缓冲区
	SelectObject(offDC, offOld);
	DeleteObject(offBmp);
	DeleteDC(offDC);
	offDC = nullptr; offBmp = nullptr; offOld = nullptr;

	EndBatchDraw();
	closegraph();
}

void Game::HandleRound() {
	// 先处理当前时间点到期的关卡事件。
	stageTimeline.Tick(
		[this]() {
			return E.checkEnemyClear(); // WaitForEnemiesClear 使用的条件
		},
		[this](const StageEvent& event) {
			switch (event.type) {
			case StageEventType::SpawnWave:
				E.scheduleSpawnWave(event.spawnWave, worldFrame);
				break;

			case StageEventType::RetreatNonBossEnemies:
				// 让现存非 Boss 敌人停止攻击并进入离场移动。
				E.retreatNonBossEnemies(static_cast<std::int64_t>(worldFrame));
				break;

			case StageEventType::WaitForEnemiesClear:
				// 这个事件由 StageTimeline 自己检查并阻塞脚本。
				break;
			}
		});

	// 每个游戏世界帧仍持续更新战斗对象。
	Barrages();
	Enemies(worldFrame);
	UpdateItems();
	UpdateSpellCard();
	CheckCollision();
	updateBoss();
	handleBGM();

	++worldFrame; // 推进世界逻辑时间
}

void Game::handleBGM() {
	bool isBossAlive = false;
	for (auto* e : E.getList()) {
		if (e == nullptr) continue;
		if (e->type == eType::boss && e->isAlive()) {
			isBossAlive = true;
			break;
		}
	}
	if (isBossAlive) {
		Game::Audio.playBGM(L"bgm_sanae");
	}
	else {
		Game::Audio.playBGM(L"bgm_stage1");

	}
}

namespace {
    constexpr int StageOpeningDelayMs = 1000; // 普通关开场等待 1 秒

	StageEvent MakeStageWave(int startTime, std::vector<EnemySpawnDef> members) {
		StageEvent event;
		event.frame = GameFramesFromMilliseconds(static_cast<std::uint64_t>(
			(std::max)(0, startTime) + StageOpeningDelayMs));
		event.type = StageEventType::SpawnWave;
		event.spawnWave.members = std::move(members);
		return event;
	}

    StageEvent MakeStageSpawn(
        int startTime,       // 关卡表中的时间，毫秒
        int count,           // 敌人数
        int interval,        // 每只之间的生成间隔，毫秒
        eType type,          // normal 或 elf
        int hp,              // 每只敌人的生命值
        float startX,        // 出生 X 坐标
        float startY,        // 出生 Y 坐标
        const MoveStrategy& movement, // 出生后的移动轨迹
        const std::vector<BarrageTask>& tasks = {}) { // 初始弹幕任务，可省略

		std::vector<EnemySpawnDef> members;
		const int safeCount = (std::max)(0, count);
		const std::uint64_t intervalFrames = GameFramesFromMilliseconds(
			static_cast<std::uint64_t>((std::max)(0, interval)));
		members.reserve(static_cast<std::size_t>(safeCount));
		for (int i = 0; i < safeCount; ++i) {
			EnemySpawnDef member;
			member.delayFrames = intervalFrames * static_cast<std::uint64_t>(i);
			member.hp = hp;
			member.type = type;
			member.startX = startX;
			member.startY = startY;
			member.moveLogic = movement;
			member.initTasks = tasks;
			members.push_back(std::move(member));
		}
		return MakeStageWave(startTime, std::move(members));
    }

    // 创建需要在敌人停留阶段发射的弹幕任务。
    // omega 是每发角度增量；dir 决定旋转方向；startDelay 让多组任务错开首发。
    BarrageTask MakeHoldingTask(const ShotPattern& pattern, int interval, float omega,
        int startDelay = 0, int dir = 1) {
        BarrageTask task(pattern, interval);
        task.requireHolding = true; // 敌人进入停留状态后才允许发射
        task.omega = omega;
        task.dir = dir;
        task.startDelay = FramesFromMs(startDelay);
        return task;
    }
}

void Game::InitStageDemo(std::vector<StageEvent>& events) {
    const float left = (float)LeftEdge; // 游戏区域左边界
    const float right = (float)Right; // 游戏区域右边界
    const float top = (float)TopEdge; // 游戏区域上边界
    const float centreX = LeftEdge + WIDTH * 0.5f; // 游戏区域水平中心
	/*
    // 0-12s：双列开场，低速直线弹仅用于教学。
    const std::vector<BarrageTask> openingTasks = { // 开场普通敌人携带的低频直线弹
        BarrageTask(BulletPatterns::Down(2.0f, BulletStyle::GREEN_), 1650)
    };
    events.push_back(MakeStageSpawn(0, 8, 450, eType::normal, 1, left - 40.0f, top + 80.0f,
        Moves::BezierPass({ left - 40.0f, top + 80.0f }, { left + 80.0f, top + 110.0f },
            { centreX - 180.0f, top + 260.0f }, { left + WIDTH * 0.42f, Bottom + 80.0f }, 5200, true, 0.30f, 0.62f), openingTasks));
    events.push_back(MakeStageSpawn(0, 8, 450, eType::normal, 1, right + 40.0f, top + 80.0f,
        Moves::BezierPass({ right + 40.0f, top + 80.0f }, { right - 80.0f, top + 110.0f },
            { centreX + 180.0f, top + 260.0f }, { left + WIDTH * 0.58f, Bottom + 80.0f }, 5200, true, 0.30f, 0.62f), openingTasks));

    // 12-27s：燕返交叉，仅在贝塞尔中段发射少量放射弹。
    const std::vector<BarrageTask> swallowTasks = { // 燕返编队携带的少量放射弹
        BarrageTask(BulletPatterns::Mill(2.15f, 6, BulletStyle::BLUE_), 2500)
    };
    events.push_back(MakeStageSpawn(12000, 10, 500, eType::normal, 1, left - 45.0f, top + 150.0f,
        Moves::BezierPass({ left - 45.0f, top + 150.0f }, { left + 190.0f, top + 40.0f },
            { right - 190.0f, top + 340.0f }, { right + 70.0f, top + 220.0f }, 6200, true, 0.35f, 0.65f), swallowTasks));
    events.push_back(MakeStageSpawn(12000, 10, 500, eType::normal, 1, right + 45.0f, top + 150.0f,
        Moves::BezierPass({ right + 45.0f, top + 150.0f }, { right - 190.0f, top + 40.0f },
            { left + 190.0f, top + 340.0f }, { left - 70.0f, top + 220.0f }, 6200, true, 0.35f, 0.65f), swallowTasks));

    // 27-42s：三点花阵，精英仅在停稳后发射，首发依次错开 0/300/600ms。
    BarrageTask flowerLeft = MakeHoldingTask(BulletPatterns::Mill(2.25f, 8, BulletStyle::BLUE_), 1500, 0.0f, 0); // 左侧停留精英的蓝色花弹
    BarrageTask flowerCenterBlue = MakeHoldingTask(BulletPatterns::Mill(2.1f, 7, BulletStyle::BLUE_), 1700, 0.0f, 300); // 中央精英第一组花弹
    BarrageTask flowerCenterRed = MakeHoldingTask(BulletPatterns::Mill(2.1f, 7, BulletStyle::RED_), 1700, 0.0f, 600); // 中央精英错开发射的红色花弹
    BarrageTask flowerRight = MakeHoldingTask(BulletPatterns::Mill(2.25f, 8, BulletStyle::RED_), 1500, 0.0f, 300); // 右侧停留精英的红色花弹
    events.push_back(MakeStageSpawn(27000, 1, 0, eType::elf, 20, left + 90.0f, top - 50.0f,
        Moves::EnterHoldExit({ left + 90.0f, top - 50.0f }, { left + 160.0f, top + 175.0f }, 1800, 8500, 180.0f), { flowerLeft }));
    events.push_back(MakeStageSpawn(27300, 1, 0, eType::elf, 20, centreX, top - 60.0f,
        Moves::EnterHoldExit({ centreX, top - 60.0f }, { centreX, top + 125.0f }, 1800, 8800, 190.0f), { flowerCenterBlue, flowerCenterRed }));
    events.push_back(MakeStageSpawn(27600, 1, 0, eType::elf, 20, right - 90.0f, top - 50.0f,
        Moves::EnterHoldExit({ right - 90.0f, top - 50.0f }, { right - 160.0f, top + 175.0f }, 1800, 8500, 180.0f), { flowerRight }));

    // 42-57s：中央风廊。两列反相折返，中心始终没有生成源。
    const std::vector<BarrageTask> windLeftTasks = { // 左侧风廊敌人发射蓝色直线弹
        BarrageTask(BulletPatterns::Down(2.35f, BulletStyle::BLUE_), 1350)
    };
    const std::vector<BarrageTask> windRightTasks = { // 右侧风廊敌人发射红色直线弹
        BarrageTask(BulletPatterns::Down(2.35f, BulletStyle::RED_), 1350)
    };
    events.push_back(MakeStageSpawn(42000, 11, 520, eType::normal, 1, left + 150.0f, top - 35.0f,
        Moves::ZigzagDive(left + 165.0f, top - 35.0f, 72.0f, 1700, 205.0f, 0.0f), windLeftTasks));
    events.push_back(MakeStageSpawn(42000, 11, 520, eType::normal, 1, right - 150.0f, top - 35.0f,
        Moves::ZigzagDive(right - 165.0f, top - 35.0f, 72.0f, 1700, 205.0f, PI), windRightTasks));
    BarrageTask sideAim = MakeHoldingTask(BulletPatterns::Aimed(3.3f, 34, 1, BulletStyle::GREEN_), 2600, 0.0f, 500); // 两侧停留精英的延迟自机狙
    events.push_back(MakeStageSpawn(44700, 1, 0, eType::elf, 28, left - 40.0f, top + 190.0f,
        Moves::EnterHoldExit({ left - 40.0f, top + 190.0f }, { left + 78.0f, top + 205.0f }, 1400, 7200, 190.0f), { sideAim }));
    events.push_back(MakeStageSpawn(45100, 1, 0, eType::elf, 28, right + 40.0f, top + 190.0f,
        Moves::EnterHoldExit({ right + 40.0f, top + 190.0f }, { right - 78.0f, top + 205.0f }, 1400, 7200, 190.0f), { sideAim }));

    // 57-72s：环祭编队，八个护卫只移动，中央精英停稳后低密度发射。
    BarrageTask ritualRing = MakeHoldingTask(BulletPatterns::Ring(2.1f, 72, 12, BulletStyle::GREEN_), 3000, 0.0f, 300); // 中央精英的环形弹
    BarrageTask ritualAim = MakeHoldingTask(BulletPatterns::Aimed(3.1f, 46, 1, BulletStyle::RED_), 3600, 0.0f, 1000); // 中央精英的延迟瞄准弹
    events.push_back(MakeStageSpawn(57000, 1, 0, eType::elf, 30, centreX, top - 60.0f,
        Moves::EnterHoldExit({ centreX, top - 60.0f }, { centreX, top + 145.0f }, 1700, 9000, 180.0f), { ritualRing, ritualAim }));
	std::vector<EnemySpawnDef> ringGuardians;
	ringGuardians.reserve(8);
	for (int i = 0; i < 8; ++i) {
        const float angle = i * (2.0f * PI / 8.0f); // 第 i 个护卫在环形编队中的角度
		EnemySpawnDef guardian;
		guardian.hp = 7;
		guardian.type = eType::normal;
		guardian.startX = centreX + 150.0f * cos(angle);
		guardian.startY = top + 150.0f + 70.0f * sin(angle);
		guardian.moveLogic = Moves::OrbitThenExit(
			{ centreX, top + 155.0f }, 150.0f, 70.0f, 7000, angle, (i % 2) == 0);
		ringGuardians.push_back(std::move(guardian));
    }
	events.push_back(MakeStageWave(57400, std::move(ringGuardians)));

    // 72-87s：蛇行突击，左右入口交替，每只仅有一到两次自机狙机会。
    const std::vector<BarrageTask> snakeAim = { // 蛇行普通敌人携带的低频瞄准弹
        BarrageTask(BulletPatterns::Aimed(3.4f, 0, 1, BulletStyle::GREEN_), 2500)
    };
    events.push_back(MakeStageSpawn(72000, 15, 1000, eType::normal, 1, left + 105.0f, top - 40.0f,
        Moves::ZigzagDive(left + 125.0f, top - 40.0f, 95.0f, 1500, 235.0f, 0.0f), snakeAim));
    events.push_back(MakeStageSpawn(72500, 15, 1000, eType::normal, 1, right - 105.0f, top - 40.0f,
        Moves::ZigzagDive(right - 125.0f, top - 40.0f, 95.0f, 1500, 235.0f, PI), snakeAim));

    // 87-103s：镜门夹击，四只精英分两批镜像停稳后发射低密度曲线弹。
    BarrageTask blueGate = MakeHoldingTask(BulletPatterns::Petal(2.0f, 6, 0.007f, 720, +1, BulletStyle::BLUE_), 2800, 9.0f, 0); // 镜门左侧精英发射的蓝色曲线弹
    BarrageTask redGate = MakeHoldingTask(BulletPatterns::Petal(2.0f, 6, 0.007f, 720, -1, BulletStyle::RED_), 2800, 9.0f, 300, -1); // 镜门右侧精英反向发射红色曲线弹
    events.push_back(MakeStageSpawn(87000, 1, 0, eType::elf, 35, left - 50.0f, top + 140.0f,
        Moves::EnterHoldExit({ left - 50.0f, top + 140.0f }, { left + 125.0f, top + 155.0f }, 1500, 7600, 185.0f), { blueGate }));
    events.push_back(MakeStageSpawn(87000, 1, 0, eType::elf, 35, right + 50.0f, top + 140.0f,
        Moves::EnterHoldExit({ right + 50.0f, top + 140.0f }, { right - 125.0f, top + 155.0f }, 1500, 7600, 185.0f), { redGate }));
    events.push_back(MakeStageSpawn(87700, 1, 0, eType::elf, 35, left - 50.0f, top + 215.0f,
        Moves::EnterHoldExit({ left - 50.0f, top + 215.0f }, { left + 190.0f, top + 215.0f }, 1500, 7200, 190.0f), { blueGate }));
    events.push_back(MakeStageSpawn(87700, 1, 0, eType::elf, 35, right + 50.0f, top + 215.0f,
        Moves::EnterHoldExit({ right + 50.0f, top + 215.0f }, { right - 190.0f, top + 215.0f }, 1500, 7200, 190.0f), { redGate }));

    // 103-116s：万华终幕。FigureEight 每 3 秒切换 segment，二者交换曲线/环绕弹。
    BarrageTask figurePetal = MakeHoldingTask(BulletPatterns::Petal(2.05f, 7, 0.008f, 760, +1, BulletStyle::BLUE_), 2500, 10.0f, 0); // 八字轨迹一侧使用的曲线弹
    figurePetal.requireHolding = false;
    figurePetal.requiredMotionSegment = 0;
    BarrageTask figureOrbit = MakeHoldingTask(BulletPatterns::OrbitRelease(2.55f, 0.042f, 12, 760, -1, 0.16f, BulletStyle::RED_), 3200, 0.0f, 0); // 八字轨迹另一阶段使用的环绕弹
    figureOrbit.requireHolding = false;
    figureOrbit.requiredMotionSegment = 1;
    events.push_back(MakeStageSpawn(103000, 1, 0, eType::elf, 30, centreX - 125.0f, top + 160.0f,
        Moves::FigureEight({ centreX - 115.0f, top + 175.0f }, 105.0f, 48.0f, 5200, 0.0f, 11000, 210.0f), { figurePetal, figureOrbit }));
    // 第二只敌人走同一套八字轨迹，但配色与路点段都交换过来，
    // 因此弹型要在创建时就分开，不能再靠改 style 字段复用同一条任务。
    BarrageTask figurePetal2 = MakeHoldingTask(BulletPatterns::Petal(2.05f, 7, 0.008f, 760, +1, BulletStyle::RED_), 2500, 10.0f, 0);
    figurePetal2.requireHolding = false;
    figurePetal2.requiredMotionSegment = 1;
    BarrageTask figureOrbit2 = MakeHoldingTask(BulletPatterns::OrbitRelease(2.55f, 0.042f, 12, 760, -1, 0.16f, BulletStyle::BLUE_), 3200, 0.0f, 0);
    figureOrbit2.requireHolding = false;
    figureOrbit2.requiredMotionSegment = 0;
    events.push_back(MakeStageSpawn(103000, 1, 0, eType::elf, 48, centreX + 125.0f, top + 160.0f,
        Moves::FigureEight({ centreX + 115.0f, top + 175.0f }, 105.0f, 48.0f, 5200, PI, 11000, 210.0f), { figurePetal2, figureOrbit2 }));
    events.push_back(MakeStageSpawn(105000, 4, 550, eType::normal, 1, left - 35.0f, top + 90.0f,
        Moves::BezierPass({ left - 35.0f, top + 90.0f }, { left + 65.0f, top + 35.0f },
            { left + 80.0f, Bottom - 80.0f }, { left - 80.0f, Bottom + 30.0f }, 6000)));
    events.push_back(MakeStageSpawn(105000, 4, 550, eType::normal, 1, right + 35.0f, top + 90.0f,
        Moves::BezierPass({ right + 35.0f, top + 90.0f }, { right - 65.0f, top + 35.0f },
            { right - 80.0f, Bottom - 80.0f }, { right + 80.0f, Bottom + 30.0f }, 6000)));
	*/
    // 116s：停止生成并让场上非 Boss 敌人离场；清场后继续到 Boss 事件。

    StageEvent retreat;
    retreat.frame = GameFramesFromMilliseconds(sanaePlaying);
    retreat.type = StageEventType::RetreatNonBossEnemies;
    events.push_back(retreat);

    StageEvent waitForClear;
    waitForClear.frame = retreat.frame;
    waitForClear.order = 1;
    waitForClear.type = StageEventType::WaitForEnemiesClear;
    events.push_back(waitForClear);
}

void Game::InitNormalLevels() {
    std::vector<StageEvent> events;
    InitStageDemo(events);
    AddSanaeBossEvent(events,
        GameFramesFromMilliseconds(sanaePlaying + 2500));
    stageTimeline.Load(std::move(events));
}

void Game::InitAILevel() {
    std::vector<StageEvent> events;
    AddSanaeBossEvent(events, GameFramesFromMilliseconds(2500));
    stageTimeline.Load(std::move(events));
}

void Game::AddSanaeBossEvent(std::vector<StageEvent>& events, std::uint64_t frame) {
    StageEvent bossEvent;
    bossEvent.frame = frame;
	bossEvent.type = StageEventType::SpawnWave;
	bossEvent.spawnWave.members.push_back(MakeSanaeBossSpawn());
    events.push_back(std::move(bossEvent));
}

EnemySpawnDef Game::MakeSanaeBossSpawn() {
	// 普通模式与 AI 演示复用阶段数据，但运行时控制器仍由各自 Enemy 持有。
	EnemySpawnDef sanae;
	sanae.type = eType::boss;
	sanae.hp = 600;
	sanae.startX = (float)LeftEdge;
	sanae.startY = (float)TopEdge;
	sanae.onBossEvent = [this](float x, float y, int id) {
        if (id == 1) {
            Audio.play(L"spell");
            Effects.spawn(EffectType::SPELL_CUTIN, 0, 0, false);
            Effects.spawn(EffectType::SPELL_NAME, 0, 0, false);
            BG.setMode(BGMode::BOSS_SPELL);
            Barr.cancelBarrage();
        }
        else if (id == 2) {
            Audio.play(L"damage");
            Effects.spawn(EffectType::EXPLOSION, x, y);
            BG.setMode(BGMode::NORMAL);
            E.dropQueue.push_back({ x, y, 10 });
            Effects.clearSpellName();
            Barr.cancelBarrage();
        }
    };
	AddSanaePhases(sanae.bossPhases);
    return sanae;
}

void Game::AddSanaePhases(std::vector<BossPhase>& phases) {
	// Phase 1：星形开幕。40 步拼出一颗五角星，每步在 5 个环绕方位各放一颗。
	BossPhase p1(600, 30000, Moves::bossEnter(80.0f), false, 1, 2000);
	p1.tasks.push_back(BarrageTask(
		BulletPatterns::Star(162.0f, 100.0f, 0.3f, 0.02f, 1500, 40, 5, BulletStyle::BLUE_),
		5000, 40, 15));
	phases.push_back(std::move(p1));

	// Phase 2：左右两根风车悬臂，外加低频自机狙。
	BossPhase p2(600, 45000, Moves::Stay(), true, 1000);
	BarrageTask leftWindmill(BulletPatterns::Mill(3.0f, 1, BulletStyle::RICE_BULE), 40);
	leftWindmill.omega = 20.3f;
	leftWindmill.headingBias = 1.2f;    // 保留旧版每波 +1.2° 的错位
	leftWindmill.headingJitter = 0.55f; // 再叠一点抖动，打破单悬臂的规则空隙
	leftWindmill.anchorMode = EmitterAnchor::ENEMY_OFFSET;
	leftWindmill.offsetX = -200;
	BarrageTask rightWindmill(BulletPatterns::Mill(3.0f, 1, BulletStyle::RICE_BULE), 40);
	rightWindmill.omega = 20.3f;
	rightWindmill.headingBias = 1.2f;
	rightWindmill.headingJitter = 0.55f;
	rightWindmill.dir = -1;
	rightWindmill.anchorMode = EmitterAnchor::ENEMY_OFFSET;
	rightWindmill.offsetX = 200;
	p2.tasks.push_back(leftWindmill);
	p2.tasks.push_back(rightWindmill);
	p2.tasks.push_back(BarrageTask(BulletPatterns::Aimed(4.0f, 150, 1, BulletStyle::RED_), 800));
	phases.push_back(std::move(p2));

	// Phase 3：摆头风车。扫射 1 秒后停顿 200ms 并反向，蓝红两组错开配色。
	BossPhase p3(600, 45000, Moves::BurstWaypointPatrol({
		{ LeftEdge + WIDTH * 0.50f, TopEdge + 120.0f },
		{ LeftEdge + WIDTH * 0.24f, TopEdge + 185.0f },
		{ LeftEdge + WIDTH * 0.76f, TopEdge + 185.0f }
		}, 1700, 900, true), false, 0);
	BarrageTask swingBlue(BulletPatterns::Mill(3.0f, 8, BulletStyle::RICE_BULE), 100, 1, 1000);
	swingBlue.omega = 8.0f;
	swingBlue.dir = 1;
	swingBlue.swingPauseMs = 200;
	BarrageTask swingRed(BulletPatterns::Mill(3.0f, 8, BulletStyle::RICE_RED), 100, 1, 1000);
	swingRed.omega = 8.0f;
	swingRed.dir = -1;
	swingRed.swingPauseMs = 200;
	p3.tasks.push_back(swingBlue);
	p3.tasks.push_back(swingRed);
	phases.push_back(std::move(p3));

	// Phase 4：24 向放射 + 两对自机狙。
	BossPhase p4(600, 45000, Moves::MoveTo(LeftEdge + WIDTH * 0.5f, TopEdge + 180.0f, 80.0f), true, 1000);
	p4.tasks.push_back(BarrageTask(BulletPatterns::Mill(3.0f, 24, BulletStyle::RICE_BULE), 500));
	p4.tasks.push_back(BarrageTask(BulletPatterns::Aimed(4.0f, 150, 2, BulletStyle::RED_), 1500));
	phases.push_back(std::move(p4));

	// Phase 5：一大一小两颗星的叠加。
	BossPhase p5(600, 60000, Moves::FlowerPath(
		{ LeftEdge + WIDTH * 0.5f, TopEdge + 165.0f }, 205.0f, 52.0f, 9000, 5), false, 1000);
	p5.tasks.push_back(BarrageTask(
		BulletPatterns::Star(370.0f, 100.0f, 0.5f, 0.02f, 1500, 40, 12, BulletStyle::RED_),
		5000, 40, 15));
	p5.tasks.push_back(BarrageTask(
		BulletPatterns::Star(162.0f, 100.0f, 0.3f, 0.02f, 1500, 40, 5, BulletStyle::BLUE_),
		5000, 40, 15));
	phases.push_back(std::move(p5));

	// Phase 6：慢速大弹旋转 + 快速小弹旋转。
	BossPhase p6(800, 45000, Moves::EllipsePatrol(
		{ LeftEdge + WIDTH * 0.5f, TopEdge + 160.0f }, 175.0f, 48.0f, 7600, PI, false), true, 1000);
	BarrageTask spinBig(BulletPatterns::Mill(1.5f, 6, BulletStyle::BLUE_BIG), 350);
	spinBig.omega = 8.0f;
	p6.tasks.push_back(spinBig);
	BarrageTask spinGreen(BulletPatterns::Mill(3.0f, 12, BulletStyle::GREEN_), 100);
	spinGreen.omega = 15.0f;
	spinGreen.headingBias = 1.2f;
	spinGreen.headingJitter = 0.55f;
	p6.tasks.push_back(spinGreen);
	phases.push_back(std::move(p6));

	// Phase 7：风符「双旋翠岚」，两组独立累计角的曲线花瓣。
	BossPhase p7(750, 42000,
		[](Enemy* enemy, int timePassed) {
			enemy->x = CentralX + 150.0f * sin(timePassed * 0.00135f);
			enemy->y = TopEdge + 165.0f;
			enemy->motionState = MotionState::MOVING;
			enemy->fire = true;
		}, false, 0);
	BarrageTask bluePetal(BulletPatterns::Petal(2.45f, 10, 0.0105f, 950, +1, BulletStyle::BLUE_), 2300, 6, 85);
	bluePetal.omega = 11.0f;
	bluePetal.currentAngle = -11.0f; // 第一发先加 -11+11，正好从 0 度开始。
	BarrageTask redPetal(BulletPatterns::Petal(2.45f, 10, 0.0105f, 950, -1, BulletStyle::RED_), 2300, 6, 85);
	redPetal.omega = 11.0f;
	redPetal.dir = -1;
	redPetal.currentAngle = 29.0f;   // 同理，首圈落到 +18 度。
	p7.tasks.push_back(bluePetal);
	p7.tasks.push_back(redPetal);
	// 低频镜像风墙只作为阶段提示；左右内沿始终由弹型保留 42px 安全通道。
	BarrageTask windWall(BulletPatterns::SineWall(2.25f, 0.058f, 10, 88.0f, +1, 0.32f, BulletStyle::GREEN_), 5200);
	windWall.startDelay = FramesFromMs(1150);
	p7.tasks.push_back(windWall);
	phases.push_back(std::move(p7));

	// Phase 8：奇迹「星环再定向」，每颗只保存一次自机坐标快照。
	BossPhase p8(800, 45000, Moves::MoveTo(LeftEdge + WIDTH * 0.5f, TopEdge + 150, 12.0f), true, 1001);
	BarrageTask brakeRing(BulletPatterns::BrakeRing(3.1f, 30, 950, 0.075f, BulletStyle::BLUE_), 3400, 3, 170);
	brakeRing.omega = 7.5f;
	brakeRing.requireHolding = true;
	p8.tasks.push_back(brakeRing);
	phases.push_back(std::move(p8));

	// Phase 9：秘术「万华天穹」。红环 700ms、花瓣 1100ms 后启动，和蓝环错开。
	BossPhase p9(1000, 55000, Moves::FlowerPath(
		{ LeftEdge + WIDTH * 0.5f, TopEdge + 165.0f }, 185.0f, 45.0f, 7600, 4, PI * 0.5f), true, 1002);
	BarrageTask blueOrbit(BulletPatterns::OrbitRelease(3.15f, 0.045f, 32, 900, +1, 0.20f, BulletStyle::BLUE_), 3000, 2, 150);
	BarrageTask redOrbit(BulletPatterns::OrbitRelease(2.85f, 0.040f, 24, 1100, -1, 0.16f, BulletStyle::RED_), 3400, 2, 180);
	redOrbit.startDelay = FramesFromMs(700);
	BarrageTask finishingPetal(BulletPatterns::Petal(2.15f, 8, 0.0080f, 800, +1, BulletStyle::GREEN_), 4700, 3, 110);
	finishingPetal.omega = 9.0f;
	finishingPetal.currentAngle = -9.0f;
	finishingPetal.startDelay = FramesFromMs(1100);
	p9.tasks.push_back(blueOrbit);
	p9.tasks.push_back(redOrbit);
	p9.tasks.push_back(finishingPetal);
	phases.push_back(std::move(p9));
}

void Game::HeroControl() {
	Hero.draw(static_cast<std::int64_t>(worldFrame));
	Hero.move(static_cast<std::int64_t>(worldFrame));

	static bool xPressed = false;
	if (GetAsyncKeyState('X') & 0x8000) {
		if (!xPressed) {
			if (Hero.tryUseBomb()) {
				CastSpellCard();
			}
			xPressed = true;
		}
	}
	else {
		xPressed = false;
	}
}

void Game::Bullets() {

	if (GetAsyncKeyState('Z') & 0x8000) { B.setFire(true); }

	// AI 开火
	if (Hero.fire) { B.setFire(true); }
	B.createBullet(&Hero, bulletLevel, E.getList());
}

// 每帧调度所有敌人的弹幕任务。
//
// 一个任务 = 一份弹型 + 一套节拍。这里只负责节拍：判断这一帧该不该开火、
// 从哪个点开火、开火前累计角度要不要推进。打出什么形状完全由 ShotPattern
// 决定，所以新增一种弹幕只要往 BulletPatterns 里加一个工厂，本函数不必改动。
void Game::Barrages() {
	const std::int64_t now = static_cast<std::int64_t>(worldFrame);

	for (Enemy* en : E.getList()) {
		if (en == nullptr || !en->isAlive() || !en->isFire()) continue;

		for (BarrageTask& task : en->GetTasks()) {
			if (!task.pattern) continue;
			if (task.requireHolding && en->motionState != MotionState::HOLDING) continue;
			if (task.requiredMotionSegment >= 0 && en->motionSegment != task.requiredMotionSegment) continue;

			bool fireNow = false;
			bool advanceBurst = true;

			// 摆头型任务把「扫射 / 停顿」做成两态：扫射态（currentBurst == 0）按
			// interval 连续开火，持续 burstInterval 后转入停顿；停顿持续
			// swingPauseMs 后回到扫射并翻转方向。这样同一组任务会来回扫，
			// 而不是单方向转圈。两态切换由这里独占，所以不参与下面的通用连发推进。
			if (task.swingPauseMs > 0) {
				advanceBurst = false;
				if (task.lastBurstTime < 0) {
					task.lastBurstTime = now;
					task.lastTime = now - task.interval;
				}
				if (task.currentBurst == 0) {
					if (now - task.lastTime >= task.interval) {
						task.lastTime = now;
						fireNow = true;
					}
					if (now - task.lastBurstTime >= task.burstInterval) {
						task.currentBurst = 1;
						task.lastBurstTime = now;
					}
				}
				else if (now - task.lastBurstTime >= FramesFromMs(task.swingPauseMs)) {
					task.currentBurst = 0;
					task.lastBurstTime = now;
					task.dir = -task.dir;
				}
			}
			else {
				if (task.currentBurst == 0) {
					if (now - task.lastTime >= task.interval) {
						task.lastTime = now;
						fireNow = true;
					}
				}
				// 连发：第一发之外的部分按 burstInterval 依次放出。
				else if (task.currentBurst < task.burstCount) {
					if (now - task.lastBurstTime >= task.burstInterval) fireNow = true;
				}
			}

			if (!fireNow) continue;

			// 发射点：以敌人中心为基准，必要时叠加任务自己的偏移。
			EmitContext ctx;
			ctx.centerX = en->x;
			ctx.centerY = en->y;
			ctx.x = en->x;
			ctx.y = en->y;
			if (task.anchorMode == EmitterAnchor::ENEMY_OFFSET) {
				ctx.x += static_cast<float>(task.offsetX);
				ctx.y += static_cast<float>(task.offsetY);
			}
			// 自机坐标只在开火这一刻取一次；弹型把它当快照存进子弹，之后不再追踪。
			ctx.aimX = Hero.x;
			ctx.aimY = Hero.y;
			ctx.burst = task.currentBurst;

			// 先推进累计角度再发射：关卡数据里给出的初值因此就是「第一发的朝向」。
			// headingBias 用于制造固定错位，headingJitter 用于打散多悬臂的规则空隙。
			if (task.omega != 0.0f || task.headingBias != 0.0f) {
				float step = task.omega + task.headingBias;
				if (task.headingJitter > 0.0f) {
					task.jitterState = task.jitterState * 1664525u + 1013904223u;
					const float unit = (float)((task.jitterState >> 8) & 0xFFFFu) / 65535.0f;
					step += (unit * 2.0f - 1.0f) * task.headingJitter;
				}
				task.currentAngle += step * task.dir;
			}
			ctx.heading = task.currentAngle;

			// 需要成组锁定的弹型（环形、星形）每轮连发分配一个新组号，组内所有
			// 子弹共用，直到整组离场才解锁。弹型自己声明要不要锁，关卡数据不用管。
			int group = -1;
			if (task.pattern->LocksGroup()) {
				if (task.groupId < 0 || task.currentBurst == 0) task.groupId = Barrage::AllocGroup();
				group = task.groupId;
			}

			Barr.SpawnPattern(*task.pattern, ctx, group);

			if (advanceBurst) {
				++task.currentBurst;
				task.lastBurstTime = now;
				if (task.currentBurst >= task.burstCount) task.currentBurst = 0;
			}
		}
	}
	Barr.update(now);
}

void Game::Enemies(std::uint64_t frame) {
	auto& enemies = E.getList();
	for (auto it = enemies.begin(); it != enemies.end(); ) {
		Enemy* e = *it;
		if (e == nullptr || !e->isAlive()) {
			if (e != nullptr) {
				delete e; 
			}
			it = enemies.erase(it); 
		}
		else {
			++it;
		}
	}
	E.moveEnemy(frame);
	E.drawAll();
	E.outBound();
}

void Game::UpdateItems() {
	// 生成新道具 (从 EnemyManager 获取掉落请求)
	auto drops = E.popDrops();
	for (auto& d : drops) {
		for (int i = 0; i < d.count; ++i) {
			// 随机撒开一点
			float offX = (rand() % 20) - 10.0f;
			float offY = (rand() % 20) - 10.0f;
			Item* it = new Item(d.x + offX, d.y + offY);
			items.push_back(it);
		}
	}

	// 移动与拾取
	float heroCx = Hero.x + Hero::getWidth() / 2;
	float heroCy = Hero.y + Hero::getHeight() / 2;

	for (auto it = items.begin(); it != items.end(); ) {
		Item* item = *it;

		// 磁力判断
		float dx = item->x - heroCx;
		float dy = item->y - heroCy;
		if (dx * dx + dy * dy < 100 * 100) item->setMagnet(true);

		// 磁力移动逻辑
		if (item->isMagnet()) {
			// 简单的飞向自机算法
			float dx = heroCx - item->x;
			float dy = heroCy - item->y;
			float angle = atan2(dy, dx);
			float speed = 8.0f; // 吸附速度
			item->x += speed * cos(angle);
			item->y += speed * sin(angle);
		}
		else {
			item->move(); // 普通移动
		}

		item->draw();

		// 拾取检测 
		if (checkCircleCollide(item->x + 8, item->y + 8, 8, heroCx, heroCy, 16)) { 
			Hero.addPower(1);
			delete item;
			it = items.erase(it);
			continue;
		}
		// 越界删除
		if (item->y > HEIGHT) {
			delete item;
			it = items.erase(it);
		}
		else {
			++it;
		}
	}
}

void Game::CheckCollision() {

	float heroR = (float)Hero.JudgeR - 1;
	float bulletR = 6.0f;
	float barrageR = 5.0f;
	auto& enemies = E.getList();
	auto& bullets = B.bulletList;

	// 子弹 vs 敌人 
	for (auto& b : bullets) {
		if (!b->isAlive()) continue;

		float bCx = b->x;
		float bCy = b->y;

		for (auto it = enemies.begin(); it != enemies.end(); ) {
			Enemy* enemy = *it;
			if (!enemy->isAlive()) { ++it; continue; }

			float eCx = enemy->x;
			float eCy = enemy->y;
			float enemyR = 15.0f;
			if (enemy->type == eType::elf) enemyR = 32.0f;
			else if (enemy->type == eType::boss) enemyR = 30.0f; // 大精灵18，小兵12
			// 粗筛 (性能优化) 
			// 如果 x 或 y 轴的投影距离超过半径之和，绝对不可能相撞
			float rSum = bulletR + enemyR;
			float dx = std::abs(bCx - eCx);
			float dy = std::abs(bCy - eCy);

			if (dx > rSum || dy > rSum) {
				++it;
				continue;
			}
			if (checkCircleCollide(bCx, bCy, bulletR, eCx, eCy, enemyR)) {
				enemy->hp--;
				b->alive = false; 
				// 死亡逻辑
				if (enemy->hp <= 0) {
					// Boss 
					if (enemy->type == eType::boss) {
						// 死亡
						if (!enemy->isAlive()) {
							Game::BG.setMode(BGMode::NORMAL);
							Game::Effects.clearSpellName(); 
							Game::Audio.play(L"break");
							Game::Effects.spawn(EffectType::EXPLOSION, enemy->x, enemy->y);
							EnemyManager::DropReq req = { eCx, eCy, 20 };
							E.dropQueue.push_back(req);
							Hero::addScore(10000);
							delete enemy;
							it = enemies.erase(it);
							goto BulletHitBreak;
						}
						// 阶段结束
						goto BulletHitBreak;
					}

					// 如果是普通敌人
					else {
						Game::Audio.play(L"break");
						Game::Effects.spawn(EffectType::EXPLOSION, enemy->x, enemy->y);

						EnemyManager::DropReq req = { eCx, eCy, 1 };
						if (enemy->type == eType::elf) req.count = 5;
						E.dropQueue.push_back(req);
						Hero::addScore(1000); 

						delete enemy;
						it = enemies.erase(it);
						goto BulletHitBreak;
					}
				}
				// 没死
				goto BulletHitBreak;
			}
			++it;
		}
		continue; 
	BulletHitBreak:
		continue; 
	}

	// 弹幕 vs 自机 
	if (!Hero.isInvincible()) {
		for (auto* b : Barr.barrList) {
			if (!b->isAlive()) continue;
			// 弹幕判定半径 
			float barrCx = b->x;
			float barrCy = b->y;
			float bR = (float)b->getWidth() / 2; 
			float barrR = 0;
			if (b->getStyle() == BulletStyle::RICE_BULE || b->getStyle() == BulletStyle::RICE_RED) barrR = bR;
			else barrR = bR - 4;

			if (checkCircleCollide(Hero.x, Hero.y, heroR, barrCx, barrCy, barrR)) {
				Hero.hit();
				Game::Audio.play(L"dead");
				b->alive = false;
				break; 
			}
		}
	}

	// 敌人 vs 自机 
	if (!Hero.isInvincible()) {
		float heroR = (float)Hero.JudgeR;

		for (auto* e : E.getList()) {
			if (e == nullptr) continue;
			if (!e->isAlive()) continue;

			float eCx = e->x;
			float eCy = e->y;
			float eR = (float)std::min(e->width, e->height) / 3; 

			if (checkCircleCollide(Hero.x, Hero.y, heroR, eCx, eCy, eR)) {
				Hero.hit();
				Game::Audio.play(L"dead");
				break;
			}
		}
	}

	// 符卡碰撞逻辑
	if (isSpellActive && !spellBarrages.empty()) {

		// 符卡弹幕 vs 敌方弹幕
		for (auto& eb : Barr.barrList) { 
			if (!eb->alive || eb->isCancelImmune()) continue;
			float sbx = eb->x - Hero.x;
			float sby = eb->y - Hero.y;
			float dist = sbx * sbx + sby * sby;

			if (dist - (spellRadius + 100) * (spellRadius + 100) < 100) {
				if (eb->alive) {
					eb->alive = false;
					Game::Effects.spawn(EffectType::CLEAR_SMALL, eb->x, eb->y);
				}
			}
		}
		
		// 符卡弹幕 vs 敌人
		for (auto* enemy : E.getList()) {
			if (!enemy->isAlive()) continue;
			float enx = enemy->x - Hero.x;
			float eny = enemy->y - Hero.y;
			float dist = enx * enx + eny * eny;
			if (dist - (spellRadius + 100) * (spellRadius + 100) < 100) {
				// 造成伤害
				enemy->hp -= 1;
				if (enemy->type == eType::boss) {
					if (enemy->isAlive()) {
						continue;
					}
				}
				enemy->alive = false;
				Game::Audio.play(L"break");
				Game::Effects.spawn(EffectType::EXPLOSION, enemy->x, enemy->y);
				if (enemy->type == eType::boss) {
					Game::BG.setMode(BGMode::NORMAL);
					Game::Effects.clearSpellName();
				}
			}
		}
	}
}

void Game::updateBoss() {
	Enemy* boss = nullptr;
	for (auto* e : E.getList()) {
		if (e == nullptr || !e->isAlive()) continue;
		if (e->type == eType::boss) {
			boss = e;
			break;
		}
	}
	if (!boss) {
		if (BG.getMode() == BGMode::BOSS_SPELL) {
			BG.setMode(BGMode::NORMAL); // 战斗结束切回普通背景
		}
		return;
	}
	HWND hwnd = GetHWnd();
	if (hwnd == nullptr || !IsWindow(hwnd)) return;
	if (boss->y < 0) return;
	// UI 绘制部分
	int currentHp = boss->hp;
	int maxPhHp = boss->getPhaseMaxHp();
	bool isSpell = boss->isSpellCardState();
	int timeLeft = boss->getPhaseTimeLeft();

	// 绘制 Boss 血条 
	int barW = 400; // 血条总宽
	int barH = 10;  // 血条高度
	int barX = (WIDTH - barW) / 2; 
	int barY = 30;  // 距离顶部 30 

	// 绘制背景槽 (灰色)
	setfillcolor(RGB(50, 50, 50));
	solidrectangle(barX, barY, barX + barW, barY + barH);
	// 绘制当前血量 (非符:白色, 符卡:红色)
	if (maxPhHp > 0) {
		float ratio = (float)currentHp / maxPhHp;
		if (ratio < 0) ratio = 0;
		if (ratio > 1) ratio = 1;
		setfillcolor(isSpell ? RGB(200, 50, 50) : WHITE);
		solidrectangle(barX, barY, barX + (int)(barW * ratio), barY + barH);
	}
	// 绘制血条外框 
	setlinecolor(WHITE);
	rectangle(barX, barY, barX + barW, barY + barH);

	// 绘制数字计时器 
	settextstyle(24, 0, L"Arial");
	// 倒计时少于 10 秒变红，否则白色
	if (timeLeft <= 10) settextcolor(RED);
	else settextcolor(BLUE);
	wchar_t timeStr[16];
	swprintf_s(timeStr, L"%02d", timeLeft);
	outtextxy(WIDTH - 50, 25, timeStr);
	settextcolor(WHITE);
}

void Game::CastSpellCard() {
	// 防止重复释放
	if (isSpellActive) return;

	// 清理可能存在的残留
	ClearSpellBarrages();

	isSpellActive = true;
	spellRadius = 10.0f; // 初始半径
	spellAngle = 0.0f;  // 初始角度
	Game::Audio.play(L"spell");
	Game::Effects.spawn(EffectType::SPELL_CUTIN, 0, 0, true);

	// 只生成 4 个弹幕
	for (int i = 0; i < 4; ++i) {
		Barrage* b = new Barrage(Hero.x, Hero.y);
		b->isFriendly = true; // 标记为友军
		b->alive = true;
		spellBarrages.push_back(b);
	}

	// 开启无敌
	Hero.invincible = true;
	// 设置一个足够长的保底时间，实际结束时间由弹幕飞出屏幕决定
	Hero.invincibleEnd = static_cast<std::int64_t>(worldFrame) + FramesFromMs(10000);
}

void Game::UpdateSpellCard() {
	if (!isSpellActive) return;

	// 更新运动参数
	spellRadius += 3.5f; // 半径扩大速度 
	spellAngle += 0.1f;  // 旋转角速度

	float heroCx = Hero.x;
	float heroCy = Hero.y;
	bool allOut = true;

	// 更新每个的位置
	for (int i = 0; i < spellBarrages.size(); ++i) {
		Barrage* b = spellBarrages[i];

		// 四个弹幕分别偏移 0, 90, 180, 270 度
		float currentB_Angle = spellAngle + i * (3.14159f / 2.0f);

		// x = 圆心x + 半径 * cos(角度)
		b->x = heroCx + spellRadius * cos(currentB_Angle) - b->getWidth() / 2;
		b->y = heroCy + spellRadius * sin(currentB_Angle) - b->getHeight() / 2;
		b->draw();

		// 检查是否还在屏幕内 (只要有一个在屏幕内，符卡就不算结束)
		if (b->x > -100 && b->x < WIDTH + 100 && b->y > -100 && b->y < HEIGHT + 100) {
			allOut = false;
		}
	}
	// 如果半径很大了，且所有弹幕都出界了
	if (allOut && spellRadius > WIDTH) {
		isSpellActive = false;
		Hero.invincible = false; 
		ClearSpellBarrages();    
	}
}

void Game::ClearSpellBarrages() {
	for (auto* b : spellBarrages) delete b;
	spellBarrages.clear();
}

void Game::DrawDebug() {
	if ((GetAsyncKeyState(VK_TAB) & 0x8000) == 0) return;

	// 绘制敌人中心和判定圈
	for (auto* e : E.getList()) {
		if (e == nullptr) continue;
		if (!e->isAlive()) continue;
		setlinecolor(RED);
		setlinestyle(PS_SOLID, 1);
		setfillcolor(RED);
		// 中心点
		fillcircle((int)e->x, (int)e->y, 3);
		// 判定圈
		setlinecolor(GREEN);
		circle((int)e->x, (int)e->y, (int)(e->type == eType::boss ? 35 : 12));
	}
}

void Game::adjustWindow() {
	HWND hwnd = GetHWnd();
	ImmAssociateContext(hwnd, NULL);
	int scrW = GetSystemMetrics(SM_CXSCREEN);
	int scrH = GetSystemMetrics(SM_CYSCREEN);
	LONG style = GetWindowLong(hwnd, GWL_STYLE);
	int w = screenWidth;
	int h = screenHeight;
	int x = (scrW - w) / 2;
	int y = (scrH - h) / 2;
	MoveWindow(hwnd, x, y, w, h, TRUE);
}

void Game::drawUI() {

	// 置文字样式和颜色
	settextstyle(40, 0, L"微软雅黑", 0, 0, FW_BOLD, false, false, false);
	settextcolor(WHITE);
	setbkmode(TRANSPARENT);

	int uiX = LeftEdge + WIDTH + 30;
	int uiY = 100;

	// 绘制残机
	settextcolor(RED);
	outtextxy(uiX, uiY, L"Player");
	wchar_t lifeStr[16];
	swprintf_s(lifeStr, L"★ × %d", Hero.getLives()); 
	settextcolor(RED); // 残机通常用粉色/红色
	outtextxy(uiX + 10, uiY + 40, lifeStr);

	// 绘制符卡
	uiY += 100;
	settextcolor(YELLOW);
	outtextxy(uiX, uiY, L"Spell");
	wchar_t bombStr[16];
	swprintf_s(bombStr, L"★ × %d", Hero.getBombs()); 
	settextcolor(YELLOW);
	outtextxy(uiX + 10, uiY + 40, bombStr);

}


	
// 主菜单相关方法 

void Game::DrawMainMenu() {
	BG.drawBackdropOnly();

	// 绘制标题
	/**/

	// 按钮参数
	const int btnWidth = 200;
	const int btnHeight = 50;
	const int btnX = (screenWidth - btnWidth) / 2;
	const int btn1Y = 300;
	const int btn2Y = 380;
	const int btn3Y = 460;

	int mouseX = menuCursorX;
	int mouseY = menuCursorY;

	// 绘制按钮1：普通模式
	bool hover1 = (mouseX >= btnX && mouseX <= btnX + btnWidth &&
		mouseY >= btn1Y && mouseY <= btn1Y + btnHeight);
	setfillcolor(hover1 ? RGB(100, 150, 255) : RGB(50, 100, 200));
	solidrectangle(btnX, btn1Y, btnX + btnWidth, btn1Y + btnHeight);
	setlinecolor(WHITE);
	rectangle(btnX, btn1Y, btnX + btnWidth, btn1Y + btnHeight);

	settextstyle(30, 0, L"微软雅黑", 0, 0, FW_NORMAL, false, false, false);
	settextcolor(WHITE);
	wchar_t btn1Text[] = L"普通模式";
	int btn1TextWidth = textwidth(btn1Text);
	outtextxy(btnX + (btnWidth - btn1TextWidth) / 2, btn1Y + 10, btn1Text);

	setbkmode(TRANSPARENT);

	// 绘制按钮2：AI演示
	bool hover2 = (mouseX >= btnX && mouseX <= btnX + btnWidth &&
		mouseY >= btn2Y && mouseY <= btn2Y + btnHeight);
	setfillcolor(hover2 ? RGB(100, 200, 100) : RGB(50, 150, 50));
	solidrectangle(btnX, btn2Y, btnX + btnWidth, btn2Y + btnHeight);
	setlinecolor(WHITE);
	rectangle(btnX, btn2Y, btnX + btnWidth, btn2Y + btnHeight);

	settextcolor(WHITE);
	wchar_t btn2Text[] = L"AI 演示";
	int btn2TextWidth = textwidth(btn2Text);
	outtextxy(btnX + (btnWidth - btn2TextWidth) / 2, btn2Y + 10, btn2Text);

	// 绘制按钮3：RL训练
	bool hover3 = (mouseX >= btnX && mouseX <= btnX + btnWidth &&
		mouseY >= btn3Y && mouseY <= btn3Y + btnHeight);
	setfillcolor(hover3 ? RGB(220, 180, 80) : RGB(170, 120, 40));
	solidrectangle(btnX, btn3Y, btnX + btnWidth, btn3Y + btnHeight);
	setlinecolor(WHITE);
	rectangle(btnX, btn3Y, btnX + btnWidth, btn3Y + btnHeight);

	settextcolor(WHITE);
	wchar_t btn3Text[] = L"RL 训练";
	int btn3TextWidth = textwidth(btn3Text);
	outtextxy(btnX + (btnWidth - btn3TextWidth) / 2, btn3Y + 10, btn3Text);
}

void Game::HandleMenuInput() {
	// 按钮参数（与DrawMainMenu保持一致）
	const int btnWidth = 200;
	const int btnHeight = 50;
	const int btnX = (screenWidth - btnWidth) / 2;
	const int btn1Y = 300;
	const int btn2Y = 380;
	const int btn3Y = 460;

	ExMessage msg;
	while (peekmessage(&msg, EM_MOUSE)) {
		menuCursorX = msg.x;
		menuCursorY = msg.y;
		if (msg.message != WM_LBUTTONDOWN) {
			continue;
		}
		int mouseX = msg.x;
		int mouseY = msg.y;

		if (mouseX >= btnX && mouseX <= btnX + btnWidth &&
			mouseY >= btn1Y && mouseY <= btn1Y + btnHeight) {
			InitNormalPlay();
			currentState = GameState::NORMAL_PLAY;
			return;
		}

		if (mouseX >= btnX && mouseX <= btnX + btnWidth &&
			mouseY >= btn2Y && mouseY <= btn2Y + btnHeight) {
			InitAIDemo();
			currentState = GameState::AI_DEMO;
			return;
		}

		if (mouseX >= btnX && mouseX <= btnX + btnWidth &&
			mouseY >= btn3Y && mouseY <= btn3Y + btnHeight) {
			InitRLTraining();
			currentState = GameState::RL_TRAINING;
			return;
		}
	}
}

void Game::InitNormalPlay() {
	// 清空敌人
	E.clearEnemy();
	// 清空子弹列表
	for (auto* bullet : B.bulletList) {
		delete bullet;
	}
	B.bulletList.clear();
	// 清空弹幕
	Barr.clearBarrage();
	// 清空道具
	for (auto* item : items) {
		delete item;
	}
	items.clear();
	// 清空符卡弹幕
	ClearSpellBarrages();
	stageTimeline.Clear();
	worldFrame = 0;
	InitNormalLevels();
	// 重置其他状态
	enemyFire = false;
	isSpellActive = false;
	bulletLevel = 1;
	// 重新初始化背景和音效
	BG.init();
	Effects.init();
}

void Game::InitRLTraining() {
	// 进入 RL 训练时清空普通关卡和 AI 演示遗留对象，只保留训练服务需要的场景。
	E.clearEnemy();
	for (auto* bullet : B.bulletList) {
		delete bullet;
	}
	B.bulletList.clear();
	Barr.clearBarrage();
	for (auto* item : items) {
		delete item;
	}
	items.clear();
	ClearSpellBarrages();
	stageTimeline.Clear();
	worldFrame = 0;

	enemyFire = false;
	isSpellActive = false;
	BG.init();
	Effects.init();

	if (aiController) {
		aiController->Close();
		delete aiController;
		aiController = nullptr;
	}
	if (aiProcessHandle != NULL) {
		TerminateProcess(aiProcessHandle, 0);
		CloseHandle(aiProcessHandle);
		aiProcessHandle = NULL;
	}
	if (rlTrainingServer) {
		delete rlTrainingServer;
		rlTrainingServer = nullptr;
	}

	// C++ 作为 Gym 环境服务端，Python 训练脚本通过 UDP 9090 请求 reset/step。
	rlTrainingServer = new RLTrainingServer(&Hero, &E, &Barr.barrList);
	if (!rlTrainingServer->Init(9090)) {
		std::cerr << "[Game] RL training server failed to start" << std::endl;
	}
	else {
		std::cout << "[Game] RL training mode is ready" << std::endl;
	}
}

void Game::HandleRLTraining() {
	// 训练模式主循环只负责展示状态和维护窗口；环境推进由 RLTrainingServer 响应 Python 请求触发。
	BG.update();
	BG.draw();

	setbkmode(TRANSPARENT);
	settextstyle(30, 0, L"微软雅黑", 0, 0, FW_BOLD, false, false, false);
	settextcolor(YELLOW);
	outtextxy(50, 50, L"RL Training Mode");

	settextstyle(20, 0, L"微软雅黑", 0, 0, FW_NORMAL, false, false, false);
	settextcolor(WHITE);
	outtextxy(50, 95, L"UDP 9090 等待 Python reset/step");
	outtextxy(50, 125, L"运行 train_sterile.py 开始训练");
	outtextxy(50, 155, L"按 ESC 返回主菜单");

	if (!rlTrainingServer || !rlTrainingServer->IsRunning()) {
		settextcolor(RED);
		outtextxy(50, 190, L"训练服务未运行，检查端口是否被占用");
	}

	// ESC 退出时销毁训练服务，释放 9090 端口，避免下次进入时 bind 失败。
	if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) {
		if (rlTrainingServer) {
			delete rlTrainingServer;
			rlTrainingServer = nullptr;
		}
		currentState = GameState::MAIN_MENU;
		Sleep(200);
	}
}

void Game::InitAIDemo() {
	// AI模式初始化：清空所有游戏对象
	E.clearEnemy();
	// 清空子弹列表
	for (auto* bullet : B.bulletList) {
		delete bullet;
	}
	B.bulletList.clear();
	// 清空弹幕
	Barr.clearBarrage();
	// 清空道具
	for (auto* item : items) {
		delete item;
	}
	items.clear();
	// 清空符卡弹幕
	ClearSpellBarrages();
	stageTimeline.Clear();
	worldFrame = 0;
	InitAILevel();
	// 重置状态
	enemyFire = false;
	isSpellActive = false;
	// 初始化背景
	BG.init();
	if (aiProcessHandle == NULL) {
		STARTUPINFOA si;
		PROCESS_INFORMATION pi;
		ZeroMemory(&si, sizeof(si));
		si.cb = sizeof(si);
		ZeroMemory(&pi, sizeof(pi));

		// 启动 python ai_server.py 
		char cmd[] = "python ai_server.py";

		// CREATE_NEW_CONSOLE 会弹出一个新的控制台黑框显示 AI 日志
		// 如果你以后不想看黑框了，可以把 CREATE_NEW_CONSOLE 换成 CREATE_NO_WINDOW
		if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, NULL, &si, &pi)) {
			aiProcessHandle = pi.hProcess; // 保存进程句柄，以后用来关掉它
			CloseHandle(pi.hThread);
			std::cout << "[Game] 已自动启动 Python AI 服务器" << std::endl;

			// 给 Python 留出 1 秒钟的启动时间，防止 C++ 发包过快导致 10054 报错
			Sleep(1000);
		}
		else {
			std::cerr << "[Game] 启动 Python 服务器失败！" << std::endl;
		}
	}
	// 创建并初始化 AI 控制器
	if (!aiController) {
		aiController = new AIController();
	}
	// 初始化网络（监听端口 9090）
	if (!aiController->Init(9090)) {
		std::cerr << "[Game] AI 控制器初始化失败！" << std::endl;
	}
	// 设置避障参数（危险半径 80 像素，斥力权重 0.8，意图权重 0.2）
	aiController->SetAvoidanceParams(80.0f, 0.8f, 0.2f);
	std::cout << "[Game] AI 演示模式初始化完成" << std::endl;
}

void Game::HandleAIDemo() {
	// 绘制背景
	BG.update();
	BG.draw();

	// 与普通模式保持一致：沿用同一套刷怪/弹幕/碰撞/Boss 逻辑
	HandleRound();

	// 1手动接管无敌时间的解除(因为 AI 模式没有调用 Hero.move())
		if (Hero.invincible && static_cast<std::int64_t>(worldFrame) > Hero.invincibleEnd) {
			Hero.invincible = false;
		}

	// 如果 AI 把残机用光了，强制拉起，保证它可以永远演示下去
	if (!Hero.isAlive()) {
		Hero.alive = true;
	}

	// AI 控制自机移动（混合避障）
	if (aiController) {
		aiController->UpdateHeroControl(Hero, Barr.barrList);
	}

	// 绘制自机
	Hero.draw(static_cast<std::int64_t>(worldFrame));

	// 自机子弹逻辑
	Bullets();

	// 更新特效
	Effects.update(static_cast<std::int64_t>(worldFrame));
	Effects.draw(static_cast<std::int64_t>(worldFrame));

	// 每隔一定帧数发送游戏状态到 Python
	static int frameCounter = 0;
	frameCounter++;
	if (frameCounter >= 10 && aiController) {  // 每 10 帧发送一次（约 6 次/秒）
		aiController->SendGameState(Hero, E.getList(), Barr.barrList);
		frameCounter = 0;
	}

	// 在左上角显示提示文字
	settextstyle(30, 0, L"微软雅黑", 0, 0, FW_BOLD, false, false, false);
	settextcolor(YELLOW);
	setbkmode(TRANSPARENT);
	outtextxy(50, 50, L"AI Demo Mode Running...");

	// 提示：按ESC返回主菜单
	settextstyle(20, 0, L"微软雅黑", 0, 0, FW_NORMAL, false, false, false);
	settextcolor(WHITE);
	outtextxy(50, 100, L"按 ESC 返回主菜单");

	// 检测ESC键返回主菜单
	if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) {
		// 清理 AI 控制器
		if (aiController) {
			aiController->Close();
			delete aiController;
			aiController = nullptr;
		}

		if (aiProcessHandle != NULL) {
			TerminateProcess(aiProcessHandle, 0); // 强制结束进程
			CloseHandle(aiProcessHandle);
			aiProcessHandle = NULL;
			std::cout << "[Game] 已自动关闭 Python AI 服务器" << std::endl;
		}

		currentState = GameState::MAIN_MENU;
		Sleep(200); 
	}
}
