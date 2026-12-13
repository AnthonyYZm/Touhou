#pragma execution_character_set("utf-8")
#include "StageConfig.h"
#include "Barrage.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace StageConfig {

BulletAppearance::BulletAppearance(BulletSheet sheet, BulletRect rect, float scale, float radius,
                                   bool rotates, bool additive)
    : sheet(sheet), rect(rect), hitRadius(radius), rotates(rotates), additive(additive) {
    // 旧米弹的尺寸向下取整，图集弹按最近像素绘制。
    const auto scaled = [sheet, scale](int size) {
        const float pixels = size * scale;
        return static_cast<int>(sheet == BulletSheet::Rice ? pixels : std::round(pixels));
    };
    drawWidth = scaled(rect.w);
    drawHeight = scaled(rect.h);
    if (radius == 0) hitRadius = (std::max)(2.0f, drawWidth * 0.5f - 4.0f);
}

// 图集、裁切、绘制比例、圆形判定半径和朝向。脚本弹另查方形判定表。
BulletAppearance GetBulletAppearance(BulletStyle style) {
    using Sheet = BulletSheet;
    switch (style) {
    case BulletStyle::GREEN_:          return {Sheet::Green,  {0, 0, 24, 24},     1.0f, 0};
    case BulletStyle::BLUE_:           return {Sheet::Blue,   {0, 0, 24, 24},     1.0f, 0};
    case BulletStyle::RED_:            return {Sheet::Red,    {0, 0, 24, 24},     1.0f, 0};
    case BulletStyle::RICE_BLUE:       return {Sheet::Rice,   {100, 0, 9, 16},    1.2f, 4.5f, true};
    case BulletStyle::RICE_RED:        return {Sheet::Rice,   {36, 0, 9, 16},     1.2f, 4.5f, true};
    case BulletStyle::BLUE_BIG:        return {Sheet::Blue,   {0, 0, 36, 36},     1.5f, 14};
    case BulletStyle::BALL_BLUE:       return {Sheet::Etama,  {96, 32, 16, 16},   kScale, 5.5f};
    case BulletStyle::BALL_RED:        return {Sheet::Etama,  {32, 32, 16, 16},   kScale, 5.5f};
    case BulletStyle::SCALE_CYAN:      return {Sheet::Etama,  {96, 97, 16, 14},   kScale, 5, true};
    case BulletStyle::SCALE_RED:       return {Sheet::Etama,  {32, 97, 16, 14},   kScale, 5, true};
    case BulletStyle::RICE_YELLOW:     return {Sheet::Etama,  {192, 65, 16, 14},  kScale, 5, true};
    case BulletStyle::RICE_CYAN:       return {Sheet::Etama,  {96, 65, 16, 14},   kScale, 5, true};
    case BulletStyle::RICE_GREEN:      return {Sheet::Etama,  {160, 65, 16, 14},  kScale, 5, true};
    case BulletStyle::ORB_BLUE:        return {Sheet::Etama6, {96, 32, 32, 32},   kScale, 12};
    case BulletStyle::STAR_BLUE:       return {Sheet::Etama6, {97, 1, 30, 30},    kScale, 10, true};
    case BulletStyle::STAR_GREEN:      return {Sheet::Etama6, {161, 1, 30, 30},   kScale, 10, true};
    case BulletStyle::STAR_SMALL_CYAN: return {Sheet::Etama,  {113, 129, 14, 14}, kScale, 5, true};
    case BulletStyle::ANIM_18:         return {Sheet::Etama2, {1, 177, 30, 30},   kScale, 0, true, true};
    case BulletStyle::ANIM_25:         return {Sheet::Etama2, {1, 145, 30, 30},   kScale, 0, true, true};
    default:                           return {Sheet::Count,  {0, 0, 24, 24},     1.0f, 0};
    }
}

static BulletRect glowRect(int color) {
    static constexpr int column[] = {0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 5, 6, 6, 6, 7};
    if (color < 0 || color >= static_cast<int>(std::size(column))) return {};
    return {1 + 32 * column[color], 209, 30, 30};
}

BulletAppearance GetBulletFrame(BulletStyle style, int age) {
    auto frame = GetBulletAppearance(style);
    if (frame.sheet == BulletSheet::Count) return frame;
    const bool animated = style == BulletStyle::ANIM_18 || style == BulletStyle::ANIM_25;
    if (age >= 0 && age < kBulletBirthFrames) {
        // bullet.anm 中断 7，透明度线性增加，缩放按模式 4 二次减速。
        const float t = static_cast<float>(age) / kBulletBirthFrames;
        const float remaining = (1 - t) * (1 - t);
        const bool orb = style == BulletStyle::ORB_BLUE;
        const float scale = animated || orb ? 1 + 4 * remaining : 0.5f + 2.5f * remaining;
        if (orb) {
            frame.rect = {97, 161, 30, 30};
        } else if (!animated) {
            frame.sheet = BulletSheet::Etama;
            frame.rect = glowRect(frame.rect.x / 16);
        }
        frame.drawWidth = frame.drawHeight = static_cast<int>(std::round(Pixels(frame.rect.w * scale)));
        frame.rotates = animated;
        frame.alpha = static_cast<std::uint8_t>(255 * t);
    } else if (animated && age >= kBulletBirthFrames) {
        frame.rect.x += 32 * (((age - kBulletBirthFrames) / 3) % 4);
    } else if (style == BulletStyle::BLUE_BIG) {
        // 大蓝弹沿用小蓝弹的 24×24 贴图，绘制尺寸由上表决定。
        frame.rect = GetBulletAppearance(BulletStyle::BLUE_).rect;
    }
    return frame;
}

// 一符和二符的激光分别取普通态 sprite 70 和 150，沿长度方向拉伸。
BulletRect GetLaserRect(int script) {
    if (script >= 96 && script < 112) return {(script - 96) * 16, 65, 16, 14};
    if (script >= 176 && script < 192) return {(script - 176) * 16 + 1, 129, 14, 14};
    return {};
}

// 0x41c966 另取 259 + color，发射点每两帧交替缩放，前八帧淡入。
BulletAppearance GetLaserOriginFrame(int color, int age) {
    BulletAppearance frame{BulletSheet::Etama, glowRect(color),
                           Pixels(age % 2 ? 1.5f : 0.5f), 0, true, true};
    frame.alpha = static_cast<std::uint8_t>(255 * (std::min)(age, 8) / 8);
    return frame;
}

// 0x406ba2 与激光初始化都按 0x474170[type] + color 取 bullet.anm 脚本号。
int BulletScript(int type, int color) {
    static constexpr int base[] = {
        0, 64, 80, 96, 112, 128, 144, 160, 176, 192, 208, 224, 275, 283,
        291, 299, 307, 347, 373, 315, 323, 331, 339, 240, 48, 374, 243
    };
    if (type < 0 || type >= static_cast<int>(std::size(base)) || color < 0) return -1;
    return base[type] + color;
}

// 0x4741e0 存放的是判定框的整边长。0x4266b0 分别比较 x、y 两个分量。
float BulletHalfSize(int type) {
    static constexpr int size[] = {
        4, 6, 6, 4, 4, 4, 4, 4, 4, 0, 4, 6, 10, 8, 8, 8, 8, 28, 6, 10, 8, 8, 8, 6, 4, 6, 4
    };
    if (type < 0 || type >= static_cast<int>(std::size(size))) return 0;
    return Pixels(size[type] * 0.5f);
}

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

// 256 / 257 创建的子敌机有独立坐标与帧龄。先推进 281，再执行本帧的发射指令。
struct Emitter {
    Point position;
    int age = 0;

    explicit Emitter(Point start) : position(start) {}
    void moveTo(Point target, int frames);
    void advance();

private:
    Point from, to;
    int duration = 0, elapsed = 0;
};

void Emitter::moveTo(Point target, int frames) {
    from = position;
    to = target;
    elapsed = 0;
    duration = frames;
    if (frames <= 0) position = target;
}

void Emitter::advance() {
    ++age;
    if (elapsed >= duration) return;
    const float t = static_cast<float>(++elapsed) / duration;
    position.x = from.x + (to.x - from.x) * t;
    position.y = from.y + (to.y - from.y) * t;
}

constexpr float pi = 3.14159274f;

// 0x44bb90。局部种子让重开关卡时能按帧复查同一组偏移和走位。
struct EclRandom {
    std::uint16_t seed = 0x10;

    std::uint32_t next16() {
        const auto value = static_cast<std::uint16_t>((seed ^ 0x9630) - 0x6553);
        seed = static_cast<std::uint16_t>((value << 2) | (value >> 14));
        return seed;
    }
    double unit() {
        const auto high = next16() << 16;
        return (high | next16()) / 4294967296.0;
    }
    float signedUnit() { return static_cast<float>(unit() * 2 - 1); }
    float angle() { return signedUnit() * pi; }
};

float wrap(float angle) {
    return std::remainder(angle, 2 * pi);
}

// 402 的两个操作数先映射到 bullet.anm 脚本，按脚本的 interrupt 2 选常态帧。
SpawnDesc shot(Point pos, int type, int color, float angle, float speed, int ways = 1) {
    SpawnDesc d;
    d.bulletType = type;
    switch (BulletScript(type, color)) {
    case 82: d.style = BulletStyle::BALL_RED; break;
    case 86: d.style = BulletStyle::BALL_BLUE; break;
    case 102: d.style = BulletStyle::RICE_CYAN; break;
    case 106: d.style = BulletStyle::RICE_GREEN; break;
    case 130: d.style = BulletStyle::SCALE_RED; break;
    case 134: d.style = BulletStyle::SCALE_CYAN; break;
    case 278: d.style = BulletStyle::ORB_BLUE; break;
    case 373: d.style = BulletStyle::ANIM_18; break;
    case 374: d.style = BulletStyle::ANIM_25; break;
    default: d.count = 0; return d;
    }
    d.x = ScreenX(pos.x);
    d.y = ScreenY(pos.y);
    d.aim = AimMode::Circle;
    d.count = ways;
    d.angle = angle;
    d.speed = Pixels(speed);
    return d;
}

struct Battle {
    Barrage* barrage;
    const Role* player;
    EclRandom random;
    Point boss, start;
    int moveAge = 0, moveDuration = 0;
    float moveAngle = 0, moveSpeed = 0;

    explicit Battle(const StageHooks& hooks) : barrage(hooks.barrage), player(hooks.player) {}

    Point target() const {
        return player ? FromScreen(player->x, player->y) : kPlayerStart;
    }
    void fire(const SpawnDesc& d) const {
        if (barrage) barrage->SpawnPattern(ShotPattern(d), {});
    }
    void place(Enemy& enemy) const {
        enemy.x = ScreenX(boss.x);
        enemy.y = ScreenY(boss.y);
    }
    // 281 模式 4 的插值是 1-(1-t)^2。
    void enter(Enemy& enemy, int frame, float y, int duration = 60) {
        if (frame == 0) start = FromScreen(enemy.x, enemy.y);
        const float t = 1.0f - static_cast<float>(frame) / duration;
        boss = {start.x * t * t, y + (start.y - y) * t * t};
        enemy.setAction(frame < duration ? 1 : 0);
        place(enemy);
    }
    // 292 根据 324 的活动范围和自机位置抽取方向，速度从指定值线性减至零。
    void startMove(int frames, float speed) {
        const bool right = boss.x < -70 || (boss.x <= 70 && boss.x < target().x);
        const float spread = std::abs(boss.x) > 70 ? pi / 3 : pi / 2;
        moveAngle = wrap((right ? 0 : pi) + random.signedUnit() * spread);
        if (boss.y < 80) moveAngle = std::abs(moveAngle);
        if (boss.y > 112) moveAngle = -std::abs(moveAngle);
        moveSpeed = speed;
        moveAge = 0;
        moveDuration = frames;
    }
    void move(Enemy& enemy) {
        if (moveAge >= moveDuration) return;
        const float speed = moveSpeed * (1 - static_cast<float>(++moveAge) / moveDuration);
        boss = boss.offset(moveAngle, speed);
        boss.x = std::clamp(boss.x, -140.0f, 140.0f);
        boss.y = std::clamp(boss.y, 64.0f, 128.0f);
        enemy.setAction(moveAge < moveDuration ? 1 : 0);
        place(enemy);
    }
};

// Boss1Dummy 和 BossCard3Dummy 共用同一条五边路径与变换链。
struct StarPattern {
    int color;
    float radius, releaseSpeed, angleStep;
};
constexpr StarPattern openingStar{6, 48, 3, 0.0654499978f};
constexpr StarPattern blueStar{6, 64, 4, 0.0245440006f};
constexpr StarPattern redStar{2, 48, 3, -0.130899996f};

struct StarEmitter : Emitter {
    StarPattern pattern;
    int direction;
    float vertex, aim, accelerationAngle = 0;

    // 256 复制父机的浮点变量 0，280 跳到起始顶点，404 在该点读取一次 -9989。
    StarEmitter(Point boss, Point player, float initialAngle, int sign, StarPattern pattern = openingStar)
        : Emitter(boss.offset(initialAngle, pattern.radius)), pattern(pattern), direction(sign),
          vertex(initialAngle), aim(position.aim(player)) {}

    void tick(const Battle& battle) {
        if (age == 50) return;
        if (age % 10 == 0) {
            vertex += direction * 2.51327395f;
            moveTo(battle.boss.offset(vertex, pattern.radius), 10);
            accelerationAngle = vertex;
        }
        advance();
        auto d = shot(position, 2, pattern.color, aim, 0.001f, 5);
        if (direction < 0) d.aim = AimMode::OffsetCircle; // 407 0 5
        // 409[0] 的 4 在变换分派器中跳过。[1] 设置越界宽限，[2..4] 顺序执行。
        d.offscreenFrames = 100;
        d.program = {
            Xform::BrakeRelaunch(60 - (age - 1), Pixels(pattern.releaseSpeed)),
            Xform::BrakeRelaunch(90, 0),
            Xform::AccelerateXY(Pixels(0.015f) * std::cos(accelerationAngle),
                                Pixels(0.015f) * std::sin(accelerationAngle), 90)
        };
        accelerationAngle = wrap(accelerationAngle + direction * pattern.angleStep);
        battle.fire(d);
    }
};

// op 15 的每个调用保留自己的 PC、等待时间和局部角度。射手坐标仍随 Boss 移动。
struct RayTask {
    int nextFrame, sign;
    float angle;
    int remaining = 20;

    void tick(const Battle& battle, int frame, float offset) {
        // 436 的 Normal 分支为 1 向 8 层。435 两端速度的差除以层数。
        auto d = shot(battle.boss.offset(offset, 64), 2, 6, angle, 1.8f);
        d.layers = 8;
        d.speedStep = Pixels((1.5f - 1.8f) / d.layers);
        d.angleStep = sign * 0.0280499347f;
        angle = wrap(angle - sign * 0.261799008f);
        battle.fire(d);
        nextFrame = frame + 30;
        --remaining;
    }
};

struct Boss1 : Battle {
    using Battle::Battle;
    std::vector<StarEmitter> stars;
    std::vector<RayTask> rays;

    void operator()(Enemy& enemy, int frame) {
        if (frame <= 0) {
            enter(enemy, frame + kSanaeEntryFrames, 112);
            return;
        }
        move(enemy);
        if (frame == 20) {
            enemy.setAction(2); // 269
            const auto playerPos = target();
            const float inherited = boss.aim(playerPos);
            stars.emplace_back(boss, playerPos, inherited, +1);
            stars.emplace_back(boss, playerPos, inherited, -1);
        }
        if (frame > 20 && frame <= 70) {
            for (auto& star : stars) star.tick(*this);
        }
        if (frame == 80) enemy.setAction(0); // 259
        if (frame == 170) enemy.setAction(2);
        // 368 在 Normal 回拨 60 帧。@02a4 跳回 @01f8，开场的 256 只执行一次。
        if (frame < 230) return;
        const int cycle = (frame - 230) % 120;
        if (cycle == 0) {
            enemy.setAction(2);
            rays.push_back({frame + 1, +1, 3.14159298f});
            rays.push_back({frame + 1 + 15, -1, 0}); // Boss1_at2 的 83 15
        }
        if (cycle == 60) {
            enemy.setAction(0);
            startMove(40, 2);
        }
        // 0x4500d0 把新异步任务放在链表头，0x44fd10 从下一帧开始执行。
        for (auto it = rays.rbegin(); it != rays.rend(); ++it) {
            if (it->nextFrame == frame) it->tick(*this, frame, random.angle());
        }
        rays.erase(std::remove_if(rays.begin(), rays.end(), [](const RayTask& task) {
            return task.remaining == 0;
        }), rays.end());
    }
};

struct BossCard1 : Battle {
    using Battle::Battle;
    float rightAngle = -3.04341793f, leftAngle = -3.04341793f;

    void operator()(Enemy& enemy, int frame) {
        if (frame <= 60) enter(enemy, frame, 128);
        if (!barrage || frame < 91) return;
        const int t = frame - 91;
        // at / at2 共用槽 0 的一次侧壁反射。Lunatic 只另起 at5。
        if (t % 4 == 0) {
            barrage->SpawnLaser(Laser::moving({boss.x - 128, boss.y}, 3, 6, leftAngle, 2, 0, 128, 0, 16, true));
            barrage->SpawnLaser(Laser::moving({boss.x + 128, boss.y}, 3, 6, rightAngle, 2, 0, 128, 0, 16, true));
            leftAngle = wrap(leftAngle - 0.106271997f);
            rightAngle = wrap(rightAngle + 0.106271997f);
        }
        if (t % 20 == 0) {
            const float aim = boss.aim(target());
            fire(shot(boss, 25, 0, aim + 0.00523598772f, 2.5f));
            fire(shot(boss, 18, 0, aim - 0.00523598772f, 2.5f));
        }
    }
};

// Boss2_at / at2 与 Boss3_at / at2。两个异步任务各自保留跨轮累积的角度。
struct ScaleRings : Battle {
    bool continuous;
    float cyanAngle = 0, redAngle = 0;

    ScaleRings(const StageHooks& hooks, bool continuous) : Battle(hooks), continuous(continuous) {}

    void volley(float& angle, int color, int sign, float speed, float endSpeed) {
        auto d = shot(boss, 5, color, angle, speed, 8);
        d.layers = 8;
        d.speedStep = Pixels((endSpeed - speed) / d.layers);
        d.angleStep = sign * (continuous ? -0.018925257f : 0.018925257f);
        fire(d);
        angle = wrap(angle + sign * 0.196349993f);
    }

    void operator()(Enemy& enemy, int frame) {
        if (frame == 0) boss = FromScreen(enemy.x, enemy.y);
        move(enemy);
        const int t = frame - (continuous ? 100 : 120);
        if (t >= 120 && (t - 120) % 180 == 0) startMove(40, continuous ? 1.0f : 2.0f);
        if (t < 1) return;
        if (continuous) {
            if ((t - 1) % 11 != 0) return;
            volley(redAngle, 2, -1, 3.6f, 3.1f);
            volley(cyanAngle, 6, +1, 3.0f, 2.6f);
        } else {
            // 每组八发，相隔 10 帧。红色在组前等待 60 帧，青色在组后等待。
            const int step = (t - 1) % 140;
            if (step % 10 != 0) return;
            if (step >= 60) volley(redAngle, 2, -1, 3.4f, 2.9f);
            if (step < 80) volley(cyanAngle, 6, +1, 2.8f, 2.4f);
        }
    }
};

// 257 Boss2Et_at 以绝对坐标创建，每只保留创建时的相位与长度。
struct SeaEmitter : Emitter {
    float phase, length;
    SeaEmitter(float y, float phase, float length) : Emitter({0, y}), phase(phase), length(length) {}

    void tick(Barrage& barrage) {
        const float wave = std::sin(phase) * 64;
        phase = wrap(phase - 0.130899996f);
        for (int sign : {+1, -1}) {
            const float size = length + sign * wave;
            if (size <= 0) continue;
            const Point source{-224.0f * sign, position.y};
            barrage.SpawnLaser(Laser::fixed(source, 8, 6, sign > 0 ? 0 : pi, size, size,
                                            {1, 10, 30, 1}, 32, 0));
        }
        position.y += 12;
        advance();
    }
};

struct SeaShots : Emitter {
    float aim;
    int volleys;
    SeaShots(Point pos, Point player, int count) : Emitter(pos), aim(pos.aim(player)), volleys(count) {}

    void tick(const Battle& battle) {
        // 411 把加速链复制给四个槽。0、1 锁定出生时的自机，2、3 固定朝下。
        if (age % 4 < 2) {
            const bool first = age % 4 == 0;
            auto aimed = first ? shot(position, 5, 2, aim, 1) : shot(position, 25, 0, aim, 1);
            auto fan = first ? shot(position, 5, 6, pi / 2, 1, 3) : shot(position, 18, 0, pi / 2, 1, 3);
            fan.aim = AimMode::Fan;
            fan.angleStep = pi / 6;
            aimed.program = fan.program = { Xform::Accelerate(Pixels(0.08f), 60) };
            battle.fire(aimed);
            battle.fire(fan);
        }
        advance();
    }
};

struct BossCard2 : Battle {
    using Battle::Battle;
    float phase = 0, length = 16;
    int count = 64;
    std::vector<SeaEmitter> waves;
    std::vector<SeaShots> shots;

    void operator()(Enemy& enemy, int frame) {
        if (frame <= 60) enter(enemy, frame, 128);
        if (!barrage || frame < 90) return;
        move(enemy);
        if (frame == 90) phase = random.angle();
        if (frame % 60 == 0) startMove(50, 3);
        if (frame % 30 == 0) {
            waves.emplace_back(static_cast<float>(random.unit() * 8), phase, length);
            phase = wrap(phase + 0.523599029f);
            length = (std::min)(128.0f, length + 16);
        }
        // BossCard2_at 的 83 120 和两次相隔 30 帧的 256。
        if (frame >= 211 && (frame - 211) % 30 == 0) {
            // 第二次召唤前无条件递增，下一轮开始时才检查 14 * 8。
            if (frame > 211 && ((frame - 211) % 60 == 30 || count < 14 * 8)) ++count;
            const float radius = static_cast<float>(random.unit() * 80);
            shots.emplace_back(boss.offset(random.angle(), radius), target(), count / 8);
        }
        for (auto& wave : waves) wave.tick(*barrage);
        waves.erase(std::remove_if(waves.begin(), waves.end(), [](const SeaEmitter& wave) {
            return wave.position.y >= kFieldHeight;
        }), waves.end());
        for (auto& emitter : shots) emitter.tick(*this);
        shots.erase(std::remove_if(shots.begin(), shots.end(), [](const SeaShots& emitter) {
            return emitter.age >= emitter.volleys * 4;
        }), shots.end());
    }
};

struct BossCard3 : Battle {
    using Battle::Battle;
    std::vector<StarEmitter> stars;
    float inherited = 0;

    void operator()(Enemy& enemy, int frame) {
        if (frame <= 60) enter(enemy, frame, 128);
        if (frame < 80) return;
        move(enemy);
        const int cycle = (frame - 80) % 360;
        if (cycle == 0 || cycle == 150) {
            enemy.setAction(2);
            const auto playerPos = target();
            // 第二批继承第一批的顶点角度。每只使魔仍从自己的顶点重新瞄准。
            if (cycle == 0) inherited = boss.aim(playerPos);
            stars.clear();
            for (const auto& pattern : {cycle == 0 ? redStar : blueStar, cycle == 0 ? blueStar : redStar}) {
                stars.emplace_back(boss, playerPos, inherited, +1, pattern);
                stars.emplace_back(boss, playerPos, inherited, -1, pattern);
            }
            return;
        }
        for (auto& star : stars) star.tick(*this);
        if (cycle == 60 || cycle == 210) enemy.setAction(0);
        if (cycle == 300) {
            enemy.setAction(2);
            startMove(40, 2);
        }
    }
};

// BossCard4_at 的 78 在跳转前将局部计数减一。循环体读到 339..0，
// 奇数直接继续，偶数执行 83 1，所以每帧铺两颗，分别保存各自的等待时间。
struct WindSpiral {
    float positionAngle = 0, step = 0, heading = 0;
    int color = 0;
    float radius = 32;
    int remaining = 0;

    void tick(const Battle& battle) {
        while (remaining > 0) {
            --remaining;
            const Point origin = battle.boss.offset(positionAngle, radius);
            positionAngle = wrap(positionAngle + step);
            heading = wrap(heading + step);
            radius += 0.5f;
            auto d = shot(origin, 3, color, heading, 0.1f);
            // 0x8000 在计时器归零的帧清位，下一帧才开始沿出射方向加速。
            d.program = {Xform::Wait(remaining + 1), Xform::Accelerate(Pixels(0.02f), 90)};
            battle.fire(d);
            if (remaining % 2 == 0) return;
        }
    }
};

struct BossCard4 : Battle {
    using Battle::Battle;
    WindSpiral spiral;

    void operator()(Enemy& enemy, int frame) {
        if (frame <= 90) enter(enemy, frame, 224, 90);
        if (frame < 150) return;
        const int cycle = (frame - 150) % 382;
        // 两次 15 的间隔为 170+16、180+16，子任务从调用的下一帧执行。
        spiral.tick(*this);
        if (cycle == 0 || cycle == 186) {
            enemy.setAction(0);
            const float a = random.angle();
            if (cycle == 0) {
                spiral = {a, 3.8832221f, a - pi / 2, 6, 32, 340};
            } else {
                // 两个 [-1] 按栈顶顺序取出，分别是位置角和出射角。
                spiral = {a + pi / 2, -3.8832221f, a + pi, 10, 32, 340};
            }
        }
        if (cycle == 170 || cycle == 366) enemy.setAction(2);
        // at2 只启动一次，跨螺旋周期连续计时。
        if (frame >= 337 && (frame - 337) % 50 == 0)
            fire(shot(boss, 12, 3, boss.aim(target()), 1.5f, 16));
    }
};
} // namespace

namespace SpiritStrike {

// bullet.anm 400 的判定圈独立于 394、395 的可见光环，0x405750 读取父动画的 Y 缩放。
float HitRadius(int frame) {
    const float t = 1.0f - (std::min)(1.0f, frame / 120.0f);
    return kRadius - (kRadius - 16.0f) * t * t * t * t;
}

std::array<Ring, 6> Rings(int frame) {
    // 394、395 各用四次、三次减速，在第 60 帧合拢，最后 20 帧淡出。
    const float t = 1.0f - (std::min)(1.0f, frame / 60.0f);
    const float cubic = t * t * t;
    const float quartic = cubic * t;
    const float alpha = (std::min)(1.0f, (kFrames - frame) / 20.0f);
    const float angle = frame * pi / 10;
    std::array<Ring, 6> rings{};
    rings[0] = {kRadius - (kRadius - 16) * quartic, 32 - 16 * quartic, -angle, alpha, false};
    rings[1] = {kRadius - (kRadius - 16) * cubic, 16, angle, alpha, false};

    // 396、397 从第 0、10、20、30 帧交替起转。
    for (int i = 0; i < 4; ++i) {
        const int age = frame - i * 10;
        if (age < 0 || age >= 60) continue;
        const float remaining = 1.0f - age / 60.0f;
        rings[i + 2] = {200 - 184 * remaining * remaining, 16,
                        age * (i % 2 ? -pi : pi) / 30, (std::min)(1.0f, 3 * remaining), true};
    }
    return rings;
}

const std::vector<Star>& Stars() {
    // 398、399 每帧各生成两颗星。使用独立的随机序列，避免影响 Boss 的走位和弹型。
    static const auto stars = [] {
        EclRandom rng;
        std::vector<Star> result;
        result.reserve(80 * 4);
        for (int frame = 31; frame < 111; ++frame) {
            for (int i = 0; i < 4; ++i) {
                const int lifetime = 20 + static_cast<int>(rng.unit() * 15);
                const float scale = 0.5f + 1.5f * static_cast<float>(rng.unit());
                const float rotation = rng.angle(), spin = rng.angle() / 20;
                result.push_back({frame, lifetime, rng.angle(), scale, rotation, spin, i % 2 == 0});
            }
        }
        return result;
    }();
    return stars;
}

} // namespace SpiritStrike

void BuildSanaePhases(std::vector<BossPhase>& phases, const StageHooks& hooks) {
    // 原作 331 写 12300，334 在剩余 2300 时切换。这里按阶段独立设置生命值。
    BossPhase p1;
    p1.phaseHp = 500;
    p1.entryFrames = kSanaeEntryFrames;
    p1.durationFrames = 4200;
    p1.invincibleFrames = p1.entryFrames + 200;
    p1.script = Boss1(hooks);
    phases.push_back(std::move(p1));

    // stage05.ecl 的 Lunatic 分支。359 的符卡编号为脚本参数 + 难度序号 - 2。
    BossPhase p2(500, 70000, {}, true, 64, 0);
    p2.spellName = L"奇迹「客星璀璨夺目之夜」";
    p2.spellBonus = 1000000;
    p2.invincibleFrames = 90;
    p2.script = BossCard1(hooks);
    phases.push_back(std::move(p2));

    BossPhase p3(500, 70000, {}, false, 0, 0);
    p3.invincibleFrames = 60;
    p3.script = ScaleRings(hooks, false);
    phases.push_back(std::move(p3));

    BossPhase p4(500, 70000, {}, true, 68, 0);
    p4.spellName = L"开海「摩西的奇迹」";
    p4.spellBonus = 1000000;
    p4.invincibleFrames = 60;
    p4.script = BossCard2(hooks);
    phases.push_back(std::move(p4));

    BossPhase p5(500, 70000, {}, false, 0, 0);
    p5.invincibleFrames = 100;
    p5.script = ScaleRings(hooks, true);
    phases.push_back(std::move(p5));

    BossPhase p6(500, 70000, {}, true, 72, 0);
    p6.spellName = L"准备「召请建御名方神」";
    p6.spellBonus = 1000000;
    p6.invincibleFrames = 60;
    p6.script = BossCard3(hooks);
    phases.push_back(std::move(p6));

    BossPhase p7(500, 70000, {}, true, 76, 0);
    p7.spellName = L"大奇迹「八坂之神风」";
    p7.spellBonus = 1000000;
    p7.spellStartFrame = 90;
    p7.invincibleFrames = 150;
    p7.script = BossCard4(hooks);
    phases.push_back(std::move(p7));
}

EnemySpawnDef MakeSanaeBossSpawn(const StageHooks& hooks) {
	EnemySpawnDef sanae;
	sanae.type = eType::boss;
	sanae.bossSlot = kSanaeBossSlot;
	sanae.spellcard = hooks.spellcard;
	sanae.startX = ScreenX(-144);
	sanae.startY = ScreenY(-16);
	sanae.onBossEvent = hooks.onBossEvent;
	BuildSanaePhases(sanae.bossPhases, hooks);
	sanae.hp = sanae.bossPhases.front().phaseHp;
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
