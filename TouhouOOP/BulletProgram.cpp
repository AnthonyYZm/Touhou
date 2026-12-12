#include "BulletProgram.h"
#include "FrameClock.h"
#include "Library.h"  
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {
constexpr float pi = 3.1415926f;

float UnitRandom(std::uint32_t& state) {
    state = state * 1664525u + 1013904223u;
    return static_cast<float>(state >> 8) / 16777216.0f;
}

bool IsPath(XformKind k) { return k == XformKind::Orbit || k == XformKind::Sine; }
bool IsEdge(XformKind k) { return k == XformKind::Bounce || k == XformKind::Wrap; }

// 五角星第 index 个顶点在半径 r 的圆周上的坐标。
struct StarVertex { float x, y; };
StarVertex getStarVertex(int index, float r) {
    const float angle = -pi / 2.0f + index * (2.0f * pi / 5.0f);
    return { r * std::cos(angle), r * std::sin(angle) };
}

void FoldEdge(float& position, float& velocity, float low, float high, bool bounce) {
    if (position >= low && position <= high) return;
    const double width = double(high) - low;
    const bool above = position > high;
    const double excess = above ? double(position) - high : double(low) - position;
    if (bounce) {
        const double offset = std::fmod(excess, 2 * width);
        const bool flip = offset > 0 && offset <= width;
        const double inward = flip ? offset : (offset == 0 ? 0 : 2 * width - offset);
        position = static_cast<float>(above ? high - inward : low + inward);
        if (flip) velocity = -velocity;
    } else {
        const double offset = std::fmod(excess, width);
        position = static_cast<float>(above ? (offset == 0 ? high : low + offset)
                                             : (offset == 0 ? low : high - offset));
    }
}

// 处理 Bounce / Wrap。两种模式共用同一套「按帧扫掠」逻辑：
//
//   无限次：把越界的多余位移用取模折回来（FoldEdge），一步到位，不需要迭代。
//   有限次：真正按时间顺序把这一帧的位移切成若干段，逐段检测与四条边的交点，
//           每碰一次扣掉一次次数并就地反射/折绕，次数用完后剩下的位移照常走完。
//           之所以不能直接取模，是因为「只反弹两次」这种限制必须精确知道碰了几次。
//
// 角点同时命中两条边时只算一次接触（tX == tY 时两边都会处理，但 contacts 只减 1）。
// 全程用 double 计算，避免一帧位移很大时 float 精度不足以定位交点。
bool ApplyEdges(float fromX, float fromY, float& x, float& y, float& vx, float& vy,
                const BulletBounds& b, bool bounce, int& contacts) {
    if (b.right <= b.left || b.bottom <= b.top ||
        (x >= b.left && x <= b.right && y >= b.top && y <= b.bottom)) return false;
    if (contacts == Xform::Forever) {
        FoldEdge(x, vx, b.left, b.right, bounce);
        FoldEdge(y, vy, b.top, b.bottom, bounce);
        return true;
    }

    // 从第一处接触开始消耗次数。角点只算一次，耗尽后剩余位移仍要走完。
    double px = (std::clamp)(fromX, b.left, b.right), py = (std::clamp)(fromY, b.top, b.bottom);
    double dx = x - px, dy = y - py;
    while (contacts > 0) {
        const double endX = px + dx, endY = py + dy;
        const double tX = endX < b.left ? (b.left - px) / dx : endX > b.right ? (b.right - px) / dx : 2;
        const double tY = endY < b.top ? (b.top - py) / dy : endY > b.bottom ? (b.bottom - py) / dy : 2;
        const double t = (std::min)(tX, tY);
        if (t > 1) break;
        px += dx * t; py += dy * t;
        if (tX == t) {
            px = bounce ? (dx > 0 ? b.right : b.left) : (dx > 0 ? b.left : b.right);
            if (bounce) { dx = -dx; vx = -vx; }
        }
        if (tY == t) {
            py = bounce ? (dy > 0 ? b.bottom : b.top) : (dy > 0 ? b.top : b.bottom);
            if (bounce) { dy = -dy; vy = -vy; }
        }
        dx *= 1 - t; dy *= 1 - t;
        --contacts;
    }
    x = static_cast<float>(px + dx); y = static_cast<float>(py + dy);
    return true;
}

// 生成单颗子弹的最小描述：位置、朝向、速度、外观。
SpawnDesc shot(float x, float y, float angle, float speed, BulletStyle style) {
    SpawnDesc d;
    d.x = x; d.y = y;
    d.angle = angle;
    d.speed = speed;
    d.style = style;
    return d;
}

// 以 degrees 为基准、把 count 颗子弹均分一整圈。
// 旧关卡先在「度」上相加再整项转弧度，这里保持一致，避免长时间旋转的舍入差异。
float ringAngle(float degrees, int index, int count) {
    return (degrees + index * (360.0f / count)) * pi / 180.0f;
}
} // namespace

// ── ShotPattern ────────────────────────────────────────────────────────────

ShotPattern::ShotPattern(const SpawnDesc& d) : count(d.count), whole(d) {}

ShotPattern::ShotPattern(int count, std::function<SpawnDesc(int, const EmitContext&)> fn)
    : count(count), fn(std::move(fn)) {}

namespace {
// 构造一个需要成组锁定的弹型。
ShotPattern lockedPattern(int count, std::function<SpawnDesc(int, const EmitContext&)> fn) {
    ShotPattern p(count, std::move(fn));
    p.SetLockGroup();
    return p;
}
} // namespace

SpawnDesc ShotPattern::At(int index, const EmitContext& ctx) const {
    if (fn) return fn(index, ctx);
    // 整次齐射共用一个描述：按 aim/angleStep/layers 摆放，角度以「开火瞬间指向
    // 目标的角度」为基准。随机布局需要可变状态，这里用本对象私有的伪随机序列。
    const float aimAngle = std::atan2(whole.aimY - whole.y, whole.aimX - whole.x);
    const ShotVelocity v = PatternVelocity(whole, index, 0, aimAngle, layoutRandom);
    SpawnDesc d = whole;
    d.count = 1;
    d.angle = v.angle;
    d.speed = v.speed;
    return d;
}

// ── 通用摆放 ───────────────────────────────────────────────────────────────

ShotVelocity PatternVelocity(const SpawnDesc& d, int index, int layer, float aimAngle, std::uint32_t& randomState) {
    float offset = 0;
    float speed = d.speed + layer * d.speedStep;
    switch (d.aim) {
    case AimMode::Fan:
    case AimMode::FanAimed:
        // 奇数颗从 0 开始、偶数颗从半步开始，保证整体居中。
        offset = (d.count % 2 ? static_cast<float>((index + 1) / 2) : index / 2 + 0.5f) * d.angleStep;
        if (index % 2) offset = -offset;
        break;
    case AimMode::Circle:
    case AimMode::CircleAimed:
    case AimMode::OffsetCircle:
        offset = (index + (d.aim == AimMode::OffsetCircle ? 0.5f : 0.0f)) * (2 * pi / d.count);
        offset += layer * d.angleStep;
        break;
    case AimMode::Random:
        offset = UnitRandom(randomState) * d.angleStep;
        speed = d.speed + UnitRandom(randomState) * d.speedStep;
        break;
    }
    const bool aimed = d.aim == AimMode::FanAimed || d.aim == AimMode::CircleAimed;
    return { d.angle + (d.reverseOrder ? -offset : offset) + (aimed ? aimAngle : 0), speed };
}

// ── 弹型库 ─────────────────────────────────────────────────────────────────

namespace BulletPatterns {

ShotPattern Down(float speed, BulletStyle style) {
    return ShotPattern(1, [=](int, const EmitContext& c) {
        return shot(c.x, c.y, pi / 2.0f, speed, style);
    });
}

ShotPattern Mill(float speed, int count, BulletStyle style) {
    // 风车类：以任务累计角度为中心均分一整圈。角度递增由任务的 omega 负责，
    // 这样同一套弹型既能做静态放射，也能做持续旋转。
    return ShotPattern(count, [=](int i, const EmitContext& c) {
        return shot(c.x, c.y, ringAngle(c.heading, i, count), speed, style);
    });
}

ShotPattern Ring(float speed, int radius, int count, BulletStyle style) {
    // 每颗子弹各自绕一个偏离发射点的圆心运动：圆心到发射点的距离等于环绕半径，
    // 因此所有子弹都从同一点出发，却沿不同的小圆扫出花瓣状轨迹。
    // 这是旧实现就有的几何，换成程序后由 phase 与 initialOrbitRadius 显式表达。
    const float r = static_cast<float>(radius);
    const std::int64_t orbitFrames = FramesFromMs(6500);
    const float launch = (std::max)(2.0f, speed);
    return lockedPattern(count, [=](int i, const EmitContext& c) {
        const float theta = i * (2.0f * pi / count);
        SpawnDesc d = shot(c.x, c.y, 0.0f, 0.0f, style);
        d.initialOrbitRadius = r;
        d.originOffsetX = r * std::cos(theta);
        d.originOffsetY = r * std::sin(theta);
        // 初相取「从圆心指向发射点」的方向，正好让第一帧的环绕位置落回发射点。
        d.phase = std::atan2(-d.originOffsetY, -d.originOffsetX);
        d.program = { Xform::Orbit(speed / r, 0, orbitFrames),
                      Xform::Release(launch), Xform::Hold(1) };
        return d;
    });
}

ShotPattern Aimed(float speed, int spacing, int pairs, BulletStyle style) {
    // 左右对称成对射出，各自朝开火瞬间的自机位置。方向在这里算死，
    // 之后子弹不再追踪玩家（AimAt 只读出生快照）。
    return ShotPattern(pairs * 2, [=](int i, const EmitContext& c) {
        const int pair = i / 2;
        const int side = i % 2;
        const float offset = (side == 0 ? -1.0f : 1.0f) * (pair + 1) * spacing;
        const float x = c.x + offset;
        return shot(x, c.y, std::atan2(c.aimY - c.y, c.aimX - x), speed, style);
    });
}

ShotPattern Rain(float speed, float minX, float maxX, BulletStyle style) {
    // 每次发射重新随机横坐标，保持旧实现的随机序列语义（在开火帧才取随机数）。
    const int span = static_cast<int>(maxX - minX) + 1;
    return ShotPattern(1, [=](int, const EmitContext&) {
        const float x = minX + static_cast<float>(std::rand() % span);
        return shot(x, static_cast<float>(TopEdge), pi / 2.0f, speed, style);
    });
}

ShotPattern Star(float orbitRadius, float starRadius, float stretchSpeed, float normalAcc,
                 int releaseDelayMs, int totalSteps, int count, BulletStyle style) {
    // 五角星按 totalSteps 步采样：ctx.burst 就是当前步序，需要调度器用
    // burstInterval 连续触发。每一步在 count 个环绕方位上各放一颗，
    // 因此整颗星由 totalSteps × count 颗子弹拼出来。
    const std::int64_t delayFrames = FramesFromMs(releaseDelayMs);
    return lockedPattern(count, [=](int i, const EmitContext& c) {
        const int step = (totalSteps > 0) ? c.burst : 0;
        const float normalized = static_cast<float>(step) / static_cast<float>(totalSteps) * 5.0f;
        int edgeIdx = static_cast<int>(normalized);
        if (edgeIdx >= 5) edgeIdx = 4;
        const float t = normalized - static_cast<float>(edgeIdx);

        const int indices[] = { 4, 1, 3, 0, 2, 4 };
        const StarVertex pStart = getStarVertex(indices[edgeIdx], starRadius);
        const StarVertex pEnd = getStarVertex(indices[edgeIdx + 1], starRadius);

        // 当前采样点在星形边上的插值位置。
        const float lx = pStart.x + (pEnd.x - pStart.x) * t;
        const float ly = pStart.y + (pEnd.y - pStart.y) * t;

        // 沿边的单位切向；再取其法向作为加速方向，法向朝外还是朝内取决于中点位置。
        const float dx = pEnd.x - pStart.x;
        const float dy = pEnd.y - pStart.y;
        const float len = std::sqrt(dx * dx + dy * dy);
        const float ux = (len > 0.001f) ? dx / len : 0.0f;
        const float uy = (len > 0.001f) ? dy / len : 0.0f;
        const float vxTan = ux * -8.0f * stretchSpeed;
        const float vyTan = uy * -8.0f * stretchSpeed;
        float nx = -uy;
        float ny = ux;
        if (((pStart.x + pEnd.x) * 0.5f) * nx + ((pStart.y + pEnd.y) * 0.5f) * ny > 0.0f) {
            nx = -nx;
            ny = -ny;
        }
        // 加速度在边的中段最强、两个顶点处归零，画出星形的尖角。
        const float accScale = (1.0f / 3.0f - t) * 0.8f;
        const float ax = nx * normalAcc * accScale;
        const float ay = ny * normalAcc * accScale;

        const float orbitAngle = -pi / 2.0f + i * (2.0f * pi / count);
        const float cx = c.centerX + orbitRadius * std::cos(orbitAngle);
        const float cy = c.centerY + orbitRadius * std::sin(orbitAngle);

        SpawnDesc d = shot(cx + lx, cy + ly, 0.0f, 0.0f, style);
        d.program = { Xform::Hold(delayFrames),
                      Xform::SetVelocity(vxTan, vyTan),
                      Xform::AccelerateXY(ax, ay, Xform::Forever) };
        return d;
    });
}

ShotPattern Petal(float speed, int count, float turnRatePerFrame, int curveMs, int dir, BulletStyle style) {
    const std::int64_t curveFrames = FramesFromMs(curveMs);
    const float turn = (dir >= 0) ? turnRatePerFrame : -turnRatePerFrame;
    return ShotPattern(count, [=](int i, const EmitContext& c) {
        SpawnDesc d = shot(c.x, c.y, ringAngle(c.heading, i, count), speed, style);
        d.program = { Xform::TurnBy(turn, curveFrames) };
        return d;
    });
}

ShotPattern BrakeRing(float speed, int count, int waitMs, float brakeRate, BulletStyle style) {
    const std::int64_t waitFrames = FramesFromMs(waitMs);
    return ShotPattern(count, [=](int i, const EmitContext& c) {
        SpawnDesc d = shot(c.x, c.y, ringAngle(c.heading, i, count), speed, style);
        d.aimX = c.aimX; d.aimY = c.aimY;   // 只保存快照，之后不再追踪玩家
        d.program = { Xform::Brake(brakeRate, waitFrames),
                      Xform::SetSpeed(speed * 1.35f),
                      Xform::AimAt(),
                      Xform::Hold(1) };
        return d;
    });
}

ShotPattern SineWall(float speed, float frequency, int perSide, float amplitude, int dir,
                     float downwardDrift, BulletStyle style) {
    // 游戏区中线确定后，左右两列的基准线对称展开。
    // 通道宽度 safeGap 固定，保证永远有一条可学习的缝，不依赖随机数。
    const float gameCentre = LeftEdge + WIDTH * 0.5f;
    const float safeCentre = gameCentre + ((dir >= 0) ? 24.0f : -24.0f);
    const float safeGap = 42.0f;
    const float leftBase = safeCentre - safeGap * 0.5f - amplitude;
    const float rightBase = safeCentre + safeGap * 0.5f + amplitude;
    const float rowSpacing = (HEIGHT + 160.0f) / static_cast<float>(perSide);
    const float phaseDirection = (dir >= 0) ? 1.0f : -1.0f;
    const float verticalSpeed = speed + downwardDrift;

    return ShotPattern(perSide * 2, [=](int i, const EmitContext&) {
        const int row = i / 2;
        const bool rightSide = (i % 2) != 0;
        const float startY = TopEdge - row * rowSpacing;   // 整列排在画面上方之外，逐行进入
        const float phase = row * 0.72f * phaseDirection;
        const float base = rightSide ? rightBase : leftBase;
        const float sign = rightSide ? -1.0f : 1.0f;

        SpawnDesc d = shot(base + sign * std::sin(phase) * amplitude, startY, pi / 2.0f, verticalSpeed, style);
        // 右侧相位取镜像，两列才能始终围绕同一条中线摆动。
        d.phase = rightSide ? (pi + phase) : phase;
        d.program = { Xform::Sine(amplitude, frequency * phaseDirection) };
        return d;
    });
}

ShotPattern OrbitRelease(float speed, float angularSpeed, int count, int orbitMs, int dir,
                         float radiusGrowth, BulletStyle style) {
    const float initialRadius = 42.0f;
    const float direction = (dir >= 0) ? 1.0f : -1.0f;
    return ShotPattern(count, [=](int i, const EmitContext& c) {
        const float phase = i * (2.0f * pi / count);
        SpawnDesc d = shot(c.x + initialRadius * std::cos(phase),
                           c.y + initialRadius * std::sin(phase),
                           0.0f, 0.0f, style);
        d.initialOrbitRadius = initialRadius;
        // 圆心就是发射点本身，因此偏移量取反。
        d.originOffsetX = c.x - d.x;
        d.originOffsetY = c.y - d.y;
        d.phase = phase;
        // 每颗按序号错开 14ms 释放。逐颗换算再相加会累积误差，所以先加后转。
        // 末尾的 Hold(1) 复刻旧实现在释放帧原地不动的观感。
        d.program = { Xform::Orbit(angularSpeed * direction, radiusGrowth, FramesFromMs(orbitMs + i * 14)),
                      Xform::Release(speed),
                      Xform::Hold(1) };
        return d;
    });
}

ShotPattern Th10Pentagram(float starRadius, float releaseSpeed, float turnRate,
                          int holdMs, int totalSteps, int dir, BulletStyle style) {
    const std::int64_t holdFrames = FramesFromMs(holdMs);
    const float sign = (dir >= 0) ? 1.0f : -1.0f;
    const bool isBeam = (style == BulletStyle::TH10_LASER_CYAN || style == BulletStyle::TH10_BEAM_CYAN);
    const StarVertex pStart = getStarVertex(0, starRadius);
    const StarVertex pEnd = getStarVertex(2, starRadius);
    const float edx = pEnd.x - pStart.x;
    const float edy = pEnd.y - pStart.y;
    const float elen = (std::max)(0.001f, std::sqrt(edx * edx + edy * edy));
    const float ux = edx / elen;
    const float uy = edy / elen;
    float nx = -uy;
    float ny = ux;
    if (((pStart.x + pEnd.x) * 0.5f) * nx + ((pStart.y + pEnd.y) * 0.5f) * ny < 0.0f) {
        nx = -nx;
        ny = -ny;
    }
    const float baseOutAngle = isBeam
        ? std::atan2(uy, ux)
        : std::atan2(ny * 0.75f + sign * uy * 0.25f, nx * 0.75f + sign * ux * 0.25f);

    return lockedPattern(5, [=](int i, const EmitContext& c) {
        const int steps = (std::max)(1, totalSteps);
        const float t = (static_cast<float>(c.burst) + 0.5f) / static_cast<float>(steps);
        const float lx = pStart.x + edx * t;
        const float ly = pStart.y + edy * t;
        const float rot = c.heading * (pi / 180.0f) + i * (2.0f * pi / 5.0f);
        const float cosR = std::cos(rot);
        const float sinR = std::sin(rot);
        const float wx = c.x + lx * cosR - ly * sinR;
        const float wy = c.y + lx * sinR + ly * cosR;

        SpawnDesc d = shot(wx, wy, baseOutAngle + rot, (std::max)(0.2f, releaseSpeed), style);
        if (holdFrames > 0) {
            d.program = { Xform::Hold(static_cast<int>(holdFrames)),
                          Xform::TurnBy(turnRate * sign, FramesFromMs(900)) };
        } else if (turnRate != 0.0f) {
            d.program = { Xform::TurnBy(turnRate * sign, FramesFromMs(900)) };
        }
        return d;
    });
}

ShotPattern Th10LayeredRing(int ways, int layers, float minSpeed, float maxSpeed,
                            float angleOffsetRad, float layerAngleStepRad, BulletStyle style) {
    const int safeWays = (std::max)(1, ways);
    const int safeLayers = (std::max)(1, layers);
    return ShotPattern(safeWays * safeLayers, [=](int i, const EmitContext& c) {
        const int way = i % safeWays;
        const int layer = i / safeWays;
        const float t = (safeLayers > 1) ? static_cast<float>(layer) / static_cast<float>(safeLayers - 1) : 0.0f;
        const float speed = minSpeed + (maxSpeed - minSpeed) * t;
        const float angle = ringAngle(c.heading, way, safeWays) + angleOffsetRad + layer * layerAngleStepRad;
        return shot(c.x, c.y, angle, speed, style);
    });
}

ShotPattern Th10CurvedStream(int ways, float speed, float turnRatePerFrame,
                             int turnFrames, int dir, BulletStyle style) {
    const int safeWays = (std::max)(1, ways);
    const float turn = turnRatePerFrame * ((dir >= 0) ? 1.0f : -1.0f);
    return ShotPattern(safeWays, [=](int i, const EmitContext& c) {
        SpawnDesc d = shot(c.x, c.y, ringAngle(c.heading, i, safeWays), speed, style);
        if (turn != 0.0f && turnFrames > 0) {
            d.program = { Xform::TurnBy(turn, turnFrames) };
        }
        return d;
    });
}

ShotPattern Th10PartingSeaWave(float speed, float accel, int rows, float gapHalfWidth,
                               BulletStyle scaleStyle, BulletStyle starStyle) {
    const int safeRows = (std::max)(1, rows);
    return ShotPattern(safeRows * 2, [=](int i, const EmitContext& c) {
        const int row = i / 2;
        const bool rightSide = (i % 2) != 0;
        const float u = (safeRows > 1) ? static_cast<float>(row) / static_cast<float>(safeRows - 1) : 0.0f;
        const float laneCenterX = LeftEdge + WIDTH * 0.5f + std::sin(c.heading * (pi / 180.0f)) * 55.0f;
        const float dist = gapHalfWidth + u * (WIDTH * 0.36f);
        const float startX = (std::clamp)(laneCenterX + (rightSide ? dist : -dist),
                                          static_cast<float>(LeftEdge) + 12.0f,
                                          static_cast<float>(Right) - 12.0f);
        const float startY = TopEdge + 40.0f + u * 260.0f;
        const float spread = 0.24f * (1.0f - 0.5f * u);
        const float angle = pi * 0.5f + (rightSide ? spread : -spread);
        const BulletStyle st = (row % 3 == 0) ? starStyle : scaleStyle;

        SpawnDesc d = shot(startX, startY, angle, speed + u * 0.6f, st);
        if (accel != 0.0f) {
            d.program = { Xform::Accelerate(accel, FramesFromMs(1100)) };
        }
        return d;
    });
}

ShotPattern Th10KamikazeSpiral(int arms, float startSpeed, float accel,
                               float turnRatePerFrame, int accelFrames, int dir, BulletStyle style) {
    const int safeArms = (std::max)(1, arms);
    const float sign = (dir >= 0) ? 1.0f : -1.0f;
    const int frames = (std::max)(1, accelFrames);
    return ShotPattern(safeArms, [=](int i, const EmitContext& c) {
        const float a = ringAngle(c.heading, i, safeArms);
        const float ox = c.x + 24.0f * std::cos(a);
        const float oy = c.y + 24.0f * std::sin(a);
        SpawnDesc d = shot(ox, oy, a, startSpeed, style);
        d.program = {
            Xform::Hold(FramesFromMs(140)),
            Xform::Accelerate(accel, frames),
            Xform::TurnBy(turnRatePerFrame * sign, frames).Concurrent()
        };
        return d;
    });
}

} // namespace BulletPatterns

// ── BulletTrajectory ───────────────────────────────────────────────────────

void BulletTrajectory::SetPolar(float heading, float magnitude) {
    polarDirty = false;
    angle = heading;
    speed = magnitude;
    vx = speed * std::cos(angle);
    vy = speed * std::sin(angle);
}

void BulletTrajectory::ReadVelocity() {
    if (!polarDirty) return;
    speed = std::hypot(vx, vy);
    if (speed > 0) angle = std::atan2(vy, vx);
    polarDirty = false;
}

void BulletTrajectory::Start(const SpawnDesc& d, ShotVelocity shot) {
    program = d.program;
    remaining.fill(0);
    pc = active = 0;
    aimX = d.aimX;
    aimY = d.aimY;
    originX = d.x + d.originOffsetX;
    originY = d.y + d.originOffsetY;
    phase = d.phase;
    radius = d.initialOrbitRadius;
    pathAngle = shot.angle;
    tangentSign = 1;
    cancelImmune = d.cancelImmune;
    SetPolar(shot.angle, shot.speed);
}

// 位置轨迹（Orbit / Sine）启动时的初始化。这里不改变运动参数，只把「轨迹自身
// 的坐标系」和子弹当前所在位置对齐，否则第一帧会瞬移到轨迹起点。
//
// Orbit 有两条启动路径：
//   • 首条指令且显式给了 InitialOrbitRadius：直接采用调用方给的半径与初相。
//     弹型工厂用的是这条，因为圆心是按极坐标反推出来的，再用位置反算会累积误差。
//   • 其余情况：从当前点到圆心的向量反推半径与角度，适合中途切入环绕。
// 这种「双路径」是刻意的：pc == 1 只对应「程序第一条指令」，之后重启环绕一律走反推。
void BulletTrajectory::BeginPositionPath(const Xform& op, float x, float y) {
    if (op.kind == XformKind::Orbit) {
        if (pc == 1 && radius >= 0) {
            pathAngle = phase;
        } else {
            const float dx = x - originX, dy = y - originY;
            radius = std::hypot(dx, dy);
            if (radius > 0) pathAngle = std::atan2(dy, dx);
        }
        // 角速度为负表示反向环绕，Release 的切线方向也要跟着镜像。
        tangentSign = op.a >= 0 ? 1.0f : -1.0f;
    } else if (op.kind == XformKind::Sine) {
        // travelled 归零，并把「不含正弦偏移的基准线」反解出来。
        // 之后每帧都用基准线重算，而不是在上一帧位置上叠加，避免逐帧漂移。
        travelled = 0;
        sineX = x - std::sin(phase) * op.a;
        sineY = y;
    }
}

// 每帧推进一颗子弹。整个函数按三个阶段执行，顺序不能调换：
//
//   ① 取指：从 pc 开始连续执行指令，直到遇到「需要占用时间片」的那条为止。
//      瞬时指令（SetSpeed / Release / SpawnChild …）一次可能连跑好几条；
//      遇到持续指令就登记进 active 并停下，等它计时结束再继续。
//   ② 计时：对 active 中每条指令施加本帧效果（加速、转向、减速），并递减剩余帧数，
//      计数归零的指令从 active 中摘除。Hold 在这一阶段只置一个标志，不产生位移。
//   ③ 积分：按 path/edge 的结果算出本帧位移，再交给边界规则处理。
//
// 之所以把「取指」和「计时」分开，是因为同一条指令既要能在激活的当帧生效
// （否则持续 N 帧的指令实际只作用 N-1 帧），又不能被重复激活。
TrajectoryStep BulletTrajectory::Step(float& x, float& y, const BulletBounds& bounds) {
    TrajectoryStep result;
    // 程序已跑完：退化成匀速直线，走这条快速路径。
    if (pc == program.size() && active == 0) {
        x += vx; y += vy;
        return result;
    }
    int path = -1, edge = -1;
    // 先扫一遍 active，确定本帧生效的位置轨迹与边界规则（最多各一条）。
    for (unsigned i = 0; (active >> i) != 0; ++i) {
        if (!(active & (1u << i))) continue;
        if (IsPath(program[i].kind)) path = i;
        if (IsEdge(program[i].kind)) edge = i;
    }
    // ① 取指循环。三条阻塞条件分别对应：还有指令在生效（非并发不得插队）、
    //    已有位置轨迹（不得再来第二条）、已有边界规则（同理）。
    while (pc < program.size()) {
        const Xform& op = program[pc];
        // 遇到 End 直接把 pc 推到末尾，后续走匀速直线快速路径。
        if (op.kind == XformKind::End) { pc = static_cast<unsigned>(program.size()); break; }
        if ((active && !op.concurrent) || (path >= 0 && IsPath(op.kind)) || (edge >= 0 && IsEdge(op.kind))) break;
        const unsigned i = pc++;
        switch (op.kind) {
        case XformKind::SetSpeed:
            ReadVelocity(); SetPolar(angle, op.a); result.orientSprite = true; break;
        case XformKind::SetVelocity:
            SetVelocity(op.a, op.b); result.orientSprite = true; break;
        case XformKind::TurnTo:
            ReadVelocity(); SetPolar(op.a, speed); result.orientSprite = true; break;
        case XformKind::AimAt: {
            ReadVelocity();
            const float dx = aimX - x, dy = aimY - y;
            const float length = std::sqrt(dx * dx + dy * dy);
            if (length > 0.001f) {
                angle = std::atan2(dy, dx);
                vx = speed * dx / length; vy = speed * dy / length;
            } else {
                angle = pi / 2; vx = 0; vy = speed;
            }
            result.orientSprite = true;
            break;
        }
        // 沿轨迹切线甩出：环绕时切线 = 轨道角 ± 90°，方向由角速度符号决定。
        // 在这里直接摘掉 Orbit 的位，因为 Release 之后再按圆周积分就错了。
        // 注意：若此时没有生效的 Orbit，pathAngle 会退化成出生角度，等于把子弹
        // 强行左转 90°——当前弹型都在 Orbit 之后才用 Release，属于潜在陷阱。
        case XformKind::Release:
            if (path >= 0 && program[path].kind == XformKind::Orbit) {
                active &= ~(1u << path);
                path = -1;
            }
            SetPolar(pathAngle + tangentSign * pi / 2, op.a);
            result.released = result.orientSprite = true;
            break;
        case XformKind::Despawn: result.alive = false; return result;
        // 派生子弹。必须紧跟一条 ChildPattern，否则视为无效指令静默跳过
        // （SpawnChild 落在最后一格时就属于这种情况）。
        // 配对成功后 pc 直接推到末尾：剩下的指令由 ChildAt 复制给子弹，父弹不再执行。
        // 紧随其后的 Despawn 表示「父弹在分裂的同一帧消失」。
        case XformKind::SpawnChild:
            if (pc < program.size() && program[pc].kind == XformKind::ChildPattern) {
                result.split = static_cast<int>(i);
                ++pc;
                if (pc < program.size() && program[pc].kind == XformKind::Despawn) result.alive = false;
            }
            if (result.split >= 0) pc = static_cast<unsigned>(program.size());
            if (!result.alive) return result;
            break;
        case XformKind::ChildPattern: break;
        default:
            // 位置轨迹在激活时就先把自身坐标系对齐到当前位置，
            // 这样即使 n == 0（零帧环绕）紧接着就要 Release，切线方向也已经就绪。
            if (IsPath(op.kind)) {
                ReadVelocity();
                BeginPositionPath(op, x, y);
            }
            // n <= 0 且不是 Forever 表示这条指令没有持续时间，执行完立即让位。
            if (op.n <= 0 && op.n != Xform::Forever) break;
            remaining[i] = op.n;
            active |= 1u << i;
            if (IsPath(op.kind)) path = i;
            if (IsEdge(op.kind)) edge = i;
            break;
        }
    }

    // ② 计时阶段：让每条生效中的指令施加本帧效果，并递减它的剩余次数。
    //    Hold 只置标志，真正的「冻结」发生在阶段 ③。
    bool hold = false;
    for (unsigned i = 0; (active >> i) != 0; ++i) {
        if (!(active & (1u << i))) continue;
        const Xform& op = program[i];
        switch (op.kind) {
        case XformKind::Hold: hold = true; break;
        case XformKind::Brake:
            ReadVelocity();
            SetPolar(angle, (std::max)(0.0f, speed - op.a));
            if (remaining[i] == Xform::Forever && speed == 0) active &= ~(1u << i);
            break;
        case XformKind::Accelerate:
            ReadVelocity(); SetPolar(angle, speed + op.a); result.orientSprite = true; break;
        case XformKind::AccelerateXY:
            vx += op.a; vy += op.b; polarDirty = true; result.orientSprite = true; break;
        case XformKind::TurnBy:
            ReadVelocity(); SetPolar(angle + op.a, speed); result.orientSprite = true; break;
        default: break;
        }
        if (IsEdge(op.kind)) continue;
        if (remaining[i] > 0 && --remaining[i] == 0) active &= ~(1u << i);
    }
    // ③ 积分阶段。fromX/fromY 是本帧起点，边界规则用它求出扫掠路径。
    const float fromX = x, fromY = y;
    if (!hold) {
        if (path < 0) {
            // 没有位置轨迹：匀速直线。
            x += vx; y += vy;
        } else {
            const Xform& op = program[path];
            if (op.kind == XformKind::Orbit) {
                // 先推进角度与半径，再由极坐标直接算出绝对位置。
                // 这里刻意写成「绝对位置」而不是「累加位移」，避免长时间环绕产生漂移。
                pathAngle += op.a;
                radius += op.b;
                x = originX + radius * std::cos(pathAngle);
                y = originY + radius * std::sin(pathAngle);
                // vx/vy 记录成「本帧实际位移」，供朝向与切线方向使用。
                vx = x - fromX; vy = y - fromY;
            } else {
                // 正弦：沿基准线前进 travelled，横向偏移由正弦给出。
                // 纵向速度恒为 speed，横向速度由本帧位移反推，朝向才不会歪。
                travelled += speed;
                x = sineX + std::sin(travelled * op.b + phase) * op.a;
                y = sineY + travelled;
                vx = x - fromX; vy = speed;
            }
            // 轨迹本帧刚好到期：把极坐标缓存标脏，下一帧从真实位移重新反推速度，
            // 这样紧随其后的 Release 拿到的是切向速度而不是旧值。
            if (!(active & (1u << path))) polarDirty = true;
            result.orientSprite = true;
        }
    }
    if (edge >= 0) {
        const bool bounce = program[edge].kind == XformKind::Bounce;
        if (ApplyEdges(fromX, fromY, x, y, vx, vy, bounds, bounce, remaining[edge])) {
            if (bounce) { polarDirty = true; result.orientSprite = true; }
            if (remaining[edge] == 0) active &= ~(1u << edge);
        }
    }
    return result;
}

// 从 SpawnChild + ChildPattern 这一对指令拼出子弹出射描述。
// 子弹继承父弹剩余的程序（从 ChildPattern 之后开始），这样「分裂后继续飞行、
// 转向、再分裂」可以一层层叠下去，而不需要关卡数据把同一段逻辑复写一遍。
// 若紧随其后的是一条 Despawn，说明那是给父弹的销毁指令，不传给子弹。
SpawnDesc BulletTrajectory::ChildAt(int instruction, float x, float y) const {
    SpawnDesc child;
    if (static_cast<unsigned>(instruction) >= program.size() - 1 ||
        program[instruction].kind != XformKind::SpawnChild || program[instruction + 1].kind != XformKind::ChildPattern) {
        child.count = 0;
        return child;
    }
    const Xform& split = program[instruction];
    const Xform& shape = program[instruction + 1];
    child.x = x; child.y = y;
    child.aimX = aimX; child.aimY = aimY;
    child.style = static_cast<BulletStyle>(split.option);
    child.count = split.n; child.speed = split.a;
    child.aim = static_cast<AimMode>(shape.option);
    child.angle = shape.a; child.angleStep = shape.b;
    child.cancelImmune = cancelImmune;
    auto suffix = program.begin() + instruction + 2;
    if (suffix != program.end() && suffix->kind == XformKind::Despawn) ++suffix;
    std::copy(suffix, program.end(), child.program.begin());
    return child;
}
