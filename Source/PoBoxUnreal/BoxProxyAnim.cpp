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
		const FTransform RefComponent = Parent.IsValid() ? Local * Component[Parent.GetInt()] : Local;
		Component[B.GetInt()] = RefComponent;
		if (ComponentTargets.IsValidIndex(Ref) && HasTarget[Ref])
		{
			// MuJoCo's position and rotation; the bone keeps its reference component-space scale (the FBX import's
			// metre->cm factor lives there), so skinning (target * ref^-1) leaves the mesh at its true size
			Component[B.GetInt()] = FTransform(ComponentTargets[Ref].GetRotation(), ComponentTargets[Ref].GetLocation(), RefComponent.GetScale3D());
		}
	}
	// local = C * parent^-1, scale included: the FBX import puts its metre->cm factor on the "root" bone (no sim body),
	// so a child's local translation is in the root's scaled frame and composes back to exactly the target
	for (FCompactPoseBoneIndex B : Pose.ForEachBoneIndex())
	{
		const int32 Ref = Bones.MakeMeshPoseIndex(B).GetInt();
		if (!(ComponentTargets.IsValidIndex(Ref) && HasTarget[Ref])) continue;	// no sim body: keep its ref local
		const FCompactPoseBoneIndex Parent = Bones.GetParentBoneIndex(B);
		Pose[B] = Parent.IsValid() ? Component[B.GetInt()].GetRelativeTransform(Component[Parent.GetInt()]) : Component[B.GetInt()];
	}
	return true;
}

// ------------------------------------------------------------------------------------------------- display (retarget)

bool UBoxDisplayAnimInstance::IsRetargeting() const
{
	const FBoxDisplayAnimProxy& P = GetProxyOnGameThread<FBoxDisplayAnimProxy>();
	return P.bReady;
}

void UBoxDisplayAnimInstance::GetFootIk(float& OutMaxCm, int32& OutOverCap, int32& OutFrames) const
{
	const FBoxDisplayAnimProxy& P = GetProxyOnGameThread<FBoxDisplayAnimProxy>();
	OutMaxCm = P.MaxCorrectionCm.load();
	OutOverCap = P.FramesOverCap.load();
	OutFrames = P.Frames.load();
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
	for (FTransform& T : SourcePose) T.SetScale3D(FVector::OneVector);	// the retargeter wants scale baked into translation
	Processor.ApplySourceScaleToPose(SourcePose);
	Processor.OnAnimGraphPreUpdateMainThread(*const_cast<USkeletalMeshComponent*>(Src), *const_cast<USkeletalMeshComponent*>(Dst));
	Retargeter = I->Retargeter;
	if (TargetMesh != Dst->GetSkeletalMeshAsset())
	{
		TargetMesh = Dst->GetSkeletalMeshAsset();
		// the Mannequin's feet in its reference pose (component space): their rest height above the floor
		const FReferenceSkeleton& RS = TargetMesh->GetRefSkeleton();
		const TCHAR* Feet[2] = { TEXT("foot_l"), TEXT("foot_r") };
		const TCHAR* Balls[2] = { TEXT("ball_l"), TEXT("ball_r") };
		for (int32 s = 0; s < 2; ++s)
		{
			FootRef[s] = RS.FindBoneIndex(Feet[s]);
			BallRef[s] = RS.FindBoneIndex(Balls[s]);
			FTransform T = FTransform::Identity;
			for (int32 b = FootRef[s]; b != INDEX_NONE; b = RS.GetParentIndex(b)) T = T * RS.GetRefBonePose()[b];
			FootRestZ[s] = FootRef[s] != INDEX_NONE ? (float)T.GetLocation().Z : 0.f;
		}
	}
	ComponentZ = Dst->GetComponentLocation().Z;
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
	// cosmetic foot IK: bring each foot to its rest height over the canvas, correction capped at 2 cm. A foot more than
	// 5 cm off is airborne (a step) and left alone; a needed correction above the cap is counted, never applied (§6).
	float Applied = 0.f;
	bool bOver = false;
	for (int32 s = 0; s < 2; ++s)
	{
		if (FootRef[s] == INDEX_NONE) continue;
		const FCompactPoseBoneIndex Foot = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(FootRef[s]));
		if (!Foot.IsValid()) continue;
		FTransform T = CSPose.GetComponentSpaceTransform(Foot);
		const float Err = (float)(FootRestZ[s] - ComponentZ - T.GetLocation().Z);	// + = the foot is in the canvas
		if (FMath::Abs(Err) > 5.f) continue;
		if (FMath::Abs(Err) > FootIkCapCm) bOver = true;
		const float Corr = FMath::Clamp(Err, -FootIkCapCm, FootIkCapCm);
		Applied = FMath::Max(Applied, FMath::Abs(Corr));
		T.AddToTranslation(FVector(0, 0, Corr));
		CSPose.SetComponentSpaceTransform(Foot, T);
		if (BallRef[s] != INDEX_NONE)
		{
			const FCompactPoseBoneIndex Ball = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(BallRef[s]));
			if (Ball.IsValid())
			{
				FTransform B = CSPose.GetComponentSpaceTransform(Ball);
				B.AddToTranslation(FVector(0, 0, Corr));
				CSPose.SetComponentSpaceTransform(Ball, B);
			}
		}
	}
	LastCorrectionCm.store(Applied);
	if (Applied > MaxCorrectionCm.load()) MaxCorrectionCm.store(Applied);
	if (bOver) FramesOverCap.fetch_add(1);
	Frames.fetch_add(1);
	UE_LOG(LogTemp, VeryVerbose, TEXT("PoBox foot IK: %.2f cm this frame (cap %.0f)"), Applied, FootIkCapCm);

	FCSPose<FCompactPose>::ConvertComponentPosesToLocalPoses(CSPose, Output.Pose);
	const TArray<FTransform>& RefPose = TargetMesh->GetRefSkeleton().GetRefBonePose();
	for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
	{
		const int32 Ref = Bones.MakeMeshPoseIndex(B).GetInt();
		if (RefPose.IsValidIndex(Ref)) Output.Pose[B].SetScale3D(Output.Pose[B].GetScale3D() + RefPose[Ref].GetScale3D() - FVector::OneVector);
	}
	return true;
}
