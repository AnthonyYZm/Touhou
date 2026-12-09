#pragma once
#pragma execution_character_set("utf-8")
#include <cstdint>

// 统一时基：战斗层（弹幕、发射器、Boss 阶段、特效、无敌时间）一律以“逻辑帧”计时，
// 不再读取 GetTickCount。好处有三：
//   1. 系统调度抖动不再影响弹速与发射间隔；
//   2. 给定相同输入序列可逐帧复现，回放与 RL 训练才有确定性；
//   3. 关卡作者只需理解“帧”一种单位。
// 真实时间仍可用于 BGM 淡入淡出等非战斗逻辑。

// 游戏逻辑帧率。主循环固定按此节奏推进。
constexpr int kGameFps = 60;

// 世界帧计数器。帧号用有符号 64 位，使“当前帧 - 基准帧”在基准帧
// 尚未到来时得到负值而不是下溢成天文数字（Boss 阶段的 startDelay 会用到）。
struct FrameClock {
    std::int64_t frame = 0;   // 自开局累计的逻辑帧

    void Advance() { ++frame; }
    void Reset() { frame = 0; }
    std::int64_t Now() const { return frame; }
};

// 毫秒换算为帧，向上取整。
//
// 取上整而不是四舍五入，是为了与改造前的行为逐帧一致：旧代码每帧轮询一次
// “elapsed >= interval”，在 60FPS 下 elapsed = 16.667k，首次满足的帧数正是
// ceil(interval / 16.667)。例如 80ms 旧代码在第 5 帧触发，本函数同样得到 5。
constexpr int FramesFromMs(int ms) {
    return (ms <= 0) ? 0 : (ms * kGameFps + 999) / 1000;
}

// 同上，但保证至少 1 帧。用于“间隔”类参数，避免 0 导致每帧触发。
constexpr int IntervalFramesFromMs(int ms) {
    const int frames = FramesFromMs(ms);
    return (frames < 1) ? 1 : frames;
}

// 帧换算回毫秒，向下取整。仅用于两个边界：
//   1. 把帧龄喂给仍以毫秒为参数的 MoveStrategy（见 Movement.h）；
//   2. UI 上显示秒数。
constexpr int MsFromFrames(std::int64_t frames) {
    return (frames <= 0) ? 0 : static_cast<int>(frames * 1000 / kGameFps);
}

// 帧换算为秒，向下取整。符卡剩余时间显示用。
constexpr int SecondsFromFrames(std::int64_t frames) {
    return (frames <= 0) ? 0 : static_cast<int>(frames / kGameFps);
}
