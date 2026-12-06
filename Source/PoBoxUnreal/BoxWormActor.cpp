#include "BoxWormActor.h"

#include "BoxConvert.h"
#include "BoxPolicy.h"
#include "BoxSha256.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NNE.h"
#include "NNEModelData.h"
#include "NNERuntimeCPU.h"
#include "PoBoxUnreal.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include <cmath>
#include <cstring>

namespace
{
	constexpr double kWormGaitPeriodS = 0.8;

	FString WormProjectPath(const FString& Rel)
	{
		return FPaths::IsRelative(Rel) ? FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), Rel)) : Rel;
	}

	TSharedPtr<FJsonObject> ReadWormJson(const FString& Path)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path)) return nullptr;
		TSharedPtr<FJsonObject> O;
		const TSharedRef<TJsonReader<>> R = TJsonReaderFactory<>::Create(Text);
		return FJsonSerializer::Deserialize(R, O) ? O : nullptr;
	}

	FString JsonStr(const FJsonObject& O, const TCHAR* Key)
	{
		FString V;
		return O.TryGetStringField(Key, V) ? V : FString();
	}

	constexpr const char* kWormRoleJoints[4] = { "seg1_pitch", "seg1_yaw", "seg2_pitch", "seg2_yaw" };
	constexpr const char* kWormRoleActuators[4] = { "act_seg1_pitch", "act_seg1_yaw", "act_seg2_pitch", "act_seg2_yaw" };
}

ABoxWormActor::ABoxWormActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PrePhysics;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	for (int32 i = 0; i < UniteContract_worm3::kNRoles; ++i)
	{
		RoleQ[i] = RoleV[i] = RoleCtrl[i] = -1;
		Targets[i] = UniteContract_worm3::kRoleDefaults[i];
	}
	std::memset(Obs, 0, sizeof(Obs));
	std::memset(Action, 0, sizeof(Action));
	std::memset(PrevAction, 0, sizeof(PrevAction));
}

void ABoxWormActor::BeginPlay()
{
	Super::BeginPlay();
	SetActorTransform(FTransform::Identity);

	FString CmdBrain;
	if (FParse::Value(FCommandLine::Get(), TEXT("BoxWormBrain="), CmdBrain) && !CmdBrain.IsEmpty())
	{
		BrainOnnxPath = CmdBrain;
	}

	FString Err;
	if (!InitMuJoCo(Err))
	{
		StatusLine = FString::Printf(TEXT("worm3 init failed: %s"), *Err);
		UE_LOG(LogPoBox, Error, TEXT("[BoxWorm] %s"), *StatusLine);
		return;
	}

	const FString FullBrain = WormProjectPath(BrainOnnxPath);
	FString PolicyErr;
	const bool bLoaded = VerifyAndLoadPolicy(FullBrain, PolicyErr);
	if (!bLoaded)
	{
		StatusLine = FString::Printf(TEXT("worm3 policy refused: %s"), *PolicyErr);
		UE_LOG(LogPoBox, Error, TEXT("[BoxWorm] %s"), *StatusLine);
	}
	else
	{
		StatusLine = FString::Printf(TEXT("%s (worm3, 67->12, PORTABLE, %s)"), *BrainName, UTF8_TO_TCHAR(UniteContract_worm3::kInterfaceSha256_16));
		UE_LOG(LogPoBox, Display, TEXT("[BoxWorm] ready: %s"), *StatusLine);
	}

	BuildVisuals();
	SyncVisuals();
	bReady = true;
}

void ABoxWormActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Net.Reset();
	if (Data) { mj_deleteData(Data); Data = nullptr; }
	if (Model) { mj_deleteModel(Model); Model = nullptr; }
	Super::EndPlay(EndPlayReason);
}

bool ABoxWormActor::InitMuJoCo(FString& OutError)
{
	const FString FullXml = WormProjectPath(SceneXmlPath);
	if (!FPaths::FileExists(FullXml))
	{
		OutError = FString::Printf(TEXT("missing scene XML at %s"), *FullXml);
		return false;
	}
	char ErrBuf[1024] = {};
	Model = mj_loadXML(TCHAR_TO_UTF8(*FullXml), nullptr, ErrBuf, sizeof(ErrBuf));
	if (!Model)
	{
		OutError = FString::Printf(TEXT("mj_loadXML failed: %s"), UTF8_TO_TCHAR(ErrBuf));
		return false;
	}
	Data = mj_makeData(Model);
	if (!Data)
	{
		OutError = TEXT("mj_makeData returned null");
		return false;
	}

	RootBodyId = mj_name2id(Model, mjOBJ_BODY, "seg0");
	if (RootBodyId < 0 || Model->body_jntnum[RootBodyId] <= 0 || Model->jnt_type[Model->body_jntadr[RootBodyId]] != mjJNT_FREE)
	{
		OutError = TEXT("worm3 root body 'seg0' with freejoint not found");
		return false;
	}
	const int32 RootJnt = Model->body_jntadr[RootBodyId];
	RootQ = Model->jnt_qposadr[RootJnt];
	RootV = Model->jnt_dofadr[RootJnt];

	for (int32 i = 0; i < 4; ++i)
	{
		const int32 j = mj_name2id(Model, mjOBJ_JOINT, kWormRoleJoints[i]);
		const int32 a = mj_name2id(Model, mjOBJ_ACTUATOR, kWormRoleActuators[i]);
		if (j < 0 || a < 0)
		{
			OutError = FString::Printf(TEXT("missing joint/actuator for role %d (%s)"), i, UTF8_TO_TCHAR(kWormRoleJoints[i]));
			return false;
		}
		RoleQ[i] = Model->jnt_qposadr[j];
		RoleV[i] = Model->jnt_dofadr[j];
		RoleCtrl[i] = a;
	}

	// Place worm on the boxing ring canvas (z = 0.045 m, facing +X).
	mj_resetData(Model, Data);
	Data->qpos[RootQ + 0] = StartPosMj.X;
	Data->qpos[RootQ + 1] = StartPosMj.Y;
	Data->qpos[RootQ + 2] = 0.045;
	Data->qpos[RootQ + 3] = 1.0;
	Data->qpos[RootQ + 4] = 0.0;
	Data->qpos[RootQ + 5] = 0.0;
	Data->qpos[RootQ + 6] = 0.0;
	mj_forward(Model, Data);

	InitialRootXY = FVector2D(Data->qpos[RootQ + 0], Data->qpos[RootQ + 1]);
	UE_LOG(LogPoBox, Display, TEXT("[BoxWorm] MuJoCo 4.1.0 loaded %s (nbody=%d ngeom=%d nu=%d timestep=%.4f)"),
		*FullXml, Model->nbody, Model->ngeom, Model->nu, Model->opt.timestep);
	return true;
}

bool ABoxWormActor::VerifyAndLoadPolicy(const FString& OnnxFullPath, FString& OutError)
{
	// 1. Verify worm3 entry in contracts.lock.json matches UniteContract_worm3 (R14, R26).
	const FString LockPath = WormProjectPath(TEXT("contracts.lock.json"));
	const TSharedPtr<FJsonObject> LockJson = ReadWormJson(LockPath);
	const TArray<TSharedPtr<FJsonValue>>* Creatures = nullptr;
	if (!LockJson || !LockJson->TryGetArrayField(TEXT("creatures"), Creatures))
	{
		OutError = TEXT("cannot read contracts.lock.json");
		return false;
	}
	bool bLocked = false;
	for (const TSharedPtr<FJsonValue>& V : *Creatures)
	{
		const TSharedPtr<FJsonObject> E = V->AsObject();
		if (!E.IsValid() || JsonStr(*E, TEXT("id")) != UTF8_TO_TCHAR(UniteContract_worm3::kCreature)) continue;
		const TSharedPtr<FJsonObject>* H = nullptr;
		const FJsonObject& Hashes = (E->TryGetObjectField(TEXT("hashes"), H) && H && (*H).IsValid()) ? **H : *E;
		const FString LI = JsonStr(Hashes, TEXT("interface_sha256"));
		const FString LM = JsonStr(Hashes, TEXT("morphology_sha256"));
		const FString LP = JsonStr(Hashes, TEXT("physics_sha256"));
		const FString LMj = JsonStr(*E, TEXT("mujoco"));
		if (UniteContract_worm3::VerifySidecarHashes(TCHAR_TO_UTF8(*LI), TCHAR_TO_UTF8(*LM), TCHAR_TO_UTF8(*LP))
			&& LMj == UTF8_TO_TCHAR(UniteContract_worm3::kMujocoVersion))
		{
			bLocked = true;
		}
	}
	if (!bLocked)
	{
		OutError = TEXT("contracts.lock.json worm3 hashes do not match Unite/worm3.gen.h");
		return false;
	}

	// 2. Verify .onnx, sidecar policy.json, card policy.training.json, and portable:true (R10, R14, R41).
	if (!FPaths::FileExists(OnnxFullPath))
	{
		OutError = FString::Printf(TEXT("missing ONNX at %s"), *OnnxFullPath);
		return false;
	}
	const FString SidecarPath = FBoxPolicy::SidecarPathFor(OnnxFullPath);
	const TSharedPtr<FJsonObject> Sc = ReadWormJson(SidecarPath);
	if (!Sc)
	{
		OutError = FString::Printf(TEXT("missing sidecar at %s"), *SidecarPath);
		return false;
	}
	const FString SI = JsonStr(*Sc, TEXT("interface_sha256"));
	const FString SM = JsonStr(*Sc, TEXT("morphology_sha256"));
	const FString SP = JsonStr(*Sc, TEXT("physics_sha256"));
	if (JsonStr(*Sc, TEXT("creature")) != UTF8_TO_TCHAR(UniteContract_worm3::kCreature)
		|| !UniteContract_worm3::VerifySidecarHashes(TCHAR_TO_UTF8(*SI), TCHAR_TO_UTF8(*SM), TCHAR_TO_UTF8(*SP)))
	{
		OutError = TEXT("sidecar creature or hashes do not match worm3 contract");
		return false;
	}
	int32 NObs = -1, NAct = -1;
	Sc->TryGetNumberField(TEXT("n_obs"), NObs);
	Sc->TryGetNumberField(TEXT("n_action"), NAct);
	if (NObs != UniteContract_worm3::kNObs || NAct != UniteContract_worm3::kNAction)
	{
		OutError = FString::Printf(TEXT("shape %d->%d != 67->12"), NObs, NAct);
		return false;
	}
	if (JsonStr(*Sc, TEXT("mujoco")) != UTF8_TO_TCHAR(UniteContract_worm3::kMujocoVersion))
	{
		OutError = TEXT("sidecar mujoco version mismatch");
		return false;
	}
	bool bPortable = false;
	Sc->TryGetBoolField(TEXT("portable"), bPortable);
	if (!bPortable)
	{
		OutError = TEXT("worm3 brain is not portable (R41)");
		return false;
	}
	const FString ActualSha = BoxSha256::HexFile(OnnxFullPath);
	if (JsonStr(*Sc, TEXT("policy_sha256")) != ActualSha)
	{
		OutError = TEXT("policy_sha256 mismatch against ONNX bytes");
		return false;
	}
	const FString CardPath = FBoxPolicy::CardPathFor(OnnxFullPath);
	const FString CardSha = JsonStr(*Sc, TEXT("training_card_sha256"));
	if (!CardSha.IsEmpty() && BoxSha256::HexFile(CardPath) != CardSha)
	{
		OutError = TEXT("training_card_sha256 mismatch");
		return false;
	}
	if (const TSharedPtr<FJsonObject> Card = ReadWormJson(CardPath))
	{
		const TSharedPtr<FJsonObject>* SkillObj = nullptr;
		const TSharedPtr<FJsonObject>* Ranges = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* VxArr = nullptr;
		if (Card->TryGetObjectField(TEXT("skill"), SkillObj)
			&& (*SkillObj)->TryGetObjectField(TEXT("command_ranges"), Ranges)
			&& (*Ranges)->TryGetArrayField(TEXT("vx"), VxArr)
			&& VxArr->Num() == 2)
		{
			CmdLoVx = (float)(*VxArr)[0]->AsNumber();
			CmdHiVx = (float)(*VxArr)[1]->AsNumber();
		}
	}
	BrainName = FPaths::GetCleanFilename(FPaths::GetPath(OnnxFullPath));
	if (BrainName.IsEmpty()) BrainName = FPaths::GetBaseFilename(OnnxFullPath);

	// 3. Load ONNX graph via UE NNE ORT CPU runtime (R34).
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *OnnxFullPath))
	{
		OutError = TEXT("failed to read ONNX file");
		return false;
	}
	UNNEModelData* ModelData = NewObject<UNNEModelData>(GetTransientPackage(), FName(*FString::Printf(TEXT("Worm3_%s"), *BrainName)));
	ModelData->AddToRoot();
	ModelData->Init(TEXT("onnx"), Bytes);
	const TWeakInterfacePtr<INNERuntimeCPU> Runtime = UE::NNE::GetRuntime<INNERuntimeCPU>(TEXT("NNERuntimeORTCpu"));
	TSharedPtr<UE::NNE::IModelCPU> NneModel = Runtime.IsValid() ? Runtime->CreateModelCPU(ModelData) : nullptr;
	Net = NneModel ? NneModel->CreateModelInstanceCPU() : nullptr;
	ModelData->RemoveFromRoot();
	if (!Net)
	{
		OutError = TEXT("NNERuntimeORTCpu could not create worm3 model instance");
		return false;
	}
	const uint32 Shape[] = { 1, (uint32)UniteContract_worm3::kNObs };
	if (Net->SetInputTensorShapes({ UE::NNE::FTensorShape::Make(Shape) }) != UE::NNE::EResultStatus::Ok)
	{
		Net.Reset();
		OutError = TEXT("SetInputTensorShapes([1, 67]) failed");
		return false;
	}
	return true;
}

void ABoxWormActor::BuildVisuals()
{
	UStaticMesh* CylinderMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	UStaticMesh* SphereMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	// Prefer BasicShapeMaterial (non-emissive) so the worm's emerald body and dark eyes keep rich contrast under the bright ring lights.
	UMaterialInterface* TintMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!TintMat)
	{
		TintMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Creatures/unitree_r1_a5/M_R1_Tint.M_R1_Tint"));
	}

	auto MakePart = [&](const FString& CompName, UStaticMesh* Mesh, const FLinearColor& Color) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this, FName(*CompName));
		Comp->SetupAttachment(RootComponent);
		Comp->SetStaticMesh(Mesh);
		Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Comp->SetSimulatePhysics(false);
		Comp->SetCastShadow(true);
		if (TintMat)
		{
			UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(TintMat, this);
			Mid->SetVectorParameterValue(TEXT("Tint"), Color);
			Mid->SetVectorParameterValue(TEXT("Color"), Color);
			Comp->SetMaterial(0, Mid);
		}
		Comp->RegisterComponent();
		return Comp;
	};

	GeomVisuals.Reset();
	for (int32 g = 0; g < Model->ngeom; ++g)
	{
		const int32 BodyId = Model->geom_bodyid[g];
		if (BodyId <= 0 || Model->body_rootid[BodyId] != RootBodyId) continue;

		const int32 Type = Model->geom_type[g];
		if (Type != mjGEOM_CAPSULE && Type != mjGEOM_SPHERE) continue;

		const float* Rgba = Model->geom_rgba + 4 * g;
		const FLinearColor Col(Rgba[0], Rgba[1], Rgba[2], 1.0f);
		const char* RawName = mj_id2name(Model, mjOBJ_GEOM, g);
		const FString GName = RawName ? UTF8_TO_TCHAR(RawName) : FString::Printf(TEXT("geom_%d"), g);

		FGeomVisual Vis;
		Vis.GeomId = g;
		Vis.GeomType = Type;
		Vis.RadiusM = Model->geom_size[3 * g + 0];
		Vis.HalfLenM = Model->geom_size[3 * g + 1];

		if (Type == mjGEOM_CAPSULE)
		{
			Vis.BodyComp = MakePart(GName + TEXT("_cyl"), CylinderMesh, Col);
			Vis.CapA = MakePart(GName + TEXT("_capA"), SphereMesh, Col);
			Vis.CapB = MakePart(GName + TEXT("_capB"), SphereMesh, Col);
		}
		else
		{
			Vis.BodyComp = MakePart(GName + TEXT("_sph"), SphereMesh, Col);
		}
		GeomVisuals.Add(Vis);
	}
	UE_LOG(LogPoBox, Display, TEXT("[BoxWorm] created visuals for %d worm3 MuJoCo geoms"), GeomVisuals.Num());
}

void ABoxWormActor::StepOnePhysicsTick()
{
	if (!Model || !Data) return;

	if (PhysicsStepCount % UniteContract_worm3::kDecimation == 0)
	{
		if (Net.IsValid())
		{
			float RolePos[UniteContract_worm3::kNRoles] = {};
			float RoleVel[UniteContract_worm3::kNRoles] = {};
			for (int32 i = 0; i < 4; ++i)
			{
				RolePos[i] = (float)Data->qpos[RoleQ[i]];
				RoleVel[i] = (float)Data->qvel[RoleV[i]];
			}
			const float Quat[4] = {
				(float)Data->qpos[RootQ + 3],
				(float)Data->qpos[RootQ + 4],
				(float)Data->qpos[RootQ + 5],
				(float)Data->qpos[RootQ + 6]
			};
			const float AngVel[3] = {
				(float)Data->qvel[RootV + 3],
				(float)Data->qvel[RootV + 4],
				(float)Data->qvel[RootV + 5]
			};
			const float Cmd[3] = { FMath::Clamp(CommandVx, CmdLoVx, CmdHiVx), 0.0f, 0.0f };

			UniteContract_worm3::BuildObs(RolePos, RoleVel, Quat, AngVel, PrevAction, Cmd, (float)GaitPhase, Obs);

			const UE::NNE::FTensorBindingCPU InBind{ Obs, sizeof(Obs) };
			const UE::NNE::FTensorBindingCPU OutBind{ Action, sizeof(Action) };
			if (Net->RunSync({ InBind }, { OutBind }) == UE::NNE::EResultStatus::Ok)
			{
				for (int32 i = 0; i < UniteContract_worm3::kNAction; ++i)
				{
					if (!std::isfinite(Action[i])) Action[i] = 0.0f;
					PrevAction[i] = Action[i];
				}
				UniteContract_worm3::MapAction(Action, Targets);
			}
			++PolicySteps;
			GaitPhase = std::fmod(GaitPhase + (double)UniteContract_worm3::kControlDt / kWormGaitPeriodS, 1.0);
		}
		else
		{
			for (int32 i = 0; i < UniteContract_worm3::kNRoles; ++i)
			{
				Targets[i] = UniteContract_worm3::kRoleDefaults[i];
			}
		}
	}

	for (int32 i = 0; i < 4; ++i)
	{
		Data->ctrl[RoleCtrl[i]] = (double)Targets[i];
	}
	mj_step(Model, Data);
	++PhysicsStepCount;
}

void ABoxWormActor::StepFixed(double Seconds)
{
	if (!bReady || !Model || !Data || Seconds <= 0.0) return;
	const int32 Steps = FMath::Max(1, FMath::RoundToInt(Seconds / (double)UniteContract_worm3::kTimestep));
	for (int32 s = 0; s < Steps; ++s)
	{
		StepOnePhysicsTick();
	}
	mj_forward(Model, Data);
	SyncVisuals();
}

void ABoxWormActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bReady || bExternalStep || !Model || !Data) return;

	AccumulatorS += FMath::Clamp((double)DeltaSeconds, 0.0, 0.05);
	const double Dt = (double)UniteContract_worm3::kTimestep;
	int32 Steps = 0;
	while (AccumulatorS >= Dt && Steps < 20)
	{
		StepOnePhysicsTick();
		AccumulatorS -= Dt;
		++Steps;
	}
	if (Steps > 0)
	{
		mj_forward(Model, Data);
		SyncVisuals();
	}
}

void ABoxWormActor::SyncVisuals()
{
	if (!Model || !Data) return;
	for (const FGeomVisual& Vis : GeomVisuals)
	{
		const double* PosMj = Data->geom_xpos + 3 * Vis.GeomId;
		const double* MatMj = Data->geom_xmat + 9 * Vis.GeomId;
		double QuatMj[4] = { 1.0, 0.0, 0.0, 0.0 };
		mju_mat2Quat(QuatMj, MatMj);

		const FVector CenterUE = BoxConvert::PosToUE(PosMj);
		const FQuat RotUE = BoxConvert::QuatToUE(QuatMj);
		const double RadiusCm = Vis.RadiusM * BoxConvert::MetresToCm;
		const double HalfLenCm = Vis.HalfLenM * BoxConvert::MetresToCm;
		const double RScale = RadiusCm / 50.0;

		if (Vis.GeomType == mjGEOM_CAPSULE)
		{
			if (Vis.BodyComp)
			{
				Vis.BodyComp->SetWorldLocationAndRotation(CenterUE, RotUE);
				Vis.BodyComp->SetWorldScale3D(FVector(RScale, RScale, HalfLenCm / 50.0));
			}
			const FVector AxisUE = RotUE.GetAxisZ();
			if (Vis.CapA)
			{
				Vis.CapA->SetWorldLocationAndRotation(CenterUE + AxisUE * HalfLenCm, RotUE);
				Vis.CapA->SetWorldScale3D(FVector(RScale));
			}
			if (Vis.CapB)
			{
				Vis.CapB->SetWorldLocationAndRotation(CenterUE - AxisUE * HalfLenCm, RotUE);
				Vis.CapB->SetWorldScale3D(FVector(RScale));
			}
		}
		else if (Vis.BodyComp)
		{
			Vis.BodyComp->SetWorldLocationAndRotation(CenterUE, RotUE);
			Vis.BodyComp->SetWorldScale3D(FVector(RScale));
		}
	}
}

double ABoxWormActor::GetMovedMeters() const
{
	if (!Data || RootQ < 0) return 0.0;
	const double Dx = Data->qpos[RootQ + 0] - InitialRootXY.X;
	const double Dy = Data->qpos[RootQ + 1] - InitialRootXY.Y;
	return std::sqrt(Dx * Dx + Dy * Dy);
}

FVector ABoxWormActor::GetWormPositionUE() const
{
	if (!Data || RootQ < 0) return FVector::ZeroVector;
	return BoxConvert::PosToUE(Data->qpos + RootQ);
}

FVector ABoxWormActor::GetWormForwardUE() const
{
	if (!Data || RootQ < 0) return FVector(1.0, 0.0, 0.0);
	const FQuat Q = BoxConvert::QuatToUE(Data->qpos + RootQ + 3);
	return Q.GetAxisX();
}
