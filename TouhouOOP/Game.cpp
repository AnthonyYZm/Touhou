#include "Game.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <mmsystem.h>
#include <iostream>
#include <utility>
#pragma comment(lib, "winmm.lib")

namespace {
	void enableDpiAwareness() {
		// 优先开启 Per-Monitor v2 DPI 感知，避免高分屏缩放导致全屏尺寸取偏或画面模糊
		HMODULE user32 = GetModuleHandleW(L"user32.dll");
		if (user32 != nullptr) {
			using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
			auto setCtx = reinterpret_cast<SetDpiCtxFn>(
				GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
			if (setCtx != nullptr && setCtx(reinterpret_cast<HANDLE>(-4))) {
				return;
			}
			using SetDpiAwareFn = BOOL(WINAPI*)();
			auto setAware = reinterpret_cast<SetDpiAwareFn>(
				GetProcAddress(user32, "SetProcessDPIAware"));
			if (setAware != nullptr) {
				setAware();
			}
		}
	}
}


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
	enableDpiAwareness();
	initgraph(screenWidth, screenHeight);
	adjustWindow();
	setbkcolor(WHITE);
	BeginBatchDraw();

	// 创建离屏缓冲区（固定游戏分辨率）
	HDC easxDC = GetImageHDC();
	offDC  = CreateCompatibleDC(easxDC);
	offBmp = CreateCompatibleBitmap(easxDC, screenWidth, screenHeight);
	offOld = (HBITMAP)SelectObject(offDC, offBmp);

	// 图形环境就绪后一次性加载贴图，避免在 Boss 登场帧解码图片。
	Enemy::loadResources();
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

		// ESC 边沿触发：局内返回主菜单，主菜单退出全屏窗口
		const bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
		const bool escEdge = escDown && !escPressed;
		escPressed = escDown;

		double bgMs = 0.0;
		double fxMs = 0.0;
		frameStats.lastBarrMs = 0.0;
		frameStats.lastEnemyMs = 0.0;

		// 根据当前状态执行不同逻辑
		switch (currentState) {
		case GameState::MAIN_MENU:
			if (escEdge) {
				PostMessageW(GetHWnd(), WM_CLOSE, 0, 0);
				break;
			}
			HandleMenuInput();
			DrawMainMenu();
			break;

		case GameState::NORMAL_PLAY:
		{
			if (escEdge) {
				currentState = GameState::MAIN_MENU;
				break;
			}
			const auto tBg0 = clock::now();
			BG.update();
			BG.draw();
			const auto tBg1 = clock::now();
			bgMs = elapsedMs(tBg0, tBg1);

			const auto tFx0 = clock::now();
			Effects.drawGroup(EFFECT_GROUP_BELOW_ENEMIES);
			const auto tFx1 = clock::now();

			const auto playerFrame = static_cast<std::int64_t>(worldFrame);
			HeroControl();
			HandleRound();

			const auto tFx2 = clock::now();
			Effects.drawGroup(EFFECT_GROUP_BELOW_BULLETS);
			Effects.drawGroup(EFFECT_GROUP_TOP);
			Spell.draw();
			const auto tFx3 = clock::now();
			fxMs = elapsedMs(tFx0, tFx1) + elapsedMs(tFx2, tFx3);

			Hero.draw(playerFrame, deathbombFramesLeft > 0);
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

void Game::updatePresentRect() {
	HWND hwnd = GetHWnd();
	RECT rc{};
	if (hwnd == nullptr || !GetClientRect(hwnd, &rc)) {
		presentClientW = screenWidth;
		presentClientH = screenHeight;
		presentX = 0;
		presentY = 0;
		presentW = screenWidth;
		presentH = screenHeight;
		return;
	}

	const int cw = (std::max)(1L, rc.right - rc.left);
	const int ch = (std::max)(1L, rc.bottom - rc.top);
	presentClientW = cw;
	presentClientH = ch;

	const double scale = (std::min)(
		static_cast<double>(cw) / static_cast<double>(screenWidth),
		static_cast<double>(ch) / static_cast<double>(screenHeight));
	presentW = (std::max)(1, static_cast<int>(std::round(static_cast<double>(screenWidth) * scale)));
	presentH = (std::max)(1, static_cast<int>(std::round(static_cast<double>(screenHeight) * scale)));
	presentX = (cw - presentW) / 2;
	presentY = (ch - presentH) / 2;
}

void Game::mapWindowToGame(int winX, int winY, int& gameX, int& gameY) {
	if (presentW <= 0 || presentH <= 0) {
		gameX = winX;
		gameY = winY;
		return;
	}
	const double gx = static_cast<double>(winX - presentX) * static_cast<double>(screenWidth) / static_cast<double>(presentW);
	const double gy = static_cast<double>(winY - presentY) * static_cast<double>(screenHeight) / static_cast<double>(presentH);
	gameX = static_cast<int>(std::floor(gx));
	gameY = static_cast<int>(std::floor(gy));
}

void Game::presentScaled() {
	// 震屏只平移最终输出缓冲，不修改任何游戏对象的碰撞或逻辑坐标。
	const int sx = Screen.GetShakeOffsetX();
	const int sy = Screen.GetShakeOffsetY();
	HDC easxDC = GetImageHDC(NULL);
	if ((sx != 0 || sy != 0) && offDC != nullptr && easxDC != nullptr) {
		BitBlt(offDC, 0, 0, screenWidth, screenHeight, easxDC, 0, 0, SRCCOPY);
		PatBlt(easxDC, 0, 0, screenWidth, screenHeight, BLACKNESS);
		BitBlt(easxDC, sx, sy, screenWidth, screenHeight, offDC, 0, 0, SRCCOPY);
	}
	Screen.DrawOverlays();

	updatePresentRect();
	if (!isFullScreen && presentClientW == screenWidth && presentClientH == screenHeight) {
		FlushBatchDraw();
		return;
	}

	HWND hwnd = GetHWnd();
	if (hwnd == nullptr || easxDC == nullptr) {
		FlushBatchDraw();
		return;
	}

	HDC wndDC = GetDC(hwnd);
	if (wndDC == nullptr) {
		FlushBatchDraw();
		return;
	}

	// 只对居中有效区域外的四条黑边清黑，避免先清整屏产生闪烁
	if (presentY > 0) {
		PatBlt(wndDC, 0, 0, presentClientW, presentY, BLACKNESS);
	}
	if (presentY + presentH < presentClientH) {
		PatBlt(wndDC, 0, presentY + presentH, presentClientW, presentClientH - (presentY + presentH), BLACKNESS);
	}
	if (presentX > 0) {
		PatBlt(wndDC, 0, presentY, presentX, presentH, BLACKNESS);
	}
	if (presentX + presentW < presentClientW) {
		PatBlt(wndDC, presentX + presentW, presentY, presentClientW - (presentX + presentW), presentH, BLACKNESS);
	}

	if (presentW == screenWidth && presentH == screenHeight) {
		BitBlt(wndDC, presentX, presentY, presentW, presentH, easxDC, 0, 0, SRCCOPY);
	} else {
		SetStretchBltMode(wndDC, COLORONCOLOR);
		StretchBlt(wndDC, presentX, presentY, presentW, presentH,
		           easxDC, 0, 0, screenWidth, screenHeight, SRCCOPY);
	}
	ReleaseDC(hwnd, wndDC);
	ValidateRect(hwnd, NULL);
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
	Barr.update(worldFrame, E.getBoss(StageConfig::kSanaeBossSlot));
	const auto tBarr2 = clock::now();
	frameStats.lastBarrMs = std::chrono::duration<double, std::milli>((tBarr1 - tBarr0) + (tBarr2 - tEnemy1)).count();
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
	hooks.barrage = &Barr;
	hooks.player = &Hero;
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
	const bool pendingHit = deathbombFramesLeft > 0;
	const bool xDown = (GetAsyncKeyState('X') & 0x8000) != 0;
	if (xDown && !xPressed) CastSpellCard();
	xPressed = xDown;

	// 决死期间停在受击位置，最后一帧仍先接受灵击输入。
	if (pendingHit) {
		if (deathbombFramesLeft > 0 && --deathbombFramesLeft == 0) LoseLife();
		return;
	}
	Hero.move(static_cast<std::int64_t>(worldFrame));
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
	constexpr float itemHalfSize = 9.0f; // Item::draw 使用 18×18，坐标为左上角。

	for (auto it = items.begin(); it != items.end(); ) {
		Item* item = *it;

		// 磁力判断
		const float dx = Hero.x - (item->x + itemHalfSize);
		const float dy = Hero.y - (item->y + itemHalfSize);
		if (dx * dx + dy * dy < 100 * 100) item->setMagnet(true);

		// 磁力移动逻辑
		if (item->isMagnet()) {
			// 简单的飞向自机算法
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
		if (checkCircleCollide(item->x + itemHalfSize, item->y + itemHalfSize, 8, Hero.x, Hero.y, 16)) {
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

	float bulletR = 6.0f;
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
				if (!enemy->invulnerable) enemy->hp--;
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

	if (Hero.isInvincible() || deathbombFramesLeft > 0 || !PlayerCollides()) return;
	Spell.FailBonus();
	if (currentState == GameState::NORMAL_PLAY && Hero.getBombs() > 0) {
		deathbombFramesLeft = StageConfig::kDeathbombFrames;
	} else {
		LoseLife();
	}
}

void Game::LoseLife() {
	Hero.hit(static_cast<std::int64_t>(worldFrame));
	Screen.StartShake(12, 5.0f, 0.0f);
	Audio.play(L"dead");
}

bool Game::PlayerCollides() {
	constexpr float half = StageConfig::kPlayerHitHalfSize;
	for (auto* b : Barr.barrList) {
		if (!b->isAlive()) continue;
		if (b->hasBoxHitbox()) {
			if (!b->hitsBox(Hero.x, Hero.y, half)) continue;
		} else {
			const float radius = StageConfig::GetBulletAppearance(b->getStyle()).hitRadius;
			if (!checkCircleCollide(Hero.x, Hero.y, half, b->x, b->y, radius)) continue;
		}
		b->alive = false;
		return true;
	}
	if (Barr.laserHits(Hero.x, Hero.y, half)) return true;

	for (auto* e : E.getList()) {
		if (!e || !e->isAlive()) continue;
		if (e->type == eType::boss && e->bossSlot == StageConfig::kSanaeBossSlot) {
			const auto age = static_cast<std::int64_t>(worldFrame) - e->birthFrame;
			if (age < StageConfig::kSanaeEntryFrames) continue;
			constexpr float reach = StageConfig::kSanaeContactHalfSize + half;
			if (std::abs(Hero.x - e->x) <= reach && std::abs(Hero.y - e->y) <= reach) return true;
		} else {
			const float radius = std::min(e->width, e->height) / 3.0f;
			if (checkCircleCollide(Hero.x, Hero.y, half, e->x, e->y, radius)) return true;
		}
	}
	return false;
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
	if (spellFrame >= 0 || !Hero.tryUseBomb()) return;
	deathbombFramesLeft = 0;
	spellCenter = { Hero.x, Hero.y };
	spellFrame = 0;
	Audio.play(L"spell");
	Spell.StartPlayerCutin();
	Screen.StartFlash(8, 90.0f);

	// 释放当帧就获得无敌，保留复活时可能更长的无敌时间。
	Hero.invincible = true;
	const auto lastFrame = static_cast<std::int64_t>(worldFrame) + StageConfig::SpiritStrike::kFrames - 1;
	Hero.invincibleEnd = (std::max)(Hero.invincibleEnd, lastFrame);
}

void Game::UpdateSpellCard() {
	using namespace StageConfig::SpiritStrike;
	if (spellFrame < 0) return;
	spellCenter.y -= StageConfig::Pixels(kSpeed);
	const auto [x, y] = spellCenter;
	const float radius = StageConfig::Pixels(HitRadius(spellFrame));
	Barr.drawSpiritStrike(spellCenter, spellFrame);
	Barr.cancelLasers(x, y, radius);
	for (auto* bullet : Barr.barrList) {
		if (!bullet->alive || bullet->isCancelImmune()) continue;
		if (!checkCircleCollide(x, y, radius, bullet->x, bullet->y, 0)) continue;
		bullet->alive = false;
		Effects.spawn(EffectId::ClearSmall, bullet->x, bullet->y);
	}
	for (auto* enemy : E.getList()) {
		if (!enemy->isAlive() || enemy->invulnerable) continue;
		if (!checkCircleCollide(x, y, radius, enemy->x, enemy->y, 0)) continue;
		--enemy->hp;
		if (enemy->type == eType::boss) continue; // Boss 由阶段控制器处理血量归零。
		enemy->alive = false;
		Audio.play(L"break");
		Effects.spawn(EffectId::Explosion, enemy->x, enemy->y);
	}
	if (++spellFrame == kFrames) spellFrame = -1;
}

void Game::ResetPlayerSpell() {
	spellFrame = -1;
	xPressed = false;
	deathbombFramesLeft = 0;
	Hero.resetControl();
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

	RECT monRect{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
	MONITORINFO mi{};
	mi.cbSize = sizeof(mi);
	HMONITOR hMon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
	if (hMon != nullptr && GetMonitorInfoW(hMon, &mi)) {
		monRect = mi.rcMonitor;
	}

	LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
	style &= ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_BORDER | WS_DLGFRAME);
	style |= WS_POPUP | WS_VISIBLE;
	SetWindowLongPtrW(hwnd, GWL_STYLE, style);

	LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
	exStyle &= ~(WS_EX_DLGMODALFRAME | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE | WS_EX_WINDOWEDGE);
	SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle);

	const int monW = (std::max)(1L, monRect.right - monRect.left);
	const int monH = (std::max)(1L, monRect.bottom - monRect.top);
	SetWindowPos(hwnd, HWND_TOP, monRect.left, monRect.top, monW, monH, SWP_FRAMECHANGED | SWP_SHOWWINDOW);

	isFullScreen = true;
	updatePresentRect();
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
		int gameX = 0;
		int gameY = 0;
		mapWindowToGame(msg.x, msg.y, gameX, gameY);
		menuCursorX = gameX;
		menuCursorY = gameY;
		if (msg.message != WM_LBUTTONDOWN) {
			continue;
		}
		int mouseX = gameX;
		int mouseY = gameY;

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
	ResetPlayerSpell();
	stageTimeline.Clear();
	worldFrame = 0;
	Hero.x = StageConfig::ScreenX(StageConfig::kPlayerStart.x);
	Hero.y = StageConfig::ScreenY(StageConfig::kPlayerStart.y);
	InitNormalLevels();
	// 重置其他状态
	enemyFire = false;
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
	ResetPlayerSpell();
	stageTimeline.Clear();
	worldFrame = 0;

	enemyFire = false;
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
	ResetPlayerSpell();
	stageTimeline.Clear();
	worldFrame = 0;
	InitAILevel();
	// 重置状态
	enemyFire = false;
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
