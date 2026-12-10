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
	// Phase 1：星形开幕。40 步拼出一颗五角星，每步在 5 个环绕方位各放一颗。
	BossPhase p1(600, 30000, Moves::bossEnter(80.0f), false, 1, 2000);
	p1.tasks.push_back(BarrageTask(
		BulletPatterns::Star(162.0f, 100.0f, 0.3f, 0.02f, 1500, 40, 5, BulletStyle::BLUE_),
		5000, 40, 15));
	// 50% 血量阈值：触发额外一波环弹，不推进阶段索引、不重置血量。
	p1.addTrigger(0.5f, [](Enemy& boss) {
		BarrageTask extraRing(BulletPatterns::Ring(2.6f, 0, 16, BulletStyle::RED_), 2200);
		extraRing.startDelay = 0;
		boss.AddTask(extraRing);
	});
	phases.push_back(std::move(p1));

	// Phase 2：左右两根风车悬臂，外加低频自机狙。
	BossPhase p2(600, 45000, Moves::Stay(), true, 1000);
	p2.spellName = L"秘术「双风车」";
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
	p4.spellName = L"奇迹「星辰放射」";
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
	p6.spellName = L"秘术「双旋流」";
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
	p8.spellName = L"奇迹「星环再定向」";
	BarrageTask brakeRing(BulletPatterns::BrakeRing(3.1f, 30, 950, 0.075f, BulletStyle::BLUE_), 3400, 3, 170);
	brakeRing.omega = 7.5f;
	brakeRing.requireHolding = true;
	p8.tasks.push_back(brakeRing);
	phases.push_back(std::move(p8));

	// Phase 9：秘术「万华天穹」。红环 700ms、花瓣 1100ms 后启动，和蓝环错开。
	BossPhase p9(1000, 55000, Moves::FlowerPath(
		{ LeftEdge + WIDTH * 0.5f, TopEdge + 165.0f }, 185.0f, 45.0f, 7600, 4, PI * 0.5f), true, 1002);
	p9.spellName = L"秘术「万华天穹」";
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

EnemySpawnDef MakeSanaeBossSpawn(const StageHooks& hooks) {
	EnemySpawnDef sanae;
	sanae.type = eType::boss;
	sanae.bossSlot = kSanaeBossSlot;
	sanae.spellcard = hooks.spellcard;
	sanae.hp = 600;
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
