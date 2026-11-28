#pragma once

// What the player sees of one R1 (UNREAL-HUMANOID.md §1, §5, R29-R34).
//   MuJoCo (URLab, authority) --body xpos/xquat--> SK_unitree_r1_a5_Proxy (exact pose copy)
//                                                 --IK Retargeter--> Mannequin-compatible display mesh (optional)
// Fixed-step sim, interpolated render: the last two MuJoCo states are blended (lerp / slerp) at the render time, never
// extrapolated (at most one 20 ms control tick of display latency). This actor sits at the world origin with identity
// transform, so proxy component space = UE world space. It never moves the creature: no Chaos, no Character Movement,
// no animation clips (R33). URLab's own per-body visual meshes are hidden; the proxy is the visual.

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BoxCreatureVisual.generated.h"

class UBoxController;
class UIKRetargeter;
class USkeletalMesh;
class USkeletalMeshComponent;
class UBoxProxyAnimInstance;

USTRUCT()
struct FBoxBodyState
{
	GENERATED_BODY()
	double SimTime = -1.0;
	TArray<FTransform> Bodies;	// per proxy target (UE world), in BodyIds order
};

UCLASS()
class POBOXUNREAL_API ABoxCreatureVisual : public AActor
{
	GENERATED_BODY()

public:
	ABoxCreatureVisual();

	/** Which R1 of the ring this actor shows (tools/duel_scene.py prefixes: red_, blue_). */
	UPROPERTY(EditAnywhere, Category = "PoBox")
	FString FighterPrefix = TEXT("red_");

	UPROPERTY(VisibleAnywhere, Category = "PoBox")
	TObjectPtr<USkeletalMeshComponent> Proxy;

	UPROPERTY(VisibleAnywhere, Category = "PoBox")
	TObjectPtr<USkeletalMeshComponent> Display;

	UPROPERTY(EditAnywhere, Category = "PoBox")
	TSoftObjectPtr<USkeletalMesh> ProxyMesh = TSoftObjectPtr<USkeletalMesh>(FSoftObjectPath(TEXT("/Game/Creatures/unitree_r1_a5/SK_unitree_r1_a5_Proxy.SK_unitree_r1_a5_Proxy")));

	UPROPERTY(EditAnywhere, Category = "PoBox")
	TSoftObjectPtr<USkeletalMesh> DisplayMesh = TSoftObjectPtr<USkeletalMesh>(FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple")));

	UPROPERTY(EditAnywhere, Category = "PoBox")
	TSoftObjectPtr<UIKRetargeter> Retargeter = TSoftObjectPtr<UIKRetargeter>(FSoftObjectPath(TEXT("/Game/Creatures/unitree_r1_a5/RTG_unitree_r1_a5_to_Mannequin.RTG_unitree_r1_a5_to_Mannequin")));

	/** The display mesh stands beside the R1 (cm, +Y) so both can be seen; 0 overlays it. */
	UPROPERTY(EditAnywhere, Category = "PoBox")
	FVector DisplayOffset = FVector(0, 0, 0);

	virtual void Tick(float DeltaSeconds) override;

	void SetShowProxy(bool b);
	void SetShowDisplay(bool b);
	bool IsShowingProxy() const;
	bool IsShowingDisplay() const;
	bool IsDisplayRetargeting() const;
	/** Display-mesh foot IK: largest correction applied (cm, cap 2), frames that needed more, frames evaluated. */
	void GetFootIk(float& OutMaxCm, int32& OutOverCap, int32& OutFrames) const;
	/** The corner colour on the R1's accent parts (red_ red, blue_ blue), so the fighters can be told apart. */
	FLinearColor GetCornerColor() const;
	int32 TintedSlots = 0;
	UBoxController* GetController() const { return Controller.Get(); }
	int32 GetFighterIndex() const { return FighterIndex; }

	/** R34 proxy vs MuJoCo: worst position (mm) and rotation (deg) error over the measurement window, and frames seen. */
	double ProxyErrMm = 0.0, ProxyErrDeg = 0.0;
	int32 ProxyFrames = 0;
	bool bMeasureProxy = false;		// -BoxSelfTest: render the latest state exactly (no blend) and compare
	FString GetSetupReport() const { return SetupReport; }

protected:
	virtual void BeginPlay() override;

private:
	bool TryBind();
	bool PullSnapshot();
	void MeasureProxy();

	TWeakObjectPtr<UBoxController> Controller;
	TArray<int32> BodyIds;			// MuJoCo body id per target
	TArray<int32> BoneIds;			// proxy ref-skeleton bone per target
	FBoxBodyState Prev, Curr;
	double RenderTime = -1.0;
	double MeasuredTime = -1.0;
	int32 FighterIndex = INDEX_NONE;
	bool bBound = false;
	FString SetupReport;
};
