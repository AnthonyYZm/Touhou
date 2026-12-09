#pragma once
#pragma execution_character_set("utf-8")
#include "Role.h"
#include "FrameClock.h" 

enum class EffectType {
	EXPLOSION,      // 敌人爆炸 
	CLEAR_SMALL,    // 清弹特效 
	SPELL_CUTIN,    // 符卡立绘 
	SPELL_NAME,
	CREATE_BARRAGE
};

struct EffectInstance {
	EffectType type;
	float x, y;
	int currentFrame;
	int totalFrames;
	std::int64_t startFrame;
	std::int64_t lastFrame;
	int frameInterval;    
	IMAGE* imgPtr;        
	int srcX, srcY, srcW, srcH;
	std::vector<POINT> frameOffsets;
	// 符卡立绘专用
	bool isPlayer;
	bool active;
	bool isPersistent; 
	float scale;       
};

class EffectManager {
private:
	std::vector<EffectInstance> effects;
	IMAGE imgDeadCircle;  // 敌人死亡
	IMAGE imgClear;       // 清弹
	IMAGE imgReimuSpell;  // 自机符卡
	IMAGE imgSanaeSpell;  // 敌人符卡
	IMAGE imgSpellName;
	IMAGE imgBarrage;      // 弹幕生成特效
	IMAGE imgRibbon;
	bool loaded;
	int activeCreateEffects;
	int activeClearEffects;

	void drawSpellRibbons(std::int64_t elapsedFrames);

public:
	EffectManager();
	void init();
	void spawn(EffectType type, float x, float y, bool isPlayer = true);
	void clearSpellName();
	void update(std::int64_t frame);
	void draw(std::int64_t frame);
};
