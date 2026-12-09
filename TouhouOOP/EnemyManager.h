#pragma once
#pragma execution_character_set("utf-8")
#include "Enemy.h"
#include "Bullet.h"
#include "Boss.h"
#include "Movement.h"
#include <cstdint>
#include <functional>
#include <vector>

// 一条独立的敌人生成指令；运行时会为它创建独立 Enemy 和脚本状态。
struct EnemySpawnDef {
	std::uint64_t delayFrames = 0;       // 相对 StageEvent 的出生延迟
	int hp = 1;                          // 初始生命值
	eType type = eType::normal;          // normal、elf 或 boss
	float startX = 0, startY = 0;        // 出生坐标
	MoveStrategy moveLogic;              // 此实例专属的移动脚本
	std::vector<BarrageTask> initTasks;  // 此实例专属的发射器配置
	std::vector<BossPhase> bossPhases;   // Boss 阶段脚本；普通敌人留空
	BossPhaseEvent onBossEvent;          // Boss 阶段特效/音效回调
};

// 一次关卡事件可以同时安排多个配置不同的敌人实例。
struct SpawnWaveDef {
	std::vector<EnemySpawnDef> members;
};

// 将毫秒换算为 60Hz 游戏逻辑帧，向上取整。
// 例如 500ms 会换算为 30 帧。
constexpr std::uint64_t GameFramesFromMilliseconds(std::uint64_t milliseconds) {
	return (milliseconds * 60 + 999) / 1000;
}

class EnemyManager {
private:
	// 每个成员独立排程，避免一组敌人共用计数器或控制配置。
	struct PendingEnemySpawn {
		EnemySpawnDef definition;
		std::uint64_t spawnFrame = 0;
	};

	std::vector<Enemy*> enemyList; // 已创建并由 EnemyManager 负责释放的敌人
	std::vector<PendingEnemySpawn> pendingEnemySpawns;
	unsigned int aliveEnemy; // 旧统计字段；清场判定使用容器状态，不依赖此计数
	void updateSpawns(std::uint64_t worldFrame);

public:
	EnemyManager();
	~EnemyManager();

	void scheduleSpawnWave(const SpawnWaveDef& wave, std::uint64_t worldFrame);
	void createEnemy(const EnemySpawnDef& definition, std::int64_t frame);
	void moveEnemy(std::uint64_t worldFrame);
	void InitRound();
	bool checkEnemyClear();
	void clearEnemy();
	void retreatNonBossEnemies(std::int64_t frame);
	void drawAll(); 
	void outBound();

	std::vector<Enemy*>& getList() { return enemyList; }
	int getAliveEnemy() const { return aliveEnemy; }
	int getEnemyCount() const { return (int)enemyList.size(); }

	void clearList() {
		for (auto enemy : enemyList) {
			delete enemy;
		}
		enemyList.clear();
		pendingEnemySpawns.clear();
	}

	void addEnemy(Enemy* newEnemy) {
		if (newEnemy != nullptr) enemyList.push_back(newEnemy);
	}

	struct DropReq {
		float x, y;
		int count; 
	};
	std::vector<DropReq> dropQueue;
	std::vector<DropReq> popDrops() {
		std::vector<DropReq> res = dropQueue;
		dropQueue.clear();
		return res;
	}
};
