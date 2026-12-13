#pragma once
#pragma execution_character_set("utf-8")
#include "Enemy.h"
#include "FrameClock.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

class Spellcard;

constexpr int kMaxPhaseTriggers = 4;
constexpr int kBossEventSpellStart = 1;
constexpr int kBossEventPhaseClear = 2;
constexpr int kBossEventDefeated = 3;

struct PhaseTrigger {
    float hpRatio = 0.0f; // 0 到 1，血量比例降到此值及以下时触发
    bool fired = false;
    std::function<void(Enemy&)> action;
};

// Boss 阶段是附着在 Enemy 实例上的脚本数据，不再定义另一种敌人子类。
// durationFrames / waitFrames 以逻辑帧存储；构造参数仍按毫秒传入，内部换算。
struct BossPhase {
    int phaseHp = 0;                    // 本阶段独立生命值
    int durationFrames = 0;             // 阶段最长存活时间，帧
    int waitFrames = 0;                 // 阶段开始后禁止开火的演出时间，帧
    int entryFrames = 0;                 // 入场期间暂停阶段倒计时
    int invincibleFrames = 0;            // 从入场首帧计起，抵挡自机射击和符卡
    std::function<void(Enemy&, int)> script; // 按逻辑帧驱动移动及独立发射器
    MoveStrategy moveLogic;             // 阶段内的独立移动脚本
    std::vector<BarrageTask> tasks;     // 进入阶段时复制到敌人实例的发射任务
    std::vector<PhaseTrigger> triggers; // 阶段内血量阈值回调（最多 4 个）
    int spellID = 0;                    // 阶段对应的符卡编号
    int spellStartFrame = 0;            // 从阶段首帧到宣告符卡的延迟
    bool isSpellCard = false;           // 是否显示符卡状态
    std::wstring spellName;             // 符卡名文本
    int spellBonus = 100000;            // 符卡基础奖励分

    BossPhase() = default;

    // _time / _wait 按毫秒传入。
    BossPhase(int _hp, int _time, MoveStrategy _move, bool _isSpell = false, int _spellID = 0, int _wait = 2000)
        : phaseHp(_hp), durationFrames(FramesFromMs(_time)), waitFrames(FramesFromMs(_wait)),
          moveLogic(std::move(_move)), spellID(_spellID), isSpellCard(_isSpell) {
    }

    void addTrigger(float hpRatio, std::function<void(Enemy&)> action) {
        if (triggers.size() >= static_cast<std::size_t>(kMaxPhaseTriggers)) return;
        triggers.push_back(PhaseTrigger{ hpRatio, false, std::move(action) });
    }
};

using BossPhaseEvent = std::function<void(float x, float y, int effectID)>;

// 每个 Boss Enemy 各自拥有一个控制器；阶段计时与发射器运行态不会跨敌人共享。
class BossController {
private:
    std::vector<BossPhase> phases;
    int currentPhaseIdx;
    std::int64_t phaseStartFrame;
    std::int64_t moveStartFrame;
    std::int64_t lastFrame;
    std::uint32_t lastStrategyVersion;
    bool phaseLoaded;
    bool spellStarted = false;
    BossPhaseEvent onEvent;
    Spellcard* spellcard;

    void enterCurrentPhase(Enemy& enemy);
    void advancePhase(Enemy& enemy, bool captured);

public:
    BossController(std::vector<BossPhase> phaseDefinitions, BossPhaseEvent phaseEvent, Spellcard* spell = nullptr);
    void update(Enemy& enemy, std::int64_t frame);
    bool isSpellCardState() const;
    int getSpellID() const;
    int getPhaseMaxHp() const;
    int getPhaseTimeLeftFrames() const;
    int getPhaseTimeLeft() const;
    int getCurrentPhaseIndex() const;
};
