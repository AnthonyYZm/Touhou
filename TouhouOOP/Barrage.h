#pragma once
#include "Role.h"
#include "FrameClock.h"
#include "EnemyManager.h"


struct BulletRect {
	int x, y, w, h;
};

// 弹幕管理器，同时也是「一颗子弹」的载体。
//
// 全局只有一个实例（Game::Barr）真正承担管理职责：它持有 barrList（存活表）与
// freeList（对象池），并对外提供 SpawnPattern / update / clearBarrage 等接口。
// 其余 Barrage 实例只是被管理的数据，自身的管理容器始终为空。
//
// 子弹的行为不再由枚举分支决定：每颗子弹持有一个 BulletTrajectory，按弹型给出的
// 指令程序自走。本类只负责对象生命周期、绘制与碰撞，不理解任何具体弹型。
class Barrage : public Role{
private:
	BulletTrajectory trajectory;
	std::int64_t bornFrame = -1; // 仅供组锁定寿命使用；轨迹按实际更新次数推进。
	static const int darkGreenWidth;
	static const int darkGreenHeight;
	static const int riceWidth;
	static const int riceHeight;
	bool outBound;
	static IMAGE mxtsSpell;
	static IMAGE imgGreen;
	static IMAGE imgBlue;
	static IMAGE imgRiceBlue;
	static IMAGE imgRiceRed;
	static IMAGE imgBlueBig;
	static IMAGE imgRed;
	static IMAGE imgTh10Etama;
	static IMAGE imgTh10Etama6;
	static IMAGE imgTh10Etama2;
	static IMAGE imgTh10Etama3;
	IMAGE cacheImg;
	bool isRotated;
	int rotationBin;
	static int globalGroupID;
	int groupID;
	BulletStyle style;
	TrajectoryStep advance(std::int64_t frame);
	void recycleDead();

	// 对象池：回收的子弹对象留着重用，避免高频 new/delete 与重复加载纹理。
	// freeList 与 barrList 始终不相交：进 freeList 的对象同一时刻已被移出 barrList。
	std::vector<Barrage*> freeList;
	// true 表示对象当前在 freeList 里；防止重复归还导致池内出现重复指针。
	bool pooled;
	Barrage* acquire(float _x, float _y, BulletStyle s);
	void release(Barrage* bullet);
	void resetForReuse(float _x, float _y, BulletStyle s);

public:

	bool isFriendly;

	Barrage(float _x = 0, float _y = 0, BulletStyle _style = BulletStyle::GREEN_);
	~Barrage();
	void draw() override;
	void move() override;
	// 带逻辑帧参数的入口：战斗主循环调用这个，move() 只是它的无参转发。
	void move(std::int64_t frame);

	// 发射一次弹型。lockedGroup >= 0 时整批子弹共享该组号并进入锁定状态，
	// 组内成员全部离场后由 update() 统一解锁。返回实际生成的子弹数。
	int SpawnPattern(const ShotPattern& pattern, const EmitContext& ctx, int lockedGroup = -1);

	void update(std::int64_t frame);
	void reset();
	void clearBarrage();
	void cancelBarrage(); // 战斗消弹保留免疫弹；整局重置仍使用 clearBarrage。
	// 预先构造 count 个空闲对象，避免首个高密度波次在战斗中途触发分配尖峰。
	void warmPool(size_t count);
	int getPoolSize() const { return (int)freeList.size(); }
	void collision(std::int64_t frame);
	bool isAlive() const { return alive; }
	void calRotation();
	std::vector<Barrage*> barrList;

	// 组号由调度器在每轮连发开始时申请，保证不同任务的锁定互不干扰。
	static int AllocGroup() { return ++globalGroupID; }

	int getBarrageCount() const { return (int)barrList.size(); }
	BulletStyle getStyle() const { return style; }
	int getWidth() const;
	int getHeight() const;
	static BulletRect getRect(BulletStyle s);
	bool isCancelImmune() const { return trajectory.IsCancelImmune(); }
	void setVx(float value) { trajectory.SetVelocity(value, trajectory.vy); }
	void setVy(float value) { trajectory.SetVelocity(trajectory.vx, value); }
	float getVx() const { return trajectory.vx; }
	float getVy() const { return trajectory.vy; }
};
