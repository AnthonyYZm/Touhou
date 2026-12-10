#pragma once

#include "EnemyManager.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

enum class StageEventType {
	SpawnWave,              // 在指定时间安排一组独立敌人生成指令
	RetreatNonBossEnemies,  // 让现有非 Boss 敌人开始离场
	WaitForEnemiesClear,    // 等待敌人和待生成指令清空
	WaitForBossDefeat,      // 指定槽位的 Boss 被击败才继续
	PublishEvent,           // 向事件槽写入一个编号
	WaitForEvent,           // 事件槽里出现该编号才继续
	SuppressSpawns          // Boss 在场期间抑制普通生成
};

struct StageEvent {
	std::uint64_t frame = 0;          // 事件触发的关卡逻辑帧
	int order = 0;                    // 同一帧内的优先顺序，数值较小的先执行
	StageEventType type = StageEventType::SpawnWave; // 事件类型
	SpawnWaveDef spawnWave;           // 各敌人拥有独立配置的生成波
	int bossSlot = 0;                 // WaitForBossDefeat 使用的 Boss 槽位（0..3）
	int eventId = -1;                 // PublishEvent / WaitForEvent 使用的事件编号
	bool suppressSpawns = false;      // SuppressSpawns 写入的抑制状态
};

class StageTimeline {
public:
    static constexpr std::size_t kEventSlotCount = 4;

private:
    std::vector<StageEvent> events;   // 已排序的关卡事件列表
    std::size_t nextEvent = 0;        // 下一项待处理事件的下标
    std::uint64_t frame = 0;          // 当前关卡脚本时间，阻塞等待时暂停
    std::array<int, kEventSlotCount> timelineEventSlots{ -1, -1, -1, -1 };
    bool spawnsSuppressed = false;

public:
    void Load(std::vector<StageEvent> stageEvents) {
        // 先按触发帧排序；同帧再按 order 排序。
        // stable_sort 会保留 frame 和 order 都相同的事件原始添加顺序。
        std::stable_sort(stageEvents.begin(), stageEvents.end(),
            [](const StageEvent& left, const StageEvent& right) {
                if (left.frame != right.frame) {
                    return left.frame < right.frame;
                }
                return left.order < right.order;
            });

        events = std::move(stageEvents);
        nextEvent = 0; // 从第一项事件开始
        frame = 0;     // 新关卡从第 0 帧计时
        ClearEvents();
        spawnsSuppressed = false;
    }

    void Clear() {
        events.clear(); // 删除当前关卡脚本
        nextEvent = 0;
        frame = 0;
        ClearEvents();
        spawnsSuppressed = false;
    }

    bool PublishEvent(int eventId) {
        if (eventId < 0) return false;
        for (int& slot : timelineEventSlots) {
            if (slot < 0) {
                slot = eventId;
                return true;
            }
        }
        return false;
    }

    bool ConsumeEvent(int eventId) {
        if (eventId < 0) return false;
        for (int& slot : timelineEventSlots) {
            if (slot == eventId) {
                slot = -1;
                return true;
            }
        }
        return false;
    }

    void ClearEvents() {
        timelineEventSlots.fill(-1);
    }

    bool IsSpawnsSuppressed() const { return spawnsSuppressed; }
    void SetSpawnsSuppressed(bool suppressed) { spawnsSuppressed = suppressed; }
    std::uint64_t CurrentFrame() const { return frame; }
    bool IsFinished() const { return nextEvent >= events.size(); }

    void Tick(
        const std::function<bool()>& enemiesClear,            // 查询敌人是否清空
        const std::function<bool(int)>& isBossDefeated,       // 查询指定槽位 Boss 是否已击败
        const std::function<void(const StageEvent&)>& dispatch) { // 派发非等待事件
        while (nextEvent < events.size()
            && events[nextEvent].frame <= frame) {
            const StageEvent& event = events[nextEvent];

            if (event.type == StageEventType::WaitForEnemiesClear) {
                // 未清场时不消费这个事件，也不推进脚本 frame。
                // 下一游戏帧会再次检查。
                if (enemiesClear && !enemiesClear()) return;
            } else if (event.type == StageEventType::WaitForBossDefeat) {
                // 指定槽位的 Boss 尚未击败时原地踏步。
                if (isBossDefeated && !isBossDefeated(event.bossSlot)) return;
            } else if (event.type == StageEventType::PublishEvent) {
                PublishEvent(event.eventId);
            } else if (event.type == StageEventType::WaitForEvent) {
                // 事件槽未出现该编号时原地踏步；出现则消费并清掉槽位。
                if (!ConsumeEvent(event.eventId)) return;
            } else if (event.type == StageEventType::SuppressSpawns) {
                spawnsSuppressed = event.suppressSpawns;
            } else {
                // 生成敌人和令敌人离场都由 Game 派发。
                if (dispatch) dispatch(event);
            }

            ++nextEvent; // 当前事件处理完成
        }

        ++frame; // 没被阻塞门拦住时，关卡脚本前进一帧
    }
};
