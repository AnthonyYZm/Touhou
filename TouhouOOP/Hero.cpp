#include "Hero.h"
#include "StageConfig.h"

int const Hero::heroWidth = 32;
int const Hero::heroHeight = 45;
long long Hero::score = 0;
static const int VISUAL_W = 48;
static const int VISUAL_H = 67;

Hero::Hero(float _x, float _y) : Role(_x, _y, 1) {
	loadimage(&hero, L"resource/hero/Reimu.png");
	frame = 8;
	row = 0;
	//Hero frame rate
	th1 = 0; th2 = 0;
	lives = 100;
	power = 0;
	score = 0;
	invincible = false;
	invincibleEnd = 0;
	bombCount = 100;
	maxBomb = 100;
}

void Hero::draw() {
	draw(th2); // 兼容旧调用点；无帧参数时沿用上一次记录的帧号，不推进动画。
}

void Hero::draw(std::int64_t frameNow, bool pendingHit) {
	th2 = frameNow;
	const int cx = std::lround(x), cy = std::lround(y);
	if (!invincible || (frameNow / IntervalFramesFromMs(50)) % 2 != 0) {
		const int sy = horizontal < 0 ? 49 : horizontal > 0 ? 98 : 0;
		putimagePNG(cx - VISUAL_W / 2, cy - VISUAL_H / 2, heroWidth, heroHeight,
			&hero, row * heroWidth, sy, VISUAL_W, VISUAL_H);
	}
	if (focused || pendingHit) {
		const auto oldFill = getfillcolor();
		setfillcolor(RED);
		solidcircle(cx, cy, pendingHit ? 9 : 4);
		setfillcolor(WHITE);
		solidcircle(cx, cy, std::lround(StageConfig::kPlayerHitHalfSize));
		setfillcolor(oldFill);
	}
	if (th2 - th1 > IntervalFramesFromMs(80)) {
		row = (row + 1) % frame;
		th1 = th2;
	}
}

void Hero::resetControl() {
	horizontal = 0;
	focused = false;
	th1 = th2 = 0;
	invincible = false;
	invincibleEnd = 0;
}

// 移动，边界检测
void Hero::move() {
	move(th2); // 兼容旧调用点；无帧参数时沿用上一次记录的帧号
}

void Hero::move(std::int64_t frameNow) {
	using namespace StageConfig;
	th2 = frameNow;
	if (invincible && frameNow > invincibleEnd) {
		invincible = false;
	}
	const auto held = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
	const bool left = held(VK_LEFT), right = held(VK_RIGHT);
	const bool up = held(VK_UP), down = held(VK_DOWN);
	focused = held(VK_SHIFT);
	// 0x4250b0：组合方向先选左、上，单独上下同时按时向下。
	horizontal = left ? -1 : int(right);
	int vertical = up ? -1 : int(down);
	if (!horizontal && down) vertical = 1;
	const auto speed = focused ? kPlayerSlow : kPlayerFast;
	const float step = Pixels(horizontal && vertical ? speed.diagonal : speed.straight);
	x = std::clamp(x + horizontal * step, ScreenX(kPlayerMin.x), ScreenX(kPlayerMax.x));
	y = std::clamp(y + vertical * step, ScreenY(kPlayerMin.y), ScreenY(kPlayerMax.y));
}

void Hero::hit(std::int64_t frameNow) {
	if (invincible) return; 
	lives--;

	x = StageConfig::ScreenX(StageConfig::kPlayerStart.x);
	y = StageConfig::ScreenY(StageConfig::kPlayerStart.y);
	invincible = true;
	invincibleEnd = frameNow + FramesFromMs(3000) - 1;

	// 如果残机耗尽，标记为死亡
	if (lives < 0) {
		alive = false;
	}
}

bool Hero::tryUseBomb() {
	if (bombCount > 0) {
		bombCount--;
		return true;
	}
	return false;
}

void Hero::addBomb(int b) {
	bombCount += b;
	if (bombCount > maxBomb) bombCount = maxBomb;
}

void Hero::addPower(int p) {
	power += p;
	if (power > 128) power = 128; 
}

void Hero::addScore(int s) {
	score += s;
}

