#pragma execution_character_set("utf-8")
#include "Boss.h"

#include <algorithm>
#include <utility>

BossController::BossController(std::vector<BossPhase> phaseDefinitions, BossPhaseEvent phaseEvent)
    : phases(std::move(phaseDefinitions)),
      currentPhaseIdx(0),
      phaseStartFrame(-1),
      lastFrame(0),
      phaseLoaded(false),
      onEvent(std::move(phaseEvent)) {
}

void BossController::enterCurrentPhase(Enemy& enemy) {
    if (currentPhaseIdx < 0 || currentPhaseIdx >= static_cast<int>(phases.size())) return;

    const BossPhase& phase = phases[currentPhaseIdx];
    // phaseStartFrame 由首次 update 锚定到真实逻辑帧，这里先置为未锚定。
    phaseStartFrame = -1;
    enemy.ClearTasks();
    for (BarrageTask task : phase.tasks) {
        // 预置 lastTime 为相对阶段起点的偏移，使第一次发射落在
        // “阶段开始 + 演出时间 + 任务延迟”。有符号帧号，偏移为负时不会下溢。
        task.lastTime = static_cast<std::int64_t>(phase.waitTime) - task.interval + task.startDelay;
        task.lastBurstTime = -1; // 哨兵：摆头型任务首次进入时再锚定
        task.currentBurst = 0;
        task.groupId = -1;       // 每个阶段重新分配锁定组，避免沿用上一阶段的组号
        enemy.AddTask(task);
    }

    enemy.maxHp = phase.phaseHp;
    enemy.hp = phase.phaseHp;
    phaseLoaded = true;
    if (phase.isSpellCard && onEvent) onEvent(enemy.x, enemy.y, 1);
}

void BossController::advancePhase(Enemy& enemy) {
    if (onEvent) onEvent(enemy.x, enemy.y, 2);
    enemy.ClearTasks();
    ++currentPhaseIdx;
    phaseLoaded = false;
    if (currentPhaseIdx >= static_cast<int>(phases.size())) enemy.alive = false;
}

void BossController::update(Enemy& enemy, std::int64_t frame) {
    if (!enemy.alive) return;
    if (phases.empty()) {
        enemy.alive = false;
        return;
    }
    if (!phaseLoaded) enterCurrentPhase(enemy);
    if (!enemy.alive || currentPhaseIdx >= static_cast<int>(phases.size())) return;

    lastFrame = frame;
    // 首次进入本阶段时，把相对偏移锚定到当前逻辑帧。
    if (phaseStartFrame < 0) {
        phaseStartFrame = frame;
        for (BarrageTask& task : enemy.GetTasks()) task.lastTime += frame;
    }

    const BossPhase& phase = phases[currentPhaseIdx];
    const std::int64_t elapsed = frame - phaseStartFrame;
    // 移动策略仍以毫秒为参数（见 Movement.h），这里只在边界换算回去。
    if (phase.moveLogic) phase.moveLogic(&enemy, MsFromFrames(elapsed));
    if (elapsed < (std::max)(0, phase.waitTime)) enemy.fire = false;

    const float bossMargin = 70.0f;
    enemy.x = (std::max)(LeftEdge + bossMargin, (std::min)(LeftEdge + WIDTH - bossMargin, enemy.x));
    enemy.y = (std::max)(TopEdge + 70.0f, (std::min)(TopEdge + 240.0f, enemy.y));

    if (enemy.hp <= 0 || elapsed >= (std::max)(0, phase.duration)) {
        advancePhase(enemy);
    }
}

bool BossController::isSpellCardState() const {
    if (currentPhaseIdx >= 0 && currentPhaseIdx < static_cast<int>(phases.size()))
        return phases[currentPhaseIdx].isSpellCard;
    return false;
}

int BossController::getPhaseMaxHp() const {
    if (currentPhaseIdx >= 0 && currentPhaseIdx < static_cast<int>(phases.size()))
        return phases[currentPhaseIdx].phaseHp;
    return 1;
}

int BossController::getSpellID() const {
    if (currentPhaseIdx >= 0 && currentPhaseIdx < static_cast<int>(phases.size()))
        return phases[currentPhaseIdx].spellID;
    return -1;
}

int BossController::getPhaseTimeLeft() const {
    if (currentPhaseIdx < 0 || currentPhaseIdx >= static_cast<int>(phases.size())) return 0;
    const int duration = phases[currentPhaseIdx].duration;
    // 阶段尚未锚定时显示满时长。
    if (phaseStartFrame < 0) return SecondsFromFrames(duration);
    const std::int64_t remaining = static_cast<std::int64_t>(duration) - (lastFrame - phaseStartFrame);
    return SecondsFromFrames(remaining);
}
