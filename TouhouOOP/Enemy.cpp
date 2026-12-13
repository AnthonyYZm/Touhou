#pragma execution_character_set("utf-8")
#include "Enemy.h"
#include "Boss.h"
#include "StageConfig.h"

#include <utility>

int const Enemy::normalWidth = 32;
int const Enemy::normalHeight = 27;
int const Enemy::elfWidth = 64;
int const Enemy::elfHeight = 50;
int const Enemy::bossWidth = 64;
int const Enemy::bossHeight = 64;
IMAGE Enemy::img;
bool Enemy::resLoaded = false;
IMAGE Enemy::sanae;
IMAGE Enemy::imgSpellCircle;

int getEnemyWidth(Enemy& e) {
    if (e.type == eType::normal) return Enemy::normalWidth;
    else if (e.type == eType::elf) return Enemy::elfWidth;
	else if (e.type == eType::boss) return Enemy::bossWidth;
	else return 0;  
}

int getEnemyHeight(Enemy& e) {
    if (e.type == eType::normal) return Enemy::normalHeight;
    else if (e.type == eType::elf) return Enemy::elfHeight;
    else if (e.type == eType::boss) return Enemy::bossHeight;
	else return 0;
}

std::map<eType, float> Enemy::speedMap = {
	{eType::normal, 4.5f},
	{eType::elf, 4.5f}
};

void Enemy::loadResources() {
	if (resLoaded) return;
	loadimage(&img, L"resource/enemy/enemy.png");
	loadimage(&sanae, StageConfig::kSanaeSprite);
	IMAGE atlas;
	loadimage(&atlas, L"resource/barrage/etama2.png");
	IMAGE* previous = GetWorkingImage();
	SetWorkingImage(&atlas);
	getimage(&imgSpellCircle, 128, 80, 128, 128);
	SetWorkingImage(previous);
	resLoaded = true;
}

Enemy::Enemy(float _x, float _y, int _hp) : Role(_x, _y, _hp) {
	loadResources();
    hp = (_hp > 0) ? _hp : 1;
	col = 0; frame = 0; row = 0;
	enemyX = 0; enemyY = 0;
    te1 = 0, te2 = 0;
    vx = 0.0f; vy = 0.0f;
    sx = 0; sy = 0;
    maxHp = _hp;
	fire = true;
	type = eType::normal;
    texWidth = 48;
    texHeight = 27;
    width = texWidth;
    height = texHeight;
	birthFrame = -1;
	mover = nullptr;	
	actionState = 0;
	moveCount = 0;
	motionState = MotionState::ENTERING;
	motionSegment = 0;
	bossSlot = -1;
	exitingFrames = 0;
	strategyVersion = 0;
	spellAngle = 0.0f;
}

Enemy::~Enemy() = default;

void Enemy::configureBossPhases(std::vector<BossPhase> phases,
	std::function<void(float, float, int)> onPhaseEvent,
	Spellcard* spellcard) {
	type = eType::boss;
	frame = 5;
	bossController = std::make_unique<BossController>(std::move(phases), std::move(onPhaseEvent), spellcard);
}

bool Enemy::isSpellCardState() const {
	return bossController && bossController->isSpellCardState();
}

int Enemy::getSpellID() const {
	return bossController ? bossController->getSpellID() : -1;
}

int Enemy::getPhaseMaxHp() const {
	return bossController ? bossController->getPhaseMaxHp() : maxHp;
}

int Enemy::getPhaseTimeLeft() const {
	return bossController ? bossController->getPhaseTimeLeft() : 0;
}

int Enemy::getPhaseTimeLeftFrames() const {
	return bossController ? bossController->getPhaseTimeLeftFrames() : 0;
}

int Enemy::getCurrentPhaseIndex() const {
	return bossController ? bossController->getCurrentPhaseIndex() : -1;
}

void Enemy::draw() {

    if (!alive) return;

    // 魔法阵
    if (this->type == eType::boss) {
        spellAngle += 6.0f;
        if (spellAngle >= 360.0f) spellAngle -= 360.0f;
        HDC hDC = GetImageHDC(NULL);
        int savedDC = SaveDC(hDC);
        IntersectClipRect(hDC, LeftEdge, TopEdge, Right, Bottom);
        SetGraphicsMode(hDC, GM_ADVANCED);

        XFORM xForm;
        float rad = spellAngle * PI / 180.0f;
        float cosA = cos(rad);
        float sinA = sin(rad);
        float scale = 3.0f;
        // 旋转矩阵
        xForm.eM11 = cosA * scale;
        xForm.eM12 = sinA * scale;
        xForm.eM21 = -sinA * scale;
        xForm.eM22 = cosA * scale;
        // 平移矩阵 
        xForm.eDx = (float)x;
        xForm.eDy = (float)y;
        SetWorldTransform(hDC, &xForm);
        HDC hSrc = GetImageHDC(&imgSpellCircle);
        BLENDFUNCTION bf = { AC_SRC_OVER, 0, 128, AC_SRC_ALPHA };

        AlphaBlend(hDC,
            -64, -64, 128, 128,   // 目标位置 (相对于旋转中心)
            hSrc,
            0, 0, 128, 128,       // 源图片区域
            bf
        );
        RestoreDC(hDC, savedDC);
    }
   
    IMAGE* currentImg = &img;
    if (type == eType::boss) {
        currentImg = &sanae;
        // stgenm05.anm 0 待机，1/2 移动，5 施法。施法帧高 80，向上偏移 8。
        const int age = static_cast<int>(te2 - te1);
        const bool cast = actionState == 2;
        texWidth = bossWidth;
        texHeight = cast ? 80 : bossHeight;
        sx = (actionState == 0 ? (age / 7) % 4 : (std::min)(age / 4, cast ? 2 : 3)) * texWidth;
        sy = actionState * 64;
        width = static_cast<int>(std::round(StageConfig::Pixels(static_cast<float>(texWidth))));
        height = static_cast<int>(std::round(StageConfig::Pixels(static_cast<float>(texHeight))));
    }
    int drawX = (int)(x - width / 2.0f);
    int drawY = (int)(y - height / 2.0f);
    if (type == eType::boss && actionState == 2) drawY -= (int)StageConfig::Pixels(8);
    putimagePNG(drawX, drawY, texWidth, texHeight, currentImg, sx, sy, width, height);

    if (type != eType::boss && te2 - te1 > IntervalFramesFromMs(80)) {
        int maxF = (frame == 0) ? 4 : frame; 
        row = (row + 1) % maxF;
        te1 = te2;
    }
}

void Enemy::move() {
	move(0);
}

void Enemy::move(std::int64_t frame) {
	if (!alive) return;
	if (birthFrame < 0) birthFrame = frame;
	te2 = frame; // 供 draw() 的精灵帧计时使用
	if (bossController) {
		bossController->update(*this, frame);
		return;
	}
	// 移动策略仍以毫秒为参数（见 Movement.h），这里只在边界换算回去。
	const int ageMs = MsFromFrames(frame - birthFrame);
	if (mover) {
		mover(this, ageMs);
	}
	else {
		y += 2.0f;
	}
}





