#include "BoxPolicy.h"

#include "BoxAlloc.h"
#include "BoxSha256.h"
#include "Dom/JsonObject.h"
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

namespace
{
	TSharedPtr<FJsonObject> ReadJson(const FString& Path)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path)) return nullptr;
		TSharedPtr<FJsonObject> O;
		const TSharedRef<TJsonReader<>> R = TJsonReaderFactory<>::Create(Text);
		return FJsonSerializer::Deserialize(R, O) ? O : nullptr;
	}

	FString Str(const FJsonObject& O, const TCHAR* K)
	{
		FString V;
		return O.TryGetStringField(K, V) ? V : FString();
	}

	FString Short(const FString& S) { return S.Left(16); }
}

FString FBoxBrainStatus::Summary() const
{
	if (!bLoaded)
		return FString::Printf(TEXT("policy incompatible: %s (%s)"), *Name, Problems.Num() ? *Problems[0] : TEXT("not loaded"));
	return FString::Printf(TEXT("%s (%s): tier %s, %s, %s"), *Name, *Skill, *Tier, bOwn ? TEXT("own") : TEXT("foreign"),
		bPortable ? TEXT("PORTABLE") : TEXT("NOT PORTABLE"));
}

FBoxLock FBoxLock::Load(const FString& LockPath)
{
	FBoxLock L;
	const FString Path = LockPath.IsEmpty() ? FPaths::Combine(FPaths::ProjectDir(), TEXT("contracts.lock.json")) : LockPath;
	const TSharedPtr<FJsonObject> J = ReadJson(Path);
	const TArray<TSharedPtr<FJsonValue>>* Creatures = nullptr;
	if (!J || !J->TryGetArrayField(TEXT("creatures"), Creatures))
	{
		L.Error = FString::Printf(TEXT("cannot read %s"), *Path);
		return L;
	}
	for (const TSharedPtr<FJsonValue>& V : *Creatures)
	{
		const TSharedPtr<FJsonObject> E = V->AsObject();
		if (!E.IsValid() || Str(*E, TEXT("id")) != BoxContract::Creature) continue;
		const TSharedPtr<FJsonObject>* H = nullptr;
		const FJsonObject& Hashes = (E->TryGetObjectField(TEXT("hashes"), H) && H && (*H).IsValid()) ? **H : *E;
		L.Interface = Str(Hashes, TEXT("interface_sha256"));
		L.Morphology = Str(Hashes, TEXT("morphology_sha256"));
		L.Physics = Str(Hashes, TEXT("physics_sha256"));
		L.MuJoCo = Str(*E, TEXT("mujoco"));
	}
	L.bMatchesHeader = L.Interface == BoxContract::InterfaceSha256 && L.Morphology == BoxContract::MorphologySha256
		&& L.Physics == BoxContract::PhysicsSha256 && L.MuJoCo == BoxContract::MuJoCoVersion;
	if (!L.bMatchesHeader)
		L.Error = TEXT("contracts.lock.json and BoxContract.gen.h disagree: run tools/contract.py --header (this build is stale)");
	return L;
}

FString FBoxPolicy::DefaultRegistryPath() { return FPaths::Combine(FPaths::ProjectDir(), TEXT("agents/registry.json")); }
FString FBoxPolicy::SidecarPathFor(const FString& OnnxPath) { return FPaths::ChangeExtension(OnnxPath, TEXT("json")); }
FString FBoxPolicy::CardPathFor(const FString& OnnxPath) { return FPaths::ChangeExtension(OnnxPath, TEXT("")) + TEXT(".training.json"); }

bool FBoxPolicy::Verify(const FString& OnnxPath, const FBoxLock& Lock, const FString& RegistryPath, FBoxBrainStatus& Out)
{
	Out = FBoxBrainStatus();
	Out.Path = OnnxPath;
	Out.Name = FPaths::GetBaseFilename(OnnxPath);
	TArray<FString>& P = Out.Problems;

	if (!Lock.bMatchesHeader) P.Add(Lock.Error);
	if (!FPaths::FileExists(OnnxPath)) { P.Add(TEXT("no .onnx at that path")); return false; }
	const TSharedPtr<FJsonObject> Sc = ReadJson(SidecarPathFor(OnnxPath));
	if (!Sc) { P.Add(TEXT("no sidecar beside the .onnx (R10)")); return false; }

	Out.SidecarInterface = Str(*Sc, TEXT("interface_sha256"));
	Out.SidecarMorphology = Str(*Sc, TEXT("morphology_sha256"));
	Out.SidecarPhysics = Str(*Sc, TEXT("physics_sha256"));
	Sc->TryGetBoolField(TEXT("portable"), Out.bPortable);
	Sc->TryGetBoolField(TEXT("robot_ready"), Out.bRobotReady);
	const TArray<TSharedPtr<FJsonValue>>* Reasons = nullptr;
	if (Sc->TryGetArrayField(TEXT("not_portable_reasons"), Reasons))
		for (const TSharedPtr<FJsonValue>& R : *Reasons) Out.NotPortableReasons.Add(R->AsString());

	if (Str(*Sc, TEXT("creature")) != BoxContract::Creature)
		P.Add(FString::Printf(TEXT("sidecar creature '%s' is not %s"), *Str(*Sc, TEXT("creature")), BoxContract::Creature));
	struct FHashRow { const TCHAR* Key; FString Got; FString Locked; FString Header; };
	const FHashRow Hashes[] = {
		{ TEXT("interface_sha256"), Out.SidecarInterface, Lock.Interface, BoxContract::InterfaceSha256 },
		{ TEXT("morphology_sha256"), Out.SidecarMorphology, Lock.Morphology, BoxContract::MorphologySha256 },
		{ TEXT("physics_sha256"), Out.SidecarPhysics, Lock.Physics, BoxContract::PhysicsSha256 } };
	for (const FHashRow& H : Hashes)
		if (H.Got != H.Locked || H.Got != H.Header)
			P.Add(FString::Printf(TEXT("%s: sidecar %s, lock %s, contract %s"), H.Key, *Short(H.Got), *Short(H.Locked), *Short(H.Header)));
	int32 NObs = -1, NAct = -1;
	Sc->TryGetNumberField(TEXT("n_obs"), NObs);
	Sc->TryGetNumberField(TEXT("n_action"), NAct);
	if (NObs != BoxContract::NObs || NAct != BoxContract::NAction)
		P.Add(FString::Printf(TEXT("sidecar shape %d -> %d, contract %d -> %d"), NObs, NAct, BoxContract::NObs, BoxContract::NAction));
	if (Str(*Sc, TEXT("mujoco")) != BoxContract::MuJoCoVersion)
		P.Add(FString::Printf(TEXT("sidecar mujoco %s != %s (R17)"), *Str(*Sc, TEXT("mujoco")), BoxContract::MuJoCoVersion));

	const FString PolicySha = BoxSha256::HexFile(OnnxPath);
	if (Str(*Sc, TEXT("policy_sha256")) != PolicySha)
		P.Add(FString::Printf(TEXT("policy_sha256: sidecar %s, file %s (the .onnx changed after its sidecar was written)"),
			*Short(Str(*Sc, TEXT("policy_sha256"))), *Short(PolicySha)));
	const FString CardSha = Str(*Sc, TEXT("training_card_sha256"));
	if (!CardSha.IsEmpty() && BoxSha256::HexFile(CardPathFor(OnnxPath)) != CardSha)
		P.Add(TEXT("training card changed or missing since the sidecar was written"));

	if (const TSharedPtr<FJsonObject> Card = ReadJson(CardPathFor(OnnxPath)))
	{
		Out.Tier = Str(*Card, TEXT("tier"));
		const TSharedPtr<FJsonObject>* SkillObj = nullptr;
		const TSharedPtr<FJsonObject>* Ranges = nullptr;
		if (Card->TryGetObjectField(TEXT("skill"), SkillObj) && (*SkillObj)->TryGetObjectField(TEXT("command_ranges"), Ranges))
		{
			Out.Skill = Str(**SkillObj, TEXT("name"));
			const TCHAR* Keys[3] = { TEXT("vx"), TEXT("vy"), TEXT("wz") };
			int32 Got = 0;
			for (int32 k = 0; k < 3; ++k)
			{
				const TArray<TSharedPtr<FJsonValue>>* R = nullptr;
				if ((*Ranges)->TryGetArrayField(Keys[k], R) && R->Num() == 2)
				{
					Out.CmdLo[k] = (float)(*R)[0]->AsNumber();
					Out.CmdHi[k] = (float)(*R)[1]->AsNumber();
					++Got;
				}
			}
			Out.bHasCmdRanges = Got == 3;
		}
	}
	else Out.Tier = TEXT("none");

	// own or foreign (R41): own means this repo's registry lists exactly these bytes
	if (const TSharedPtr<FJsonObject> Reg = ReadJson(RegistryPath))
	{
		const TArray<TSharedPtr<FJsonValue>>* Agents = nullptr;
		if (Reg->TryGetArrayField(TEXT("agents"), Agents) || Reg->TryGetArrayField(TEXT("policies"), Agents))
			for (const TSharedPtr<FJsonValue>& A : *Agents)
			{
				const TSharedPtr<FJsonObject> O = A->AsObject();
				if (O.IsValid() && Str(*O, TEXT("policy_sha256")) == PolicySha && Str(*O, TEXT("app")) == TEXT("PoBoxUnreal")) Out.bOwn = true;
			}
	}
	if (!Out.bOwn && !Out.bPortable)
	{
		const FString Why = Out.NotPortableReasons.Num() ? FString::Join(Out.NotPortableReasons, TEXT("; ")) : FString(TEXT("sidecar predates the training standard"));
		P.Add(FString::Printf(TEXT("foreign brain is not portable (R41): %s"), *Why));
	}
	return P.Num() == 0;
}

bool FBoxPolicy::Load(const FString& OnnxPath, const FBoxLock& Lock, const FString& RegistryPath)
{
	Unload();
	if (!Verify(OnnxPath, Lock, RegistryPath, Status))
	{
		UE_LOG(LogPoBox, Error, TEXT("policy incompatible, refused %s: %s | sidecar interface %s morphology %s physics %s | contract interface %s morphology %s physics %s"),
			*OnnxPath, *FString::Join(Status.Problems, TEXT("; ")), *Short(Status.SidecarInterface), *Short(Status.SidecarMorphology),
			*Short(Status.SidecarPhysics), *Short(FString(BoxContract::InterfaceSha256)), *Short(FString(BoxContract::MorphologySha256)),
			*Short(FString(BoxContract::PhysicsSha256)));
		return false;
	}
	TArray<uint8> Bytes;
	FFileHelper::LoadFileToArray(Bytes, *OnnxPath);
	UNNEModelData* Data = NewObject<UNNEModelData>(GetTransientPackage(), FName(*Status.Name));
	Data->AddToRoot();
	Data->Init(TEXT("onnx"), Bytes);
	const TWeakInterfacePtr<INNERuntimeCPU> Runtime = UE::NNE::GetRuntime<INNERuntimeCPU>(TEXT("NNERuntimeORTCpu"));
	TSharedPtr<UE::NNE::IModelCPU> Model = Runtime.IsValid() ? Runtime->CreateModelCPU(Data) : nullptr;
	Net = Model ? Model->CreateModelInstanceCPU() : nullptr;
	Data->RemoveFromRoot();
	if (!Net)
	{
		Status.Problems.Add(TEXT("NNERuntimeORTCpu could not create the model"));
		return false;
	}
	const TConstArrayView<UE::NNE::FTensorDesc> In = Net->GetInputTensorDescs();
	const TConstArrayView<UE::NNE::FTensorDesc> OutD = Net->GetOutputTensorDescs();
	const uint32 Shape[] = { 1, (uint32)BoxContract::NObs };
	const bool bShapes = In.Num() == 1 && OutD.Num() == 1
		&& Net->SetInputTensorShapes({ UE::NNE::FTensorShape::Make(Shape) }) == UE::NNE::EResultStatus::Ok;
	const TConstArrayView<int32> OutShape = bShapes ? OutD[0].GetShape().GetData() : TConstArrayView<int32>();
	if (!bShapes || OutShape.Num() != 2 || (OutShape[1] != BoxContract::NAction && OutShape[1] != -1))
	{
		Status.Problems.Add(TEXT("graph is not obs[1,131] -> action[1,28]"));
		Net.Reset();
		return false;
	}
	Status.bLoaded = true;
	UE_LOG(LogPoBox, Log, TEXT("brain loaded: %s"), *Status.Summary());
	return true;
}

bool FBoxPolicy::LoadAndroidBin(const FString& BinPath, const FString& Name, const FString& Skill)
{
	Unload();
	TArray<uint8> Raw;
	if (!FFileHelper::LoadFileToArray(Raw, *BinPath) || Raw.Num() < 8)
	{
		Status.Name = Name;
		Status.Problems.Add(FString::Printf(TEXT("cannot read Android MLP %s"), *BinPath));
		return false;
	}
	int64 Off = 0;
	auto ReadBytes = [&](void* Dst, int64 N) -> bool
	{
		if (N < 0 || Off + N > Raw.Num()) return false;
		FMemory::Memcpy(Dst, Raw.GetData() + Off, N);
		Off += N;
		return true;
	};
	uint32 Magic = 0;
	int32 NumLayers = 0;
	if (!ReadBytes(&Magic, 4) || Magic != 0x504D4C50u || !ReadBytes(&NumLayers, 4) || NumLayers < 1 || NumLayers > 16)
	{
		Status.Name = Name;
		Status.Problems.Add(TEXT("malformed Android MLP header"));
		return false;
	}
	int32 MaxWidth = 0;
	MlpLayers.Reserve(NumLayers);
	for (int32 l = 0; l < NumLayers; ++l)
	{
		FMlpLayer L;
		if (!ReadBytes(&L.InDim, 4) || !ReadBytes(&L.OutDim, 4) || !ReadBytes(&L.Act, 4) || !ReadBytes(&L.Alpha, 4)
			|| L.InDim < 1 || L.OutDim < 1 || L.InDim > 4096 || L.OutDim > 4096)
		{
			Unload();
			Status.Name = Name;
			Status.Problems.Add(TEXT("malformed Android MLP layer metadata"));
			return false;
		}
		L.Weights.SetNumUninitialized((int64)L.OutDim * L.InDim);
		L.Bias.SetNumUninitialized(L.OutDim);
		if (!ReadBytes(L.Weights.GetData(), (int64)L.Weights.Num() * sizeof(float))
			|| !ReadBytes(L.Bias.GetData(), (int64)L.Bias.Num() * sizeof(float)))
		{
			Unload();
			Status.Name = Name;
			Status.Problems.Add(TEXT("truncated Android MLP weights"));
			return false;
		}
		MaxWidth = FMath::Max(MaxWidth, FMath::Max(L.InDim, L.OutDim));
		MlpLayers.Add(MoveTemp(L));
	}
	if (MlpLayers[0].InDim != BoxContract::NObs || MlpLayers.Last().OutDim != BoxContract::NAction)
	{
		Unload();
		Status.Name = Name;
		Status.Problems.Add(TEXT("Android MLP shape does not match contract 131 -> 28"));
		return false;
	}
	MlpBufA.SetNumZeroed(MaxWidth);
	MlpBufB.SetNumZeroed(MaxWidth);
	bMlpLoaded = true;
	Status.Path = BinPath;
	Status.Name = Name;
	Status.Skill = Skill;
	Status.Tier = TEXT("release");
	Status.bPortable = true;
	Status.bLoaded = true;
	Status.CmdLo[0] = -0.5f; Status.CmdHi[0] = 1.0f;
	Status.CmdLo[1] = -0.3f; Status.CmdHi[1] = 0.3f;
	Status.CmdLo[2] = -1.0f; Status.CmdHi[2] = 1.0f;
	Status.bHasCmdRanges = true;
	UE_LOG(LogPoBox, Log, TEXT("brain loaded (Android MLP): %s"), *Status.Summary());
	return true;
}

void FBoxPolicy::Unload()
{
	Net.Reset();
	bMlpLoaded = false;
	MlpLayers.Reset();
	MlpBufA.Reset();
	MlpBufB.Reset();
	Status = FBoxBrainStatus();
}

bool FBoxPolicy::Run(const float* Obs, float* Action) const
{
	if (bMlpLoaded && MlpLayers.Num() > 0)
	{
		const uint64 T0 = FPlatformTime::Cycles64();
		FMemory::Memcpy(MlpBufA.GetData(), Obs, (size_t)BoxContract::NObs * sizeof(float));
		float* Src = MlpBufA.GetData();
		float* Dst = MlpBufB.GetData();
		for (int32 l = 0; l < MlpLayers.Num(); ++l)
		{
			const FMlpLayer& L = MlpLayers[l];
			const float* W = L.Weights.GetData();
			const float* B = L.Bias.GetData();
			for (int32 o = 0; o < L.OutDim; ++o)
			{
				const float* Row = W + (int64)o * L.InDim;
				float Sum = B[o];
				for (int32 i = 0; i < L.InDim; ++i) Sum += Row[i] * Src[i];
				if (L.Act == 1 && Sum < 0.f) Sum = L.Alpha * (std::exp(Sum) - 1.f);
				Dst[o] = Sum;
			}
			Swap(Src, Dst);
		}
		for (int32 i = 0; i < BoxContract::NAction; ++i)
		{
			const float V = Src[i];
			if (!std::isfinite(V)) { Action[i] = 0.f; NonFinite.fetch_add(1, std::memory_order_relaxed); }
			else Action[i] = V;
		}
		InferenceCycles.fetch_add(FPlatformTime::Cycles64() - T0, std::memory_order_relaxed);
		InferenceCalls.fetch_add(1, std::memory_order_relaxed);
		return true;
	}
	if (!Net) return false;
	const UE::NNE::FTensorBindingCPU In{ (void*)Obs, (uint64)BoxContract::NObs * sizeof(float) };
	const UE::NNE::FTensorBindingCPU Out{ Action, (uint64)BoxContract::NAction * sizeof(float) };
	const uint64 A0 = BoxAlloc::ThreadCount();
	const uint64 T0 = FPlatformTime::Cycles64();
	const bool bOk = Net->RunSync({ In }, { Out }) == UE::NNE::EResultStatus::Ok;
	InferenceCycles.fetch_add(FPlatformTime::Cycles64() - T0, std::memory_order_relaxed);
	RunAllocs.fetch_add(BoxAlloc::ThreadCount() - A0, std::memory_order_relaxed);
	InferenceCalls.fetch_add(1, std::memory_order_relaxed);
	for (int32 i = 0; i < BoxContract::NAction; ++i)
		if (!std::isfinite(Action[i])) { Action[i] = 0.f; NonFinite.fetch_add(1, std::memory_order_relaxed); }
	return bOk;
}
