#include "BoxProxyAnim.h"

#include "Animation/AnimNodeBase.h"
#include "BonePose.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Retargeter/IKRetargeter.h"

// ------------------------------------------------------------------------------------------------- proxy (pose copy)

void FBoxProxyAnimProxy::PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds)
{
	FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
	const UBoxProxyAnimInstance* I = CastChecked<UBoxProxyAnimInstance>(InAnimInstance);
	ComponentTargets = I->ComponentTargets;	// same size every frame after the first: no reallocation
	HasTarget = I->HasTarget;
}

bool FBoxProxyAnimProxy::Evaluate(FPoseContext& Output)
{
	FCompactPose& Pose = Output.Pose;
	Pose.ResetToRefPose();
	const FBoneContainer& Bones = Pose.GetBoneContainer();
	if (ComponentTargets.IsEmpty()) return true;

	// component-space target per compact bone (ref pose chain where a bone has no sim body), then local = C * parent^-1
	const int32 N = Pose.GetNumBones();
	TArray<FTransform, TInlineAllocator<64>> Component;
	Component.SetNumUninitialized(N);
	for (FCompactPoseBoneIndex B : Pose.ForEachBoneIndex())
	{
		const int32 Ref = Bones.MakeMeshPoseIndex(B).GetInt();
		const FCompactPoseBoneIndex Parent = Bones.GetParentBoneIndex(B);
		const FTransform Local = Pose[B];
		if (ComponentTargets.IsValidIndex(Ref) && HasTarget[Ref]) Component[B.GetInt()] = ComponentTargets[Ref];
		else Component[B.GetInt()] = Parent.IsValid() ? Local * Component[Parent.GetInt()] : Local;
	}
	for (FCompactPoseBoneIndex B : Pose.ForEachBoneIndex())
	{
		const FCompactPoseBoneIndex Parent = Bones.GetParentBoneIndex(B);
		FTransform L = Parent.IsValid() ? Component[B.GetInt()].GetRelativeTransform(Component[Parent.GetInt()]) : Component[B.GetInt()];
		L.SetScale3D(FVector::OneVector);
		Pose[B] = L;
	}
	return true;
}

// ------------------------------------------------------------------------------------------------- display (retarget)

bool UBoxDisplayAnimInstance::IsRetargeting() const
{
	const FBoxDisplayAnimProxy& P = GetProxyOnGameThread<FBoxDisplayAnimProxy>();
	return P.bReady;
}

void FBoxDisplayAnimProxy::PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds)
{
	FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
	UBoxDisplayAnimInstance* I = CastChecked<UBoxDisplayAnimInstance>(InAnimInstance);
	const USkeletalMeshComponent* Src = I->Source.Get();
	const USkeletalMeshComponent* Dst = I->GetSkelMeshComponent();
	bReady = false;
	if (!I->Retargeter || !Src || !Dst || !Src->GetSkeletalMeshAsset() || !Dst->GetSkeletalMeshAsset()) return;

	if (!Processor.WasInitializedWithTheseAssets(Src->GetSkeletalMeshAsset(), Dst->GetSkeletalMeshAsset(), I->Retargeter))
	{
		FRetargetInitParameters Params;
		Params.SourceSkeletalMesh = Src->GetSkeletalMeshAsset();
		Params.TargetSkeletalMesh = Dst->GetSkeletalMeshAsset();
		Params.RetargeterAsset = I->Retargeter;
		Processor.Initialize(Params);
	}
	if (!Processor.IsInitialized()) return;
	const TArray<FTransform>& CS = Src->GetComponentSpaceTransforms();
	if (CS.Num() != Processor.GetSkeleton(ERetargetSourceOrTarget::Source).BoneNames.Num()) return;
	SourcePose = CS;
	Processor.ApplySourceScaleToPose(SourcePose);
	Processor.OnAnimGraphPreUpdateMainThread(*const_cast<USkeletalMeshComponent*>(Src), *const_cast<USkeletalMeshComponent*>(Dst));
	Retargeter = I->Retargeter;
	TargetMesh = Dst->GetSkeletalMeshAsset();
	bReady = true;
}

bool FBoxDisplayAnimProxy::Evaluate(FPoseContext& Output)
{
	Output.Pose.ResetToRefPose();
	if (!bReady || !Processor.IsInitialized()) return true;
	Processor.OnAnimGraphEvaluateAnyThread(Output);
	FRetargetProfile Profile;
	Profile.MergeWithOtherProfile(Retargeter->GetCurrentProfile() ? *Retargeter->GetCurrentProfile() : Profile);
	FRetargetRunParameters Params;
	Params.SourceGlobalPose = &SourcePose;
	Params.Profile = &Profile;
	const TArray<FTransform>& Global = Processor.RunRetargeter(Params);

	// component -> local, keeping the mesh's own ref scale (as AnimNode_RetargetPoseFromMesh does)
	FCSPose<FCompactPose> CSPose;
	CSPose.InitPose(Output.Pose);
	const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
	for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
	{
		const int32 Ref = Bones.MakeMeshPoseIndex(B).GetInt();
		if (Global.IsValidIndex(Ref)) CSPose.SetComponentSpaceTransform(B, Global[Ref]);
	}
	FCSPose<FCompactPose>::ConvertComponentPosesToLocalPoses(CSPose, Output.Pose);
	const TArray<FTransform>& RefPose = TargetMesh->GetRefSkeleton().GetRefBonePose();
	for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
	{
		const int32 Ref = Bones.MakeMeshPoseIndex(B).GetInt();
		if (RefPose.IsValidIndex(Ref)) Output.Pose[B].SetScale3D(Output.Pose[B].GetScale3D() + RefPose[Ref].GetScale3D() - FVector::OneVector);
	}
	return true;
}
