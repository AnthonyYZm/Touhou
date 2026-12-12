#pragma execution_character_set("utf-8")
#include "Barrage.h"
#include "Game.h"

#include <cstring>

namespace {
    // 展开描述符和派生子弹共用同一个存活上限。
    constexpr size_t kMaxLiveBarrages = 1800;
    // 弹幕音效节流按真实时间，不随逻辑帧，避免掉帧时音效被压缩。
    constexpr DWORD kBarrageSoundInterval = 80;
    // 锁定弹的强制寿命：18000ms 向上取整到帧。
    constexpr int kForcedLockedLifetimeFrames = FramesFromMs(18000);

    void playBarrageSoundThrottled() {
        static DWORD lastSoundTime = 0;
        const DWORD now = GetTickCount();
        if (lastSoundTime == 0 || (DWORD)(now - lastSoundTime) >= kBarrageSoundInterval) {
            Game::Audio.play(L"barrage");
            lastSoundTime = now;
        }
    }

    // 特效按波次抽样，避免高密度弹幕把大量 CREATE_BARRAGE 特效压入队列。
    void spawnBarrageEffectSampled(int index, float x, float y) {
        if (index == 0 || index % 8 == 0) {
            Game::Effects.spawn(EffectId::CreateBarrage, x, y);
        }
    }
}

int const Barrage::darkGreenWidth = 24;
int const Barrage::darkGreenHeight = 24;
int const Barrage::riceWidth = 9;
int const Barrage::riceHeight = 16;
int Barrage::globalGroupID = 0;
IMAGE Barrage::imgBlue;
IMAGE Barrage::imgGreen;
IMAGE Barrage::imgRiceBlue;
IMAGE Barrage::imgRiceRed;
IMAGE Barrage::imgBlueBig;
IMAGE Barrage::mxtsSpell;
IMAGE Barrage::imgRed;
IMAGE Barrage::imgTh10Etama;
IMAGE Barrage::imgTh10Etama6;
IMAGE Barrage::imgTh10Etama2;
IMAGE Barrage::imgTh10Etama3;

namespace {
    constexpr int kRotBins = 32;
    constexpr int kStyleCount = static_cast<int>(BulletStyle::TH10_BEAM_CYAN) + 1;
    IMAGE gRotCache[kStyleCount][kRotBins];
    bool gRotReady[kStyleCount][kRotBins] = {};

    bool isRotatingStyle(BulletStyle s) {
        switch (s) {
        case BulletStyle::RICE_BULE:
        case BulletStyle::RICE_RED:
        case BulletStyle::TH10_SCALE_CYAN:
        case BulletStyle::TH10_SCALE_RED:
        case BulletStyle::TH10_RICE_YELLOW:
        case BulletStyle::TH10_STAR_BLUE:
        case BulletStyle::TH10_STAR_GREEN:
        case BulletStyle::TH10_STAR_SMALL_CYAN:
        case BulletStyle::TH10_LASER_CYAN:
        case BulletStyle::TH10_BEAM_CYAN:
            return true;
        default:
            return false;
        }
    }

    IMAGE* sheetForStyle(BulletStyle s,
                         IMAGE& imgGreen, IMAGE& imgBlue, IMAGE& imgRiceBlue,
                         IMAGE& imgRiceRed, IMAGE& imgRed,
                         IMAGE& imgEtama, IMAGE& imgEtama6,
                         IMAGE& imgEtama2, IMAGE& imgEtama3) {
        switch (s) {
        case BulletStyle::GREEN_: return &imgGreen;
        case BulletStyle::BLUE_:
        case BulletStyle::BLUE_BIG: return &imgBlue;
        case BulletStyle::RED_: return &imgRed;
        case BulletStyle::RICE_BULE: return &imgRiceBlue;
        case BulletStyle::RICE_RED: return &imgRiceRed;
        case BulletStyle::TH10_BALL_BLUE:
        case BulletStyle::TH10_BALL_RED:
        case BulletStyle::TH10_SCALE_CYAN:
        case BulletStyle::TH10_SCALE_RED:
        case BulletStyle::TH10_RICE_YELLOW:
        case BulletStyle::TH10_ORB_BLUE:
        case BulletStyle::TH10_STAR_SMALL_CYAN:
            return &imgEtama;
        case BulletStyle::TH10_STAR_BLUE:
        case BulletStyle::TH10_STAR_GREEN:
            return &imgEtama6;
        case BulletStyle::TH10_LASER_CYAN:
        case BulletStyle::TH10_BEAM_CYAN:
            (void)imgEtama2;
            return &imgEtama3;
        default: return nullptr;
        }
    }

    void drawSizeForStyle(BulletStyle s, const BulletRect& r, int& dstX, int& dstY) {
        switch (s) {
        case BulletStyle::RICE_BULE:
        case BulletStyle::RICE_RED:
            dstX = (int)(r.w * 1.2f); dstY = (int)(r.h * 1.2f);
            break;
        case BulletStyle::BLUE_BIG:
            dstX = (int)(r.w * 1.5f); dstY = (int)(r.h * 1.5f);
            break;
        case BulletStyle::TH10_BALL_BLUE:
        case BulletStyle::TH10_BALL_RED:
            dstX = 24; dstY = 24;
            break;
        case BulletStyle::TH10_SCALE_CYAN:
        case BulletStyle::TH10_SCALE_RED:
            dstX = 24; dstY = 21;
            break;
        case BulletStyle::TH10_RICE_YELLOW:
            dstX = 22; dstY = 19;
            break;
        case BulletStyle::TH10_ORB_BLUE:
        case BulletStyle::TH10_STAR_BLUE:
        case BulletStyle::TH10_STAR_GREEN:
            dstX = 46; dstY = 46;
            break;
        case BulletStyle::TH10_STAR_SMALL_CYAN:
            dstX = 22; dstY = 22;
            break;
        case BulletStyle::TH10_LASER_CYAN:
            dstX = 20; dstY = 128;
            break;
        case BulletStyle::TH10_BEAM_CYAN:
            dstX = 28; dstY = 160;
            break;
        default:
            dstX = r.w; dstY = r.h;
            break;
        }
    }
}

Barrage::Barrage(float _x, float _y, BulletStyle _style) : Role(_x, _y) {
    if (imgGreen.getwidth() == 0) loadimage(&imgGreen, L"resource/barrage/mid_bullet_darkGreen.png");
    if (imgBlue.getwidth() == 0) loadimage(&imgBlue, L"resource/barrage/blue_bullet.png");
    if (imgRiceBlue.getwidth() == 0) loadimage(&imgRiceBlue, L"resource/barrage/rice_bullet.png");
    if (imgRiceRed.getwidth() == 0) loadimage(&imgRiceRed, L"resource/barrage/rice_bullet.png");
    if (mxtsSpell.getwidth() == 0) loadimage(&mxtsSpell, L"resource/barrage/etama_big.png");
    if (imgRed.getwidth() == 0) loadimage(&imgRed, L"resource/barrage/red_bullet.png");
    if (imgTh10Etama.getwidth() == 0) loadimage(&imgTh10Etama, L"resource/th10/etama.png");
    if (imgTh10Etama6.getwidth() == 0) loadimage(&imgTh10Etama6, L"resource/th10/etama6.png");
    if (imgTh10Etama2.getwidth() == 0) loadimage(&imgTh10Etama2, L"resource/th10/etama2.png");
    if (imgTh10Etama3.getwidth() == 0) loadimage(&imgTh10Etama3, L"resource/th10/etama3.png");

    resetForReuse(_x, _y, _style);
}

Barrage::~Barrage() {
    // 析构是唯一真正释放内存的地方：存活对象和池中空闲对象都要 delete。
    for (auto* b : barrList) {
        delete b;
    }
    barrList.clear();
    for (auto* b : freeList) {
        delete b;
    }
    freeList.clear();
}

// 发射一次弹型。这是所有弹幕唯一的出口：关卡里的每个任务最终都归约成
// 一份 ShotPattern，由这里按序号展开成一颗颗真实子弹。
// 超过硬上限时提前停止，返回值让调用方知道这一炮打出了几颗。
int Barrage::SpawnPattern(const ShotPattern& pattern, const EmitContext& ctx, int lockedGroup) {
    if (pattern.Empty()) return 0;
    int emitted = 0;
    for (int i = 0; i < pattern.Count(); ++i) {
        if (barrList.size() >= kMaxLiveBarrages) break;
        const SpawnDesc d = pattern.At(i, ctx);
        Barrage* bullet = acquire(d.x, d.y, d.style);
        bullet->trajectory.Start(d, { d.angle, d.speed });
        bullet->alive = true;
        bullet->groupID = lockedGroup;
        bullet->lock = lockedGroup >= 0;
        // 有初速的子弹需要按朝向预生成旋转位图；速度为 0 的（环绕、正弦、星形）
        // 由轨迹在运动中自己触发重绘，这里跳过以省掉一次无意义的 GDI 调用。
        if (bullet->trajectory.vx != 0.0f || bullet->trajectory.vy != 0.0f) bullet->calRotation();
        barrList.push_back(bullet);
        spawnBarrageEffectSampled(i, d.x, d.y);
        ++emitted;
    }
    if (emitted > 0) {
        playBarrageSoundThrottled();
    }
    return emitted;
}

void Barrage::reset() {
    bornFrame = -1;
    trajectory = {};
}

void Barrage::resetForReuse(float _x, float _y, BulletStyle _style) {
    reset();
    x = _x; y = _y; style = _style;
    hp = 0;
    alive = fire = lock = false;
    outBound = isFriendly = pooled = false;
    groupID = -1;
    // 位图可以复用，旋转状态不能从上一颗弹继承。
    isRotated = false;
    rotationBin = -1;
}

Barrage* Barrage::acquire(float _x, float _y, BulletStyle s) {
    if (freeList.empty()) return new Barrage(_x, _y, s);
    Barrage* bullet = freeList.back();
    freeList.pop_back();
    bullet->resetForReuse(_x, _y, s);
    return bullet;
}

void Barrage::release(Barrage* bullet) {
    if (bullet == nullptr || bullet->pooled) return;
    bullet->alive = false;
    bullet->pooled = true;
    freeList.push_back(bullet);
}

void Barrage::warmPool(size_t count) {
    if (freeList.size() >= count) return;
    barrList.reserve(count);
    freeList.reserve(count);
    while (freeList.size() < count) {
        Barrage* bullet = new Barrage();
        bullet->pooled = true; // 入池即视为"在 freeList 中"
        freeList.push_back(bullet);
    }
}

BulletRect Barrage::getRect(BulletStyle s) {
    switch (s) {
    case BulletStyle::GREEN_: return { 0, 0, darkGreenWidth, darkGreenHeight };
    case BulletStyle::BLUE_: return { 0, 0, darkGreenWidth, darkGreenHeight };
    case BulletStyle::RICE_BULE: return { 100, 0, riceWidth, riceHeight };
    case BulletStyle::RICE_RED: return { 36, 0, riceWidth, riceHeight };
    case BulletStyle::RED_: return { 0, 0, darkGreenWidth, darkGreenHeight };
    case BulletStyle::BLUE_BIG: return { 0, 0, (int)(darkGreenWidth * 1.5f), (int)(darkGreenWidth * 1.5f) };
    case BulletStyle::TH10_BALL_BLUE: return { 96, 48, 16, 16 };
    case BulletStyle::TH10_BALL_RED: return { 32, 48, 16, 16 };
    case BulletStyle::TH10_SCALE_CYAN: return { 96, 97, 16, 14 };
    case BulletStyle::TH10_SCALE_RED: return { 32, 97, 16, 14 };
    case BulletStyle::TH10_RICE_YELLOW: return { 192, 65, 16, 14 };
    case BulletStyle::TH10_ORB_BLUE: return { 97, 209, 30, 30 };
    case BulletStyle::TH10_STAR_BLUE: return { 97, 1, 30, 30 };
    case BulletStyle::TH10_STAR_GREEN: return { 161, 1, 30, 30 };
    case BulletStyle::TH10_STAR_SMALL_CYAN: return { 113, 129, 14, 14 };
    case BulletStyle::TH10_LASER_CYAN: return { 48, 0, 14, 128 };
    case BulletStyle::TH10_BEAM_CYAN: return { 0, 0, 14, 128 };
    default: return { 0, 0, darkGreenWidth, darkGreenHeight };
    }
}

int Barrage::getWidth() const {
    int dw = 0, dh = 0;
    drawSizeForStyle(style, getRect(style), dw, dh);
    return dw;
}
int Barrage::getHeight() const {
    int dw = 0, dh = 0;
    drawSizeForStyle(style, getRect(style), dw, dh);
    return dh;
}

void Barrage::calRotation() {
    if (!isRotatingStyle(style)) {
        isRotated = false;
        return;
    }

    const int sIdx = static_cast<int>(style);
    if (sIdx < 0 || sIdx >= kStyleCount) {
        isRotated = false;
        return;
    }

    IMAGE* imgPtr = sheetForStyle(style, imgGreen, imgBlue, imgRiceBlue, imgRiceRed, imgRed,
                                  imgTh10Etama, imgTh10Etama6, imgTh10Etama2, imgTh10Etama3);
    if (imgPtr == nullptr || imgPtr->getwidth() == 0) return;

    // 旋转位图只在朝向改变到另一个 11.25° 的格子时才重画，并按 (BulletStyle, bin) 全局共享。
    const float angle = atan2(trajectory.vy, trajectory.vx);
    const int bin = static_cast<int>(std::floor(angle * (16.0f / PI) + 0.5f) + 32) % 32;
    if (isRotated && rotationBin == bin) return;
    rotationBin = bin;

    if (!gRotReady[sIdx][bin]) {
        const BulletRect r = getRect(style);
        const float theta = PI / 2.0f - static_cast<float>(bin) * (PI / 16.0f);
        const int side = (std::max)(r.w, r.h);
        IMAGE squareImg(side, side);
        SetWorkingImage(&squareImg);
        std::memset(GetImageBuffer(&squareImg), 0, side * side * sizeof(DWORD));
        const int offsetX = (side - r.w) / 2;
        const int offsetY = (side - r.h) / 2;
        SetWorkingImage(imgPtr);
        IMAGE tempImg;
        getimage(&tempImg, r.x, r.y, r.w, r.h);
        SetWorkingImage(&squareImg);
        putimage(offsetX, offsetY, &tempImg, SRCPAINT);
        SetWorkingImage(NULL);
        rotateimage(&gRotCache[sIdx][bin], &squareImg, theta);

        DWORD* pMem = GetImageBuffer(&gRotCache[sIdx][bin]);
        const int pixelCount = gRotCache[sIdx][bin].getwidth() * gRotCache[sIdx][bin].getheight();
        for (int i = 0; i < pixelCount; ++i) {
            if ((pMem[i] & 0x00FFFFFF) != 0) pMem[i] |= 0xFF000000;
        }
        gRotReady[sIdx][bin] = true;
    }
    isRotated = true;
}

void Barrage::draw() {
    if (isFriendly) {
        const int drawW = 200;
        const int drawH = 200;
        putimagePNG((int)(x - drawW / 2), (int)(y - drawH / 2), 256, 256, &mxtsSpell, 0, 0, drawW, drawH);
        return;
    }

    // update() 会保留边界外一圈生命周期缓冲；激光片段较长，放宽裁剪边距以免提前消失。
    const float renderMargin = (style == BulletStyle::TH10_LASER_CYAN || style == BulletStyle::TH10_BEAM_CYAN) ? 140.0f : 44.0f;
    if (x < LeftEdge - renderMargin || x > Right + renderMargin ||
        y < TopEdge - renderMargin || y > Bottom + renderMargin) {
        return;
    }

    BulletRect r = getRect(style);
    int dstX = r.w;
    int dstY = r.h;
    drawSizeForStyle(style, r, dstX, dstY);

    if (isRotated) {
        const int sIdx = static_cast<int>(style);
        if (sIdx >= 0 && sIdx < kStyleCount && rotationBin >= 0 && rotationBin < kRotBins && gRotReady[sIdx][rotationBin]) {
            IMAGE& rotImg = gRotCache[sIdx][rotationBin];
            const int rw = rotImg.getwidth();
            const int rh = rotImg.getheight();
            const int sideSrc = (std::max)(r.w, r.h);
            const int sideDst = (std::max)(dstX, dstY);
            const float scale = (sideSrc > 0) ? (static_cast<float>(sideDst) / static_cast<float>(sideSrc)) : 1.0f;
            const int drawW = (std::max)(1, static_cast<int>(std::round(rw * scale)));
            const int drawH = (std::max)(1, static_cast<int>(std::round(rh * scale)));
            putimagePNG((int)(x - drawW / 2), (int)(y - drawH / 2), rw, rh, &rotImg, 0, 0, drawW, drawH);
            return;
        }
    }

    IMAGE* imgPtr = sheetForStyle(style, imgGreen, imgBlue, imgRiceBlue, imgRiceRed, imgRed,
                                  imgTh10Etama, imgTh10Etama6, imgTh10Etama2, imgTh10Etama3);
    if (style == BulletStyle::BLUE_BIG) {
        r.w = darkGreenWidth; r.h = darkGreenHeight;
    }
    if (imgPtr != nullptr && imgPtr->getwidth() > 0) {
        putimagePNG((int)(x - dstX / 2), (int)(y - dstY / 2), r.w, r.h, imgPtr, r.x, r.y, dstX, dstY);
    }
}

void Barrage::move() {
    move(0);
}

void Barrage::move(std::int64_t frame) {
    if (alive) advance(frame);
}

// 推进一帧轨迹。bornFrame 只服务于「组锁定强制寿命」，与轨迹推进无关——
// 轨迹按 Step 的调用次数推进，不读绝对帧号，所以掉帧也不会跳步。
TrajectoryStep Barrage::advance(std::int64_t frame) {
    if (bornFrame < 0) bornFrame = frame;
    const BulletBounds bounds = { LeftEdge, TopEdge, Right, Bottom };
    const TrajectoryStep result = trajectory.Step(x, y, bounds);
    alive = result.alive;
    if (result.released) lock = false;
    if (alive && result.orientSprite) calRotation();
    return result;
}

void Barrage::collision(std::int64_t frame) {
    const float margin = 80.0f;
    if (x < LeftEdge - margin || x > Right + margin || y < TopEdge - margin || y > Bottom + margin) {
        outBound = true;
        if (!lock) alive = false;
    }
    if (lock && (groupID < 0 || frame - bornFrame >= kForcedLockedLifetimeFrames)) {
        lock = false;
        if (outBound) alive = false;
    }
}

// 每帧的弹幕总调度。顺序有明确依赖，不能随意调换：
//
//   ① 只推进「本帧开始时已存在」的子弹：originalCount 是快照，本帧新生的子弹出
//      不会在出生当帧就位移，画面上一律从下一逻辑帧开始动。
//   ② 先 advance 再 collision：轨迹先算出新位置，才谈得上判越界。
//   ③ 分裂请求只收集不立即生成：SpawnDesc 先攒进 children，等回收完再统一发射，
//      否则会在遍历途中扩容 barrList。
//   ④ 组锁定解锁要在回收之前：判据是「同组是否还有人在场内」，必须基于本帧位置。
//   ⑤ recycleDead 先归还父弹再展开子弹：父弹腾出的存活名额可以立刻被子弹复用，
//      也保证 kMaxLiveBarrages 这个硬上限统计的是真实在场数量。
//   ⑥ 最后统一绘制：只有这一处调用 draw()，子弹因此在出生当帧就是可见的。
void Barrage::update(std::int64_t frame) {
    std::set<int> groupsInside;
    std::vector<SpawnDesc> children;
    const size_t originalCount = barrList.size();
    for (size_t i = 0; i < originalCount; ++i) {
        Barrage* b = barrList[i];
        if (!b || !b->alive) continue;
        const float fromX = b->x, fromY = b->y;
        const auto result = b->advance(frame);
        if (result.split >= 0) children.push_back(b->trajectory.ChildAt(result.split, fromX, fromY));
        if (!b->alive) continue;
        b->collision(frame);
        if (b->lock && b->groupID >= 0 && !b->outBound) groupsInside.insert(b->groupID);
    }
    for (auto* b : barrList) {
        if (!b || !b->lock || b->groupID < 0) continue;
        if (groupsInside.find(b->groupID) == groupsInside.end()) {
            b->lock = false;
            if (b->outBound) b->alive = false;
        }
    }

    // 先归还父弹再展开子描述符。子弹本帧可见，从下一逻辑帧才开始运动。
    recycleDead();
    for (const SpawnDesc& child : children) {
        if (barrList.size() >= kMaxLiveBarrages) break;
        // 子弹出射用的是一份「整体描述」，交给 ShotPattern 的 SpawnDesc 构造路径
        // 按 aim / angleStep 摆放，因此这里不需要额外的发射上下文。
        const ShotPattern pattern(child);
        SpawnPattern(pattern, EmitContext{}, -1);
    }
    for (auto* b : barrList) if (!b->outBound) b->draw();
}

// 原地压缩存活表，把死掉的子弹归还对象池。
// 用「慢指针 live」写法：因为 live <= 当前下标，写入的位置永远是被访问过的槽，
// 所以可以在同一个 vector 上边读边写，不需要额外缓冲区，也不产生分配。
void Barrage::recycleDead() {
    size_t live = 0;
    for (auto*& slot : barrList) {
        Barrage* b = slot;
        if (b && b->alive) {
            barrList[live++] = b;
        } else {
            slot = nullptr;
            release(b);
        }
    }
    barrList.resize(live);
}

// Boss 换阶段时的消弹：只标记死亡再统一回收，不直接 delete，
// 这样带 cancelImmune 的子弹（例如转阶段后仍需延续的演出弹）可以留下来。
void Barrage::cancelBarrage() {
    for (auto* b : barrList) if (b && !b->isCancelImmune()) b->alive = false;
    recycleDead();
}

void Barrage::clearBarrage() {
    while (!barrList.empty()) {
        Barrage* b = barrList.back();
        barrList.pop_back();
        release(b);
    }
}
