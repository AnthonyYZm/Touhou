#pragma once
#pragma execution_character_set("utf-8")
#include "Enemy.h"
#include "FrameClock.h"
#include <functional>
#include <vector>

// Boss 阶段是附着在 Enemy 实例上的脚本数据，不再定义另一种敌人子类。
// duration / waitTime 以逻辑帧存储；构造参数仍按毫秒传入，内部换算。
struct BossPhase {
    int duration;                       // 阶段最长存活时间，帧
    MoveStrategy moveLogic;             // 阶段内的独立移动脚本
    std::vector<BarrageTask> tasks;     // 进入阶段时复制到敌人实例的发射任务
    int spellID;                        // 阶段对应的符卡编号
    bool isSpellCard;                   // 是否显示符卡状态
    int phaseHp;                        // 本阶段独立生命值
    int waitTime;                       // 阶段开始后禁止开火的演出时间，帧

    // _time / _wait 按毫秒传入。
    BossPhase(int _hp, int _time, MoveStrategy _move, bool _isSpell = false, int _spellID = 0, int _wait = 2000)
        : phaseHp(_hp), duration(FramesFromMs(_time)), moveLogic(_move), isSpellCard(_isSpell),
          spellID(_spellID), waitTime(FramesFromMs(_wait)) {
    }
};

using BossPhaseEvent = std::function<void(float x, float y, int effectID)>;

// 每个 Boss Enemy 各自拥有一个控制器；阶段计时与发射器运行态不会跨敌人共享。
class BossController {
private:
    std::vector<BossPhase> phases;
    int currentPhaseIdx;
    std::int64_t phaseStartFrame;
    std::int64_t lastFrame;
    bool phaseLoaded;
    BossPhaseEvent onEvent;

    void enterCurrentPhase(Enemy& enemy);
    void advancePhase(Enemy& enemy);

public:
    BossController(std::vector<BossPhase> phaseDefinitions, BossPhaseEvent phaseEvent);
    void update(Enemy& enemy, std::int64_t frame);
    bool isSpellCardState() const;
    int getSpellID() const;
    int getPhaseMaxHp() const;
    int getPhaseTimeLeft() const;
};
