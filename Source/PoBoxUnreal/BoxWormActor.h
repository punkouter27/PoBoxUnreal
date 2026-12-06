#pragma once

// UNITE worm3 actor on the PoBoxUnreal boxing ring floor (RULES.md R3, R6-R14, R16, R32, R41, R47).
// MuJoCo 4.1.0 compiles data/assets/ring_worm.xml directly (mounting UNITE's unmodified worm3/creature.xml on the
// ring floor), steps at 200 Hz (0.005 s), and queries the verified ONNX brain (unite/brains/worm3_crawl_v1/policy.onnx)
// at 50 Hz through NNERuntimeORTCpu using UniteContract_worm3::BuildObs / MapAction from Unite/worm3.gen.h.
// Because worm3 is a primitive creature with no skin.glb (R47), each MuJoCo geom is rendered directly from d->geom_xpos
// / d->geom_xmat via BoxConvert onto Chaos-free static mesh primitives.

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "PoBoxThirdParty.h"
#include "Unite/worm3.gen.h"
POBOX_MUJOCO_INCLUDES_START
#include <mujoco/mujoco.h>
POBOX_MUJOCO_INCLUDES_END
#include "BoxWormActor.generated.h"

class UStaticMeshComponent;
namespace UE::NNE { class IModelInstanceCPU; }

UCLASS()
class POBOXUNREAL_API ABoxWormActor : public AActor
{
	GENERATED_BODY()

public:
	ABoxWormActor();

	/** Relative to ProjectDir. */
	UPROPERTY(EditAnywhere, Category = "PoBox|Worm")
	FString SceneXmlPath = TEXT("data/assets/ring_worm.xml");

	/** Relative to ProjectDir (overridden by -BoxWormBrain=<path>). */
	UPROPERTY(EditAnywhere, Category = "PoBox|Worm")
	FString BrainOnnxPath = TEXT("unite/brains/worm3_crawl_v1/policy.onnx");

	/** Heading-frame crawl speed command (m/s, clamped to the card's vx range [0.08, 0.15]). */
	UPROPERTY(EditAnywhere, Category = "PoBox|Worm")
	float CommandVx = 0.13f;

	/** Starting X/Y on the boxing ring canvas (MuJoCo metres). */
	UPROPERTY(EditAnywhere, Category = "PoBox|Worm")
	FVector2D StartPosMj = FVector2D(-0.45, 0.0);

	/** When true, Tick() does not advance physics automatically (caller drives StepFixed for frame-locked capture). */
	bool bExternalStep = false;

	virtual void Tick(float DeltaSeconds) override;

	/** Advance MuJoCo + policy by an exact simulation interval and refresh UE visuals. */
	void StepFixed(double Seconds);

	bool IsReady() const { return bReady; }
	bool IsPolicyLoaded() const { return Net.IsValid(); }
	double GetSimTime() const { return Data ? Data->time : 0.0; }
	uint64 GetPolicySteps() const { return PolicySteps; }
	double GetMovedMeters() const;
	FVector GetWormPositionUE() const;
	FVector GetWormForwardUE() const;
	const FString& GetStatusLine() const { return StatusLine; }
	const FString& GetBrainName() const { return BrainName; }

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	struct FGeomVisual
	{
		int32 GeomId = -1;
		int32 GeomType = 0;
		double RadiusM = 0.0;
		double HalfLenM = 0.0;
		TObjectPtr<UStaticMeshComponent> BodyComp;
		TObjectPtr<UStaticMeshComponent> CapA;
		TObjectPtr<UStaticMeshComponent> CapB;
	};

	bool VerifyAndLoadPolicy(const FString& OnnxFullPath, FString& OutError);
	bool InitMuJoCo(FString& OutError);
	void BuildVisuals();
	void StepOnePhysicsTick();
	void SyncVisuals();

	mjModel* Model = nullptr;
	mjData* Data = nullptr;

	int32 RootBodyId = -1;
	int32 RootQ = -1;
	int32 RootV = -1;
	int32 RoleQ[UniteContract_worm3::kNRoles];
	int32 RoleV[UniteContract_worm3::kNRoles];
	int32 RoleCtrl[UniteContract_worm3::kNRoles];

	float Obs[UniteContract_worm3::kNObs];
	float Action[UniteContract_worm3::kNAction];
	float PrevAction[UniteContract_worm3::kNAction];
	float Targets[UniteContract_worm3::kNRoles];

	TSharedPtr<UE::NNE::IModelInstanceCPU> Net;
	TArray<FGeomVisual> GeomVisuals;

	double AccumulatorS = 0.0;
	double GaitPhase = 0.0;
	uint64 PhysicsStepCount = 0;
	uint64 PolicySteps = 0;
	FVector2D InitialRootXY = FVector2D::ZeroVector;
	float CmdLoVx = 0.08f;
	float CmdHiVx = 0.15f;

	bool bReady = false;
	FString BrainName = TEXT("worm3_crawl_v1");
	FString StatusLine;
};
