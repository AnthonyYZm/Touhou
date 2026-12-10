#pragma once
#pragma execution_character_set("utf-8")
#include "Role.h"
#include "FrameClock.h"
#include <cstdint>
#include <functional>
#include <string>

// 最小插值器（对应 th08 AnmVm 插值单元），使用 smoothstep 曲线。
struct Interp {
	float from = 0.0f;
	float to = 0.0f;
	int duration = 0;
	int elapsed = 0;

	static constexpr Interp Constant(float value) {
		return { value, value, 0, 0 };
	}

	static constexpr Interp Make(float startValue, float endValue, int frames) {
		return { startValue, endValue, frames, 0 };
	}

	void Reset(float startValue, float endValue, int frames) {
		from = startValue;
		to = endValue;
		duration = frames;
		elapsed = 0;
	}

	bool Active() const { return elapsed < duration; }

	float Value() const {
		if (duration <= 0) return to;
		float t = static_cast<float>(elapsed) / static_cast<float>(duration);
		if (t < 0.0f) t = 0.0f;
		if (t > 1.0f) t = 1.0f;
		t = t * t * (3.0f - 2.0f * t);
		return from + (to - from) * t;
	}

	void Advance() {
		if (elapsed < duration) ++elapsed;
	}
};

enum class EffectId : std::uint8_t {
	Explosion = 0,
	ClearSmall,
	CreateBarrage,
	Count
};

enum EffectDrawGroup : std::uint8_t {
	EFFECT_GROUP_BELOW_ENEMIES = 0, // 背景之上、敌人之下
	EFFECT_GROUP_BELOW_BULLETS = 1, // 敌人之上、弹幕之下
	EFFECT_GROUP_TOP = 2,           // 最上层
	EFFECT_GROUP_COUNT = 3
};

struct EffectTemplate {
	IMAGE* sheet = nullptr;
	int srcX = 0, srcY = 0, srcW = 0, srcH = 0;
	int frameCount = 1;
	int frameInterval = 0;    // 每几帧切一帧，0 表示不切帧
	int lifetimeFrames = 0;   // 总寿命，0 表示由 frameCount * frameInterval 决定
	bool loop = false;
	std::uint8_t drawGroup = EFFECT_GROUP_BELOW_BULLETS;
	float scaleFrom = 1.0f;
	float scaleTo = 1.0f;
	float alphaFrom = 255.0f;
	float alphaTo = 255.0f;
	int frameStrideX = 0;     // 横向条带帧步进，0 表示固定 srcX
	int frameOffsetCount = 0; // >0 时按 frameOffsets 查源矩形坐标
	POINT frameOffsets[8] = {};
};

extern const EffectTemplate kEffectTemplates[static_cast<int>(EffectId::Count)];

struct EffectInstance {
	bool active = false;
	EffectId id = EffectId::Explosion;
	const EffectTemplate* tmpl = nullptr;
	std::uint8_t drawGroup = EFFECT_GROUP_BELOW_BULLETS;
	int currentFrame = 0;
	int frameTimer = 0;
	int elapsedFrames = 0;
	int lifetimeFrames = 0;
	Interp x;
	Interp y;
	Interp scale;
	Interp alpha;
};

// 瞬时特效管理器：256 定长池 + 轮转游标 + 模板表驱动 + 3 层绘制分组。
class EffectManager {
public:
	static constexpr int kPoolCapacity = 256;

private:
	EffectInstance slots[kPoolCapacity];
	int cursor = 0;
	int activeCount = 0;
	bool loaded = false;

public:
	EffectManager();
	void init();
	void clear();
	bool spawn(EffectId id, float x, float y);
	void update(std::int64_t frame = 0);
	void drawGroup(int group) const;
	void draw() const;

	int activeEffectCount() const { return activeCount; }
	const EffectInstance& slotAt(int idx) const { return slots[idx]; }
};

// 独立符卡演出对象：管理符卡名、倒计时 bonus 计分以及双方立绘平滑插值。
class Spellcard {
public:
	struct PortraitAnim {
		bool active = false;
		IMAGE* img = nullptr;
		int imgW = 0;
		int imgH = 0;
		int stage = 0;
		int stage0Frames = 0;
		int stage1Frames = 0;
		int stage2Frames = 0;
		Interp x;
		Interp y;
		Interp alpha;

		void Reset();
		void Start(IMAGE* image, int fallbackW, int fallbackH, int durationFrames);
		void Update();
	};

private:
	bool active = false;
	int spellId = -1;
	std::wstring name;
	int totalFrames = 0;
	int remainingFrames = 0;
	int baseBonus = 100000;
	int currentBonus = 0;
	int lastAwardedBonus = 0;
	bool bonusFailed = false;
	std::int64_t ribbonElapsed = 0;

	PortraitAnim bossPortrait;
	PortraitAnim playerPortrait;

	int nameStage = 0;
	Interp nameX;
	Interp nameY;
	Interp nameScale;
	Interp nameAlpha;

	IMAGE imgReimuSpell;
	IMAGE imgSanaeSpell;
	IMAGE imgSpellName;
	IMAGE imgRibbon;
	bool loaded = false;

	std::function<void(int)> onBonusAwarded;

	void drawSpellRibbons() const;

public:
	Spellcard() = default;
	void init();
	void Reset();
	void SetBonusCallback(std::function<void(int)> cb);
	void Start(int id, const std::wstring& spellName, int durationFrames, int bonus = 100000);
	void StartPlayerCutin();
	void FailBonus();
	int End(bool captured);
	void update();
	void draw() const;

	bool IsActive() const { return active; }
	int GetSpellId() const { return spellId; }
	const std::wstring& GetName() const { return name; }
	int GetRemainingFrames() const { return remainingFrames; }
	int GetCurrentBonus() const { return currentBonus; }
	int GetLastAwardedBonus() const { return lastAwardedBonus; }
	bool IsBonusFailed() const { return bonusFailed; }
	bool IsBossPortraitActive() const { return bossPortrait.active; }
	bool IsPlayerPortraitActive() const { return playerPortrait.active; }
	float GetBossPortraitX() const { return bossPortrait.x.Value(); }
	float GetPlayerPortraitX() const { return playerPortrait.x.Value(); }
	float GetNameY() const { return nameY.Value(); }
	float GetNameScale() const { return nameScale.Value(); }
};

// 全屏演出通道：全屏淡入淡出、震屏、短促闪白。
enum class ScreenEffectKind : std::uint8_t {
	None = 0,
	Fade,
	Shake,
	Flash
};

struct ScreenEffectEntry {
	ScreenEffectKind kind = ScreenEffectKind::None;
	int remainingFrames = 0;
	int totalFrames = 0;
	float param0 = 0.0f;
	float param1 = 0.0f;
};

class ScreenEffect {
public:
	static constexpr int kMaxEntries = 8;

private:
	ScreenEffectEntry entries[kMaxEntries];
	std::uint32_t rngState = 0x12345678u;
	int shakeOffsetX = 0;
	int shakeOffsetY = 0;
	float fadeAlpha = 0.0f;
	float flashAlpha = 0.0f;

	ScreenEffectEntry* allocSlot(ScreenEffectKind kind);
	float nextSignedUnit();

public:
	void StartFade(int durationFrames, float fromAlpha, float toAlpha);
	void StartShake(int durationFrames, float startAmplitude, float endAmplitude = 0.0f);
	void StartFlash(int durationFrames, float peakAlpha = 200.0f);
	void Clear();
	void update();
	void DrawOverlays() const;

	int GetShakeOffsetX() const { return shakeOffsetX; }
	int GetShakeOffsetY() const { return shakeOffsetY; }
	float GetFadeAlpha() const { return fadeAlpha; }
	float GetFlashAlpha() const { return flashAlpha; }
	bool HasActiveEffects() const;
};
