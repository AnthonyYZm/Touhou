#pragma execution_character_set("utf-8")
#include "Boss.h"
#include "Effect.h"

#include <algorithm>
#include <utility>

BossController::BossController(std::vector<BossPhase> phaseDefinitions, BossPhaseEvent phaseEvent, Spellcard* spell)
    : phases(std::move(phaseDefinitions)),
      currentPhaseIdx(0),
      phaseStartFrame(-1),
      moveStartFrame(-1),
      lastFrame(0),
      lastStrategyVersion(0),
      phaseLoaded(false),
      onEvent(std::move(phaseEvent)),
      spellcard(spell) {
}

void BossController::enterCurrentPhase(Enemy& enemy) {
    if (currentPhaseIdx < 0 || currentPhaseIdx >= static_cast<int>(phases.size())) return;

    BossPhase& phase = phases[currentPhaseIdx];
    // phaseStartFrame 由首次 update 锚定到真实逻辑帧，这里先置为未锚定。
    phaseStartFrame = -1;
    moveStartFrame = -1;
    for (PhaseTrigger& trigger : phase.triggers) {
        trigger.fired = false;
    }

    enemy.ClearTasks();
    for (BarrageTask task : phase.tasks) {
        // 预置 lastTime 为相对阶段起点的偏移，使第一次发射落在
        // “阶段开始 + 演出时间 + 任务延迟”。有符号帧号，偏移为负时不会下溢。
        task.lastTime = static_cast<std::int64_t>(phase.waitFrames) - task.interval + task.startDelay;
        task.lastBurstTime = -1; // 哨兵：摆头型任务首次进入时再锚定
        task.currentBurst = 0;
        task.groupId = -1;       // 每个阶段重新分配锁定组，避免沿用上一阶段的组号
        enemy.AddTask(task);
    }

    enemy.setStrategy(phase.moveLogic);
    lastStrategyVersion = enemy.getStrategyVersion();

    enemy.maxHp = phase.phaseHp;
    enemy.hp = phase.phaseHp;
    phaseLoaded = true;
}

void BossController::advancePhase(Enemy& enemy, bool captured) {
    if (spellStarted && spellcard) spellcard->End(captured);
    spellStarted = false;
    if (onEvent) onEvent(enemy.x, enemy.y, kBossEventPhaseClear);
    enemy.ClearTasks();
    ++currentPhaseIdx;
    phaseLoaded = false;
    if (currentPhaseIdx >= static_cast<int>(phases.size())) {
        enemy.alive = false;
        if (onEvent) onEvent(enemy.x, enemy.y, kBossEventDefeated);
    }
}

void BossController::update(Enemy& enemy, std::int64_t frame) {
    if (!enemy.alive) return;
    if (phases.empty()) {
        enemy.alive = false;
        if (onEvent) onEvent(enemy.x, enemy.y, kBossEventDefeated);
        return;
    }
    if (!phaseLoaded) enterCurrentPhase(enemy);
    if (!enemy.alive || currentPhaseIdx >= static_cast<int>(phases.size())) return;

    lastFrame = frame;
    // 首次进入本阶段时，把相对偏移锚定到当前逻辑帧。
    if (phaseStartFrame < 0) {
        phaseStartFrame = frame;
        moveStartFrame = frame;
        for (BarrageTask& task : enemy.GetTasks()) task.lastTime += frame;
    }

    BossPhase& phase = phases[currentPhaseIdx];
    const std::int64_t elapsed = frame - phaseStartFrame;

    // 阶段内血量阈值回调（对应 th08 lifeCallbackThresholds[4]）：
    // 只触发一次，不推进阶段索引、不重置血量。
    if (enemy.hp > 0 && phase.phaseHp > 0 && !phase.triggers.empty()) {
        const float ratio = static_cast<float>(enemy.hp) / static_cast<float>(phase.phaseHp);
        const std::size_t triggerLimit = (std::min)(phase.triggers.size(), static_cast<std::size_t>(kMaxPhaseTriggers));
        for (std::size_t i = 0; i < triggerLimit; ++i) {
            PhaseTrigger& trigger = phase.triggers[i];
            if (!trigger.fired && ratio <= trigger.hpRatio) {
                trigger.fired = true;
                if (trigger.action) trigger.action(enemy);
            }
        }
        for (BarrageTask& task : enemy.GetTasks()) {
            if (task.lastTime == BarrageTask::kUnanchoredFrame) {
                task.lastTime = frame - task.interval + task.startDelay;
                task.lastBurstTime = -1;
                task.currentBurst = 0;
                task.groupId = -1;
            }
        }
        if (enemy.getStrategyVersion() != lastStrategyVersion) {
            lastStrategyVersion = enemy.getStrategyVersion();
            moveStartFrame = frame;
        }
    }

    enemy.invulnerable = elapsed < phase.invincibleFrames;
    if (phase.script) {
        phase.script(enemy, static_cast<int>(elapsed) - phase.entryFrames);
    } else {
        if (moveStartFrame < 0) moveStartFrame = frame;
        if (enemy.mover) enemy.mover(&enemy, MsFromFrames(frame - moveStartFrame));
        if (elapsed < (std::max)(0, phase.waitFrames)) enemy.fire = false;
        const float bossMargin = 70.0f;
        enemy.x = std::clamp(enemy.x, LeftEdge + bossMargin, LeftEdge + WIDTH - bossMargin);
        enemy.y = std::clamp(enemy.y, TopEdge + 70.0f, TopEdge + HEIGHT * 0.55f);
    }

    if (phase.isSpellCard && !spellStarted && elapsed >= phase.spellStartFrame) {
        spellStarted = true;
        if (spellcard) spellcard->Start(phase.spellID, phase.spellName, phase.durationFrames, phase.spellBonus);
        if (onEvent) onEvent(enemy.x, enemy.y, kBossEventSpellStart);
    }
    if (enemy.hp <= 0 || elapsed - phase.entryFrames >= (std::max)(0, phase.durationFrames)) {
        advancePhase(enemy, enemy.hp <= 0);
    }
}

bool BossController::isSpellCardState() const {
    return spellStarted;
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

int BossController::getPhaseTimeLeftFrames() const {
    if (currentPhaseIdx < 0 || currentPhaseIdx >= static_cast<int>(phases.size())) return 0;
    const int duration = phases[currentPhaseIdx].durationFrames;
    // 阶段尚未锚定时显示满时长。
    if (phaseStartFrame < 0) return (std::max)(0, duration);
    const auto elapsed = lastFrame - phaseStartFrame - phases[currentPhaseIdx].entryFrames;
    const auto remaining = duration - (std::max<std::int64_t>)(0, elapsed);
    return (remaining > 0) ? static_cast<int>(remaining) : 0;
}

int BossController::getPhaseTimeLeft() const {
    return SecondsFromFrames(getPhaseTimeLeftFrames());
}

int BossController::getCurrentPhaseIndex() const {
    return currentPhaseIdx;
}
