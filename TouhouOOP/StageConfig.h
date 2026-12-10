#pragma once
#pragma execution_character_set("utf-8")

#include "StageTimeline.h"
#include <cstdint>
#include <vector>

class Spellcard;

// 战斗与关卡配置入口
// 修改道中波次、时间轴同步或 Boss 阶段/弹幕参数时，只需编辑 StageConfig.cpp。
namespace StageConfig {

constexpr int kStageOpeningDelayMs = 1000; // 普通关开场等待 1 秒
constexpr int kSanaeBossSlot = 0;
constexpr int kEventSanaeDefeated = 100;
constexpr int kSanaeStartMs = 1;

// 由 Game 注入的运行时演出回调，避免配置层反向依赖 Game。
struct StageHooks {
	BossPhaseEvent onBossEvent;
	Spellcard* spellcard = nullptr;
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

void BuildSanaePhases(std::vector<BossPhase>& phases);
EnemySpawnDef MakeSanaeBossSpawn(const StageHooks& hooks);
void AddSanaeBossEvents(std::vector<StageEvent>& events, std::uint64_t frame, const StageHooks& hooks);

std::vector<StageEvent> BuildNormalStage(const StageHooks& hooks);
std::vector<StageEvent> BuildAIStage(const StageHooks& hooks);

} // namespace StageConfig
