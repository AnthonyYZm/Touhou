#pragma execution_character_set("utf-8")
#include "Barrage.h"
#include "Game.h"

#include <cstring>
#include <emmintrin.h>
#include <iterator>
#include <map>
#include <tuple>

namespace {
    using StageConfig::kMaxLiveBarrages;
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

int Barrage::globalGroupID = 0;

namespace {
    using StageConfig::BulletSheet;
    constexpr int kRotBins = 32;
    constexpr int kStyleCount = static_cast<int>(BulletStyle::COUNT);
    IMAGE gRotCache[kStyleCount][kRotBins];
    bool gRotReady[kStyleCount][kRotBins] = {};

    static_assert(std::size(StageConfig::kBulletSheetPaths) == static_cast<size_t>(BulletSheet::Count));
    IMAGE bulletSheets[std::size(StageConfig::kBulletSheetPaths)];

    IMAGE& sheet(BulletSheet id) {
        return bulletSheets[static_cast<size_t>(id)];
    }

    // 图集保留预乘透明度。旋转和缩放只在首次遇到该帧、尺寸和朝向时采样。
    constexpr int kDirectionCount = 128;
    struct Sprite {
        int width, height;
        std::vector<DWORD> pixels;
    };

    // 同时缩放两个相隔 16 位的通道，保留预乘的 BGRA 格式。
    DWORD scaleChannels(DWORD pixel, unsigned factor) {
        constexpr DWORD mask = 0x00ff00ff;
        const DWORD rb = ((pixel & mask) * factor >> 8) & mask;
        const DWORD ga = (((pixel >> 8) & mask) * factor) & (mask << 8);
        return rb | ga;
    }

    Sprite makeSprite(const StageConfig::BulletAppearance& frame, int direction) {
        const auto r = frame.rect;
        const float angle = direction * (2.0f * PI / kDirectionCount);
        const float c = std::cos(angle), s = std::sin(angle);
        const int w = frame.drawWidth, h = frame.drawHeight;
        Sprite sprite{};
        sprite.width = static_cast<int>(std::ceil(std::abs(c) * w + std::abs(s) * h));
        sprite.height = static_cast<int>(std::ceil(std::abs(s) * w + std::abs(c) * h));
        sprite.pixels.resize(sprite.width * sprite.height);
        IMAGE& atlas = sheet(frame.sheet);
        const auto* src = GetImageBuffer(&atlas);
        const int stride = atlas.getwidth();
        for (int y = 0; y < sprite.height; ++y) {
            const float dy = y + 0.5f - sprite.height * 0.5f;
            for (int x = 0; x < sprite.width; ++x) {
                const float dx = x + 0.5f - sprite.width * 0.5f;
                const float u = ((c * dx + s * dy) / w + 0.5f) * r.w;
                const float v = ((c * dy - s * dx) / h + 0.5f) * r.h;
                if (u < 0 || v < 0 || u >= r.w || v >= r.h) continue;
                DWORD pixel = src[(r.y + static_cast<int>(v)) * stride + r.x + static_cast<int>(u)];
                if (!(pixel >> 24)) continue;
                if (frame.additive) pixel = scaleChannels(pixel & 0xffffff, frame.alpha + 1);
                sprite.pixels[y * sprite.width + x] = pixel;
            }
        }
        return sprite;
    }

    // ANM 66=1，各颜色通道饱和相加。预乘后的透明像素为零，可以整行处理。
    void addLight(DWORD& dst, DWORD pixel) {
        dst = _mm_cvtsi128_si32(_mm_adds_epu8(_mm_cvtsi32_si128(dst), _mm_cvtsi32_si128(pixel)));
    }

    void addLightRow(DWORD* dst, const DWORD* src, int count) {
        int x = 0;
        for (; x + 4 <= count; x += 4) {
            const auto light = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + x));
            auto* target = reinterpret_cast<__m128i*>(dst + x);
            _mm_storeu_si128(target, _mm_adds_epu8(_mm_loadu_si128(target), light));
        }
        for (; x < count; ++x) addLight(dst[x], src[x]);
    }

    // 同一纹理像素沿激光长度覆盖一段屏幕像素，混色公式与斜向激光一致。
    void blendSpan(DWORD* dst, int count, DWORD pixel) {
        if (!(pixel >> 24)) return;
        const unsigned factor = 255 - (pixel >> 24);
        const auto color = _mm_set1_epi32(pixel);
        const auto weight = _mm_set1_epi16(static_cast<short>(factor));
        const auto zero = _mm_setzero_si128();
        int x = 0;
        for (; x + 4 <= count; x += 4) {
            auto* target = reinterpret_cast<__m128i*>(dst + x);
            const auto bg = _mm_loadu_si128(target);
            const auto lo = _mm_mullo_epi16(_mm_unpacklo_epi8(bg, zero), weight);
            const auto hi = _mm_mullo_epi16(_mm_unpackhi_epi8(bg, zero), weight);
            const auto scaled = _mm_packus_epi16(_mm_srli_epi16(lo, 8), _mm_srli_epi16(hi, 8));
            _mm_storeu_si128(target, _mm_add_epi32(color, scaled));
        }
        for (; x < count; ++x) dst[x] = pixel + scaleChannels(dst[x], factor);
    }

    void drawSprite(const StageConfig::BulletAppearance& frame, int direction, float x, float y) {
        if (!frame.alpha || !frame.drawWidth || !frame.drawHeight) return;
        const auto r = frame.rect;
        IMAGE& atlas = sheet(frame.sheet);
        if (r.x + r.w > atlas.getwidth() || r.y + r.h > atlas.getheight()) return;
        // 出生时放大的光晕只缓存 16 个朝向，常态按 128 个方向绘制。
        if (!frame.rotates) direction = 0;
        else if (frame.alpha < 255) direction = ((direction + 4) / 8 * 8) % kDirectionCount;
        auto key = std::make_tuple(frame.sheet, r.x, r.y, r.w, r.h, frame.drawWidth, frame.drawHeight,
                                   direction, frame.alpha, frame.additive);
        static std::map<decltype(key), Sprite> cache;
        auto it = cache.find(key);
        if (it == cache.end()) it = cache.emplace(key, makeSprite(frame, direction)).first;
        const auto& sprite = it->second;
        const int left = static_cast<int>(x) - sprite.width / 2;
        const int top = static_cast<int>(y) - sprite.height / 2;
        const int x0 = (std::max)(left, LeftEdge), x1 = (std::min)(left + sprite.width, Right);
        const int y0 = (std::max)(top, TopEdge), y1 = (std::min)(top + sprite.height, Bottom);
        if (x0 >= x1 || y0 >= y1) return;
        auto* buffer = GetImageBuffer();
        const int stride = getwidth();
        const auto* pixels = sprite.pixels.data();
        for (int row = y0; row < y1; ++row) {
            auto* dst = buffer + row * stride + x0;
            const auto* src = pixels + (row - top) * sprite.width + (x0 - left);
            if (frame.additive) {
                addLightRow(dst, src, x1 - x0);
                continue;
            }
            for (int col = x0; col < x1; ++col, ++src, ++dst) {
                if (!*src) continue;
                const DWORD pixel = frame.alpha == 255 ? *src : scaleChannels(*src, frame.alpha + 1);
                *dst = pixel + scaleChannels(*dst, 255 - (pixel >> 24));
            }
        }
    }

    struct Vertex {
        float x, y, u, v;
    };

    Vertex edgeAtY(Vertex a, Vertex b, float y) {
        const float t = (y - a.y) / (b.y - a.y);
        return {a.x + t * (b.x - a.x), y, a.u + t * (b.u - a.u), a.v + t * (b.v - a.v)};
    }

    // 只为两小块原图做一次双线性放大。U 限制在裁切区内，V 沿圆周循环。
    Sprite makeGlowSprite(IMAGE& atlas, BulletRect rect) {
        const int pitch = atlas.getwidth();
        if (rect.x + rect.w > pitch || rect.y + rect.h > atlas.getheight()) return {};
        const auto* pixels = GetImageBuffer(&atlas) + rect.y * pitch + rect.x;
        constexpr int scale = 8;
        Sprite result{rect.w * scale, rect.h * scale, {}};
        result.pixels.resize(result.width * result.height);
        for (int y = 0; y < result.height; ++y) {
            const float v = (y + 0.5f) / scale + rect.h - 0.5f;
            const int row = static_cast<int>(v);
            const unsigned fy = static_cast<unsigned>((v - row) * 256);
            for (int x = 0; x < result.width; ++x) {
                const float u = std::clamp((x + 0.5f) / scale - 0.5f, 0.0f, float(rect.w - 1));
                const int col = static_cast<int>(u);
                const unsigned fx = static_cast<unsigned>((u - col) * 256);
                const auto sampleRow = [&](int line) {
                    const DWORD* src = pixels + (line % rect.h) * pitch;
                    return scaleChannels(src[col], 256 - fx) + scaleChannels(src[(std::min)(col + 1, rect.w - 1)], fx);
                };
                result.pixels[y * result.width + x] =
                    scaleChannels(sampleRow(row), 256 - fy) + scaleChannels(sampleRow(row + 1), fy);
            }
        }
        return result;
    }

    struct StrikeTextures {
        Sprite ring = makeGlowSprite(sheet(BulletSheet::Etama3), StageConfig::SpiritStrike::kRingStrip);
        Sprite star = makeGlowSprite(sheet(BulletSheet::Etama2), StageConfig::SpiritStrike::kStarSprite);
    };

    const StrikeTextures& strikeTextures() {
        static const StrikeTextures textures;
        return textures;
    }

    // 光环和星粒每帧都在变形，直接把纹理三角形写到后缓冲，不缓存旋转结果。
    struct GlowRenderer {
        const Sprite& texture;
        DWORD* buffer = GetImageBuffer();
        int stride = getwidth();
        DWORD tint = 0xffffff;
        unsigned opacity = 256;

        void triangle(Vertex a, Vertex b, Vertex c) const {
            if (a.y > b.y) std::swap(a, b);
            if (b.y > c.y) std::swap(b, c);
            if (a.y > b.y) std::swap(a, b);
            // 用半开区间分配共边上的像素，避免叠加两次产生亮缝。
            const auto firstPixel = [](float edge) { return static_cast<int>(std::ceil(edge - 0.5f)); };
            const int top = (std::max)(TopEdge, firstPixel(a.y));
            const int bottom = (std::min)(Bottom, firstPixel(c.y));
            const auto* pixels = texture.pixels.data();
            for (int y = top; y < bottom; ++y) {
                const float py = y + 0.5f;
                Vertex left = edgeAtY(a, c, py);
                Vertex right = py < b.y ? edgeAtY(a, b, py) : edgeAtY(b, c, py);
                if (left.x > right.x) std::swap(left, right);
                const int start = (std::max)(LeftEdge, firstPixel(left.x));
                const int end = (std::min)(Right, firstPixel(right.x));
                if (start >= end) continue;
                const float du = (right.u - left.u) * texture.width / (right.x - left.x);
                const float dv = (right.v - left.v) * texture.height / (right.x - left.x);
                float u = left.u * texture.width + (start + 0.5f - left.x) * du;
                float v = left.v * texture.height + (start + 0.5f - left.x) * dv;
                auto* dst = buffer + y * stride;
                for (int x = start; x < end; ++x, u += du, v += dv) {
                    int col = static_cast<int>(u);
                    if (col < 0) col = 0;
                    if (col >= texture.width) col = texture.width - 1;
                    const int row = v < 0 ? 0 : static_cast<int>(v) % texture.height;
                    const DWORD light = pixels[row * texture.width + col] & tint;
                    if (light) addLight(dst[x], scaleChannels(light, opacity));
                }
            }
        }
    };
}

void Barrage::drawSpiritStrike(StageConfig::Point center, int frame) const {
    using namespace StageConfig::SpiritStrike;
    using StageConfig::Pixels;
    GdiFlush();
    const auto& [ringTexture, starTexture] = strikeTextures();
    if (ringTexture.pixels.empty() || starTexture.pixels.empty()) return;
    GlowRenderer strip{ringTexture}, star{starTexture};

    for (const auto& ring : Rings(frame)) {
        if (ring.opacity <= 0) continue;
        strip.tint = ring.purple ? 0xff00ff : 0xffffff;
        strip.opacity = static_cast<unsigned>(ring.opacity * 256);
        const float outer = Pixels(ring.radius + ring.width * 0.5f);
        const float inner = Pixels(ring.radius - ring.width * 0.5f);
        Vertex prevOuter{}, prevInner{};
        for (int i = 0; i <= kRingSegments; ++i) {
            const float t = float(i) / kRingSegments;
            const float angle = ring.angle + 2 * PI * t;
            const float c = std::cos(angle), s = std::sin(angle);
            const Vertex edge{center.x + c * outer, center.y + s * outer, 0, t * kTextureRepeats};
            const Vertex inside{center.x + c * inner, center.y + s * inner, 1, t * kTextureRepeats};
            if (i > 0) {
                strip.triangle(prevOuter, prevInner, edge);
                strip.triangle(prevInner, edge, inside);
            }
            prevOuter = edge;
            prevInner = inside;
        }
    }

    for (const auto& particle : Stars()) {
        const int age = frame - particle.birth;
        if (age < 0) break;
        if (age >= particle.lifetime) continue;
        const float remaining = 1.0f - float(age) / particle.lifetime;
        const float scale = remaining * remaining;
        const float travel = kStarTravel * (1 - scale);
        const auto pos = center.offset(particle.direction, Pixels(kRadius + (particle.outward ? travel : -travel)));
        const float half = Pixels(kStarSprite.w * particle.scale * scale) * 0.5f;
        const float angle = particle.rotation + particle.spin * age;
        const float c = half * std::cos(angle), s = half * std::sin(angle);
        const Vertex topLeft{pos.x - c + s, pos.y - s - c, 0, 0};
        const Vertex topRight{pos.x + c + s, pos.y + s - c, 1, 0};
        const Vertex bottomLeft{pos.x - c - s, pos.y - s + c, 0, 1};
        const Vertex bottomRight{pos.x + c - s, pos.y + s + c, 1, 1};
        star.tint = particle.outward ? 0xff0000 : 0x0000ff;
        star.triangle(topLeft, topRight, bottomLeft);
        star.triangle(topRight, bottomLeft, bottomRight);
    }
}

Laser::Laser(Point source, int type, int color, float angle, float length, float maxLength, float width)
    : origin(source), direction{std::cos(angle), std::sin(angle)}, script(StageConfig::BulletScript(type, color)), color(color),
      length(length), maxLength(maxLength), width(width), maxWidth(width) {}

Laser Laser::moving(Point source, int type, int color, float angle, float speed,
                    float length, float maxLength, float range, float width, bool reflectSides) {
    Laser beam(source, type, color, angle, length, maxLength, width);
    beam.speed = speed;
    beam.range = range;
    beam.reflectSides = reflectSides;
    beam.traveled = length > 0 ? 0.01f : 0.0f;
    return beam;
}

Laser Laser::fixed(Point source, int type, int color, float angle, float length,
                   float maxLength, Timing timing, float width, int flags) {
    Laser beam(source, type, color, angle, length, maxLength, width);
    beam.stationary = true;
    beam.follow = (flags & 1) != 0;
    beam.timing = timing;
    beam.width = 2;
    return beam;
}

bool Laser::update(const Role* boss, std::vector<Laser>& reflected) {
    const int frame = age++;
    if (stationary) {
        if (follow && boss) origin = StageConfig::FromScreen(boss->x, boss->y);
        if (length < maxLength) length = (std::min)(maxLength, length + 8);
        const int expand = frame - timing.warning;
        const int hold = expand - timing.expand;
        const int fade = hold - timing.hold;
        if (fade >= timing.fade) return false;
        active = expand >= 0 && fade < 0 && length > 16;
        if (expand <= 0) width = 2;
        else if (hold < 0) width = maxWidth * expand / timing.expand;
        else if (fade < 0) width = maxWidth;
        else width = maxWidth * (1.0f - static_cast<float>(fade) / timing.fade);
        return true;
    }

    // 433 + 409(0x08000000, 1)：先检查本帧移动前的前端，原束继续出界。
    if (reflectSides) {
        const float x = origin.x + direction.x * length;
        if (x < -StageConfig::kHalfFieldWidth || x >= StageConfig::kHalfFieldWidth) {
            reflectSides = false;
            Laser child = *this;
            child.origin = {x, origin.y + direction.y * length};
            child.direction.x = -direction.x;
            child.age = 0;
            child.length = child.traveled = 0;
            child.active = false;
            reflected.push_back(child);
        }
    }
    // 0x41d3d0 先伸长，达到上限后才推进尾端。射程从起始点量到前端。
    if (length < maxLength) {
        length = (std::min)(maxLength, length + speed);
    } else {
        traveled += speed;
        origin.x += direction.x * speed;
        origin.y += direction.y * speed;
        if (range > 0 && traveled + length > range) {
            maxLength = length = range - traveled;
            if (length <= 0) return false;
        }
    }
    active = length > 16 && width > 3;
    const auto outside = [this](Point p) {
        return p.x < -StageConfig::kHalfFieldWidth - width || p.x >= StageConfig::kHalfFieldWidth + width
            || p.y < -width || p.y >= StageConfig::kFieldHeight + width;
    };
    const Point tip{origin.x + direction.x * length, origin.y + direction.y * length};
    return frame < 30 || !outside(origin) || !outside(tip);
}

bool Laser::hits(Point player, float halfSize) const {
    if (!active) return false;
    const float dx = player.x - origin.x, dy = player.y - origin.y;
    const float along = dx * direction.x + dy * direction.y;
    const float across = dy * direction.x - dx * direction.y;
    const float hitWidth = width < 32 ? width * 0.5f : width - (width + 16) / (stationary ? 3 : 2);
    return along >= 0.1f * length - halfSize && along <= 0.9f * length + halfSize
        && std::abs(across) <= hitWidth * 0.5f + halfSize;
}

bool Laser::intersects(Point center, float radius) const {
    const float dx = center.x - origin.x, dy = center.y - origin.y;
    const float along = std::clamp(dx * direction.x + dy * direction.y, 0.0f, length);
    return std::hypot(dx - along * direction.x, dy - along * direction.y) <= radius + width * 0.5f;
}

void Laser::draw(IMAGE& atlas) const {
    if (length <= 0 || width <= 0 || !atlas.getwidth()) return;
    const auto rect = StageConfig::GetLaserRect(script);
    if (!rect.w || rect.x + rect.w > atlas.getwidth() || rect.y + rect.h > atlas.getheight()) return;
    // 0x41d7c0 以贴图底边中心为原点。按扫描线裁出光束覆盖的区域，避免每束切换 GDI 矩阵。
    const float w = StageConfig::Pixels(width), h = StageConfig::Pixels(length);
    const float ox = StageConfig::ScreenX(origin.x), oy = StageConfig::ScreenY(origin.y);
    const float endX = ox + h * direction.x, endY = oy + h * direction.y;
    const float padX = std::abs(direction.y) * w * 0.5f, padY = std::abs(direction.x) * w * 0.5f;
    const float left = (std::max)(float(LeftEdge), (std::min)(ox, endX) - padX);
    const float right = (std::min)(float(Right), (std::max)(ox, endX) + padX);
    const int top = (std::max)(TopEdge, static_cast<int>(std::floor((std::min)(oy, endY) - padY)));
    const int bottom = (std::min)(Bottom, static_cast<int>(std::ceil((std::max)(oy, endY) + padY)));
    if (left >= right || top >= bottom) return;
    const int stride = getwidth(), pitch = atlas.getwidth();
    auto* dst = GetImageBuffer();
    const auto* src = GetImageBuffer(&atlas) + rect.y * pitch + rect.x;
    const float du = -direction.y * rect.w / w, dv = -direction.x * rect.h / h;
    // 分海的水平束只需沿 X 扫一次 V，每个连续段共用同一纹理行。容忍 sin(π) 的舍入误差。
    if (std::abs(direction.y) < 1e-6f) {
        int start = static_cast<int>(left);
        const int end = static_cast<int>(std::ceil(right));
        float v = (1.0f - (start + 0.5f - ox) * direction.x / h) * rect.h;
        while (start < end) {
            const int row = static_cast<int>(std::floor(v));
            int next = start;
            do {
                ++next;
                v += dv;
            } while (next < end && v >= row && v < row + 1);
            if (row >= 0 && row < rect.h) {
                for (int y = top; y < bottom; ++y) {
                    const float u = (0.5f + (y + 0.5f - oy) * direction.x / w) * rect.w;
                    if (u < 0 || u >= rect.w) continue;
                    blendSpan(dst + y * stride + start, next - start, src[row * pitch + static_cast<int>(u)]);
                }
            }
            start = next;
        }
        return;
    }
    for (int y = top; y < bottom; ++y) {
        const float dy = y + 0.5f - oy;
        float x0 = left, x1 = right;
        if (std::abs(direction.y) > 0.001f) {
            const float center = ox + dy * direction.x / direction.y;
            const float half = w * 0.5f / std::abs(direction.y);
            x0 = (std::max)(x0, center - half);
            x1 = (std::min)(x1, center + half);
        }
        const int start = static_cast<int>(x0), end = static_cast<int>(std::ceil(x1));
        const float dx = start + 0.5f - ox;
        float u = (0.5f + (dy * direction.x - dx * direction.y) / w) * rect.w;
        float v = (1.0f - (dx * direction.x + dy * direction.y) / h) * rect.h;
        for (int x = start; x < end; ++x, u += du, v += dv) {
            if (u < 0 || v < 0 || u >= rect.w || v >= rect.h) continue;
            const DWORD pixel = src[static_cast<int>(v) * pitch + static_cast<int>(u)];
            if (!(pixel >> 24)) continue;
            auto& target = dst[y * stride + x];
            target = pixel + scaleChannels(target, 255 - (pixel >> 24));
        }
    }
}

void Laser::drawOrigin() const {
    if (stationary || traveled > 0 || age == 0) return;
    const auto frame = StageConfig::GetLaserOriginFrame(color, age);
    drawSprite(frame, (age % 16) * (kDirectionCount / 16),
               StageConfig::ScreenX(origin.x), StageConfig::ScreenY(origin.y));
}

Barrage::Barrage(float _x, float _y, BulletStyle _style) : Role(_x, _y) {
    for (size_t i = 0; i < std::size(bulletSheets); ++i) {
        if (bulletSheets[i].getwidth() == 0) loadimage(&bulletSheets[i], StageConfig::kBulletSheetPaths[i]);
    }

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
        if (d.bulletType >= 0) {
            // 0x4067d0，默认射手 flags=0x203，interrupt 7 从出射点后退四帧。
            bullet->animationAge = 0;
            // 0x406d10 在出生时就分派 409，0x407078 写入越界倒计时。
            bullet->offscreenFrames = d.offscreenFrames;
            bullet->hitHalfSize = StageConfig::BulletHalfSize(d.bulletType);
            bullet->x -= 4 * bullet->trajectory.vx;
            bullet->y -= 4 * bullet->trajectory.vy;
        }
        bullet->alive = true;
        bullet->groupID = lockedGroup;
        bullet->lock = lockedGroup >= 0;
        // 有初速的子弹需要按朝向预生成旋转位图；速度为 0 的（环绕、正弦、星形）
        // 由轨迹在运动中自己触发重绘，这里跳过以省掉一次无意义的 GDI 调用。
        if (bullet->trajectory.vx != 0.0f || bullet->trajectory.vy != 0.0f) bullet->calRotation();
        barrList.push_back(bullet);
        if (d.bulletType < 0) spawnBarrageEffectSampled(i, d.x, d.y);
        ++emitted;
    }
    if (emitted > 0) {
        playBarrageSoundThrottled();
    }
    return emitted;
}

void Barrage::reset() {
    bornFrame = -1;
    animationAge = -1;
    offscreenFrames = 0;
    hitHalfSize = 0;
    trajectory = {};
}

void Barrage::resetForReuse(float _x, float _y, BulletStyle _style) {
    reset();
    x = _x; y = _y; style = _style;
    hp = 0;
    alive = fire = lock = false;
    outBound = pooled = false;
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
    // 在图形环境就绪时完成双线性采样，避免首次灵击的分配和采样尖峰。
    strikeTextures();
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
    return StageConfig::GetBulletAppearance(s).rect;
}

int Barrage::getWidth() const {
    return StageConfig::GetBulletAppearance(style).drawWidth;
}

int Barrage::getHeight() const {
    return StageConfig::GetBulletAppearance(style).drawHeight;
}

void Barrage::calRotation() {
    const auto appearance = StageConfig::GetBulletAppearance(style);
    if (!appearance.rotates) {
        isRotated = false;
        return;
    }
    if (animationAge >= 0) {
        const float angle = std::atan2(trajectory.vy, trajectory.vx) + PI / 2;
        rotationBin = static_cast<int>(std::round(angle * (kDirectionCount / (2.0f * PI))) + kDirectionCount)
                    % kDirectionCount;
        return;
    }

    const int sIdx = static_cast<int>(style);
    if (sIdx < 0 || sIdx >= kStyleCount) {
        isRotated = false;
        return;
    }

    IMAGE* imgPtr = &sheet(appearance.sheet);
    if (imgPtr->getwidth() == 0) return;

    // 旋转位图只在朝向改变到另一个 11.25° 的格子时才重画，并按 (BulletStyle, bin) 全局共享。
    const float angle = atan2(trajectory.vy, trajectory.vx);
    const int bin = static_cast<int>(std::floor(angle * (16.0f / PI) + 0.5f) + 32) % 32;
    if (isRotated && rotationBin == bin) return;
    rotationBin = bin;

    if (!gRotReady[sIdx][bin]) {
        const BulletRect r = appearance.rect;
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
    const float renderMargin = 44.0f;
    if (x < LeftEdge - renderMargin || x > Right + renderMargin ||
        y < TopEdge - renderMargin || y > Bottom + renderMargin) {
        return;
    }

    const auto frame = StageConfig::GetBulletFrame(style, animationAge);
    if (frame.sheet == BulletSheet::Count) return;
    if (animationAge >= 0) {
        drawSprite(frame, rotationBin, x, y);
        return;
    }
    const BulletRect r = frame.rect;
    const int dstX = frame.drawWidth;
    const int dstY = frame.drawHeight;
    if (frame.rotates && isRotated) {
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

    IMAGE& image = sheet(frame.sheet);
    if (image.getwidth() > 0) {
        putimagePNG((int)(x - dstX / 2), (int)(y - dstY / 2), r.w, r.h, &image, r.x, r.y, dstX, dstY, frame.alpha);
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
    // 0x406240 在半速移动之后读取 ANM 变量 10000。第 8 帧末变量置位，
    // 第 9 帧完成最后一次半速移动，随后同帧推进速度变换和正常移动。
    if (animationAge >= 0 && ++animationAge <= StageConfig::kBulletBirthFrames + 1) {
        x += trajectory.vx * 0.5f;
        y += trajectory.vy * 0.5f;
        if (animationAge <= StageConfig::kBulletBirthFrames) return {};
    }
    const BulletBounds bounds = { LeftEdge, TopEdge, Right, Bottom };
    const TrajectoryStep result = trajectory.Step(x, y, bounds);
    alive = result.alive;
    if (result.released) lock = false;
    if (alive && result.orientSprite) calRotation();
    return result;
}

void Barrage::collision(std::int64_t frame) {
    if (animationAge >= 0) {
        if (animationAge <= offscreenFrames) return;
        const auto p = StageConfig::FromScreen(x, y);
        const auto r = getRect(style);
        if (p.x < -StageConfig::kHalfFieldWidth - r.w * 0.5f || p.x >= StageConfig::kHalfFieldWidth + r.w * 0.5f ||
            p.y < -64 - r.h * 0.5f || p.y >= StageConfig::kFieldHeight + r.h * 0.5f)
            alive = false;
        return;
    }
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

bool Barrage::hitsBox(float px, float py, float halfSize) const {
    return animationAge > StageConfig::kBulletBirthFrames && std::abs(x - px) <= hitHalfSize + halfSize
        && std::abs(y - py) <= hitHalfSize + halfSize;
}

void Barrage::SpawnLaser(const Laser& laser) {
    if (lasers.size() < StageConfig::kMaxLasers) lasers.push_back(laser);
}

bool Barrage::laserHits(float x, float y, float halfSize) const {
    const auto player = StageConfig::FromScreen(x, y);
    for (const auto& laser : lasers) {
        if (laser.hits(player, halfSize / StageConfig::kScale)) return true;
    }
    return false;
}

void Barrage::cancelLasers(float x, float y, float radius) {
    const auto center = StageConfig::FromScreen(x, y);
    lasers.erase(std::remove_if(lasers.begin(), lasers.end(), [&](const Laser& beam) {
        return beam.intersects(center, radius / StageConfig::kScale);
    }), lasers.end());
}

// 每帧的弹幕总调度。顺序有明确依赖，不能随意调换：
//
//   ① 本帧敌机发射的弹已在 originalCount 内，当帧推进。分裂产生的子弹从下帧开始推进。
//   ② 先 advance 再 collision：轨迹先算出新位置，才谈得上判越界。
//   ③ 分裂请求只收集不立即生成：SpawnDesc 先攒进 children，等回收完再统一发射，
//      否则会在遍历途中扩容 barrList。
//   ④ 组锁定解锁要在回收之前：判据是「同组是否还有人在场内」，必须基于本帧位置。
//   ⑤ recycleDead 先归还父弹再展开子弹：父弹腾出的存活名额可以立刻被子弹复用，
//      也保证 kMaxLiveBarrages 这个硬上限统计的是真实在场数量。
//   ⑥ 最后统一绘制：只有这一处调用 draw()，子弹因此在出生当帧就是可见的。
void Barrage::update(std::int64_t frame, const Role* boss) {
    std::vector<Laser> reflected;
    lasers.erase(std::remove_if(lasers.begin(), lasers.end(), [&](Laser& beam) {
        return !beam.update(boss, reflected);
    }), lasers.end());
    for (const auto& beam : reflected) SpawnLaser(beam);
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
    // 先提交本帧的 GDI 底图，再把光束和弹幕混合到 EasyX 后缓冲。
    GdiFlush();
    for (const auto& laser : lasers) {
        laser.draw(sheet(BulletSheet::Etama));
        laser.drawOrigin();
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
    lasers.clear();
    for (auto* b : barrList) if (b && !b->isCancelImmune()) b->alive = false;
    recycleDead();
}

void Barrage::clearBarrage() {
    lasers.clear();
    while (!barrList.empty()) {
        Barrage* b = barrList.back();
        barrList.pop_back();
        release(b);
    }
}
