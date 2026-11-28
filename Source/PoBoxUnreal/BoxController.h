#pragma once

// The R1s' brain path inside URLab (RULES.md R6-R9, R14-R16). The ring is one URLab articulation holding two R1s,
// red_ and blue_ (tools/duel_scene.py). MuJoCo steps them; this component only reads state and writes ctrl, on URLab's
// physics thread, every 5 ms physics step:
//   Bind (once, after URLab compiles the scene): reapply the contract's physics.option and the scene fingerprint
//     (free-joint defaults, gains, masses, contacts) over URLab's rebuild for each fighter (R15), assert, load the brain.
//   ComputeAndApply (200 Hz): every Decimation-th step, per fighter: its own 131 observation (nothing about the
//     opponent: the brain stays 131-only), the shared policy (50 Hz), targets clip(default + a*scale, soft_lo, soft_hi),
//     then the world's 10 ms latency delay line. Masked roles are PD-held at default. Nothing here allocates.

#include "CoreMinimal.h"
#include "BoxContract.gen.h"
#include "BoxPolicy.h"
#include "PoBoxThirdParty.h"
POBOX_MUJOCO_INCLUDES_START
#include "MuJoCo/Components/Controllers/MjArticulationController.h"
#include <mujoco/mujoco.h>
POBOX_MUJOCO_INCLUDES_END
#include <atomic>
#include "BoxController.generated.h"

UENUM()
enum class EBoxControlMode : uint8
{
	Policy,		// the ONNX brain drives the 28 roles
	Hold		// PD hold at the contract defaults (no brain, or brain refused)
};

/** One R1 in the ring: its indices, its per-step state, and what /diag reads (atomics, written by physics). */
struct FBoxFighter
{
	FString Prefix;

	// resolved at bind (per role; -1 where masked / absent)
	int32 RoleQ[BoxContract::NRoles];
	int32 RoleV[BoxContract::NRoles];
	int32 RoleCtrl[BoxContract::NRoles];
	int32 RootQ = -1, RootV = -1, RootBody = -1;
	double Home[7];				// free-joint home: corner position + facing, UNITE stand height
	bool bBound = false;

	// physics thread only
	double ResetTime = 0.0;
	double FallTime = -1.0;
	float Obs[BoxContract::NObs];
	float Action[BoxContract::NAction];
	float PrevAction[BoxContract::NAction];
	double Target[BoxContract::NRoles];
	static constexpr int32 MaxDelay = 8;	// physics steps (40 ms > the world's 10 ms)
	double DelayLine[MaxDelay][BoxContract::NRoles];
	int32 DelayHead = 0;

	// game thread -> physics thread
	std::atomic<float> CmdVx{ 0.f }, CmdVy{ 0.f }, CmdWz{ 0.f };
	std::atomic<bool> bPushRequested{ false };
	std::atomic<bool> bResetRequested{ false };
	FVector PendingPush = FVector::ZeroVector;	// written before bPushRequested is set

	// physics thread -> /diag
	std::atomic<uint64> PolicySteps{ 0 };
	std::atomic<int32> Falls{ 0 };
	std::atomic<double> PelvisZ{ 0.0 };
	std::atomic<double> X{ 0.0 }, Y{ 0.0 }, Yaw{ 0.0 };
	std::atomic<bool> bFallen{ false };

	// contact events for sound (physics thread counts, game thread plays whatever is new)
	std::atomic<int32> Footsteps{ 0 };		// a foot touching down
	std::atomic<int32> Impacts{ 0 };		// a hard robot-robot contact
	std::atomic<int32> Thuds{ 0 };			// a body (not a foot) hitting the canvas hard
	std::atomic<float> LastImpactN{ 0.f };
	uint8 FeetDown = 0;						// physics thread: bit 0 left, bit 1 right
	double LastImpactT = -1.0, LastThudT = -1.0;
};

UCLASS(ClassGroup = (PoBox), meta = (BlueprintSpawnableComponent))
class POBOXUNREAL_API UBoxController : public UMjArticulationController
{
	GENERATED_BODY()

public:
	/** The fighters in the scene, by name prefix (tools/duel_scene.py writes red_ and blue_). */
	UPROPERTY(EditAnywhere, Category = "PoBox")
	TArray<FString> FighterPrefixes = { TEXT("red_"), TEXT("blue_") };

	/** The .onnx both fighters run, relative to the project dir (its sidecar, card and train_log.csv sit beside it).
	 *  Empty = the first PoBoxUnreal entry in agents/registry.json. Overridden by -BoxBrain=<path>. */
	UPROPERTY(EditAnywhere, Category = "PoBox")
	FString BrainPath;

	/** Content/Data/ring_fingerprint.json (tools/fingerprint.py): MuJoCo's own compile of the scene, written back here. */
	UPROPERTY(EditAnywhere, Category = "PoBox")
	FString FingerprintPath = TEXT("Content/Data/ring_fingerprint.json");

	/** Seconds a fallen R1 lies before it is reset to its corner. */
	UPROPERTY(EditAnywhere, Category = "PoBox")
	float ResetAfterFallS = 2.0f;

	virtual void Bind(mjModel* m, mjData* d, const TMap<int32, UMjActuator*>& ActuatorIdMap) override;
	virtual void ComputeAndApply(mjModel* m, mjData* d, uint8 Source) override;
	virtual FString GetKindName() const override { return TEXT("pobox_r1_duel"); }

	// --- game thread ---
	int32 NumFighters() const { return Fighters.Num(); }
	int32 FindFighter(const FString& FighterPrefix) const;
	const FBoxFighter* GetFighter(int32 i) const { return Fighters.IsValidIndex(i) ? Fighters[i].Get() : nullptr; }
	void SetCommand(int32 i, float Vx, float Vy, float Wz);
	/** A shove: a velocity change (m/s, MuJoCo world frame) added to the pelvis, like the envelope's pushes (<= 0.8). */
	void RequestPush(int32 i, const FVector& MjDeltaV);
	void RequestReset(int32 i);
	void SetMode(EBoxControlMode M) { Mode.store(M); }
	/** Off during a bout: the referee counts a knockdown, then the bout resets the R1 at its corner. */
	void SetAutoReset(bool b) { bAutoReset.store(b); }

	// --- profiling (R34): ComputeAndApply cost on the physics thread, and allocations in it (BoxAlloc, -BoxSelfTest) ---
	double GetTickUsAvg() const { const uint64 N = TickCount.load(); return N ? TickUsSum.load() / N : 0.0; }
	double GetTickUsMax() const { return TickUsMax.load(); }
	uint64 GetTickAllocsTotal() const { return TickAllocsTotal.load(); }
	uint64 GetTickAllocsMax() const { return TickAllocsMax.load(); }
	uint64 GetTicksMeasured() const { return TickCount.load(); }
	bool IsCountingAllocs() const;

	// --- read by /diag ---
	const FBoxBrainStatus& GetBrainStatus() const { return Policy.GetStatus(); }
	const FBoxPolicy& GetPolicy() const { return Policy; }
	EBoxControlMode GetMode() const { return Mode.load(); }
	FString GetBindReport() const { return BindReport; }
	bool IsReady() const { return bReady; }
	int32 GetLatencySteps() const { return LatencySteps; }
	uint64 GetPhysicsSteps() const { return PhysicsSteps.load(); }
	double GetSimTime() const { return SimTime.load(); }
	const FString& GetScenePrefix() const { return ScenePrefix; }

	/** Every live controller. */
	static TArray<TWeakObjectPtr<UBoxController>> Live;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	bool ApplyFingerprint(mjModel* m, FString& Report);
	bool BindFighter(const mjModel* m, FBoxFighter& F, FString& Report);
	void ResetFighter(const mjModel* m, mjData* d, FBoxFighter& F);
	void StepFighter(const mjModel* m, mjData* d, FBoxFighter& F, bool bPolicyTick);
	void ScanContacts(const mjModel* m, const mjData* d);
	FString ResolveBrainPath() const;

	FBoxPolicy Policy;
	TArray<TUniquePtr<FBoxFighter>> Fighters;
	FString ScenePrefix;	// URLab's prefix for this articulation (prepended to every name)
	FString BindReport;
	bool bReady = false;
	int32 LatencySteps = 2;	// world.json action_latency_ms 10 / timestep 5 ms
	uint64 StepCount = 0;
	std::atomic<uint64> PhysicsSteps{ 0 };
	std::atomic<double> SimTime{ 0.0 };
	std::atomic<EBoxControlMode> Mode{ EBoxControlMode::Policy };
	double HomeZ = 0.7332;
	std::atomic<bool> bAutoReset{ true };

	// geom -> fighter (-1 = the ring) and foot side (0 none, 1 left, 2 right); built at bind, read-only after
	TArray<int8> GeomOwner;
	TArray<uint8> GeomFoot;

	std::atomic<double> TickUsSum{ 0.0 }, TickUsMax{ 0.0 };
	std::atomic<uint64> TickCount{ 0 }, TickAllocsTotal{ 0 }, TickAllocsMax{ 0 };
};
