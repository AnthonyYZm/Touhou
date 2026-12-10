#pragma execution_character_set("utf-8")
#include "EnemyManager.h"
#include <utility>

EnemyManager::EnemyManager() {
	aliveEnemy = 0;
	bosses.fill(nullptr);
}

EnemyManager::~EnemyManager() {
	for (auto* e : enemyList) delete e;
	enemyList.clear();
	bosses.fill(nullptr);
}


void EnemyManager::scheduleSpawnWave(
	const SpawnWaveDef& wave,
	std::uint64_t worldFrame,
	bool suppressNormalSpawns) {
	const bool suppressed = (suppressNormalSpawns || isBossPresent()) && !wave.ignoreSuppress;
	for (const EnemySpawnDef& member : wave.members) {
		if (suppressed && member.type != eType::boss) continue;
		pendingEnemySpawns.push_back({ member, worldFrame + member.delayFrames, wave.ignoreSuppress });
	}
}

void EnemyManager::updateSpawns(std::uint64_t worldFrame, bool suppressNormalSpawns) {
	for (auto it = pendingEnemySpawns.begin(); it != pendingEnemySpawns.end();) {
		if (worldFrame < it->spawnFrame) {
			++it;
			continue;
		}

		const bool suppressed = (suppressNormalSpawns || isBossPresent()) && !it->ignoreSuppress;
		if (it->definition.type == eType::boss || !suppressed) {
			createEnemy(it->definition, static_cast<std::int64_t>(worldFrame));
		}
		it = pendingEnemySpawns.erase(it);
	}
}

Enemy* EnemyManager::getBoss(int slot) const {
	if (slot < 0 || slot >= kMaxBossSlots) return nullptr;
	return bosses[slot];
}

bool EnemyManager::isBossPresent() const {
	for (const Enemy* boss : bosses) {
		if (boss != nullptr && boss->isAlive()) return true;
	}
	return false;
}

bool EnemyManager::isBossDefeated(int slot) const {
	if (slot < 0 || slot >= kMaxBossSlots) return true;
	if (bosses[slot] != nullptr && bosses[slot]->isAlive()) return false;
	for (const PendingEnemySpawn& pending : pendingEnemySpawns) {
		if (pending.definition.type != eType::boss) continue;
		const int pendingSlot = (pending.definition.bossSlot >= 0 && pending.definition.bossSlot < kMaxBossSlots)
			? pending.definition.bossSlot
			: 0;
		if (pendingSlot == slot) return false;
	}
	return true;
}

void EnemyManager::unregisterBoss(const Enemy* enemy) {
	if (enemy == nullptr) return;
	for (Enemy*& slotPtr : bosses) {
		if (slotPtr == enemy) slotPtr = nullptr;
	}
}

void EnemyManager::setExitingReclaimFrames(int frames) {
	exitingReclaimFrames = (frames < 1) ? 1 : frames;
}

void EnemyManager::pruneDeadEnemies() {
	for (auto it = enemyList.begin(); it != enemyList.end();) {
		Enemy* e = *it;
		if (e == nullptr || !e->isAlive()) {
			if (e != nullptr) {
				unregisterBoss(e);
				delete e;
			}
			it = enemyList.erase(it);
		}
		else {
			++it;
		}
	}
}


// 清场判定同时检查已生成敌人和仍在生成中的组。
// 否则可能在一组尚未刷完时错误地认为场上已经清空。
bool EnemyManager::checkEnemyClear() {
	return enemyList.empty() && pendingEnemySpawns.empty();
}

void EnemyManager::retreatNonBossEnemies(std::int64_t frame) {
	for (Enemy* enemy : enemyList) {
		if (enemy == nullptr || !enemy->isAlive() || enemy->type == eType::boss) continue;
		const float startX = enemy->x; // 退场开始时固定的水平位置
		const float startY = enemy->y; // 退场开始时的位置
		// 退场开始时的敌人年龄（毫秒）。移动策略仍以毫秒为参数。
		const int exitStartMs = (enemy->birthFrame < 0) ? 0 : MsFromFrames(frame - enemy->birthFrame);
		enemy->setStrategy([startX, startY, exitStartMs](Enemy* target, int elapsedMs) {
			const int relativeMs = elapsedMs > exitStartMs ? elapsedMs - exitStartMs : 0; // 进入退场后的时间
			const float elapsedSeconds = relativeMs * 0.001f; // 转为秒以计算离场距离
			target->x = startX;
			target->y = startY - 360.0f * elapsedSeconds;
			target->motionState = MotionState::EXITING;
			target->motionSegment = 0;
			target->fire = false;
		});
	}
}

void EnemyManager::createEnemy(const EnemySpawnDef& definition, std::int64_t frame) {
	const int initialHp = definition.type == eType::boss && definition.hp <= 0
		? 2000 : definition.hp;
	Enemy* newEnemy = new Enemy(definition.startX, definition.startY, initialHp);
	newEnemy->type = definition.type;
	newEnemy->alive = true;
	newEnemy->birthFrame = frame;
	newEnemy->setStrategy(definition.moveLogic);
	for (BarrageTask task : definition.initTasks) {
		// 预置 lastTime，使第一次发射落在“出生帧 + startDelay”。
		// 有符号帧号，startDelay 小于 interval 时得到负值而不是下溢。
		task.lastTime = frame - task.interval + task.startDelay;
		task.lastBurstTime = -1;
		task.currentBurst = 0;
		task.groupId = -1;
		newEnemy->AddTask(task);
	}
	if (definition.type == eType::boss) {
		const int slot = (definition.bossSlot >= 0 && definition.bossSlot < kMaxBossSlots)
			? definition.bossSlot
			: 0;
		newEnemy->bossSlot = slot;
		bosses[slot] = newEnemy;
		if (!definition.bossPhases.empty()) {
			newEnemy->configureBossPhases(definition.bossPhases, definition.onBossEvent, definition.spellcard);
		}
	}
	enemyList.push_back(newEnemy);
	aliveEnemy++;
}

void EnemyManager::moveEnemy(std::uint64_t worldFrame, bool suppressNormalSpawns) {
	updateSpawns(worldFrame, suppressNormalSpawns);
	for (auto it = enemyList.begin(); it != enemyList.end(); ++it) {
		Enemy* e = *it;
		if (e == nullptr) continue;
		if (e->isAlive()) {
			e->move(static_cast<std::int64_t>(worldFrame));
			if (e->isAlive() && e->type != eType::boss) {
				if (e->motionState == MotionState::EXITING) {
					++e->exitingFrames;
					if (e->exitingFrames >= exitingReclaimFrames) {
						e->alive = false;
					}
				}
				else {
					e->exitingFrames = 0;
				}
			}
		}
	}
}

void EnemyManager::outBound() {
	for (auto it = enemyList.begin(); it != enemyList.end(); ) {
		Enemy* e = *it;
		if (e == nullptr) {
			it = enemyList.erase(it);
			continue;
		}
		// 敌人的坐标使用游戏区域坐标，而不是窗口原点坐标。
		bool isOut = (e->y > Bottom + 100 || e->x < LeftEdge - 150 ||
			e->x > LeftEdge + WIDTH + 150 || e->y < TopEdge - 300);
		bool exitExpired = (e->motionState == MotionState::EXITING && e->exitingFrames >= exitingReclaimFrames);
		if (e->type != eType::boss && (isOut || exitExpired)) {
			delete e;
			it = enemyList.erase(it);
			continue;
		}
		++it;
	}
}

void EnemyManager::drawAll() {
	for (auto it = enemyList.begin(); it != enemyList.end(); ) {
		Enemy* e = *it;
		if (!e->isAlive()) {
			++it;
			continue;
		}
		if (e->type == eType::normal) {
			e->sx = (int)(e->row * 32.5f);
			e->sy = 322;
			e->frame = 4;
		}
		else if (e->type == eType::elf) {
			e->sx = e->row * 64;
			e->sy = 454;
			e->frame = 5;
		}
		e->texWidth = getEnemyWidth(*e);
		e->texHeight = getEnemyHeight(*e);
		e->width = (int)(e->texWidth * 1.5);
		e->height = (int)(e->texHeight * 1.5);
		e->draw();
		++it;	
	}
}

void EnemyManager::clearEnemy() {
	for (auto* e : enemyList) {
		delete e;
	}
	enemyList.clear();
	pendingEnemySpawns.clear();
	bosses.fill(nullptr);
}

void EnemyManager::InitRound() {
	aliveEnemy = 0;
	clearEnemy();
}
