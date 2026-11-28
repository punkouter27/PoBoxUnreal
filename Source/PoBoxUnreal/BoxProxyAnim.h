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

protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override { return new FBoxDisplayAnimProxy(this); }
	virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override { delete InProxy; }
};
