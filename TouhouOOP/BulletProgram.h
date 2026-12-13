#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>

// ───────────────────────────────────────────────────────────────────────────
// 子弹轨迹指令程序
//
// 一颗子弹的飞行不再由 switch(BulletMotion) 决定，而是由一段最多 8 条的有序
// 指令描述。指令分三类：
//   • 瞬时指令：立刻改运动参数、不占用时间片
//     （SetSpeed / SetVelocity / TurnTo / AimAt / Release / Despawn / SpawnChild）
//   • 持续指令：生效 N 帧后才把控制权交给下一条
//     （Wait / Hold / Accelerate / AccelerateXY / TurnBy / Brake / Orbit / Sine /
//       Bounce / Wrap）
//   • 配对指令：SpawnChild 必须紧跟一条 ChildPattern，二者共同描述子弹出射形状
//
// 运行期只有两个游标：pc（下一条待取指令）和 active（正在生效的指令位图）。
// 因此同一份 BulletProgram 可以被任意多颗子弹共享——关卡数据里一份程序常量，
// 每颗子弹只额外付出一个 BulletTrajectory（约 230 字节）的运行状态。
//
// 三条硬性约定：
//   1) 同一时刻最多一条位置轨迹（Orbit / Sine）和一条边界规则（Bounce / Wrap），
//      第二条会被 Step 的取指循环直接拒绝。
//   2) 只要还有指令生效，非并发指令就不会被取到；Xform::Concurrent() 可打破
//      这条限制（当前关卡数据未使用并发）。
//   3) 程序走完或遇到 End 之后，子弹保持最后的速度继续直飞，不会自动消失；
//      需要销毁必须显式写 Despawn。
// ───────────────────────────────────────────────────────────────────────────

// 子弹外观。放在这里而不是 Barrage.h，是因为 SpawnDesc 要按外观描述子弹出射。
enum class BulletStyle {
	GREEN_, BLUE_, RED_, RICE_BLUE, RICE_RED, BLUE_BIG,
	BALL_BLUE,
	BALL_RED,
	SCALE_CYAN,
	SCALE_RED,
	RICE_YELLOW,
	ORB_BLUE,
	STAR_BLUE,
	STAR_GREEN,
	STAR_SMALL_CYAN,
	ANIM_18,
	ANIM_25,
	RICE_CYAN,
	RICE_GREEN,
	COUNT
};

// 一次齐射的角度排布方式。仅在「用 SpawnDesc 直接描述整个齐射」时生效
// （见 ShotPattern 的 SpawnDesc 构造函数与子弹出射），具名弹型工厂会自行摆放。
//   Fan / FanAimed       关于基准角左右交替展开，*Aimed 额外叠加朝向玩家的角度
//   Circle / CircleAimed 绕满一圈均分，*Aimed 额外叠加朝向玩家的角度
//   OffsetCircle         绕满一圈但整体错开半格
//   Random               角度与速度各自在 angleStep / speedStep 范围内随机
enum class AimMode : std::uint8_t { Fan, FanAimed, Circle, CircleAimed, OffsetCircle, Random };

enum class XformKind : std::uint8_t {
    End,               // 程序结束标记；默认构造的 Xform 就是它
    Wait,              // 占用 n 帧但不改变运动：子弹照常按当前速度飞行
    Hold,              // 冻结 n 帧：期间不做位置积分，其余指令仍然生效
    SetSpeed,          // 保持当前朝向，只把速率改成 a
    SetVelocity,       // 直接指定速度分量 (a, b)，并同步极坐标缓存
    Accelerate,        // 沿当前朝向每帧加速 a，持续 n 帧
    AccelerateXY,      // 按分量每帧加速 (a, b)，持续 n 帧；星形弹的各向异性加速用
    TurnTo,            // 绝对转向到 a 弧度（速度不变）
    TurnBy,            // 每帧偏转 a 弧度，持续 n 帧；曲线弹用
    AimAt,             // 朝出生瞬间快照的目标点转向，不持续追踪玩家
    Brake,             // 每帧减速 a，最低减到 0，持续 n 帧
    BrakeRelaunch,     // 409/0x40 先线性减速 n 帧，第 n+1 帧按相对角度改速
    Orbit,             // 绕圆心做极坐标运动：a 是每帧角增量，b 是每帧半径增量
    Release,           // 沿当前轨迹的切线方向甩出，速率取 a
    Sine,              // 以 a 为振幅、b 为角频率的横向摆动，同时保持前进
    Bounce,            // 碰边界反弹，n 为可碰次数（Forever 表示无限次）
    Wrap,              // 穿出边界后从对侧折回，n 为可穿次数
    SpawnChild,        // 派生子弹：option 为子弹外观，n 为数量，a 为子弹初速
    ChildPattern,      // 必须紧跟 SpawnChild：option 为排布方式，a/b 为角度参数
    Despawn            // 本帧结束时销毁自身
};

// 一条指令。字段复用以节省内存，含义随 kind 变化：
//   n        持续帧数（Forever = -1 表示无限）、碰壁次数，或子弹数量
//   a / b    速度、角度、加速度、振幅等数值参数
//   option   仅 SpawnChild（子弹外观）与 ChildPattern（排布方式）使用
struct Xform {
    XformKind kind = XformKind::End;
    bool concurrent = false;   // true 时允许与其它指令同时生效
    std::uint8_t option = 0;
    int n = 0;
    float a = 0, b = 0;

    static constexpr int Forever = -1;

    // 下表的工厂函数保证「字段含义 ↔ 构造参数」不会错位，新增指令时请照样补一条。
    static constexpr Xform Wait(int frames) { return { XformKind::Wait, false, 0, frames }; }
    static constexpr Xform Hold(int frames) { return { XformKind::Hold, false, 0, frames }; }
    static constexpr Xform SetSpeed(float speed) { return { XformKind::SetSpeed, false, 0, 0, speed }; }
    static constexpr Xform SetVelocity(float vx, float vy) { return { XformKind::SetVelocity, false, 0, 0, vx, vy }; }
    static constexpr Xform Accelerate(float delta, int frames) { return { XformKind::Accelerate, false, 0, frames, delta }; }
    static constexpr Xform AccelerateXY(float ax, float ay, int frames) { return { XformKind::AccelerateXY, false, 0, frames, ax, ay }; }
    static constexpr Xform TurnTo(float angle) { return { XformKind::TurnTo, false, 0, 0, angle }; }
    static constexpr Xform TurnBy(float radiansPerFrame, int frames) { return { XformKind::TurnBy, false, 0, frames, radiansPerFrame }; }
    static constexpr Xform AimAt() { return { XformKind::AimAt }; }
    static constexpr Xform Brake(float delta, int frames = Forever) { return { XformKind::Brake, false, 0, frames, delta }; }
    static constexpr Xform BrakeRelaunch(int frames, float newSpeed, float turn = 0) {
        return { XformKind::BrakeRelaunch, false, 0, frames, newSpeed, turn };
    }
    static constexpr Xform Orbit(float radiansPerFrame, float growth, int frames) { return { XformKind::Orbit, false, 0, frames, radiansPerFrame, growth }; }
    static constexpr Xform Release(float speed) { return { XformKind::Release, false, 0, 0, speed }; }
    static constexpr Xform Sine(float amplitude, float frequency, int frames = Forever) { return { XformKind::Sine, false, 0, frames, amplitude, frequency }; }
    static constexpr Xform Bounce(int contacts) { return { XformKind::Bounce, false, 0, contacts }; }
    static constexpr Xform Wrap(int contacts = Forever) { return { XformKind::Wrap, false, 0, contacts }; }
    static constexpr Xform SpawnChild(BulletStyle style, int count, float speed) {
        return { XformKind::SpawnChild, false, static_cast<std::uint8_t>(style), count, speed };
    }
    static constexpr Xform ChildPattern(AimMode mode, float angle = 0, float step = 0) {
        return { XformKind::ChildPattern, false, static_cast<std::uint8_t>(mode), 0, angle, step };
    }
    static constexpr Xform Despawn() { return { XformKind::Despawn }; }

    // 标记为并发：其它指令生效期间也允许本指令被取指执行。
    constexpr Xform Concurrent() const { Xform x = *this; x.concurrent = true; return x; }
};

// 程序长度上限。数组定长是为了让 SpawnDesc 可以按值拷贝、按字节共享，
// 也避免每颗子弹各自持有变长容器。超长程序在编译期就会报错。
constexpr std::size_t kBulletProgramSize = 8;
using BulletProgram = std::array<Xform, kBulletProgramSize>;

// 单颗子弹的完整描述：什么外观、从哪出生、朝哪飞、飞多快、之后走什么程序。
// 它是纯数据，发射时被整体拷贝进该子弹的 BulletTrajectory。
struct SpawnDesc {
    BulletStyle style = BulletStyle::GREEN_;
    float x = 0, y = 0;              // 出生点（世界坐标）
    float angle = 0, angleStep = 0;  // 弧度；0 指向右方，正方向朝下
    float speed = 2, speedStep = 0;  // speedStep 供 Random 与多层使用
    int count = 1, layers = 1;       // 用于把整个齐射交给 PatternVelocity 摆放
    AimMode aim = AimMode::Fan;
    BulletProgram program{};
    float aimX = 0, aimY = 0;        // 出生瞬间保存的目标坐标，AimAt 只读快照
    float originOffsetX = 0, originOffsetY = 0, phase = 0; // 环绕/正弦用的圆心偏移与初相
    float initialOrbitRadius = -1;   // >=0 时首条 Orbit 直接采用该半径，不再由位置反推
    bool cancelImmune = false;       // true 时不受 cancelBarrage（Boss 换阶段消弹）影响
    int bulletType = -1;             // op 402 指定的索引，选择 ANM 出生时序和原作判定框
    int offscreenFrames = 10;        // op 409/0x2000 可在出生时覆盖默认越界宽限
    bool reverseOrder = false;       // 反转整圈的排布顺序
};

// 发射那一刻的上下文，由调度器填好后交给弹型。
// 弹型据此算出生点、朝向与角度，所以同一份弹型可以被不同敌人复用。
struct EmitContext {
    float x = 0, y = 0;              // 发射点（已套用 EmitterAnchor 偏移）
    float centerX = 0, centerY = 0;  // 敌人中心，星形/环绕类以它为基准
    float aimX = 0, aimY = 0;        // 开火瞬间的自机坐标快照，之后不再更新
    float heading = 0;               // 任务累计角度（度），旋转类弹型每发递增
    int burst = 0;                   // 当前连发序号，星形弹用它表示绘制到第几步
};

// 一次齐射的弹型：Count() 颗子弹，At(i) 给出第 i 颗的完整描述。
//
// 之所以按「序号 → 描述」而不是让所有子弹共用一个 SpawnDesc，是因为不少弹型
// 每颗子弹的几何与程序都不同：环形弹每颗有各自的圆心偏移与初相，环绕释放每颗
// 的环绕时长还逐颗错开。把差异收在弹型内部，调度器就不必知道任何弹型细节。
class ShotPattern {
public:
    ShotPattern() = default;

    // 用一个 SpawnDesc 描述整次齐射，按 d.aim / d.angleStep / d.layers 摆放。
    // 子弹出射走这条路：ChildAt 给出的就是一份「整体」描述。
    explicit ShotPattern(const SpawnDesc& d);

    // 自定义弹型：count 颗子弹，fn(index, ctx) 生成第 index 颗。
    ShotPattern(int count, std::function<SpawnDesc(int, const EmitContext&)> fn);

    int Count() const { return count; }
    SpawnDesc At(int index, const EmitContext& ctx) const;
    bool Empty() const { return count <= 0; }

    // 弹型自己声明「这批子弹需要成组锁定」。
    // 环形弹与星形弹的子弹在演出期间会飞到画外，如果按常规规则离场即销毁，
    // 就会在还没有形成图案之前消失。由弹型声明而不是让关卡数据手写标志，
    // 避免每个用到它的任务各写一遍、漏写一处就出错。
    bool LocksGroup() const { return lockGroup; }
    void SetLockGroup() { lockGroup = true; }

private:
    int count = 0;
    bool lockGroup = false;
    SpawnDesc whole{};  // 整次齐射共用一个描述时使用
    std::function<SpawnDesc(int, const EmitContext&)> fn;
    // 仅整次齐射描述 + AimMode::Random 时用到；做成成员而不是函数内 static，
    // 免得同一场景里多个弹型互相污染随机序列、导致同一波次重放结果不一致。
    mutable std::uint32_t layoutRandom = 0x41731u;
};

struct ShotVelocity { float angle, speed; };

// 按 SpawnDesc 的 aim / angleStep / layers 算出第 index 颗、第 layer 层的初速。
// 只有「用一份 SpawnDesc 描述整次齐射」时才会用到（ShotPattern 的另一条构造路径
// 与子弹出射）；具名弹型工厂各自摆放，不经过这里。
ShotVelocity PatternVelocity(const SpawnDesc& d, int index, int layer, float aimAngle, std::uint32_t& randomState);

// 子弹可活动的矩形区域，Bounce / Wrap 以它为界。
struct BulletBounds { float left, top, right, bottom; };

// Step 的返回值：告诉调用方这一帧发生了什么。
struct TrajectoryStep {
    bool alive = true;         // false 表示本帧执行了 Despawn，调用方应回收
    bool released = false;     // true 表示刚执行 Release，可以解除组锁定
    bool orientSprite = false; // true 表示朝向变了，米弹需要重画旋转位图
    int split = -1;            // >=0 表示本帧执行了 SpawnChild，值为该指令下标
};

// 单颗子弹的轨迹运行状态。一个程序 + 每指令剩余的帧数 + 少量缓存量。
class BulletTrajectory {
public:
    void Start(const SpawnDesc& d, ShotVelocity shot);
    TrajectoryStep Step(float& x, float& y, const BulletBounds& bounds);
    // 取 SpawnChild + ChildPattern 这一对指令描述的子弹出射参数。
    SpawnDesc ChildAt(int instruction, float x, float y) const;
    bool IsCancelImmune() const { return cancelImmune; }
    void SetVelocity(float dx, float dy) { vx = dx; vy = dy; polarDirty = true; }
    float vx = 0, vy = 0;

private:
    void SetPolar(float heading, float magnitude);
    void ReadVelocity();
    void BeginPositionPath(const Xform& op, float x, float y);

    BulletProgram program{};
    std::array<int, kBulletProgramSize> remaining{}; // 每条指令各自的剩余帧数或碰壁次数
    unsigned pc = 0;        // 下一条待取指令
    unsigned active = 0;    // 正在生效的指令位图
    float brakeStartSpeed = 0;
    float speed = 0, angle = 0, aimX = 0, aimY = 0;
    float originX = 0, originY = 0, radius = 0, phase = 0, travelled = 0;
    float sineX = 0, sineY = 0;             // 正弦轨迹的基准线，避免逐帧累加漂移
    float pathAngle = 0, tangentSign = 1;   // 环绕角度与切线符号，Release 时用到
    bool cancelImmune = false;
    bool polarDirty = false;                // 速度被直接改过，极坐标缓存需要重算
};

// ───────────────────────────────────────────────────────────────────────────
// 弹型库
//
// 每个工厂返回一份可直接放进 BarrageTask 的弹型。参数全部具名，替代原先
// 那种十三个位置参数、且同一个字段在不同弹型里含义完全不同的写法
// （例如旧版星形弹把 x0 当作星角半径、把 r 当作释放延迟）。
//
// 所有工厂都不含调度逻辑：发射间隔、连发、起始延迟、锚点、摆头仍然由
// BarrageTask 与调度器负责。工厂只回答「这一炮打出去是什么形状」。
// ───────────────────────────────────────────────────────────────────────────
namespace BulletPatterns {

// 单发直线下落。
ShotPattern Down(float speed, BulletStyle style);

// 以当前累计角度为中心、把 count 颗子弹均分一整圈打出去。
// 风车类弹型每发的角度递增由任务负责，这里只按 ctx.heading 摆环。
ShotPattern Mill(float speed, int count, BulletStyle style);

// 锁定环：count 颗子弹各自绕一个偏离发射点的圆心环绕，到期后沿切线甩出。
ShotPattern Ring(float speed, int radius, int count, BulletStyle style);

// 自机狙双侧：pairs 对子弹左右对称射出，各自朝开火瞬间的自机位置。
ShotPattern Aimed(float speed, int spacing, int pairs, BulletStyle style);

// 顶部随机横坐标下落。
ShotPattern Rain(float speed, BulletStyle style);

// 五角星：沿星形边缘分 totalSteps 步采样，每步在 count 个环绕位置上各生成一颗。
// ctx.burst 即当前步序，需要调度器按 burstInterval 连续触发。
ShotPattern Star(float orbitRadius, float starRadius, float stretchSpeed, float normalAcc,
                 int releaseDelayMs, int totalSteps, int count, BulletStyle style);

// 曲线花瓣：count 颗均分一圈，先按 turnRatePerFrame 弯曲 curveMs，之后直线。
ShotPattern Petal(float speed, int count, float turnRatePerFrame, int curveMs, int dir, BulletStyle style);

// 刹停环：均分一圈射出，逐帧减速直到停住，waitMs 后朝开火瞬间的自机位置重新加速。
ShotPattern BrakeRing(float speed, int count, int waitMs, float brakeRate, BulletStyle style);

// 镜像正弦墙：左右各 perSide 列，围绕中线留出固定安全通道后正弦下扫。
ShotPattern SineWall(float speed, float frequency, int perSide, float amplitude, int dir,
                     float downwardDrift, BulletStyle style);

// 环绕释放：count 颗以固定半径环绕，环绕时长逐颗错开 14ms，到期后沿切线甩出。
ShotPattern OrbitRelease(float speed, float angularSpeed, int count, int orbitMs, int dir,
                         float radiusGrowth, BulletStyle style);

// 五芒星轨迹（沿五角星边分 totalSteps 步采样，每步对称发射 5 颗并短暂滞留后偏转展开）。
ShotPattern Pentagram(float starRadius, float releaseSpeed, float turnRate,
                      int holdMs, int totalSteps, int dir, BulletStyle style);

// 多层同心环形弹（Boss2 / Boss3 分层鳞弹、神之风 16 向中玉环）。
ShotPattern LayeredRing(int ways, int layers, float minSpeed, float maxSpeed,
                        float angleOffsetRad, float layerAngleStepRad, BulletStyle style);

// 定向弯曲螺旋流（星术仪式的对转弯曲射线）。
ShotPattern CurvedStream(int ways, float speed, float turnRatePerFrame,
                         int turnFrames, int dir, BulletStyle style);

// 奇迹「神之风」神风米弹螺旋（短暂停顿后同步加速与偏转，形成对称双旋风）。
ShotPattern KamikazeSpiral(int arms, float startSpeed, float accel,
                           float turnRatePerFrame, int accelFrames, int dir, BulletStyle style);

} // namespace BulletPatterns
