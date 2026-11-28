#pragma once

// Pose copy for the sim proxy (UNREAL-HUMANOID.md §1-2, R29): every MuJoCo body's world transform goes onto the proxy
// bone of the same name. No IK, no blending, no retargeting at this stage. Native anim instances (no AnimBP graph), so
// the pose path is code that a test can check.
//   UBoxProxyAnimInstance  : component-space targets in, local bone pose out (bones not in the sim keep ref pose).
//   UBoxDisplayAnimInstance: one IK Retargeter (RTG_<id>_to_Mannequin) from the proxy component onto a
//                            Mannequin-compatible mesh, at runtime. Display only; nothing flows back to the sim.

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "Retargeter/IKRetargetProcessor.h"
#include <atomic>
#include "BoxProxyAnim.generated.h"

class UIKRetargeter;

struct FBoxProxyAnimProxy : public FAnimInstanceProxy
{
	using FAnimInstanceProxy::FAnimInstanceProxy;
	virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override;
	virtual bool Evaluate(FPoseContext& Output) override;

	TArray<FTransform> ComponentTargets;	// per ref-skeleton bone, component space
	TArray<uint8> HasTarget;
};

UCLASS(Transient, NotBlueprintable)
class POBOXUNREAL_API UBoxProxyAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	/** Ref-skeleton bone index -> component-space transform. Written on the game thread before animation evaluates. */
	TArray<FTransform> ComponentTargets;
	TArray<uint8> HasTarget;

protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override { return new FBoxProxyAnimProxy(this); }
	virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override { delete InProxy; }
};

struct FBoxDisplayAnimProxy : public FAnimInstanceProxy
{
	using FAnimInstanceProxy::FAnimInstanceProxy;
	virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override;
	virtual bool Evaluate(FPoseContext& Output) override;

	FIKRetargetProcessor Processor;
	TArray<FTransform> SourcePose;		// proxy component-space pose, copied on the game thread
	const UIKRetargeter* Retargeter = nullptr;
	const USkeletalMesh* SourceMesh = nullptr;
	const USkeletalMesh* TargetMesh = nullptr;
	bool bReady = false;

	// cosmetic foot IK (UNREAL-HUMANOID.md §6): display mesh only, capped at 2 cm, measured every frame
	static constexpr float FootIkCapCm = 2.f;
	int32 FootRef[2] = { INDEX_NONE, INDEX_NONE };	// foot_l, foot_r (ref skeleton)
	int32 BallRef[2] = { INDEX_NONE, INDEX_NONE };	// ball_l, ball_r
	float FootRestZ[2] = { 0.f, 0.f };				// ankle height above the floor in the reference pose (cm)
	double ComponentZ = 0.0;						// the display component's world z: the canvas is world z = 0
	std::atomic<float> LastCorrectionCm{ 0.f }, MaxCorrectionCm{ 0.f };
	std::atomic<int32> FramesOverCap{ 0 }, Frames{ 0 };
};

UCLASS(Transient, NotBlueprintable)
class POBOXUNREAL_API UBoxDisplayAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	UPROPERTY(Transient)
	TObjectPtr<UIKRetargeter> Retargeter;

	UPROPERTY(Transient)
	TWeakObjectPtr<USkeletalMeshComponent> Source;

	bool IsRetargeting() const;
	/** Foot IK stats: largest applied correction (cm, <= 2), frames whose needed correction exceeded the cap, frames. */
	void GetFootIk(float& OutMaxCm, int32& OutOverCap, int32& OutFrames) const;

protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override { return new FBoxDisplayAnimProxy(this); }
	virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override { delete InProxy; }
};
