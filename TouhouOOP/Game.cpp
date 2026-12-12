#include "Game.h"
#include <chrono>
#include <cstdio>
#include <thread>
#include <mmsystem.h>
#include <iostream>
#include <utility>
#pragma comment(lib, "winmm.lib")


int Game::bulletLevel = 1;
AudioManager Game::Audio;
EffectManager Game::Effects;
Spellcard Game::Spell;
ScreenEffect Game::Screen;
BackgroundManager Game::BG;

Game::Game() {

	SetConsoleOutputCP(CP_UTF8);

	enemyFire = false;
	bulletLevel = 1;
	isSpellActive = false;
	spellAngle = 0.0f;
	spellRadius = 10.0f;
	Audio.init();
	Effects.init();
	Spell.init();
	Spell.SetBonusCallback([](int pts) { Hero::addScore(pts); });
	BG.init();

	// 初始化状态为主菜单
	currentState = GameState::MAIN_MENU;

	// 初始化 AI 控制器为空指针
	aiController = nullptr;
	rlTrainingServer = nullptr;
}


Game::~Game() {
	ClearSpellBarrages();

	// 清理 AI 控制器
	if (aiController) {
		delete aiController;
		aiController = nullptr;
	}

	if (rlTrainingServer) {
		delete rlTrainingServer;
		rlTrainingServer = nullptr;
	}

	if (aiProcessHandle != NULL) {
		TerminateProcess(aiProcessHandle, 0);
		CloseHandle(aiProcessHandle);
		aiProcessHandle = NULL;
	}
}

void Game::Touhou() {
	initgraph(screenWidth, screenHeight);
	adjustWindow();
	setbkcolor(WHITE);
	BeginBatchDraw();

	// 创建离屏缓冲区（固定游戏分辨率）
	HDC easxDC = GetImageHDC();
	offDC  = CreateCompatibleDC(easxDC);
	offBmp = CreateCompatibleBitmap(easxDC, screenWidth, screenHeight);
	offOld = (HBITMAP)SelectObject(offDC, offBmp);

	// 图形环境就绪后再预热弹幕池：构造函数会加载子弹纹理，必须在 initgraph 之后。
	// 放在这里只执行一次，避免在 Boss 换阶段或刷波时触发分配尖峰。
	Barr.warmPool(512);

	using clock = std::chrono::high_resolution_clock;
	auto elapsedMs = [](clock::time_point a, clock::time_point b) -> double {
		return std::chrono::duration<double, std::milli>(b - a).count();
	};
	constexpr auto TARGET_FRAME_TIME = std::chrono::microseconds(1000000 / 60);
	constexpr auto SLEEP_THRESHOLD = std::chrono::microseconds(2000);
	constexpr auto FPS_REPORT_INTERVAL = std::chrono::milliseconds(500);

	auto fpsWindowStart = clock::now();
	std::printf("[FPS] Console FPS monitor enabled (press F3 to toggle)\n");
	std::fflush(stdout);

	timeBeginPeriod(1);
	while (IsWindow(GetHWnd())) {
		const auto frameStart = clock::now();
		cleardevice();

		// F3 边沿触发切换控制台帧率打印
		const bool f3Down = (GetAsyncKeyState(VK_F3) & 0x8000) != 0;
		if (f3Down && !frameStats.f3Pressed) {
			frameStats.enabled = !frameStats.enabled;
			std::printf("[FPS] Console FPS monitor %s\n", frameStats.enabled ? "enabled" : "disabled");
			std::fflush(stdout);
		}
		frameStats.f3Pressed = f3Down;

		double bgMs = 0.0;
		double fxMs = 0.0;
		frameStats.lastBarrMs = 0.0;
		frameStats.lastEnemyMs = 0.0;

		// 根据当前状态执行不同逻辑
		switch (currentState) {
		case GameState::MAIN_MENU:
			HandleMenuInput();
			DrawMainMenu();
			break;

		case GameState::NORMAL_PLAY:
		{
			const auto tBg0 = clock::now();
			BG.update();
			BG.draw();
			const auto tBg1 = clock::now();
			bgMs = elapsedMs(tBg0, tBg1);

			const auto tFx0 = clock::now();
			Effects.drawGroup(EFFECT_GROUP_BELOW_ENEMIES);
			const auto tFx1 = clock::now();

			HandleRound();

			const auto tFx2 = clock::now();
			Effects.drawGroup(EFFECT_GROUP_BELOW_BULLETS);
			Effects.drawGroup(EFFECT_GROUP_TOP);
			Spell.draw();
			const auto tFx3 = clock::now();
			fxMs = elapsedMs(tFx0, tFx1) + elapsedMs(tFx2, tFx3);

			HeroControl();
			Bullets();
			drawUI();
			break;
		}

		case GameState::AI_DEMO:
			HandleAIDemo();
			break;

		case GameState::RL_TRAINING:
			HandleRLTraining();
			break;
		}

		// 最后一步应用全屏演出（震屏偏移 + 淡入淡出/闪白），再刷到窗口
		const auto tPresent0 = clock::now();
		presentScaled();
		const auto tPresent1 = clock::now();
		const double presentMs = elapsedMs(tPresent0, tPresent1);
		const double workMs = elapsedMs(frameStart, tPresent1);

		++frameStats.frames;
		frameStats.sumWorkMs += workMs;
		if (workMs > frameStats.maxWorkMs) frameStats.maxWorkMs = workMs;
		frameStats.sumBgMs += bgMs;
		frameStats.sumBarrMs += frameStats.lastBarrMs;
		frameStats.sumEnemyMs += frameStats.lastEnemyMs;
		frameStats.sumFxMs += fxMs;
		frameStats.sumPresentMs += presentMs;

		const auto windowElapsed = clock::now() - fpsWindowStart;
		if (windowElapsed >= FPS_REPORT_INTERVAL) {
			const double sec = std::chrono::duration<double>(windowElapsed).count();
			if (frameStats.enabled && sec > 0.0 && frameStats.frames > 0) {
				const double fps = static_cast<double>(frameStats.frames) / sec;
				const double invN = 1.0 / static_cast<double>(frameStats.frames);
				std::printf(
					"[FPS] %.1f | work avg=%.2fms max=%.2fms (bg=%.2f barr=%.2f enemy=%.2f fx=%.2f present=%.2f) | barr=%d enemy=%d eff=%d\n",
					fps,
					frameStats.sumWorkMs * invN,
					frameStats.maxWorkMs,
					frameStats.sumBgMs * invN,
					frameStats.sumBarrMs * invN,
					frameStats.sumEnemyMs * invN,
					frameStats.sumFxMs * invN,
					frameStats.sumPresentMs * invN,
					Barr.getBarrageCount(),
					E.getEnemyCount(),
					Effects.activeEffectCount());
				std::fflush(stdout);
			}
			frameStats.frames = 0;
			frameStats.sumWorkMs = 0.0;
			frameStats.maxWorkMs = 0.0;
			frameStats.sumBgMs = 0.0;
			frameStats.sumBarrMs = 0.0;
			frameStats.sumEnemyMs = 0.0;
			frameStats.sumFxMs = 0.0;
			frameStats.sumPresentMs = 0.0;
			fpsWindowStart = clock::now();
		}

		while (true) {
			const auto now = clock::now();
			const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(now - frameStart);
			const auto remain = TARGET_FRAME_TIME - elapsed;
			if (remain <= std::chrono::microseconds(0)) break;
			if (remain > SLEEP_THRESHOLD) {
				Sleep(1);
			}
			else {
				break;
			}
		}

		while (std::chrono::duration_cast<std::chrono::microseconds>(clock::now() - frameStart) < TARGET_FRAME_TIME) {
			std::this_thread::yield();
		}
	}
	timeEndPeriod(1);

	// 释放离屏缓冲区
	SelectObject(offDC, offOld);
	DeleteObject(offBmp);
	DeleteDC(offDC);
	offDC = nullptr; offBmp = nullptr; offOld = nullptr;

	EndBatchDraw();
	closegraph();
}

void Game::presentScaled() {
	// 震屏只平移最终输出缓冲，不修改任何游戏对象的碰撞或逻辑坐标。
	const int sx = Screen.GetShakeOffsetX();
	const int sy = Screen.GetShakeOffsetY();
	if ((sx != 0 || sy != 0) && offDC != nullptr) {
		HDC easxDC = GetImageHDC(NULL);
		if (easxDC != nullptr) {
			BitBlt(offDC, 0, 0, screenWidth, screenHeight, easxDC, 0, 0, SRCCOPY);
			PatBlt(easxDC, 0, 0, screenWidth, screenHeight, BLACKNESS);
			BitBlt(easxDC, sx, sy, screenWidth, screenHeight, offDC, 0, 0, SRCCOPY);
		}
	}
	Screen.DrawOverlays();
	FlushBatchDraw();
}

void Game::HandleRound() {
	// 先处理当前时间点到期的关卡事件。

	stageTimeline.Tick(
		[this]() {
			return E.checkEnemyClear(); // WaitForEnemiesClear 使用的条件
		},
		[this](int bossSlot) {
			return E.isBossDefeated(bossSlot); // WaitForBossDefeat 使用的条件
		},
		[this](const StageEvent& event) {
			switch (event.type) {
			case StageEventType::SpawnWave:
				for (const EnemySpawnDef& member : event.spawnWave.members) {
					if (member.type == eType::boss) {
						Screen.StartShake(30, 8.0f, 0.0f);
						break;
					}
				}
				E.scheduleSpawnWave(event.spawnWave, worldFrame, stageTimeline.IsSpawnsSuppressed());
				break;

			case StageEventType::RetreatNonBossEnemies:
				// 让现存非 Boss 敌人停止攻击并进入离场移动。
				E.retreatNonBossEnemies(static_cast<std::int64_t>(worldFrame));
				break;

			case StageEventType::WaitForEnemiesClear:
			case StageEventType::WaitForBossDefeat:
			case StageEventType::PublishEvent:
			case StageEventType::WaitForEvent:
			case StageEventType::SuppressSpawns:
				// 这些事件由 StageTimeline 自己检查并处理。
				break;
			}
		});

	// 每个游戏世界帧仍持续更新战斗对象。
	using clock = std::chrono::high_resolution_clock;
	const auto tBarr0 = clock::now();
	Barrages();
	const auto tBarr1 = clock::now();
	Enemies(worldFrame);
	const auto tEnemy1 = clock::now();
	frameStats.lastBarrMs = std::chrono::duration<double, std::milli>(tBarr1 - tBarr0).count();
	frameStats.lastEnemyMs = std::chrono::duration<double, std::milli>(tEnemy1 - tBarr1).count();

	UpdateItems();
	UpdateSpellCard();
	CheckCollision();
	updateBoss();
	handleBGM();
	Effects.update(static_cast<std::int64_t>(worldFrame));
	Spell.update();
	Screen.update();

	++worldFrame; // 推进世界逻辑时间
}

void Game::handleBGM() {
	bool isBossAlive = false;
	for (auto* e : E.getList()) {
		if (e == nullptr) continue;
		if (e->type == eType::boss && e->isAlive()) {
			isBossAlive = true;
			break;
		}
	}
	if (isBossAlive) {
		Game::Audio.playBGM(L"bgm_sanae");
	}
	else {
		Game::Audio.playBGM(L"bgm_stage1");

	}
}

StageConfig::StageHooks Game::makeStageHooks() {
	StageConfig::StageHooks hooks;
	hooks.spellcard = &Spell;
	hooks.onBossEvent = [this](float x, float y, int id) {
		if (id == kBossEventSpellStart) {
			Audio.play(L"spell");
			Screen.StartFlash(10, 100.0f);
			BG.setMode(BGMode::BOSS_SPELL);
			Barr.cancelBarrage();
		}
		else if (id == kBossEventPhaseClear) {
			Audio.play(L"damage");
			Effects.spawn(EffectId::Explosion, x, y);
			BG.setMode(BGMode::NORMAL);
			E.dropQueue.push_back({ x, y, 10 });
			Barr.cancelBarrage();
		}
		else if (id == kBossEventDefeated) {
			stageTimeline.PublishEvent(StageConfig::kEventSanaeDefeated);
			Audio.play(L"break");
			Screen.StartShake(36, 10.0f, 0.0f);
			Screen.StartFlash(16, 160.0f);
			Hero::addScore(10000);
		}
	};
	return hooks;
}

void Game::InitNormalLevels() {
	stageTimeline.Load(StageConfig::BuildNormalStage(makeStageHooks()));
}

void Game::InitAILevel() {
	stageTimeline.Load(StageConfig::BuildAIStage(makeStageHooks()));
}

void Game::HeroControl() {
	Hero.draw(static_cast<std::int64_t>(worldFrame));
	Hero.move(static_cast<std::int64_t>(worldFrame));

	static bool xPressed = false;
	if (GetAsyncKeyState('X') & 0x8000) {
		if (!xPressed) {
			if (Hero.tryUseBomb()) {
				CastSpellCard();
			}
			xPressed = true;
		}
	}
	else {
		xPressed = false;
	}
}

void Game::Bullets() {

	if (GetAsyncKeyState('Z') & 0x8000) { B.setFire(true); }

	// AI 开火
	if (Hero.fire) { B.setFire(true); }
	B.createBullet(&Hero, bulletLevel, E.getList());
}

// 每帧调度所有敌人的弹幕任务。
//
// 一个任务 = 一份弹型 + 一套节拍。这里只负责节拍：判断这一帧该不该开火、
// 从哪个点开火、开火前累计角度要不要推进。打出什么形状完全由 ShotPattern
// 决定，所以新增一种弹幕只要往 BulletPatterns 里加一个工厂，本函数不必改动。
void Game::Barrages() {
	const std::int64_t now = static_cast<std::int64_t>(worldFrame);

	for (Enemy* en : E.getList()) {
		if (en == nullptr || !en->isAlive() || !en->isFire()) continue;

		for (BarrageTask& task : en->GetTasks()) {
			if (!task.pattern) continue;
			if (task.lastTime == BarrageTask::kUnanchoredFrame) {
				task.lastTime = now - task.interval + task.startDelay;
			}
			if (task.requireHolding && en->motionState != MotionState::HOLDING) continue;
			if (task.requiredMotionSegment >= 0 && en->motionSegment != task.requiredMotionSegment) continue;

			bool fireNow = false;
			bool advanceBurst = true;

			// 摆头型任务把「扫射 / 停顿」做成两态：扫射态（currentBurst == 0）按
			// interval 连续开火，持续 burstInterval 后转入停顿；停顿持续
			// swingPauseMs 后回到扫射并翻转方向。这样同一组任务会来回扫，
			// 而不是单方向转圈。两态切换由这里独占，所以不参与下面的通用连发推进。
			if (task.swingPauseMs > 0) {
				advanceBurst = false;
				if (task.lastBurstTime < 0) {
					task.lastBurstTime = now;
					task.lastTime = now - task.interval;
				}
				if (task.currentBurst == 0) {
					if (now - task.lastTime >= task.interval) {
						task.lastTime = now;
						fireNow = true;
					}
					if (now - task.lastBurstTime >= task.burstInterval) {
						task.currentBurst = 1;
						task.lastBurstTime = now;
					}
				}
				else if (now - task.lastBurstTime >= FramesFromMs(task.swingPauseMs)) {
					task.currentBurst = 0;
					task.lastBurstTime = now;
					task.dir = -task.dir;
				}
			}
			else {
				if (task.currentBurst == 0) {
					if (now - task.lastTime >= task.interval) {
						task.lastTime = now;
						fireNow = true;
					}
				}
				// 连发：第一发之外的部分按 burstInterval 依次放出。
				else if (task.currentBurst < task.burstCount) {
					if (now - task.lastBurstTime >= task.burstInterval) fireNow = true;
				}
			}

			if (!fireNow) continue;

			// 发射点：以敌人中心为基准，必要时叠加任务自己的偏移。
			EmitContext ctx;
			ctx.centerX = en->x;
			ctx.centerY = en->y;
			ctx.x = en->x;
			ctx.y = en->y;
			if (task.anchorMode == EmitterAnchor::ENEMY_OFFSET) {
				ctx.x += static_cast<float>(task.offsetX);
				ctx.y += static_cast<float>(task.offsetY);
			}
			// 自机坐标只在开火这一刻取一次；弹型把它当快照存进子弹，之后不再追踪。
			ctx.aimX = Hero.x;
			ctx.aimY = Hero.y;
			ctx.burst = task.currentBurst;

			// 先推进累计角度再发射：关卡数据里给出的初值因此就是「第一发的朝向」。
			// headingBias 用于制造固定错位，headingJitter 用于打散多悬臂的规则空隙。
			if (task.omega != 0.0f || task.headingBias != 0.0f) {
				float step = task.omega + task.headingBias;
				if (task.headingJitter > 0.0f) {
					task.jitterState = task.jitterState * 1664525u + 1013904223u;
					const float unit = (float)((task.jitterState >> 8) & 0xFFFFu) / 65535.0f;
					step += (unit * 2.0f - 1.0f) * task.headingJitter;
				}
				task.currentAngle += step * task.dir;
			}
			ctx.heading = task.currentAngle;

			// 需要成组锁定的弹型（环形、星形）每轮连发分配一个新组号，组内所有
			// 子弹共用，直到整组离场才解锁。弹型自己声明要不要锁，关卡数据不用管。
			int group = -1;
			if (task.pattern->LocksGroup()) {
				if (task.groupId < 0 || task.currentBurst == 0) task.groupId = Barrage::AllocGroup();
				group = task.groupId;
			}

			Barr.SpawnPattern(*task.pattern, ctx, group);

			if (advanceBurst) {
				++task.currentBurst;
				task.lastBurstTime = now;
				if (task.currentBurst >= task.burstCount) task.currentBurst = 0;
			}
		}
	}
	Barr.update(now);
}

void Game::Enemies(std::uint64_t frame) {
	E.pruneDeadEnemies();
	E.moveEnemy(frame, stageTimeline.IsSpawnsSuppressed());
	E.drawAll();
	E.outBound();
}

void Game::UpdateItems() {
	// 生成新道具 (从 EnemyManager 获取掉落请求)
	auto drops = E.popDrops();
	for (auto& d : drops) {
		for (int i = 0; i < d.count; ++i) {
			// 随机撒开一点
			float offX = (rand() % 20) - 10.0f;
			float offY = (rand() % 20) - 10.0f;
			Item* it = new Item(d.x + offX, d.y + offY);
			items.push_back(it);
		}
	}

	// 移动与拾取
	float heroCx = Hero.x + Hero::getWidth() / 2;
	float heroCy = Hero.y + Hero::getHeight() / 2;

	for (auto it = items.begin(); it != items.end(); ) {
		Item* item = *it;

		// 磁力判断
		float dx = item->x - heroCx;
		float dy = item->y - heroCy;
		if (dx * dx + dy * dy < 100 * 100) item->setMagnet(true);

		// 磁力移动逻辑
		if (item->isMagnet()) {
			// 简单的飞向自机算法
			float dx = heroCx - item->x;
			float dy = heroCy - item->y;
			float angle = atan2(dy, dx);
			float speed = 8.0f; // 吸附速度
			item->x += speed * cos(angle);
			item->y += speed * sin(angle);
		}
		else {
			item->move(); // 普通移动
		}

		item->draw();

		// 拾取检测 
		if (checkCircleCollide(item->x + 8, item->y + 8, 8, heroCx, heroCy, 16)) { 
			Hero.addPower(1);
			delete item;
			it = items.erase(it);
			continue;
		}
		// 越界删除
		if (item->y > HEIGHT) {
			delete item;
			it = items.erase(it);
		}
		else {
			++it;
		}
	}
}

void Game::CheckCollision() {

	float heroR = (float)Hero.JudgeR - 1;
	float bulletR = 6.0f;
	float barrageR = 5.0f;
	auto& enemies = E.getList();
	auto& bullets = B.bulletList;

	// 子弹 vs 敌人 
	for (auto& b : bullets) {
		if (!b->isAlive()) continue;

		float bCx = b->x;
		float bCy = b->y;

		for (auto it = enemies.begin(); it != enemies.end(); ) {
			Enemy* enemy = *it;
			if (!enemy->isAlive()) { ++it; continue; }

			float eCx = enemy->x;
			float eCy = enemy->y;
			float enemyR = 15.0f;
			if (enemy->type == eType::elf) enemyR = 32.0f;
			else if (enemy->type == eType::boss) enemyR = 30.0f; // 大精灵18，小兵12
			// 粗筛 (性能优化) 
			// 如果 x 或 y 轴的投影距离超过半径之和，绝对不可能相撞
			float rSum = bulletR + enemyR;
			float dx = std::abs(bCx - eCx);
			float dy = std::abs(bCy - eCy);

			if (dx > rSum || dy > rSum) {
				++it;
				continue;
			}
			if (checkCircleCollide(bCx, bCy, bulletR, eCx, eCy, enemyR)) {
				enemy->hp--;
				b->alive = false; 
				// 死亡逻辑
				if (enemy->hp <= 0) {
					// Boss 
					if (enemy->type == eType::boss) {
						// 死亡
						if (!enemy->isAlive()) {
							Game::BG.setMode(BGMode::NORMAL);
							Game::Spell.End(false);
							Game::Audio.play(L"break");
							Game::Effects.spawn(EffectId::Explosion, enemy->x, enemy->y);
							EnemyManager::DropReq req = { eCx, eCy, 20 };
							E.dropQueue.push_back(req);
							Hero::addScore(10000);
							E.unregisterBoss(enemy);
							delete enemy;
							it = enemies.erase(it);
							goto BulletHitBreak;
						}
						// 阶段结束
						goto BulletHitBreak;
					}

					// 如果是普通敌人
					else {
						Game::Audio.play(L"break");
						Game::Effects.spawn(EffectId::Explosion, enemy->x, enemy->y);

						EnemyManager::DropReq req = { eCx, eCy, 1 };
						if (enemy->type == eType::elf) req.count = 5;
						E.dropQueue.push_back(req);
						Hero::addScore(1000); 

						delete enemy;
						it = enemies.erase(it);
						goto BulletHitBreak;
					}
				}
				// 没死
				goto BulletHitBreak;
			}
			++it;
		}
		continue; 
	BulletHitBreak:
		continue; 
	}

	// 弹幕 vs 自机 
	if (!Hero.isInvincible()) {
		for (auto* b : Barr.barrList) {
			if (!b->isAlive()) continue;
			// 弹幕判定半径（激光束按朝向做线段最近点判定）
			float barrCx = b->x;
			float barrCy = b->y;
			float barrR = 0.0f;
			const BulletStyle st = b->getStyle();
			if (st == BulletStyle::TH10_LASER_CYAN || st == BulletStyle::TH10_BEAM_CYAN) {
				const float vx = b->getVx();
				const float vy = b->getVy();
				const float vLen = std::hypot(vx, vy);
				const float dx = (vLen > 1e-4f) ? (vx / vLen) : 0.0f;
				const float dy = (vLen > 1e-4f) ? (vy / vLen) : 1.0f;
				const float halfLen = (std::max)(8.0f, static_cast<float>(b->getHeight()) * 0.42f);
				const float proj = (std::clamp)((Hero.x - b->x) * dx + (Hero.y - b->y) * dy, -halfLen, halfLen);
				barrCx = b->x + dx * proj;
				barrCy = b->y + dy * proj;
				barrR = (st == BulletStyle::TH10_BEAM_CYAN) ? 7.0f : 5.0f;
			} else {
				switch (st) {
				case BulletStyle::RICE_BULE:
				case BulletStyle::RICE_RED:
					barrR = 4.5f;
					break;
				case BulletStyle::TH10_BALL_BLUE:
				case BulletStyle::TH10_BALL_RED:
					barrR = 5.5f;
					break;
				case BulletStyle::TH10_SCALE_CYAN:
				case BulletStyle::TH10_SCALE_RED:
				case BulletStyle::TH10_RICE_YELLOW:
				case BulletStyle::TH10_STAR_SMALL_CYAN:
					barrR = 5.0f;
					break;
				case BulletStyle::TH10_STAR_BLUE:
				case BulletStyle::TH10_STAR_GREEN:
					barrR = 10.0f;
					break;
				case BulletStyle::TH10_ORB_BLUE:
					barrR = 12.0f;
					break;
				case BulletStyle::BLUE_BIG:
					barrR = 14.0f;
					break;
				default:
					barrR = (std::max)(2.0f, static_cast<float>(b->getWidth()) * 0.5f - 4.0f);
					break;
				}
			}

			if (checkCircleCollide(Hero.x, Hero.y, heroR, barrCx, barrCy, barrR)) {
				Hero.hit();
				Game::Spell.FailBonus();
				Game::Screen.StartShake(12, 5.0f, 0.0f);
				Game::Audio.play(L"dead");
				b->alive = false;
				break; 
			}
		}
	}

	// 敌人 vs 自机 
	if (!Hero.isInvincible()) {
		float heroR = (float)Hero.JudgeR;

		for (auto* e : E.getList()) {
			if (e == nullptr) continue;
			if (!e->isAlive()) continue;

			float eCx = e->x;
			float eCy = e->y;
			float eR = (float)std::min(e->width, e->height) / 3; 

			if (checkCircleCollide(Hero.x, Hero.y, heroR, eCx, eCy, eR)) {
				Hero.hit();
				Game::Spell.FailBonus();
				Game::Screen.StartShake(12, 5.0f, 0.0f);
				Game::Audio.play(L"dead");
				break;
			}
		}
	}

	// 符卡碰撞逻辑
	if (isSpellActive && !spellBarrages.empty()) {

		// 符卡弹幕 vs 敌方弹幕
		for (auto& eb : Barr.barrList) { 
			if (!eb->alive || eb->isCancelImmune()) continue;
			float sbx = eb->x - Hero.x;
			float sby = eb->y - Hero.y;
			float dist = sbx * sbx + sby * sby;

			if (dist - (spellRadius + 100) * (spellRadius + 100) < 100) {
				if (eb->alive) {
					eb->alive = false;
					Game::Effects.spawn(EffectId::ClearSmall, eb->x, eb->y);
				}
			}
		}
		
		// 符卡弹幕 vs 敌人
		for (auto* enemy : E.getList()) {
			if (!enemy->isAlive()) continue;
			float enx = enemy->x - Hero.x;
			float eny = enemy->y - Hero.y;
			float dist = enx * enx + eny * eny;
			if (dist - (spellRadius + 100) * (spellRadius + 100) < 100) {
				// 造成伤害
				enemy->hp -= 1;
				if (enemy->type == eType::boss) {
					if (enemy->isAlive()) {
						continue;
					}
				}
				enemy->alive = false;
				Game::Audio.play(L"break");
				Game::Effects.spawn(EffectId::Explosion, enemy->x, enemy->y);
				if (enemy->type == eType::boss) {
					Game::BG.setMode(BGMode::NORMAL);
					Game::Spell.End(false);
				}
			}
		}
	}
}

void Game::updateBoss() {
	Enemy* boss = nullptr;
	for (auto* e : E.getList()) {
		if (e == nullptr || !e->isAlive()) continue;
		if (e->type == eType::boss) {
			boss = e;
			break;
		}
	}
	if (!boss) {
		if (BG.getMode() == BGMode::BOSS_SPELL) {
			BG.setMode(BGMode::NORMAL); // 战斗结束切回普通背景
		}
		return;
	}
	HWND hwnd = GetHWnd();
	if (hwnd == nullptr || !IsWindow(hwnd)) return;
	if (boss->y < 0) return;
	// UI 绘制部分
	int currentHp = boss->hp;
	int maxPhHp = boss->getPhaseMaxHp();
	bool isSpell = boss->isSpellCardState();
	int timeLeft = boss->getPhaseTimeLeft();

	// 绘制 Boss 血条 
	int barW = 400; // 血条总宽
	int barH = 10;  // 血条高度
	int barX = (WIDTH - barW) / 2; 
	int barY = 30;  // 距离顶部 30 

	// 绘制背景槽 (灰色)
	setfillcolor(RGB(50, 50, 50));
	solidrectangle(barX, barY, barX + barW, barY + barH);
	// 绘制当前血量 (非符:白色, 符卡:红色)
	if (maxPhHp > 0) {
		float ratio = (float)currentHp / maxPhHp;
		if (ratio < 0) ratio = 0;
		if (ratio > 1) ratio = 1;
		setfillcolor(isSpell ? RGB(200, 50, 50) : WHITE);
		solidrectangle(barX, barY, barX + (int)(barW * ratio), barY + barH);
	}
	// 绘制血条外框 
	setlinecolor(WHITE);
	rectangle(barX, barY, barX + barW, barY + barH);

	// 绘制数字计时器 
	settextstyle(24, 0, L"Arial");
	// 倒计时少于 10 秒变红，否则白色
	if (timeLeft <= 10) settextcolor(RED);
	else settextcolor(BLUE);
	wchar_t timeStr[16];
	swprintf_s(timeStr, L"%02d", timeLeft);
	outtextxy(WIDTH - 50, 25, timeStr);
	settextcolor(WHITE);
}

void Game::CastSpellCard() {
	// 防止重复释放
	if (isSpellActive) return;

	// 清理可能存在的残留
	ClearSpellBarrages();

	isSpellActive = true;
	spellRadius = 10.0f; // 初始半径
	spellAngle = 0.0f;  // 初始角度
	Game::Audio.play(L"spell");
	Game::Spell.StartPlayerCutin();
	Game::Screen.StartFlash(8, 90.0f);

	// 只生成 4 个弹幕
	for (int i = 0; i < 4; ++i) {
		Barrage* b = new Barrage(Hero.x, Hero.y);
		b->isFriendly = true; // 标记为友军
		b->alive = true;
		spellBarrages.push_back(b);
	}

	// 开启无敌
	Hero.invincible = true;
	// 设置一个足够长的保底时间，实际结束时间由弹幕飞出屏幕决定
	Hero.invincibleEnd = static_cast<std::int64_t>(worldFrame) + FramesFromMs(10000);
}

void Game::UpdateSpellCard() {
	if (!isSpellActive) return;

	// 更新运动参数
	spellRadius += 3.5f; // 半径扩大速度 
	spellAngle += 0.1f;  // 旋转角速度

	float heroCx = Hero.x;
	float heroCy = Hero.y;
	bool allOut = true;

	// 更新每个的位置
	for (int i = 0; i < spellBarrages.size(); ++i) {
		Barrage* b = spellBarrages[i];

		// 四个弹幕分别偏移 0, 90, 180, 270 度
		float currentB_Angle = spellAngle + i * (3.14159f / 2.0f);

		// x = 圆心x + 半径 * cos(角度)
		b->x = heroCx + spellRadius * cos(currentB_Angle) - b->getWidth() / 2;
		b->y = heroCy + spellRadius * sin(currentB_Angle) - b->getHeight() / 2;
		b->draw();

		// 检查是否还在屏幕内 (只要有一个在屏幕内，符卡就不算结束)
		if (b->x > -100 && b->x < WIDTH + 100 && b->y > -100 && b->y < HEIGHT + 100) {
			allOut = false;
		}
	}
	// 如果半径很大了，且所有弹幕都出界了
	if (allOut && spellRadius > WIDTH) {
		isSpellActive = false;
		Hero.invincible = false; 
		ClearSpellBarrages();    
	}
}

void Game::ClearSpellBarrages() {
	for (auto* b : spellBarrages) delete b;
	spellBarrages.clear();
}

void Game::DrawDebug() {
	if ((GetAsyncKeyState(VK_TAB) & 0x8000) == 0) return;

	// 绘制敌人中心和判定圈
	for (auto* e : E.getList()) {
		if (e == nullptr) continue;
		if (!e->isAlive()) continue;
		setlinecolor(RED);
		setlinestyle(PS_SOLID, 1);
		setfillcolor(RED);
		// 中心点
		fillcircle((int)e->x, (int)e->y, 3);
		// 判定圈
		setlinecolor(GREEN);
		circle((int)e->x, (int)e->y, (int)(e->type == eType::boss ? 35 : 12));
	}
}

void Game::adjustWindow() {
	HWND hwnd = GetHWnd();
	ImmAssociateContext(hwnd, NULL);
	int scrW = GetSystemMetrics(SM_CXSCREEN);
	int scrH = GetSystemMetrics(SM_CYSCREEN);
	LONG style = GetWindowLong(hwnd, GWL_STYLE);
	int w = screenWidth;
	int h = screenHeight;
	int x = (scrW - w) / 2;
	int y = (scrH - h) / 2;
	MoveWindow(hwnd, x, y, w, h, TRUE);
}

void Game::drawUI() {

	// 置文字样式和颜色
	settextstyle(40, 0, L"微软雅黑", 0, 0, FW_BOLD, false, false, false);
	settextcolor(WHITE);
	setbkmode(TRANSPARENT);

	int uiX = LeftEdge + WIDTH + 30;
	int uiY = 100;

	// 绘制残机
	settextcolor(RED);
	outtextxy(uiX, uiY, L"Player");
	wchar_t lifeStr[16];
	swprintf_s(lifeStr, L"★ × %d", Hero.getLives()); 
	settextcolor(RED); // 残机通常用粉色/红色
	outtextxy(uiX + 10, uiY + 40, lifeStr);

	// 绘制符卡
	uiY += 100;
	settextcolor(YELLOW);
	outtextxy(uiX, uiY, L"Spell");
	wchar_t bombStr[16];
	swprintf_s(bombStr, L"★ × %d", Hero.getBombs()); 
	settextcolor(YELLOW);
	outtextxy(uiX + 10, uiY + 40, bombStr);

}


	
// 主菜单相关方法 

void Game::DrawMainMenu() {
	BG.drawBackdropOnly();

	// 绘制标题
	/**/

	// 按钮参数
	const int btnWidth = 200;
	const int btnHeight = 50;
	const int btnX = (screenWidth - btnWidth) / 2;
	const int btn1Y = 300;
	const int btn2Y = 380;
	const int btn3Y = 460;

	int mouseX = menuCursorX;
	int mouseY = menuCursorY;

	// 绘制按钮1：普通模式
	bool hover1 = (mouseX >= btnX && mouseX <= btnX + btnWidth &&
		mouseY >= btn1Y && mouseY <= btn1Y + btnHeight);
	setfillcolor(hover1 ? RGB(100, 150, 255) : RGB(50, 100, 200));
	solidrectangle(btnX, btn1Y, btnX + btnWidth, btn1Y + btnHeight);
	setlinecolor(WHITE);
	rectangle(btnX, btn1Y, btnX + btnWidth, btn1Y + btnHeight);

	settextstyle(30, 0, L"微软雅黑", 0, 0, FW_NORMAL, false, false, false);
	settextcolor(WHITE);
	wchar_t btn1Text[] = L"普通模式";
	int btn1TextWidth = textwidth(btn1Text);
	outtextxy(btnX + (btnWidth - btn1TextWidth) / 2, btn1Y + 10, btn1Text);

	setbkmode(TRANSPARENT);

	// 绘制按钮2：AI演示
	bool hover2 = (mouseX >= btnX && mouseX <= btnX + btnWidth &&
		mouseY >= btn2Y && mouseY <= btn2Y + btnHeight);
	setfillcolor(hover2 ? RGB(100, 200, 100) : RGB(50, 150, 50));
	solidrectangle(btnX, btn2Y, btnX + btnWidth, btn2Y + btnHeight);
	setlinecolor(WHITE);
	rectangle(btnX, btn2Y, btnX + btnWidth, btn2Y + btnHeight);

	settextcolor(WHITE);
	wchar_t btn2Text[] = L"AI 演示";
	int btn2TextWidth = textwidth(btn2Text);
	outtextxy(btnX + (btnWidth - btn2TextWidth) / 2, btn2Y + 10, btn2Text);

	// 绘制按钮3：RL训练
	bool hover3 = (mouseX >= btnX && mouseX <= btnX + btnWidth &&
		mouseY >= btn3Y && mouseY <= btn3Y + btnHeight);
	setfillcolor(hover3 ? RGB(220, 180, 80) : RGB(170, 120, 40));
	solidrectangle(btnX, btn3Y, btnX + btnWidth, btn3Y + btnHeight);
	setlinecolor(WHITE);
	rectangle(btnX, btn3Y, btnX + btnWidth, btn3Y + btnHeight);

	settextcolor(WHITE);
	wchar_t btn3Text[] = L"RL 训练";
	int btn3TextWidth = textwidth(btn3Text);
	outtextxy(btnX + (btnWidth - btn3TextWidth) / 2, btn3Y + 10, btn3Text);
}

void Game::HandleMenuInput() {
	// 按钮参数（与DrawMainMenu保持一致）
	const int btnWidth = 200;
	const int btnHeight = 50;
	const int btnX = (screenWidth - btnWidth) / 2;
	const int btn1Y = 300;
	const int btn2Y = 380;
	const int btn3Y = 460;

	ExMessage msg;
	while (peekmessage(&msg, EM_MOUSE)) {
		menuCursorX = msg.x;
		menuCursorY = msg.y;
		if (msg.message != WM_LBUTTONDOWN) {
			continue;
		}
		int mouseX = msg.x;
		int mouseY = msg.y;

		if (mouseX >= btnX && mouseX <= btnX + btnWidth &&
			mouseY >= btn1Y && mouseY <= btn1Y + btnHeight) {
			InitNormalPlay();
			currentState = GameState::NORMAL_PLAY;
			return;
		}

		if (mouseX >= btnX && mouseX <= btnX + btnWidth &&
			mouseY >= btn2Y && mouseY <= btn2Y + btnHeight) {
			InitAIDemo();
			currentState = GameState::AI_DEMO;
			return;
		}

		if (mouseX >= btnX && mouseX <= btnX + btnWidth &&
			mouseY >= btn3Y && mouseY <= btn3Y + btnHeight) {
			InitRLTraining();
			currentState = GameState::RL_TRAINING;
			return;
		}
	}
}

void Game::InitNormalPlay() {
	// 清空敌人
	E.clearEnemy();
	// 清空子弹列表
	for (auto* bullet : B.bulletList) {
		delete bullet;
	}
	B.bulletList.clear();
	// 清空弹幕
	Barr.clearBarrage();
	// 清空道具
	for (auto* item : items) {
		delete item;
	}
	items.clear();
	// 清空符卡弹幕
	ClearSpellBarrages();
	stageTimeline.Clear();
	worldFrame = 0;
	InitNormalLevels();
	// 重置其他状态
	enemyFire = false;
	isSpellActive = false;
	bulletLevel = 1;
	// 重新初始化背景和音效
	BG.init();
	Effects.init();
	Effects.clear();
	Spell.init();
	Spell.Reset();
	Screen.Clear();
}

void Game::InitRLTraining() {
	// 进入 RL 训练时清空普通关卡和 AI 演示遗留对象，只保留训练服务需要的场景。
	E.clearEnemy();
	for (auto* bullet : B.bulletList) {
		delete bullet;
	}
	B.bulletList.clear();
	Barr.clearBarrage();
	for (auto* item : items) {
		delete item;
	}
	items.clear();
	ClearSpellBarrages();
	stageTimeline.Clear();
	worldFrame = 0;

	enemyFire = false;
	isSpellActive = false;
	BG.init();
	Effects.init();
	Effects.clear();
	Spell.Reset();
	Screen.Clear();

	if (aiController) {
		aiController->Close();
		delete aiController;
		aiController = nullptr;
	}
	if (aiProcessHandle != NULL) {
		TerminateProcess(aiProcessHandle, 0);
		CloseHandle(aiProcessHandle);
		aiProcessHandle = NULL;
	}
	if (rlTrainingServer) {
		delete rlTrainingServer;
		rlTrainingServer = nullptr;
	}

	// C++ 作为 Gym 环境服务端，Python 训练脚本通过 UDP 9090 请求 reset/step。
	rlTrainingServer = new RLTrainingServer(&Hero, &E, &Barr.barrList);
	if (!rlTrainingServer->Init(9090)) {
		std::cerr << "[Game] RL training server failed to start" << std::endl;
	}
	else {
		std::cout << "[Game] RL training mode is ready" << std::endl;
	}
}

void Game::HandleRLTraining() {
	// 训练模式主循环只负责展示状态和维护窗口；环境推进由 RLTrainingServer 响应 Python 请求触发。
	BG.update();
	BG.draw();

	setbkmode(TRANSPARENT);
	settextstyle(30, 0, L"微软雅黑", 0, 0, FW_BOLD, false, false, false);
	settextcolor(YELLOW);
	outtextxy(50, 50, L"RL Training Mode");

	settextstyle(20, 0, L"微软雅黑", 0, 0, FW_NORMAL, false, false, false);
	settextcolor(WHITE);
	outtextxy(50, 95, L"UDP 9090 等待 Python reset/step");
	outtextxy(50, 125, L"运行 train_sterile.py 开始训练");
	outtextxy(50, 155, L"按 ESC 返回主菜单");

	if (!rlTrainingServer || !rlTrainingServer->IsRunning()) {
		settextcolor(RED);
		outtextxy(50, 190, L"训练服务未运行，检查端口是否被占用");
	}

	// ESC 退出时销毁训练服务，释放 9090 端口，避免下次进入时 bind 失败。
	if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) {
		if (rlTrainingServer) {
			delete rlTrainingServer;
			rlTrainingServer = nullptr;
		}
		currentState = GameState::MAIN_MENU;
		Sleep(200);
	}
}

void Game::InitAIDemo() {
	// AI模式初始化：清空所有游戏对象
	E.clearEnemy();
	// 清空子弹列表
	for (auto* bullet : B.bulletList) {
		delete bullet;
	}
	B.bulletList.clear();
	// 清空弹幕
	Barr.clearBarrage();
	// 清空道具
	for (auto* item : items) {
		delete item;
	}
	items.clear();
	// 清空符卡弹幕
	ClearSpellBarrages();
	stageTimeline.Clear();
	worldFrame = 0;
	InitAILevel();
	// 重置状态
	enemyFire = false;
	isSpellActive = false;
	// 初始化背景
	BG.init();
	Effects.init();
	Effects.clear();
	Spell.init();
	Spell.Reset();
	Screen.Clear();
	if (aiProcessHandle == NULL) {
		STARTUPINFOA si;
		PROCESS_INFORMATION pi;
		ZeroMemory(&si, sizeof(si));
		si.cb = sizeof(si);
		ZeroMemory(&pi, sizeof(pi));

		// 启动 python ai_server.py 
		char cmd[] = "python ai_server.py";

		// CREATE_NEW_CONSOLE 会弹出一个新的控制台黑框显示 AI 日志
		// 如果你以后不想看黑框了，可以把 CREATE_NEW_CONSOLE 换成 CREATE_NO_WINDOW
		if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, NULL, &si, &pi)) {
			aiProcessHandle = pi.hProcess; // 保存进程句柄，以后用来关掉它
			CloseHandle(pi.hThread);
			std::cout << "[Game] 已自动启动 Python AI 服务器" << std::endl;

			// 给 Python 留出 1 秒钟的启动时间，防止 C++ 发包过快导致 10054 报错
			Sleep(1000);
		}
		else {
			std::cerr << "[Game] 启动 Python 服务器失败！" << std::endl;
		}
	}
	// 创建并初始化 AI 控制器
	if (!aiController) {
		aiController = new AIController();
	}
	// 初始化网络（监听端口 9090）
	if (!aiController->Init(9090)) {
		std::cerr << "[Game] AI 控制器初始化失败！" << std::endl;
	}
	// 设置避障参数（危险半径 80 像素，斥力权重 0.8，意图权重 0.2）
	aiController->SetAvoidanceParams(80.0f, 0.8f, 0.2f);
	std::cout << "[Game] AI 演示模式初始化完成" << std::endl;
}

void Game::HandleAIDemo() {
	// 绘制背景
	BG.update();
	BG.draw();
	Effects.drawGroup(EFFECT_GROUP_BELOW_ENEMIES);

	// 与普通模式保持一致：沿用同一套刷怪/弹幕/碰撞/Boss 逻辑
	HandleRound();

	// 1手动接管无敌时间的解除(因为 AI 模式没有调用 Hero.move())
		if (Hero.invincible && static_cast<std::int64_t>(worldFrame) > Hero.invincibleEnd) {
			Hero.invincible = false;
		}

	// 如果 AI 把残机用光了，强制拉起，保证它可以永远演示下去
	if (!Hero.isAlive()) {
		Hero.alive = true;
	}

	// AI 控制自机移动（混合避障）
	if (aiController) {
		aiController->UpdateHeroControl(Hero, Barr.barrList);
	}

	// 绘制自机
	Hero.draw(static_cast<std::int64_t>(worldFrame));

	// 自机子弹逻辑
	Bullets();

	// 按分组绘制特效与符卡演出（更新已在 HandleRound 中完成）
	Effects.drawGroup(EFFECT_GROUP_BELOW_BULLETS);
	Effects.drawGroup(EFFECT_GROUP_TOP);
	Spell.draw();

	// 每隔一定帧数发送游戏状态到 Python
	static int frameCounter = 0;
	frameCounter++;
	if (frameCounter >= 10 && aiController) {  // 每 10 帧发送一次（约 6 次/秒）
		aiController->SendGameState(Hero, E.getList(), Barr.barrList);
		frameCounter = 0;
	}

	// 在左上角显示提示文字
	settextstyle(30, 0, L"微软雅黑", 0, 0, FW_BOLD, false, false, false);
	settextcolor(YELLOW);
	setbkmode(TRANSPARENT);
	outtextxy(50, 50, L"AI Demo Mode Running...");

	// 提示：按ESC返回主菜单
	settextstyle(20, 0, L"微软雅黑", 0, 0, FW_NORMAL, false, false, false);
	settextcolor(WHITE);
	outtextxy(50, 100, L"按 ESC 返回主菜单");

	// 检测ESC键返回主菜单
	if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) {
		// 清理 AI 控制器
		if (aiController) {
			aiController->Close();
			delete aiController;
			aiController = nullptr;
		}

		if (aiProcessHandle != NULL) {
			TerminateProcess(aiProcessHandle, 0); // 强制结束进程
			CloseHandle(aiProcessHandle);
			aiProcessHandle = NULL;
			std::cout << "[Game] 已自动关闭 Python AI 服务器" << std::endl;
		}

		currentState = GameState::MAIN_MENU;
		Sleep(200); 
	}
}
