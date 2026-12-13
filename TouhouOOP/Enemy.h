#pragma once
#pragma execution_character_set("utf-8")
#include "Role.h"
#include "FrameClock.h"
#include "Bullet.h"
#include <cstdint>
#include <map>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

enum class eType : int {
	normal = 0,
	elf = 1,
	boss = 2
};

// 供移动策略与弹幕调度共享的通用运动状态。
enum class MotionState {
	ENTERING,
	MOVING,
	HOLDING,
	EXITING
};

class Enemy;
class BossController;
struct BossPhase;
class Spellcard;

// 定义移动策略函数签名：接收 自身指针 和 存活时间(ms)
using MoveStrategy = std::function<void(Enemy*, int)>;

class Enemy : public Role {

	static const int normalWidth;
	static const int normalHeight;
	static const int elfWidth;
	static const int elfHeight;
	static const int bossWidth;
	static const int bossHeight;
	static IMAGE img;
	static IMAGE sanae;
	static bool resLoaded;
	int actionState;
	
	std::int64_t te1, te2;
	IMAGE enemy1, Elf;	
	static IMAGE imgSpellCircle;
	float spellAngle = 0.0f;
	std::unique_ptr<BossController> bossController;
	std::uint32_t strategyVersion = 0;

protected:

	float enemyX;
	float enemyY;
	float vx, vy;

public:

	MoveStrategy mover; 
	std::int64_t birthFrame; 
	eType type;
	static const int bossFrameW = 64; 
	static const int bossFrameH = 85; 
	int texWidth;
	int texHeight;
	int moveCount;
	MotionState motionState;
	int motionSegment;
	int bossSlot = -1;
	bool invulnerable = false;
	int exitingFrames = 0;
	Enemy(float _x = 0, float _y = 0, int _hp = 1);
	static void loadResources();

	int col, frame, row, sx, sy;
	int width, height;
	int maxHp;
	
	static std::map<eType, float> speedMap; 
	std::vector<BarrageTask> tasks;

	void draw() override;
	virtual void move() override;
		// 带逻辑帧参数的入口：战斗主循环调用这个，move() 只是它的无参转发。
		void move(std::int64_t frame);
	~Enemy() override;
	void configureBossPhases(std::vector<BossPhase> phases,
		std::function<void(float, float, int)> onPhaseEvent = {},
		Spellcard* spellcard = nullptr);
	bool hasBossController() const { return static_cast<bool>(bossController); }
	bool isSpellCardState() const;
	int getSpellID() const;
	int getPhaseMaxHp() const;
	int getPhaseTimeLeft() const;
	int getPhaseTimeLeftFrames() const;
	int getCurrentPhaseIndex() const;
	void InitRound();
	bool checkEnemyClear();
	bool isFire() const { return fire; }
	bool isAlive() const { return alive; }
	void setStrategy(MoveStrategy ms) {
		mover = std::move(ms);
		++strategyVersion;
	}
	std::uint32_t getStrategyVersion() const { return strategyVersion; }

	void AddTask(BarrageTask task) { tasks.push_back(task); }
	void ClearTasks() {	tasks.clear(); }
	std::vector<BarrageTask>& GetTasks() { return tasks; }

	friend int getEnemyWidth(Enemy& e);
	friend int getEnemyHeight(Enemy& e);
	float getEnemyX() const { return enemyX; }

	void setVx(float _vx) { vx = _vx; };	
	void setVy(float _vy) { vy = _vy; };
	void setAction(int state) {
        if (actionState != state) te1 = te2;
        actionState = state;
    }
};

