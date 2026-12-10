#pragma once
#pragma execution_character_set("utf-8")
#include "Library.h"
#include "FrameClock.h"
#include "BulletProgram.h"
#include <limits>
#include <memory>

enum class EmitterAnchor {
    ENEMY_CENTER,   // 以敌人中心为发射点
    ENEMY_OFFSET    // 以敌人中心加上 (offsetX, offsetY) 为发射点
};

// 一个弹幕任务 = 一份弹型（ShotPattern）+ 一套调度规则。
//
// 弹型回答「打出去是什么形状」，调度回答「什么时候打、打几发、从哪打」。两者
// 分离之后，同一份弹型可以被任意敌人复用，而每个敌人各自保留自己的发射节拍与
// 角度累计状态——这正是旧版把 13 个位置参数塞进构造函数时做不到的。
// 时间字段统一以逻辑帧存储（见 FrameClock.h），构造参数仍按毫秒传入并在内部换算，
// 因此关卡数据里的毫秒字面量保持原样。
struct BarrageTask {
    static constexpr std::int64_t kUnanchoredFrame = (std::numeric_limits<std::int64_t>::min)();

    std::shared_ptr<const ShotPattern> pattern; // 只读弹型；为空表示该任务不发射

    int interval = 0;             // 发射间隔，帧
    int burstCount = 1;           // 连发次数
    int burstInterval = 0;        // 连发间隔，帧
    std::int64_t lastTime = kUnanchoredFrame;    // 上一次发射所在的逻辑帧
    std::int64_t lastBurstTime = -1;
    int currentBurst = 0;         // 当前连发序号；星形弹用它表示绘制到第几步

    float currentAngle = 0.0f;    // 累计角度（度），旋转类弹型每发递增
    float omega = 0.0f;           // 每发角度增量（度）
    float headingBias = 0.0f;     // 叠加在角度增量上的固定偏移（度），用于制造错位
    float headingJitter = 0.0f;   // 角度增量上的随机扰动幅度（度），0 表示不抖
    int dir = 1;
    int swingPauseMs = 0;         // >0 启用摆头：扫射一段时间后停顿并反向，如此往复

    int startDelay = 0;           // 阶段开始后的首次发射延迟，帧
    unsigned int jitterState = 1; // 任务私有伪随机状态，不同任务不得共享

    EmitterAnchor anchorMode = EmitterAnchor::ENEMY_CENTER;
    int offsetX = 0, offsetY = 0;

    bool requireHolding = false;      // true 时仅在移动策略报告 HOLDING 后发射
    int requiredMotionSegment = -1;   // -1 表示任意路点段

    // 组锁定由弹型自己声明（ShotPattern::LocksGroup），这里只保存调度器分配的组号。
    int groupId = -1;             // -1 表示尚未分配；同一轮连发共用同一个组号

    BarrageTask() = default;

    // intervalMs / burstMs 按毫秒传入，这里换算成帧后存储。
    BarrageTask(const ShotPattern& shot, int intervalMs, int burst = 1, int burstMs = 0)
        : pattern(std::make_shared<const ShotPattern>(shot)),
          interval(IntervalFramesFromMs(intervalMs)),
          burstCount(burst),
          burstInterval(FramesFromMs(burstMs)) {
        // 构造函数按固定顺序执行，所以用单调计数器派生种子仍然可复现，
        // 同时保证每个任务的抖动序列彼此独立。
        static unsigned int seedSequence = 0x9E3779B9u;
        seedSequence = seedSequence * 1664525u + 1013904223u;
        jitterState = seedSequence | 1u;
    }
};


class Role {
public:

	float x, y;
	int hp;
	bool alive, fire, lock;

	Role(float _x, float _y, int _hp) {
		x = _x;
		y = _y;
		hp = _hp;
		alive = true;
		fire = false;
		lock = false;
	}

	Role(float _x, float _y) {
		x = _x;
		y = _y;
        alive = true;
        fire = false;
		lock = false;
	}

    virtual ~Role() {}
	virtual void draw() = 0;
    virtual void move() = 0;
};


// Put images

inline void putimagePNG(int x, int y, int srcW, int srcH, IMAGE* srcImg, int sx, int sy, int dstW, int dstH, BYTE alpha = 255)
{
    if (alpha == 0 || srcImg == nullptr || srcImg->getwidth() <= 0 || srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0) {
        return;
    }

    int clipLeft = LeftEdge;
    int clipTop = TopEdge;
    int clipRight = LeftEdge + WIDTH;
    int clipBottom = TopEdge + HEIGHT;

    if (x >= clipRight || y >= clipBottom || x + dstW <= clipLeft || y + dstH <= clipTop) {
        return;
    }

    HDC hDC = GetImageHDC(NULL);
    HDC hSrc = GetImageHDC(srcImg);
    if (hDC == nullptr || hSrc == nullptr) {
        return;
    }

    BLENDFUNCTION bf = { 0 };
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = alpha;
    bf.AlphaFormat = AC_SRC_ALPHA;

    // 绝大多数弹幕完整位于游戏区：直接绘制，避免每颗都 SaveDC/裁剪/RestoreDC。
    if (x >= clipLeft && y >= clipTop && x + dstW <= clipRight && y + dstH <= clipBottom) {
        AlphaBlend(hDC, x, y, dstW, dstH, hSrc, sx, sy, srcW, srcH, bf);
        return;
    }

    // 只有贴边对象才需要临时裁剪，保持不会画入右侧 UI 区域的原有效果。
    int savedDC = SaveDC(hDC);
    IntersectClipRect(hDC, clipLeft, clipTop, clipRight, clipBottom);
    AlphaBlend(
        hDC, x, y, dstW, dstH,
        hSrc, sx, sy, srcW, srcH,
        bf
    );

    RestoreDC(hDC, savedDC);
}
