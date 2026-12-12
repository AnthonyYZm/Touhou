#pragma execution_character_set("utf-8")
#include "StageConfig.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace StageConfig {

StageEvent MakeStageWave(int startTimeMs, std::vector<EnemySpawnDef> members) {
	StageEvent event;
	event.frame = GameFramesFromMilliseconds(static_cast<std::uint64_t>(
		(std::max)(0, startTimeMs) + kStageOpeningDelayMs));
	event.type = StageEventType::SpawnWave;
	event.spawnWave.members = std::move(members);
	return event;
}

StageEvent MakeStageSpawn(
	int startTimeMs,
	int count,
	int intervalMs,
	eType type,
	int hp,
	float startX,
	float startY,
	const MoveStrategy& movement,
	const std::vector<BarrageTask>& tasks) {
	std::vector<EnemySpawnDef> members;
	const int safeCount = (std::max)(0, count);
	const std::uint64_t intervalFrames = GameFramesFromMilliseconds(
		static_cast<std::uint64_t>((std::max)(0, intervalMs)));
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
	return MakeStageWave(startTimeMs, std::move(members));
}

BarrageTask MakeHoldingTask(
	const ShotPattern& pattern,
	int intervalMs,
	float omega,
	int startDelayMs,
	int dir) {
	BarrageTask task(pattern, intervalMs);
	task.requireHolding = true; // 敌人进入停留状态后才允许发射
	task.omega = omega;
	task.dir = dir;
	task.startDelay = FramesFromMs(startDelayMs);
	return task;
}

namespace {

void BuildStage1Waves(std::vector<StageEvent>& events) {
	const float left = (float)LeftEdge;          // 游戏区域左边界
	const float right = (float)Right;            // 游戏区域右边界
	const float top = (float)TopEdge;            // 游戏区域上边界
	const float centreX = LeftEdge + WIDTH * 0.5f; // 游戏区域水平中心
	(void)left;
	(void)right;
	(void)top;
	(void)centreX;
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
	BarrageTask flowerLeft = MakeHoldingTask(BulletPatterns::Mill(2.25f, 8, BulletStyle::BLUE_), 1500, 0.0f, 0);
	BarrageTask flowerCenterBlue = MakeHoldingTask(BulletPatterns::Mill(2.1f, 7, BulletStyle::BLUE_), 1700, 0.0f, 300);
	BarrageTask flowerCenterRed = MakeHoldingTask(BulletPatterns::Mill(2.1f, 7, BulletStyle::RED_), 1700, 0.0f, 600);
	BarrageTask flowerRight = MakeHoldingTask(BulletPatterns::Mill(2.25f, 8, BulletStyle::RED_), 1500, 0.0f, 300);
	events.push_back(MakeStageSpawn(27000, 1, 0, eType::elf, 20, left + 90.0f, top - 50.0f,
		Moves::EnterHoldExit({ left + 90.0f, top - 50.0f }, { left + 160.0f, top + 175.0f }, 1800, 8500, 180.0f), { flowerLeft }));
	events.push_back(MakeStageSpawn(27300, 1, 0, eType::elf, 20, centreX, top - 60.0f,
		Moves::EnterHoldExit({ centreX, top - 60.0f }, { centreX, top + 125.0f }, 1800, 8800, 190.0f), { flowerCenterBlue, flowerCenterRed }));
	events.push_back(MakeStageSpawn(27600, 1, 0, eType::elf, 20, right - 90.0f, top - 50.0f,
		Moves::EnterHoldExit({ right - 90.0f, top - 50.0f }, { right - 160.0f, top + 175.0f }, 1800, 8500, 180.0f), { flowerRight }));

	// 42-57s：中央风廊。两列反相折返，中心始终没有生成源。
	const std::vector<BarrageTask> windLeftTasks = {
		BarrageTask(BulletPatterns::Down(2.35f, BulletStyle::BLUE_), 1350)
	};
	const std::vector<BarrageTask> windRightTasks = {
		BarrageTask(BulletPatterns::Down(2.35f, BulletStyle::RED_), 1350)
	};
	events.push_back(MakeStageSpawn(42000, 11, 520, eType::normal, 1, left + 150.0f, top - 35.0f,
		Moves::ZigzagDive(left + 165.0f, top - 35.0f, 72.0f, 1700, 205.0f, 0.0f), windLeftTasks));
	events.push_back(MakeStageSpawn(42000, 11, 520, eType::normal, 1, right - 150.0f, top - 35.0f,
		Moves::ZigzagDive(right - 165.0f, top - 35.0f, 72.0f, 1700, 205.0f, PI), windRightTasks));
	BarrageTask sideAim = MakeHoldingTask(BulletPatterns::Aimed(3.3f, 34, 1, BulletStyle::GREEN_), 2600, 0.0f, 500);
	events.push_back(MakeStageSpawn(44700, 1, 0, eType::elf, 28, left - 40.0f, top + 190.0f,
		Moves::EnterHoldExit({ left - 40.0f, top + 190.0f }, { left + 78.0f, top + 205.0f }, 1400, 7200, 190.0f), { sideAim }));
	events.push_back(MakeStageSpawn(45100, 1, 0, eType::elf, 28, right + 40.0f, top + 190.0f,
		Moves::EnterHoldExit({ right + 40.0f, top + 190.0f }, { right - 78.0f, top + 205.0f }, 1400, 7200, 190.0f), { sideAim }));

	// 57-72s：环祭编队，八个护卫只移动，中央精英停稳后低密度发射。
	BarrageTask ritualRing = MakeHoldingTask(BulletPatterns::Ring(2.1f, 72, 12, BulletStyle::GREEN_), 3000, 0.0f, 300);
	BarrageTask ritualAim = MakeHoldingTask(BulletPatterns::Aimed(3.1f, 46, 1, BulletStyle::RED_), 3600, 0.0f, 1000);
	events.push_back(MakeStageSpawn(57000, 1, 0, eType::elf, 30, centreX, top - 60.0f,
		Moves::EnterHoldExit({ centreX, top - 60.0f }, { centreX, top + 145.0f }, 1700, 9000, 180.0f), { ritualRing, ritualAim }));
	std::vector<EnemySpawnDef> ringGuardians;
	ringGuardians.reserve(8);
	for (int i = 0; i < 8; ++i) {
		const float angle = i * (2.0f * PI / 8.0f);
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
	const std::vector<BarrageTask> snakeAim = {
		BarrageTask(BulletPatterns::Aimed(3.4f, 0, 1, BulletStyle::GREEN_), 2500)
	};
	events.push_back(MakeStageSpawn(72000, 15, 1000, eType::normal, 1, left + 105.0f, top - 40.0f,
		Moves::ZigzagDive(left + 125.0f, top - 40.0f, 95.0f, 1500, 235.0f, 0.0f), snakeAim));
	events.push_back(MakeStageSpawn(72500, 15, 1000, eType::normal, 1, right - 105.0f, top - 40.0f,
		Moves::ZigzagDive(right - 125.0f, top - 40.0f, 95.0f, 1500, 235.0f, PI), snakeAim));

	// 87-103s：镜门夹击，四只精英分两批镜像停稳后发射低密度曲线弹。
	BarrageTask blueGate = MakeHoldingTask(BulletPatterns::Petal(2.0f, 6, 0.007f, 720, +1, BulletStyle::BLUE_), 2800, 9.0f, 0);
	BarrageTask redGate = MakeHoldingTask(BulletPatterns::Petal(2.0f, 6, 0.007f, 720, -1, BulletStyle::RED_), 2800, 9.0f, 300, -1);
	events.push_back(MakeStageSpawn(87000, 1, 0, eType::elf, 35, left - 50.0f, top + 140.0f,
		Moves::EnterHoldExit({ left - 50.0f, top + 140.0f }, { left + 125.0f, top + 155.0f }, 1500, 7600, 185.0f), { blueGate }));
	events.push_back(MakeStageSpawn(87000, 1, 0, eType::elf, 35, right + 50.0f, top + 140.0f,
		Moves::EnterHoldExit({ right + 50.0f, top + 140.0f }, { right - 125.0f, top + 155.0f }, 1500, 7600, 185.0f), { redGate }));
	events.push_back(MakeStageSpawn(87700, 1, 0, eType::elf, 35, left - 50.0f, top + 215.0f,
		Moves::EnterHoldExit({ left - 50.0f, top + 215.0f }, { left + 190.0f, top + 215.0f }, 1500, 7200, 190.0f), { blueGate }));
	events.push_back(MakeStageSpawn(87700, 1, 0, eType::elf, 35, right + 50.0f, top + 215.0f,
		Moves::EnterHoldExit({ right + 50.0f, top + 215.0f }, { right - 190.0f, top + 215.0f }, 1500, 7200, 190.0f), { redGate }));

	// 103-116s：万华终幕。FigureEight 每 3 秒切换 segment，二者交换曲线/环绕弹。
	BarrageTask figurePetal = MakeHoldingTask(BulletPatterns::Petal(2.05f, 7, 0.008f, 760, +1, BulletStyle::BLUE_), 2500, 10.0f, 0);
	figurePetal.requireHolding = false;
	figurePetal.requiredMotionSegment = 0;
	BarrageTask figureOrbit = MakeHoldingTask(BulletPatterns::OrbitRelease(2.55f, 0.042f, 12, 760, -1, 0.16f, BulletStyle::RED_), 3200, 0.0f, 0);
	figureOrbit.requireHolding = false;
	figureOrbit.requiredMotionSegment = 1;
	events.push_back(MakeStageSpawn(103000, 1, 0, eType::elf, 30, centreX - 125.0f, top + 160.0f,
		Moves::FigureEight({ centreX - 115.0f, top + 175.0f }, 105.0f, 48.0f, 5200, 0.0f, 11000, 210.0f), { figurePetal, figureOrbit }));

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

	// 停止生成并让场上非 Boss 敌人离场；清场后继续到 Boss 事件。
	StageEvent retreat;
	retreat.frame = GameFramesFromMilliseconds(kSanaeStartMs);
	retreat.type = StageEventType::RetreatNonBossEnemies;
	events.push_back(retreat);

	StageEvent waitForClear;
	waitForClear.frame = retreat.frame;
	waitForClear.order = 1;
	waitForClear.type = StageEventType::WaitForEnemiesClear;
	events.push_back(waitForClear);
}

} // namespace

void BuildSanaePhases(std::vector<BossPhase>& phases) {
	// 复刻《东方风神录》Normal 难度 5 面 Boss 东风谷早苗（3 非符 + 4 符卡，共 7 阶段）。
	// Phase 1（Boss1，一非）：蓝色五芒星（Boss1Dummy）+ 对转蓝色小玉射线（Boss1_at/at2）。
	BossPhase p1(2300, 70000, Moves::bossEnter(80.0f), false, 0, 1800);
	p1.tasks.push_back(BarrageTask(
		BulletPatterns::Th10Pentagram(175.0f, 2.2f, 0.015f, 1100, 32, +1, BulletStyle::TH10_BALL_BLUE),
		4800, 32, 22));
	BarrageTask p1StreamCw(BulletPatterns::Th10CurvedStream(6, 3.0f, 0.016f, 45, +1, BulletStyle::TH10_BALL_BLUE), 340);
	p1StreamCw.omega = 22.5f;
	p1StreamCw.dir = 1;
	p1StreamCw.startDelay = FramesFromMs(400);
	BarrageTask p1StreamCcw(BulletPatterns::Th10CurvedStream(6, 3.0f, 0.016f, 45, -1, BulletStyle::TH10_BALL_BLUE), 340);
	p1StreamCcw.omega = 22.5f;
	p1StreamCcw.dir = -1;
	p1StreamCcw.startDelay = FramesFromMs(570);
	p1.tasks.push_back(p1StreamCw);
	p1.tasks.push_back(p1StreamCcw);
	// 保留 50% 血量阈值触发器（用于 Stage 3 验收）：追加一波红色环形弹，不重置血量。
	p1.addTrigger(0.5f, [](Enemy& boss) {
		BarrageTask extraRing(BulletPatterns::Ring(2.6f, 0, 16, BulletStyle::TH10_BALL_RED), 2200);
		extraRing.startDelay = 0;
		boss.AddTask(extraRing);
	});
	phases.push_back(std::move(p1));

	// Phase 2（BossCard1，符卡 1，spellID=61）：奇迹「白昼客星」
	BossPhase p2(2400, 70000, Moves::MoveTo(CentralX, TopEdge + 165.0f, 80.0f), true, 61, 1500);
	p2.spellName = L"奇迹「白昼客星」";
	p2.spellBonus = 1000000;
	BarrageTask c1Pentagram(
		BulletPatterns::Th10Pentagram(185.0f, 1.15f, 0.008f, 950, 3, +1, BulletStyle::TH10_LASER_CYAN),
		4600, 3, 18);
	c1Pentagram.omega = 15.0f;
	BarrageTask c1ScaleCw(BulletPatterns::Th10CurvedStream(8, 2.2f, 0.026f, 55, +1, BulletStyle::TH10_SCALE_CYAN), 520);
	c1ScaleCw.omega = 7.5f;
	c1ScaleCw.dir = 1;
	BarrageTask c1ScaleCcw(BulletPatterns::Th10CurvedStream(8, 2.2f, 0.026f, 55, -1, BulletStyle::TH10_SCALE_CYAN), 520);
	c1ScaleCcw.omega = 7.5f;
	c1ScaleCcw.dir = -1;
	c1ScaleCcw.startDelay = FramesFromMs(260);
	BarrageTask c1Stars(BulletPatterns::Th10LayeredRing(6, 1, 1.85f, 1.85f, 0.0f, 0.0f, BulletStyle::TH10_STAR_BLUE), 2100);
	c1Stars.omega = 18.0f;
	c1Stars.startDelay = FramesFromMs(600);
	p2.tasks.push_back(c1Pentagram);
	p2.tasks.push_back(c1ScaleCw);
	p2.tasks.push_back(c1ScaleCcw);
	p2.tasks.push_back(c1Stars);
	phases.push_back(std::move(p2));

	// Phase 3（Boss2，二非）：青/红分层 8 向鳞弹交替扫射（Boss2_at / Boss2_at2）。
	BossPhase p3(2400, 70000, Moves::BurstWaypointPatrol({
		{ CentralX, TopEdge + 145.0f },
		{ LeftEdge + WIDTH * 0.28f, TopEdge + 175.0f },
		{ LeftEdge + WIDTH * 0.72f, TopEdge + 175.0f }
		}, 2000, 900, true), false, 0, 1500);
	BarrageTask p3Cyan(BulletPatterns::Th10LayeredRing(8, 5, 2.2f, 4.1f, 0.0f, 0.019f, BulletStyle::TH10_SCALE_CYAN), 240, 3, 70);
	p3Cyan.omega = 11.25f;
	p3Cyan.dir = 1;
	BarrageTask p3Red(BulletPatterns::Th10LayeredRing(8, 5, 2.7f, 4.7f, 0.0f, -0.019f, BulletStyle::TH10_SCALE_RED), 240, 3, 70);
	p3Red.omega = 11.25f;
	p3Red.dir = -1;
	p3Red.startDelay = FramesFromMs(600);
	p3.tasks.push_back(p3Cyan);
	p3.tasks.push_back(p3Red);
	phases.push_back(std::move(p3));

	// Phase 4（BossCard2，符卡 2，spellID=65）：开海「割海成路之日」
	BossPhase p4(2500, 70000, Moves::MoveTo(CentralX, TopEdge + 165.0f, 80.0f), true, 65, 1500);
	p4.spellName = L"开海「割海成路之日」";
	p4.spellBonus = 1000000;
	BarrageTask c2Beams(
		BulletPatterns::Th10PartingSeaWave(2.2f, 0.045f, 4, 88.0f, BulletStyle::TH10_BEAM_CYAN, BulletStyle::TH10_STAR_GREEN),
		2200);
	c2Beams.omega = 12.0f;
	BarrageTask c2RedWave(
		BulletPatterns::Th10PartingSeaWave(1.85f, 0.045f, 9, 82.0f, BulletStyle::TH10_SCALE_RED, BulletStyle::TH10_STAR_GREEN),
		780);
	c2RedWave.omega = 10.0f;
	c2RedWave.startDelay = FramesFromMs(300);
	BarrageTask c2CyanWave(
		BulletPatterns::Th10PartingSeaWave(1.85f, 0.045f, 8, 86.0f, BulletStyle::TH10_SCALE_CYAN, BulletStyle::TH10_STAR_BLUE),
		900);
	c2CyanWave.omega = -10.0f;
	c2CyanWave.startDelay = FramesFromMs(650);
	BarrageTask c2Aim(BulletPatterns::Aimed(3.2f, 52, 2, BulletStyle::TH10_STAR_SMALL_CYAN), 1800);
	p4.tasks.push_back(c2Beams);
	p4.tasks.push_back(c2RedWave);
	p4.tasks.push_back(c2CyanWave);
	p4.tasks.push_back(c2Aim);
	phases.push_back(std::move(p4));

	// Phase 5（Boss3，三非）：更高速的对转分层 8 向青/红鳞弹（Boss3_at / Boss3_at2）。
	BossPhase p5(2400, 70000, Moves::BurstWaypointPatrol({
		{ CentralX, TopEdge + 145.0f },
		{ LeftEdge + WIDTH * 0.24f, TopEdge + 180.0f },
		{ LeftEdge + WIDTH * 0.76f, TopEdge + 180.0f }
		}, 1800, 850, true), false, 0, 1500);
	BarrageTask p5Cyan(BulletPatterns::Th10LayeredRing(8, 6, 2.3f, 4.6f, 0.0f, -0.022f, BulletStyle::TH10_SCALE_CYAN), 210, 4, 60);
	p5Cyan.omega = 11.25f;
	p5Cyan.dir = -1;
	BarrageTask p5Red(BulletPatterns::Th10LayeredRing(8, 6, 2.9f, 5.2f, 0.0f, 0.022f, BulletStyle::TH10_SCALE_RED), 210, 4, 60);
	p5Red.omega = 11.25f;
	p5Red.dir = 1;
	p5Red.startDelay = FramesFromMs(450);
	p5.tasks.push_back(p5Cyan);
	p5.tasks.push_back(p5Red);
	phases.push_back(std::move(p5));

	// Phase 6（BossCard3，符卡 3，spellID=69）：准备「呼唤神风的星术仪式」
	BossPhase p6(2600, 70000, Moves::MoveTo(CentralX, TopEdge + 165.0f, 80.0f), true, 69, 1500);
	p6.spellName = L"准备「呼唤神风的星术仪式」";
	p6.spellBonus = 1000000;
	BarrageTask c3RedStar(
		BulletPatterns::Th10Pentagram(225.0f, 2.3f, 0.015f, 1150, 32, +1, BulletStyle::TH10_BALL_RED),
		5000, 32, 22);
	c3RedStar.omega = 18.0f;
	BarrageTask c3BlueStar(
		BulletPatterns::Th10Pentagram(155.0f, 2.5f, 0.018f, 1150, 28, -1, BulletStyle::TH10_BALL_BLUE),
		5000, 28, 24);
	c3BlueStar.omega = 18.0f;
	c3BlueStar.startDelay = FramesFromMs(1100);
	BarrageTask c3StreamCw(BulletPatterns::Th10CurvedStream(6, 2.5f, 0.024f, 50, +1, BulletStyle::TH10_BALL_BLUE), 560);
	c3StreamCw.omega = 22.5f;
	c3StreamCw.dir = 1;
	BarrageTask c3StreamCcw(BulletPatterns::Th10CurvedStream(6, 2.5f, 0.024f, 50, -1, BulletStyle::TH10_BALL_BLUE), 560);
	c3StreamCcw.omega = 22.5f;
	c3StreamCcw.dir = -1;
	c3StreamCcw.startDelay = FramesFromMs(280);
	p6.tasks.push_back(c3RedStar);
	p6.tasks.push_back(c3BlueStar);
	p6.tasks.push_back(c3StreamCw);
	p6.tasks.push_back(c3StreamCcw);
	phases.push_back(std::move(p6));

	// Phase 7（BossCard4，符卡 4，spellID=73）：奇迹「神之风」
	// Boss 下移至画面中央（TopEdge + 448.0f），发出双向黄色神风米弹螺旋 + 16 向蓝色中玉环。
	BossPhase p7(3000, 70000, Moves::MoveTo(CentralX, TopEdge + 448.0f, 90.0f), true, 73, 1500);
	p7.spellName = L"奇迹「神之风」";
	p7.spellBonus = 1000000;
	BarrageTask c4WindCw(
		BulletPatterns::Th10KamikazeSpiral(12, 0.9f, 0.025f, 0.022f, 90, +1, BulletStyle::TH10_RICE_YELLOW),
		220);
	c4WindCw.omega = 22.5f;
	c4WindCw.dir = 1;
	BarrageTask c4WindCcw(
		BulletPatterns::Th10KamikazeSpiral(12, 0.9f, 0.025f, 0.022f, 90, -1, BulletStyle::TH10_RICE_YELLOW),
		220);
	c4WindCcw.omega = 22.5f;
	c4WindCcw.dir = -1;
	c4WindCcw.startDelay = FramesFromMs(270);
	BarrageTask c4OrbRing(
		BulletPatterns::Th10LayeredRing(16, 3, 2.1f, 3.3f, 0.0f, 0.065f, BulletStyle::TH10_ORB_BLUE),
		1280);
	c4OrbRing.omega = 22.5f;
	c4OrbRing.startDelay = FramesFromMs(450);
	p7.tasks.push_back(c4WindCw);
	p7.tasks.push_back(c4WindCcw);
	p7.tasks.push_back(c4OrbRing);
	phases.push_back(std::move(p7));
}

EnemySpawnDef MakeSanaeBossSpawn(const StageHooks& hooks) {
	EnemySpawnDef sanae;
	sanae.type = eType::boss;
	sanae.bossSlot = kSanaeBossSlot;
	sanae.spellcard = hooks.spellcard;
	sanae.hp = 2300;
	sanae.startX = (float)LeftEdge;
	sanae.startY = (float)TopEdge;
	sanae.onBossEvent = hooks.onBossEvent;
	BuildSanaePhases(sanae.bossPhases);
	return sanae;
}

void AddSanaeBossEvents(std::vector<StageEvent>& events, std::uint64_t frame, const StageHooks& hooks) {
	StageEvent suppressOn;
	suppressOn.frame = frame;
	suppressOn.order = 0;
	suppressOn.type = StageEventType::SuppressSpawns;
	suppressOn.suppressSpawns = true;
	events.push_back(suppressOn);

	StageEvent bossEvent;
	bossEvent.frame = frame;
	bossEvent.order = 1;
	bossEvent.type = StageEventType::SpawnWave;
	bossEvent.spawnWave.members.push_back(MakeSanaeBossSpawn(hooks));
	events.push_back(std::move(bossEvent));

	StageEvent waitBossDefeat;
	waitBossDefeat.frame = frame;
	waitBossDefeat.order = 2;
	waitBossDefeat.type = StageEventType::WaitForBossDefeat;
	waitBossDefeat.bossSlot = kSanaeBossSlot;
	events.push_back(waitBossDefeat);

	StageEvent waitDefeatedEvent;
	waitDefeatedEvent.frame = frame;
	waitDefeatedEvent.order = 3;
	waitDefeatedEvent.type = StageEventType::WaitForEvent;
	waitDefeatedEvent.eventId = kEventSanaeDefeated;
	events.push_back(waitDefeatedEvent);

	StageEvent suppressOff;
	suppressOff.frame = frame;
	suppressOff.order = 4;
	suppressOff.type = StageEventType::SuppressSpawns;
	suppressOff.suppressSpawns = false;
	events.push_back(suppressOff);
}

std::vector<StageEvent> BuildNormalStage(const StageHooks& hooks) {
	std::vector<StageEvent> events;
	BuildStage1Waves(events);
	AddSanaeBossEvents(events, GameFramesFromMilliseconds(kSanaeStartMs + 2500), hooks);
	return events;
}

std::vector<StageEvent> BuildAIStage(const StageHooks& hooks) {
	std::vector<StageEvent> events;
	AddSanaeBossEvents(events, GameFramesFromMilliseconds(2500), hooks);
	return events;
}

} // namespace StageConfig
