#pragma once
#pragma execution_character_set("utf-8")

#include "Library.h"
#include "StageTimeline.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

class Spellcard;
class Barrage;

struct BulletRect {
    int x, y, w, h;
};

// 战斗与关卡配置入口
// 修改道中波次、时间轴同步或 Boss 阶段/弹幕参数时，见 StageConfig.cpp。
namespace StageConfig {

constexpr int kStageOpeningDelayMs = 1000; // 普通关开场等待 1 秒
constexpr int kSanaeBossSlot = 0;
constexpr int kEventSanaeDefeated = 100;
constexpr int kSanaeStartMs = 1;

// ECL 以场地上边中央为原点，距离、速度、加速度和判定尺寸共用一个比例。
constexpr float kFieldWidth = 384.0f;
constexpr float kFieldHeight = 448.0f;
constexpr float kHalfFieldWidth = kFieldWidth * 0.5f;
constexpr float kScale = (std::min)(WIDTH / kFieldWidth, HEIGHT / kFieldHeight);
constexpr float kOriginX = LeftEdge + WIDTH * 0.5f;
constexpr float kOriginY = TopEdge + (HEIGHT - kFieldHeight * kScale) * 0.5f;
constexpr float Pixels(float distance) { return distance * kScale; }
constexpr float ScreenX(float x) { return kOriginX + Pixels(x); }
constexpr float ScreenY(float y) { return kOriginY + Pixels(y); }

struct Point {
    float x = 0, y = 0;

    Point offset(float angle, float distance) const {
        return { x + distance * std::cos(angle), y + distance * std::sin(angle) };
    }
    float aim(Point target) const { return std::atan2(target.y - y, target.x - x); }
};

constexpr Point FromScreen(float x, float y) {
    return { (x - kOriginX) / kScale, (y - kOriginY) / kScale };
}

constexpr Point kPlayerStart{0, 400};
constexpr Point kPlayerMin{-184, 32};
constexpr Point kPlayerMax{184, 432};
// pl00a/b/c.sht 的四档速度在读入时截断到 1/100 像素，斜向为每轴的步长。
struct PlayerSpeed {
    float straight, diagonal;
};
constexpr PlayerSpeed kPlayerFast{4.50f, 3.18f};
constexpr PlayerSpeed kPlayerSlow{2.00f, 1.41f};
constexpr int kDeathbombFrames = 8; // 0x425730，受击状态计数 0..7 仍能灵击。
// 原作 0x4247f0 灵梦判定框边长为 2，0x4266b0 和 0x4267f0 使用半边长。
constexpr float kPlayerHitHalfSize = Pixels(1.0f);
// Boss 的 321 设置接触框，322/323 在入场期间关闭接触。
constexpr float kSanaeContactHalfSize = Pixels(16.0f);
constexpr int kSanaeEntryFrames = 60;
constexpr int kBulletBirthFrames = 8;
constexpr std::size_t kMaxLiveBarrages = 2000; // 0x4067d0 扫描 2,000 个弹位后停止。
constexpr std::size_t kMaxLasers = 256;

// 关卡资源。弹幕图集的顺序与 BulletSheet 一致。
inline constexpr wchar_t kSpellBase[] = L"resource/th10/cdbg05a.png";
inline constexpr wchar_t kSpellLayer[] = L"resource/th10/cdbg05b.png";
inline constexpr wchar_t kSanaeSprite[] = L"resource/th10/stg5enm.png";
inline constexpr wchar_t kSanaePortrait[] = L"resource/other/sanaeSpell.png";

// 灵梦灵击。尺寸以原作场地为单位，绘制和碰撞时统一换算。
namespace SpiritStrike {
constexpr BulletRect kRingStrip{65, 0, 14, 128}; // etama3
constexpr BulletRect kStarSprite{0, 224, 32, 32}; // etama2
constexpr int kRingSegments = 31; // 84 的 32 对顶点中最后一对重复首点。
constexpr int kTextureRepeats = 3;
constexpr int kFrames = 140;
constexpr float kSpeed = 1.0f;
constexpr float kRadius = 160.0f;
constexpr float kStarTravel = 48.0f;

struct Ring {
    float radius, width, angle, opacity;
    bool purple;
};

struct Star {
    int birth, lifetime;
    float direction, scale, rotation, spin;
    bool outward;
};

float HitRadius(int frame);
std::array<Ring, 6> Rings(int frame);
const std::vector<Star>& Stars();
} // namespace SpiritStrike

enum class BulletSheet { Green, Blue, Red, Rice, Etama, Etama2, Etama3, Etama6, Count };
inline constexpr const wchar_t* kBulletSheetPaths[] = {
    L"resource/barrage/mid_bullet_darkGreen.png",
    L"resource/barrage/blue_bullet.png",
    L"resource/barrage/red_bullet.png",
    L"resource/barrage/rice_bullet.png",
    L"resource/th10/etama.png",
    L"resource/th10/etama2.png",
    L"resource/th10/etama3.png",
    L"resource/th10/etama6.png"
};

struct BulletAppearance {
    BulletSheet sheet;
    BulletRect rect;
    int drawWidth, drawHeight;
    float hitRadius;
    bool rotates;
    bool additive;
    std::uint8_t alpha = 255;

    BulletAppearance(BulletSheet sheet, BulletRect rect, float scale, float radius,
                     bool rotates = false, bool additive = false);
};

// 碰撞和越界取常态尺寸，绘制按帧龄选择出生帧和循环帧。
BulletAppearance GetBulletAppearance(BulletStyle style);
BulletAppearance GetBulletFrame(BulletStyle style, int age);
BulletRect GetLaserRect(int script);
BulletAppearance GetLaserOriginFrame(int color, int age);
int BulletScript(int type, int color);
float BulletHalfSize(int type);

// 由 Game 注入的运行时演出回调，避免配置层反向依赖 Game。
struct StageHooks {
	BossPhaseEvent onBossEvent;
	Spellcard* spellcard = nullptr;
	Barrage* barrage = nullptr;
	const Role* player = nullptr;
};

StageEvent MakeStageWave(int startTimeMs, std::vector<EnemySpawnDef> members);

StageEvent MakeStageSpawn(
	int startTimeMs,
	int count,
	int intervalMs,
	eType type,
	int hp,
	float startX,
	float startY,
	const MoveStrategy& movement,
	const std::vector<BarrageTask>& tasks = {});

BarrageTask MakeHoldingTask(
	const ShotPattern& pattern,
	int intervalMs,
	float omega,
	int startDelayMs = 0,
	int dir = 1);

void BuildSanaePhases(std::vector<BossPhase>& phases, const StageHooks& hooks = {});
EnemySpawnDef MakeSanaeBossSpawn(const StageHooks& hooks);
void AddSanaeBossEvents(std::vector<StageEvent>& events, std::uint64_t frame, const StageHooks& hooks);

std::vector<StageEvent> BuildNormalStage(const StageHooks& hooks);
std::vector<StageEvent> BuildAIStage(const StageHooks& hooks);

} // namespace StageConfig
