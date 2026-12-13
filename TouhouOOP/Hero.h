#pragma once
#include "Role.h"
#include "Audio.h"
#include "FrameClock.h"

class Hero : public Role {

	int row;
	static const int heroWidth;
	static const int heroHeight;
	int frame;
	int horizontal = 0;
	bool focused = false;
	std::int64_t th1, th2;

	int lives;
	int power;
	static long long score;	

	int bombCount;
	int maxBomb;

public:

	int JudgeR = 6; // 训练环境的圆形判定半径
	bool invincible;
	std::int64_t invincibleEnd;

	Hero(float _x = Right / 2 - heroWidth / 2, float _y = HEIGHT / 4 * 3 + TopEdge);

	IMAGE hero;

	void draw() override;
	void draw(std::int64_t frame, bool pendingHit = false);
	void move() override;
	void move(std::int64_t frame);
	void resetControl();

	void hit(std::int64_t frame);
	void addPower(int p);
	static void addScore(int s);
	bool tryUseBomb();
	void addBomb(int b);

	bool isInvincible() const { return invincible; }
	bool isAlive() const { return alive; }
	int getPower() const { return power; }
	int getLives() const { return lives; }
	int getBombs() const { return bombCount; }
	long long getScore() const { return score; }
	static int getWidth() { return heroWidth; }
	static int getHeight() { return heroHeight; }
};
