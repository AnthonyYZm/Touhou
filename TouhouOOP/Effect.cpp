#pragma execution_character_set("utf-8")
#include "Effect.h"
#include "StageConfig.h"
#include <algorithm>
#include <cmath>

namespace {
	IMAGE gImgDeadCircle;
	IMAGE gImgClear;
	IMAGE gImgBarrage;

	BYTE clampAlphaByte(float value) {
		if (value <= 0.0f) return 0;
		if (value >= 255.0f) return 255;
		return static_cast<BYTE>(value);
	}

	HDC solidOverlay(COLORREF color) {
		// 同尺寸纯色图让 GDI 直接混合，避免灵击闪光每帧拉伸单个像素。
		static IMAGE overlay(screenWidth, screenHeight);
		static COLORREF cachedColor = CLR_INVALID;
		HDC hSrc = GetImageHDC(&overlay);
		if (hSrc && cachedColor != color) {
			if (!PatBlt(hSrc, 0, 0, screenWidth, screenHeight, color == WHITE ? WHITENESS : BLACKNESS)) return nullptr;
			cachedColor = color;
		}
		return hSrc;
	}

	void drawSolidFullscreenOverlay(COLORREF color, BYTE alpha) {
		if (alpha == 0) return;
		HDC hDC = GetImageHDC(NULL);
		HDC hSrc = solidOverlay(color);
		if (!hDC || !hSrc) return;

		BLENDFUNCTION bf = {};
		bf.BlendOp = AC_SRC_OVER;
		bf.BlendFlags = 0;
		bf.SourceConstantAlpha = alpha;
		bf.AlphaFormat = 0;
		AlphaBlend(hDC, 0, 0, screenWidth, screenHeight, hSrc, 0, 0, screenWidth, screenHeight, bf);
	}
}

// 数据表驱动全部瞬时特效：新增特效只需在表里加一行，不需要改 spawn / update / draw。
const EffectTemplate kEffectTemplates[static_cast<int>(EffectId::Count)] = {
	// Explosion
	{
		&gImgDeadCircle,
		64, 0, 64, 64,
		1,
		0,
		FramesFromMs(300),
		false,
		EFFECT_GROUP_TOP,
		0.2f, 2.7f,
		255.0f, 255.0f,
		0,
		0,
		{}
	},
	// ClearSmall
	{
		&gImgClear,
		65, 224, 30, 30,
		3,
		IntervalFramesFromMs(50),
		0,
		false,
		EFFECT_GROUP_TOP,
		1.0f, 1.0f,
		255.0f, 255.0f,
		0,
		3,
		{ { 65, 224 }, { 97, 224 }, { 158, 224 } }
	},
	// CreateBarrage
	{
		&gImgBarrage,
		0, 0, 32, 32,
		5,
		IntervalFramesFromMs(30),
		0,
		false,
		EFFECT_GROUP_BELOW_BULLETS,
		0.5f, 2.0f,
		255.0f, 255.0f,
		0,
		0,
		{}
	}
};

EffectManager::EffectManager() {
	clear();
}

void EffectManager::init() {
	if (loaded) return;
	loadimage(&gImgDeadCircle, L"resource/barrage/eff_deadcircle.png");
	loadimage(&gImgClear, L"resource/barrage/etama2.png");
	loadimage(&gImgBarrage, L"resource/barrage/bullet_create.png");
	loaded = true;
}

void EffectManager::clear() {
	for (int i = 0; i < kPoolCapacity; ++i) {
		slots[i].active = false;
	}
	cursor = 0;
	activeCount = 0;
}

bool EffectManager::spawn(EffectId id, float x, float y) {
	const int index = static_cast<int>(id);
	if (index < 0 || index >= static_cast<int>(EffectId::Count)) return false;

	const EffectTemplate& tmpl = kEffectTemplates[index];
	int found = -1;
	for (int probe = 0; probe < kPoolCapacity; ++probe) {
		const int candidate = (cursor + probe) % kPoolCapacity;
		if (!slots[candidate].active) {
			found = candidate;
			break;
		}
	}
	if (found < 0) return false; // 池满直接丢弃

	cursor = (found + 1) % kPoolCapacity;

	const int resolvedLifetime = (tmpl.lifetimeFrames > 0)
		? tmpl.lifetimeFrames
		: tmpl.frameCount * (std::max)(1, tmpl.frameInterval);

	EffectInstance& inst = slots[found];
	inst.active = true;
	inst.id = id;
	inst.tmpl = &tmpl;
	inst.drawGroup = tmpl.drawGroup;
	inst.currentFrame = 0;
	inst.frameTimer = 0;
	inst.elapsedFrames = 0;
	inst.lifetimeFrames = resolvedLifetime;

	inst.x = Interp::Constant(x);
	inst.y = Interp::Constant(y);
	inst.scale.Reset(tmpl.scaleFrom, tmpl.scaleTo, resolvedLifetime);
	inst.alpha.Reset(tmpl.alphaFrom, tmpl.alphaTo, resolvedLifetime);

	++activeCount;
	return true;
}

void EffectManager::update(std::int64_t /*frame*/) {
	int live = 0;
	for (int i = 0; i < kPoolCapacity; ++i) {
		EffectInstance& inst = slots[i];
		if (!inst.active || inst.tmpl == nullptr) continue;

		const EffectTemplate& tmpl = *inst.tmpl;
		inst.x.Advance();
		inst.y.Advance();
		inst.scale.Advance();
		inst.alpha.Advance();
		++inst.elapsedFrames;

		if (tmpl.frameInterval > 0) {
			++inst.frameTimer;
			if (inst.frameTimer >= tmpl.frameInterval) {
				inst.frameTimer = 0;
				++inst.currentFrame;
				if (inst.currentFrame >= tmpl.frameCount) {
					inst.currentFrame = tmpl.loop ? 0 : (std::max)(0, tmpl.frameCount - 1);
				}
			}
		}

		if (!tmpl.loop && inst.lifetimeFrames > 0 && inst.elapsedFrames >= inst.lifetimeFrames) {
			inst.active = false;
			continue;
		}
		++live;
	}
	activeCount = live;
}

void EffectManager::drawGroup(int group) const {
	if (GetImageHDC(NULL) == nullptr) return;

	for (int i = 0; i < kPoolCapacity; ++i) {
		const EffectInstance& inst = slots[i];
		if (!inst.active || inst.drawGroup != group || inst.tmpl == nullptr) continue;

		const EffectTemplate& tmpl = *inst.tmpl;
		if (tmpl.sheet == nullptr || tmpl.sheet->getwidth() <= 0) continue;

		int sx = tmpl.srcX + inst.currentFrame * tmpl.frameStrideX;
		int sy = tmpl.srcY;
		if (tmpl.frameOffsetCount > 0) {
			const int fIdx = (std::min)(inst.currentFrame, tmpl.frameOffsetCount - 1);
			sx = tmpl.frameOffsets[fIdx].x;
			sy = tmpl.frameOffsets[fIdx].y;
		}

		const float sc = inst.scale.Value();
		const int dstW = (std::max)(1, static_cast<int>(tmpl.srcW * sc));
		const int dstH = (std::max)(1, static_cast<int>(tmpl.srcH * sc));
		const int drawX = static_cast<int>(inst.x.Value() - dstW * 0.5f);
		const int drawY = static_cast<int>(inst.y.Value() - dstH * 0.5f);
		const BYTE alphaByte = clampAlphaByte(inst.alpha.Value());

		putimagePNG(drawX, drawY, tmpl.srcW, tmpl.srcH, tmpl.sheet, sx, sy, dstW, dstH, alphaByte);
	}
}

void EffectManager::draw() const {
	for (int group = 0; group < EFFECT_GROUP_COUNT; ++group) {
		drawGroup(group);
	}
}

// ---------------------------------------------------------------------------
// Spellcard
// ---------------------------------------------------------------------------

void Spellcard::PortraitAnim::Reset() {
	active = false;
	img = nullptr;
	imgW = 0;
	imgH = 0;
	stage = 0;
	stage0Frames = 0;
	stage1Frames = 0;
	stage2Frames = 0;
	x = Interp::Constant(0.0f);
	y = Interp::Constant(0.0f);
	alpha = Interp::Constant(0.0f);
}

void Spellcard::PortraitAnim::Start(IMAGE* image, int fallbackW, int fallbackH, int durationFrames) {
	const int total = (std::max)(3, durationFrames);
	stage0Frames = (std::max)(1, total / 5);
	stage2Frames = (std::max)(1, total / 5);
	stage1Frames = (std::max)(1, total - stage0Frames - stage2Frames);

	img = image;
	imgW = (img != nullptr && img->getwidth() > 0) ? img->getwidth() : fallbackW;
	imgH = (img != nullptr && img->getheight() > 0) ? img->getheight() : fallbackH;

	const float startX = static_cast<float>(LeftEdge - imgW);
	const float centerX = static_cast<float>(LeftEdge) + WIDTH * 0.5f - imgW * 0.5f;
	x.Reset(startX, centerX, stage0Frames);
	y = Interp::Constant(static_cast<float>(TopEdge));
	alpha.Reset(0.0f, 255.0f, stage0Frames);
	stage = 0;
	active = true;
}

void Spellcard::PortraitAnim::Update() {
	if (!active) return;

	x.Advance();
	y.Advance();
	alpha.Advance();

	if (!x.Active()) {
		if (stage == 0) {
			stage = 1;
			const float centerX = x.to;
			x.Reset(centerX, centerX + 20.0f, stage1Frames);
			alpha = Interp::Constant(255.0f);
		}
		else if (stage == 1) {
			stage = 2;
			const float endX = static_cast<float>(LeftEdge + WIDTH);
			x.Reset(x.to, endX, stage2Frames);
			alpha.Reset(255.0f, 0.0f, stage2Frames);
		}
		else {
			active = false;
		}
	}
}

void Spellcard::init() {
	if (loaded) return;
	loadimage(&imgReimuSpell, L"resource/other/ReimuSpell.png");
	loadimage(&imgSanaeSpell, StageConfig::kSanaePortrait);
	loadimage(&imgSpellName, L"resource/text/spellcardAttack.png");
	loadimage(&imgRibbon, L"resource/other/etama3.png");
	loaded = true;
}

void Spellcard::Reset() {
	active = false;
	spellId = -1;
	name.clear();
	totalFrames = 0;
	remainingFrames = 0;
	baseBonus = 100000;
	currentBonus = 0;
	lastAwardedBonus = 0;
	bonusFailed = false;
	ribbonElapsed = 0;
	bossPortrait.Reset();
	playerPortrait.Reset();
	nameStage = 0;
	nameX = Interp::Constant(0.0f);
	nameY = Interp::Constant(0.0f);
	nameScale = Interp::Constant(1.0f);
	nameAlpha = Interp::Constant(0.0f);
}

void Spellcard::SetBonusCallback(std::function<void(int)> cb) {
	onBonusAwarded = std::move(cb);
}

void Spellcard::Start(int id, const std::wstring& spellName, int durationFrames, int bonus) {
	active = true;
	spellId = id;
	name = spellName;
	totalFrames = (std::max)(1, durationFrames);
	remainingFrames = totalFrames;
	baseBonus = (std::max)(0, bonus);
	currentBonus = baseBonus;
	bonusFailed = false;
	ribbonElapsed = 0;

	bossPortrait.Start(&imgSanaeSpell, WIDTH, HEIGHT, FramesFromMs(1500));

	nameStage = 0;
	nameX = Interp::Constant(static_cast<float>(LeftEdge + WIDTH - 150));
	nameY = Interp::Constant(static_cast<float>(TopEdge + HEIGHT - 100));
	nameScale.Reset(3.0f, 1.0f, FramesFromMs(300));
	nameAlpha.Reset(0.0f, 255.0f, FramesFromMs(200));
}

void Spellcard::StartPlayerCutin() {
	playerPortrait.Start(&imgReimuSpell, 256, 384, FramesFromMs(1500));
	if (active) {
		FailBonus();
	}
}

void Spellcard::FailBonus() {
	bonusFailed = true;
	currentBonus = 0;
}

int Spellcard::End(bool captured) {
	int awarded = 0;
	if (active && captured && !bonusFailed) {
		awarded = currentBonus;
		lastAwardedBonus = awarded;
		if (onBonusAwarded && awarded > 0) {
			onBonusAwarded(awarded);
		}
	}
	active = false;
	remainingFrames = 0;
	currentBonus = 0;
	return awarded;
}

void Spellcard::update() {
	bossPortrait.Update();
	playerPortrait.Update();
	if (bossPortrait.active || playerPortrait.active) {
		++ribbonElapsed;
	}

	if (!active) return;

	if (remainingFrames > 0) {
		--remainingFrames;
	}
	if (bonusFailed) {
		currentBonus = 0;
	}
	else {
		currentBonus = static_cast<int>((static_cast<std::int64_t>(baseBonus) * remainingFrames) / totalFrames);
	}

	nameX.Advance();
	nameY.Advance();
	nameScale.Advance();
	nameAlpha.Advance();

	if (nameStage == 0 && !nameScale.Active()) {
		nameStage = 1;
		nameY.Reset(
			static_cast<float>(TopEdge + HEIGHT - 100),
			static_cast<float>(TopEdge + 50),
			FramesFromMs(700));
	}
	else if (nameStage == 1 && !nameY.Active()) {
		nameStage = 2;
	}
}

void Spellcard::drawSpellRibbons() const {
	const int imgW = imgRibbon.getwidth();
	const int imgH = 15;
	if (imgW <= 0) return;

	const long elapsedMs = MsFromFrames(ribbonElapsed);
	const int gapX = 200;
	const int cycleW = imgW + gapX;
	const int count = 12;
	const int spacing = HEIGHT / (count + 1);

	for (int i = 0; i < count; ++i) {
		const float y = static_cast<float>(spacing * (i + 1));
		const int dir = (i % 2 == 0) ? 1 : -1;
		const float speed = 0.5f;
		const float totalMove = elapsedMs * speed * dir;
		float startX = std::fmod(totalMove, static_cast<float>(cycleW));
		while (startX > -cycleW) {
			startX -= cycleW;
		}
		while (startX > -imgW) {
			startX -= imgW;
		}
		for (float x = startX; x < WIDTH; x += cycleW) {
			putimagePNG(static_cast<int>(x), static_cast<int>(y) - imgH / 2,
				imgW, imgH, const_cast<IMAGE*>(&imgRibbon), 0, 97, imgW * 2, imgH * 2);
		}
	}
}

void Spellcard::draw() const {
	if (GetImageHDC(NULL) == nullptr) return;

	if (bossPortrait.active || playerPortrait.active) {
		drawSpellRibbons();
	}

	if (bossPortrait.active && bossPortrait.img != nullptr && bossPortrait.img->getwidth() > 0) {
		putimagePNG(
			static_cast<int>(bossPortrait.x.Value()),
			static_cast<int>(bossPortrait.y.Value()),
			bossPortrait.imgW, bossPortrait.imgH,
			bossPortrait.img, 0, 0, bossPortrait.imgW, bossPortrait.imgH,
			clampAlphaByte(bossPortrait.alpha.Value()));
	}

	if (playerPortrait.active && playerPortrait.img != nullptr && playerPortrait.img->getwidth() > 0) {
		putimagePNG(
			static_cast<int>(playerPortrait.x.Value()),
			static_cast<int>(playerPortrait.y.Value()),
			playerPortrait.imgW, playerPortrait.imgH,
			playerPortrait.img, 0, 0, playerPortrait.imgW, playerPortrait.imgH,
			clampAlphaByte(playerPortrait.alpha.Value()));
	}

	if (!active) return;

	const float cx = nameX.Value();
	const float cy = nameY.Value();
	const float sc = nameScale.Value();
	if (imgSpellName.getwidth() > 0) {
		const int srcW = imgSpellName.getwidth();
		const int srcH = imgSpellName.getheight();
		const int drawW = (std::max)(1, static_cast<int>(srcW * sc * 2.0f));
		const int drawH = (std::max)(1, static_cast<int>(srcH * sc * 2.0f));
		putimagePNG(
			static_cast<int>(cx - drawW * 0.5f),
			static_cast<int>(cy - drawH * 0.5f),
			srcW, srcH, const_cast<IMAGE*>(&imgSpellName), 0, 0, drawW, drawH,
			clampAlphaByte(nameAlpha.Value()));
	}

	if (nameStage >= 1) {
		setbkmode(TRANSPARENT);
		if (!name.empty()) {
			settextstyle(20, 0, L"微软雅黑", 0, 0, FW_BOLD, false, false, false);
			settextcolor(WHITE);
			const int tw = textwidth(name.c_str());
			outtextxy(LeftEdge + WIDTH - tw - 20, static_cast<int>(cy) + 22, name.c_str());
		}

		wchar_t bonusBuf[48];
		if (bonusFailed) {
			swprintf_s(bonusBuf, L"Bonus: Failed");
			settextcolor(RGB(220, 120, 120));
		}
		else {
			swprintf_s(bonusBuf, L"Bonus: %d", currentBonus);
			settextcolor(YELLOW);
		}
		settextstyle(16, 0, L"Arial", 0, 0, FW_BOLD, false, false, false);
		const int bw = textwidth(bonusBuf);
		outtextxy(LeftEdge + WIDTH - bw - 20, static_cast<int>(cy) + 46, bonusBuf);
		settextcolor(WHITE);
	}
}

// ---------------------------------------------------------------------------
// ScreenEffect
// ---------------------------------------------------------------------------

ScreenEffectEntry* ScreenEffect::allocSlot(ScreenEffectKind kind) {
	for (int i = 0; i < kMaxEntries; ++i) {
		if (entries[i].kind == kind && entries[i].remainingFrames > 0) {
			return &entries[i];
		}
	}
	for (int i = 0; i < kMaxEntries; ++i) {
		if (entries[i].kind == ScreenEffectKind::None || entries[i].remainingFrames <= 0) {
			return &entries[i];
		}
	}
	return &entries[0];
}

float ScreenEffect::nextSignedUnit() {
	rngState = rngState * 1664525u + 1013904223u;
	const float unit = static_cast<float>((rngState >> 8) & 0xFFFFu) / 65535.0f;
	return unit * 2.0f - 1.0f;
}

void ScreenEffect::StartFade(int durationFrames, float fromAlpha, float toAlpha) {
	if (durationFrames <= 0) return;
	ScreenEffectEntry* slot = allocSlot(ScreenEffectKind::Fade);
	slot->kind = ScreenEffectKind::Fade;
	slot->totalFrames = durationFrames;
	slot->remainingFrames = durationFrames;
	slot->param0 = fromAlpha;
	slot->param1 = toAlpha;
}

void ScreenEffect::StartShake(int durationFrames, float startAmplitude, float endAmplitude) {
	if (durationFrames <= 0) return;
	ScreenEffectEntry* slot = allocSlot(ScreenEffectKind::Shake);
	slot->kind = ScreenEffectKind::Shake;
	slot->totalFrames = durationFrames;
	slot->remainingFrames = durationFrames;
	slot->param0 = startAmplitude;
	slot->param1 = endAmplitude;
}

void ScreenEffect::StartFlash(int durationFrames, float peakAlpha) {
	if (durationFrames <= 0) return;
	ScreenEffectEntry* slot = allocSlot(ScreenEffectKind::Flash);
	slot->kind = ScreenEffectKind::Flash;
	slot->totalFrames = durationFrames;
	slot->remainingFrames = durationFrames;
	slot->param0 = peakAlpha;
	slot->param1 = 0.0f;
}

void ScreenEffect::Clear() {
	// 开局准备第一张符卡和灵击共用的闪白图。
	solidOverlay(WHITE);
	for (int i = 0; i < kMaxEntries; ++i) {
		entries[i] = {};
	}
	shakeOffsetX = 0;
	shakeOffsetY = 0;
	fadeAlpha = 0.0f;
	flashAlpha = 0.0f;
}

void ScreenEffect::update() {
	shakeOffsetX = 0;
	shakeOffsetY = 0;
	fadeAlpha = 0.0f;
	flashAlpha = 0.0f;

	for (int i = 0; i < kMaxEntries; ++i) {
		ScreenEffectEntry& e = entries[i];
		if (e.kind == ScreenEffectKind::None || e.remainingFrames <= 0) {
			e.kind = ScreenEffectKind::None;
			continue;
		}

		const int total = (std::max)(1, e.totalFrames);
		const int elapsed = total - e.remainingFrames;
		const float t = static_cast<float>(elapsed) / static_cast<float>(total);

		if (e.kind == ScreenEffectKind::Fade) {
			const float a = e.param0 + (e.param1 - e.param0) * t;
			fadeAlpha = (std::max)(fadeAlpha, a);
		}
		else if (e.kind == ScreenEffectKind::Flash) {
			const float a = e.param0 * (1.0f - t);
			flashAlpha = (std::max)(flashAlpha, a);
		}
		else if (e.kind == ScreenEffectKind::Shake) {
			const float amp = e.param0 + (e.param1 - e.param0) * t;
			shakeOffsetX += static_cast<int>(std::round(nextSignedUnit() * amp));
			shakeOffsetY += static_cast<int>(std::round(nextSignedUnit() * amp));
		}

		--e.remainingFrames;
		if (e.remainingFrames <= 0) {
			e.kind = ScreenEffectKind::None;
		}
	}
}

void ScreenEffect::DrawOverlays() const {
	if (GetImageHDC(NULL) == nullptr) return;
	if (fadeAlpha > 0.0f) {
		drawSolidFullscreenOverlay(BLACK, clampAlphaByte(fadeAlpha));
	}
	if (flashAlpha > 0.0f) {
		drawSolidFullscreenOverlay(WHITE, clampAlphaByte(flashAlpha));
	}
}

bool ScreenEffect::HasActiveEffects() const {
	for (int i = 0; i < kMaxEntries; ++i) {
		if (entries[i].kind != ScreenEffectKind::None && entries[i].remainingFrames > 0) {
			return true;
		}
	}
	return false;
}
