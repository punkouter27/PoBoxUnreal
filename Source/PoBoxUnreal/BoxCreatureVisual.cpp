#include "BoxCreatureVisual.h"

#include "BoxContract.gen.h"
#include "BoxController.h"
#include "BoxConvert.h"
#include "BoxProxyAnim.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "EngineUtils.h"
#include "PoBoxThirdParty.h"
#include "PoBoxUnreal.h"
#include "Retargeter/IKRetargeter.h"
POBOX_MUJOCO_INCLUDES_START
#include "MuJoCo/Core/AMjManager.h"
#include "MuJoCo/Core/MjArticulation.h"
#include "MuJoCo/Core/MjPhysicsEngine.h"
#include "MuJoCo/Core/MjRenderSnapshot.h"
#include <mujoco/mujoco.h>
POBOX_MUJOCO_INCLUDES_END

ABoxCreatureVisual::ABoxCreatureVisual()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PrePhysics;	// write the pose buffer before animation evaluates (§5 tick order)
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Proxy = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Proxy"));
	Proxy->SetupAttachment(RootComponent);
	Display = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Display"));
	Display->SetupAttachment(RootComponent);
	for (USkeletalMeshComponent* C : { Proxy.Get(), Display.Get() })
	{
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);	// R33: no Chaos on the creature
		C->SetSimulatePhysics(false);
		C->bEnableUpdateRateOptimizations = false;				// hero creature (§7)
		C->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		C->SetAnimationMode(EAnimationMode::AnimationCustomMode);
	}
	Display->SetVisibility(false);
}

void ABoxCreatureVisual::BeginPlay()
{
	Super::BeginPlay();
	SetActorTransform(FTransform::Identity);
	if (USkeletalMesh* M = ProxyMesh.LoadSynchronous())
	{
		Proxy->SetSkeletalMeshAsset(M);
		Proxy->SetAnimInstanceClass(UBoxProxyAnimInstance::StaticClass());
		// LOD1 (Scripts/build_proxy_lods.py, ~1/3 of Unitree's STL triangles, every bone kept): the broadcast cameras
		// never come close enough to see LOD0's detail, and every shadow pass draws the R1 again (ProfileGPU 2026-11-28)
		if (M->GetLODNum() > 1) Proxy->SetForcedLOD(2);
		// corner colour on the accent parts (head, knees): a dynamic instance of M_R1_Tint (Scripts/build_materials.py)
		UMaterialInterface* TintBase = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Creatures/unitree_r1_a5/M_R1_Tint.M_R1_Tint"));
		const TArray<FName> Slots = Proxy->GetMaterialSlotNames();
		for (int32 i = 0; TintBase && i < Proxy->GetNumMaterials(); ++i)
		{
			const UMaterialInterface* Mat = Proxy->GetMaterial(i);
			const bool bAccent = (Mat && Mat->GetName().Contains(TEXT("Accent"))) || (Slots.IsValidIndex(i) && Slots[i].ToString().Contains(TEXT("Accent")));
			if (!bAccent) continue;
			UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(TintBase, this);
			Mid->SetVectorParameterValue(TEXT("Tint"), GetCornerColor());
			Proxy->SetMaterial(i, Mid);
			++TintedSlots;
		}
		if (!TintBase) SetupReport += TEXT("tint material missing; ");
	}
	else SetupReport += TEXT("proxy mesh missing; ");
	if (USkeletalMesh* D = DisplayMesh.LoadSynchronous())
	{
		Display->SetSkeletalMeshAsset(D);
		Display->SetAnimInstanceClass(UBoxDisplayAnimInstance::StaticClass());
		Display->SetRelativeLocation(DisplayOffset);
		if (UBoxDisplayAnimInstance* I = Cast<UBoxDisplayAnimInstance>(Display->GetAnimInstance()))
		{
			I->Retargeter = Retargeter.LoadSynchronous();
			I->Source = Proxy;
			if (!I->Retargeter) SetupReport += TEXT("retargeter missing; ");
		}
	}
	else SetupReport += TEXT("display mesh missing; ");
	bMeasureProxy = FParse::Param(FCommandLine::Get(), TEXT("BoxSelfTest"));
}

bool ABoxCreatureVisual::TryBind()
{
	AAMjManager* Mgr = AAMjManager::Instance;
	if (!Mgr || !Mgr->PhysicsEngine || !Mgr->PhysicsEngine->GetModel()) return false;
	for (const TWeakObjectPtr<UBoxController>& C : UBoxController::Live)
		if (C.IsValid() && C->IsReady() && C->FindFighter(FighterPrefix) != INDEX_NONE) { Controller = C; FighterIndex = C->FindFighter(FighterPrefix); break; }
	if (!Controller.IsValid() || !Proxy->GetSkeletalMeshAsset()) return false;

	// one target per proxy bone that names a MuJoCo body of this creature (§1: bones are the bodies, same names)
	const mjModel* m = Mgr->PhysicsEngine->GetModel();
	const FReferenceSkeleton& Ref = Proxy->GetSkeletalMeshAsset()->GetRefSkeleton();
	BodyIds.Reset();
	BoneIds.Reset();
	for (int32 Bone = 0; Bone < Ref.GetNum(); ++Bone)
	{
		const FString Name = Controller->GetScenePrefix() + FighterPrefix + Ref.GetBoneName(Bone).ToString();
		const int32 b = mj_name2id(m, mjOBJ_BODY, TCHAR_TO_UTF8(*Name));
		if (b > 0) { BodyIds.Add(b); BoneIds.Add(Bone); }
	}
	if (UBoxProxyAnimInstance* I = Cast<UBoxProxyAnimInstance>(Proxy->GetAnimInstance()))
	{
		I->ComponentTargets.Init(FTransform::Identity, Ref.GetNum());
		I->HasTarget.Init(0, Ref.GetNum());
	}

	// URLab's own per-body visuals are replaced by the proxy (and must never collide: Chaos stays off)
	int32 Hidden = 0;
	for (TActorIterator<AMjArticulation> It(GetWorld()); It; ++It)
		for (UActorComponent* C : It->GetComponents())
			if (UPrimitiveComponent* P = Cast<UPrimitiveComponent>(C))
			{
				P->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				P->SetSimulatePhysics(false);
				if (Cast<UStaticMeshComponent>(P)) { P->SetHiddenInGame(true); ++Hidden; }
			}
	SetupReport += FString::Printf(TEXT("%sproxy: %d of %d bones bound to MuJoCo bodies; %d URLab meshes hidden"), *FighterPrefix, BodyIds.Num(), Ref.GetNum(), Hidden);
	UE_LOG(LogPoBox, Log, TEXT("visual: %s"), *SetupReport);
	return BodyIds.Num() > 0;
}

bool ABoxCreatureVisual::PullSnapshot()
{
	AAMjManager* Mgr = AAMjManager::Instance;
	if (!Mgr || !Mgr->PhysicsEngine) return false;
	bool bNew = false;
	Mgr->PhysicsEngine->WithRenderState([&](const FMjRenderSnapshot& Snap)
	{
		if (Snap.SimTime == Curr.SimTime || Snap.XPos.Num() == 0) return;
		Swap(Prev, Curr);
		Curr.SimTime = Snap.SimTime;
		Curr.Bodies.SetNum(BodyIds.Num(), EAllowShrinking::No);
		for (int32 k = 0; k < BodyIds.Num(); ++k)
		{
			const int32 b = BodyIds[k];
			if (3 * b + 2 < Snap.XPos.Num() && 4 * b + 3 < Snap.XQuat.Num())
				Curr.Bodies[k] = BoxConvert::ToUE(Snap.XPos.GetData() + 3 * b, Snap.XQuat.GetData() + 4 * b);
		}
		bNew = true;
	});
	return bNew;
}

void ABoxCreatureVisual::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bBound) { bBound = TryBind(); if (!bBound) return; }
	PullSnapshot();
	if (Curr.SimTime < 0.0) return;
	if (Prev.SimTime < 0.0 || Prev.Bodies.Num() != Curr.Bodies.Num()) Prev = Curr;

	// render time chases the newest sim time; blend inside [Prev, Curr], never beyond Curr (no extrapolation)
	RenderTime = RenderTime < 0.0 ? Curr.SimTime : RenderTime + DeltaSeconds;
	RenderTime = FMath::Clamp(RenderTime, Prev.SimTime, Curr.SimTime);
	const double Span = Curr.SimTime - Prev.SimTime;
	const double Alpha = bMeasureProxy || Span <= 1e-9 ? 1.0 : (RenderTime - Prev.SimTime) / Span;

	UBoxProxyAnimInstance* I = Cast<UBoxProxyAnimInstance>(Proxy->GetAnimInstance());
	if (!I) return;
	for (int32 k = 0; k < BodyIds.Num(); ++k)
	{
		const FTransform& A = Prev.Bodies[k];
		const FTransform& B = Curr.Bodies[k];
		FTransform T;
		T.SetLocation(FMath::Lerp(A.GetLocation(), B.GetLocation(), Alpha));
		T.SetRotation(FQuat::Slerp(A.GetRotation(), B.GetRotation(), Alpha).GetNormalized());
		I->ComponentTargets[BoneIds[k]] = T;
		I->HasTarget[BoneIds[k]] = 1;
	}
	if (bMeasureProxy) MeasureProxy();
}

void ABoxCreatureVisual::MeasureProxy()
{
	// compares the pose the proxy actually rendered last frame with the MuJoCo state it was given (after the first frames)
	const TArray<FTransform>& CS = Proxy->GetComponentSpaceTransforms();
	if (CS.Num() == 0 || Curr.Bodies.Num() != BodyIds.Num()) return;
	if (MeasuredTime >= 0.0)
	{
		for (int32 k = 0; k < BodyIds.Num(); ++k)
		{
			if (!CS.IsValidIndex(BoneIds[k])) continue;
			const FTransform& Want = Prev.Bodies.IsValidIndex(k) && Prev.SimTime == MeasuredTime ? Prev.Bodies[k] : Curr.Bodies[k];
			const double Mm = 10.0 * FVector::Dist(CS[BoneIds[k]].GetLocation(), Want.GetLocation());
			const double Deg = FMath::RadiansToDegrees(CS[BoneIds[k]].GetRotation().AngularDistance(Want.GetRotation()));
			ProxyErrMm = FMath::Max(ProxyErrMm, Mm);
			ProxyErrDeg = FMath::Max(ProxyErrDeg, Deg);
		}
		++ProxyFrames;
	}
	MeasuredTime = Curr.SimTime;
}

void ABoxCreatureVisual::SetShowProxy(bool b) { Proxy->SetVisibility(b); }
void ABoxCreatureVisual::SetShowDisplay(bool b) { Display->SetVisibility(b); }
bool ABoxCreatureVisual::IsShowingProxy() const { return Proxy->IsVisible(); }
bool ABoxCreatureVisual::IsShowingDisplay() const { return Display->IsVisible(); }
FLinearColor ABoxCreatureVisual::GetCornerColor() const
{
	return FighterPrefix.StartsWith(TEXT("blue")) ? FLinearColor(0.05f, 0.25f, 1.0f) : FLinearColor(1.0f, 0.06f, 0.04f);
}

void ABoxCreatureVisual::GetFootIk(float& OutMaxCm, int32& OutOverCap, int32& OutFrames) const
{
	OutMaxCm = 0.f; OutOverCap = 0; OutFrames = 0;
	if (const UBoxDisplayAnimInstance* I = Cast<UBoxDisplayAnimInstance>(Display->GetAnimInstance())) I->GetFootIk(OutMaxCm, OutOverCap, OutFrames);
}

bool ABoxCreatureVisual::IsDisplayRetargeting() const
{
	const UBoxDisplayAnimInstance* I = Cast<UBoxDisplayAnimInstance>(Display->GetAnimInstance());
	return I && I->IsRetargeting();
}
