#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "Library.h"
#include "Role.h"
#include "Hero.h"
#include "Bullet.h"
#include "Enemy.h"
#include "Barrage.h"
#include "EnemyManager.h"
#include "StageTimeline.h"
#include "StageConfig.h"
#include "Boss.h"
#include "Item.h"
#include "Audio.h"
#include "Effect.h"
#include "Background.h"
#include "AIController.h"
#include "RLTrainingServer.h"
#include <imm.h>
#pragma comment(lib, "imm32.lib")
#include <functional>
#include <unordered_map>

// 游戏状态枚举
enum class GameState {
	MAIN_MENU,    // 主菜单
	NORMAL_PLAY,  // 普通模式
	AI_DEMO,      // AI演示模式
	RL_TRAINING
};

class Game {

	static int bulletLevel; // 自机火力等级，供静态弹幕逻辑共用
	bool enemyFire; // 当前关卡的敌机射击开关
	EnemyManager E; // 敌人实体与待生成组的所有者
	StageTimeline stageTimeline; // 当前模式的关卡事件脚本
	std::uint64_t worldFrame = 0; // 游戏世界帧；清场门暂停脚本时仍继续推进
	Hero Hero;
	Barrage Barr;
	Bullet B;

	std::vector<Item*> items; // 场上掉落道具
	StageConfig::Point spellCenter; // 灵击中心，屏幕坐标
	int spellFrame = -1;
	bool xPressed = false;
	int deathbombFramesLeft = 0;
	void LoseLife();
	bool PlayerCollides();

	bool isFullScreen = false;
	bool escPressed = false;
	std::wstring currentBGM;

	// 状态机相关
	GameState currentState;

	// 主菜单：上一帧起缓存的鼠标客户区坐标（避免依赖消息队列导致悬停闪烁）
	int menuCursorX = -1;
	int menuCursorY = -1;

	// AI 控制器
	AIController* aiController;
	RLTrainingServer* rlTrainingServer;
	HANDLE aiProcessHandle = NULL;

	// 控制台实时帧率与分阶段耗时统计
	struct FrameStats {
		bool enabled = true;
		bool f3Pressed = false;
		int frames = 0;
		double sumWorkMs = 0.0;
		double maxWorkMs = 0.0;
		double sumBgMs = 0.0;
		double sumBarrMs = 0.0;
		double sumEnemyMs = 0.0;
		double sumFxMs = 0.0;
		double sumPresentMs = 0.0;
		double lastBarrMs = 0.0;
		double lastEnemyMs = 0.0;
	};
	FrameStats frameStats;

	// 离屏缓冲区与等比缩放呈现区域缓存
	HDC     offDC   = nullptr;
	HBITMAP offBmp  = nullptr;
	HBITMAP offOld  = nullptr;
	int     presentClientW = screenWidth;
	int     presentClientH = screenHeight;
	int     presentX = 0;
	int     presentY = 0;
	int     presentW = screenWidth;
	int     presentH = screenHeight;

	// 计算窗口等比缩放后的居中目标区域
	void updatePresentRect();
	// 将窗口坐标映射到游戏逻辑坐标（用于菜单鼠标判断）
	void mapWindowToGame(int winX, int winY, int& gameX, int& gameY);
	// 每帧将离屏缓冲等比缩放输出到窗口
	void presentScaled();
	// 关卡配置统一放在 StageConfig.h/.cpp；Game 只注入运行时演出回调。
	StageConfig::StageHooks makeStageHooks();

public:

	static AudioManager Audio;
	static EffectManager Effects;
	static Spellcard Spell;
	static ScreenEffect Screen;
	static BackgroundManager BG;

	Game();
	~Game();

	void Touhou();
	void InitNormalLevels();    
	void InitAILevel();
	void HandleRound();
	void updateBoss();
	void Bullets();	
	void HeroControl();
	void UpdateItems();
	void CheckCollision();
	void Barrages();
	void Enemies(std::uint64_t frame);
	void CastSpellCard();
	void UpdateSpellCard();
	void ResetPlayerSpell();
	void handleBGM();
	void adjustWindow();
	void drawUI();

	// 主菜单相关方法
	void DrawMainMenu();      // 绘制主菜单界面
	void HandleMenuInput();   // 处理菜单输入
	void InitNormalPlay();    // 初始化普通模式
	void InitAIDemo();        // 初始化AI演示模式
	void HandleAIDemo();      // AI演示模式主逻辑
	void InitRLTraining();
	void HandleRLTraining();
	
	// Åö×²¼ì²â
	bool checkCircleCollide(float x1, float y1, float r1, float x2, float y2, float r2) {
		float dx = x1 - x2;
		float dy = y1 - y2;
		float distSq = dx * dx + dy * dy;
		float rSum = r1 + r2;
		return distSq < (rSum * rSum);
	}
	
	void DrawDebug();
	
};

