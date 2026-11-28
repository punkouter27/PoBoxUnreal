// Unreal automation tests (run headless: UnrealEditor-Cmd PoBoxUnreal.uproject -ExecCmds="Automation RunTests PoBox; Quit"
// -unattended -nullrhi). They cover the native halves of the checks the Python tests cover on the trainer side.

#include "BoxContract.gen.h"
#include "BoxConvert.h"
#include "BoxPolicy.h"
#include "BoxRoleObs.h"
#include "BoxSha256.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	FString TestDir()
	{
		const FString D = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("PoBoxTests")));
		IFileManager::Get().MakeDirectory(*D, true);
		return D;
	}

	void WriteJson(const FString& Path, const TSharedRef<FJsonObject>& O)
	{
		FString S;
		const TSharedRef<TJsonWriter<>> W = TJsonWriterFactory<>::Create(&S);
		FJsonSerializer::Serialize(O, W);
		FFileHelper::SaveStringToFile(S, *Path);
	}

	/** A fake brain: arbitrary .onnx bytes plus a sidecar that is correct for them (Verify never parses the graph). */
	FString MakeBrain(const FString& Name, bool bPortable, TFunctionRef<void(FJsonObject&)> Edit = [](FJsonObject&) {})
	{
		const FString Onnx = FPaths::Combine(TestDir(), Name + TEXT(".onnx"));
		TArray<uint8> Bytes;
		for (int32 i = 0; i < 256; ++i) Bytes.Add((uint8)(i * 7 + Name.Len()));
		FFileHelper::SaveArrayToFile(Bytes, *Onnx);
		TSharedRef<FJsonObject> Sc = MakeShared<FJsonObject>();
		Sc->SetStringField(TEXT("policy_name"), Name);
		Sc->SetStringField(TEXT("creature"), BoxContract::Creature);
		Sc->SetNumberField(TEXT("n_obs"), BoxContract::NObs);
		Sc->SetNumberField(TEXT("n_action"), BoxContract::NAction);
		Sc->SetStringField(TEXT("interface_sha256"), BoxContract::InterfaceSha256);
		Sc->SetStringField(TEXT("morphology_sha256"), BoxContract::MorphologySha256);
		Sc->SetStringField(TEXT("physics_sha256"), BoxContract::PhysicsSha256);
		Sc->SetStringField(TEXT("policy_sha256"), BoxSha256::Hex(Bytes));
		Sc->SetStringField(TEXT("mujoco"), BoxContract::MuJoCoVersion);
		Sc->SetBoolField(TEXT("portable"), bPortable);
		if (!bPortable) Sc->SetArrayField(TEXT("not_portable_reasons"), { MakeShared<FJsonValueString>(TEXT("tier smoke is never portable")) });
		Edit(*Sc);
		WriteJson(FBoxPolicy::SidecarPathFor(Onnx), Sc);
		return Onnx;
	}

	FString EmptyRegistry()
	{
		const FString P = FPaths::Combine(TestDir(), TEXT("registry_empty.json"));
		TSharedRef<FJsonObject> R = MakeShared<FJsonObject>();
		R->SetArrayField(TEXT("agents"), {});
		WriteJson(P, R);
		return P;
	}

	FString RegistryWith(const FString& Onnx)
	{
		const FString P = FPaths::Combine(TestDir(), TEXT("registry_own.json"));
		TSharedRef<FJsonObject> A = MakeShared<FJsonObject>();
		A->SetStringField(TEXT("app"), TEXT("PoBoxUnreal"));
		A->SetStringField(TEXT("policy_sha256"), BoxSha256::HexFile(Onnx));
		TSharedRef<FJsonObject> R = MakeShared<FJsonObject>();
		R->SetArrayField(TEXT("agents"), { MakeShared<FJsonValueObject>(A) });
		WriteJson(P, R);
		return P;
	}

	FBoxLock GoodLock()
	{
		FBoxLock L;
		L.Interface = BoxContract::InterfaceSha256;
		L.Morphology = BoxContract::MorphologySha256;
		L.Physics = BoxContract::PhysicsSha256;
		L.MuJoCo = BoxContract::MuJoCoVersion;
		L.bMatchesHeader = true;
		return L;
	}

	bool Mentions(const FBoxBrainStatus& S, const TCHAR* What)
	{
		for (const FString& P : S.Problems) if (P.Contains(What)) return true;
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBoxConvertRoundTrip, "PoBox.Convert.RoundTrip", Flags)
bool FBoxConvertRoundTrip::RunTest(const FString&)
{
	FRandomStream R(7);
	double WorstP = 0.0, WorstQ = 0.0;
	for (int32 i = 0; i < 1000; ++i)
	{
		const double P[3] = { R.FRandRange(-10, 10), R.FRandRange(-10, 10), R.FRandRange(-2, 3) };
		FQuat Rand(R.FRandRange(-1, 1), R.FRandRange(-1, 1), R.FRandRange(-1, 1), R.FRandRange(-1, 1));
		Rand.Normalize();
		const double Q[4] = { Rand.W, Rand.X, Rand.Y, Rand.Z };
		double P2[3], Q2[4];
		BoxConvert::PosToMj(BoxConvert::PosToUE(P), P2);
		BoxConvert::QuatToMj(BoxConvert::QuatToUE(Q), Q2);
		for (int32 k = 0; k < 3; ++k) WorstP = FMath::Max(WorstP, FMath::Abs(P2[k] - P[k]));
		const double Dot = FMath::Abs(Q[0] * Q2[0] + Q[1] * Q2[1] + Q[2] * Q2[2] + Q[3] * Q2[3]);
		WorstQ = FMath::Max(WorstQ, 2.0 * FMath::Acos(FMath::Min(1.0, Dot)));
	}
	// the conversion is a mirror: a MuJoCo +Y point lands on UE -Y, metres become cm, and a +90 deg MuJoCo yaw is -90 in UE
	const double Py[3] = { 0, 1, 0 };
	TestEqual(TEXT("+Y metre -> -100 cm"), BoxConvert::PosToUE(Py).Y, -100.0);
	const double Yaw90[4] = { FMath::Cos(PI / 4), 0, 0, FMath::Sin(PI / 4) };
	TestTrue(TEXT("+90 deg MuJoCo yaw is -90 deg in UE"), FMath::IsNearlyEqual(BoxConvert::QuatToUE(Yaw90).Rotator().Yaw, -90.0, 1e-6));
	AddInfo(FString::Printf(TEXT("round trip over 1000 poses: %.3g m, %.3g rad"), WorstP, WorstQ));
	TestTrue(TEXT("position round trip <= 1e-6 m"), WorstP <= 1e-6);
	TestTrue(TEXT("rotation round trip <= 1e-6 rad"), WorstQ <= 1e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBoxSha256Vector, "PoBox.Sha256.Vector", Flags)
bool FBoxSha256Vector::RunTest(const FString&)
{
	const uint8 Abc[3] = { 'a', 'b', 'c' };
	TestEqual(TEXT("FIPS 180-4 'abc'"), BoxSha256::Hex(Abc, 3), FString(TEXT("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")));
	TestEqual(TEXT("empty"), BoxSha256::Hex(nullptr, 0), FString(TEXT("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855")));
	TArray<uint8> Long;
	for (int32 i = 0; i < 1000000; ++i) Long.Add('a');
	TestEqual(TEXT("one million 'a'"), BoxSha256::Hex(Long), FString(TEXT("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBoxRoleObsGolden, "PoBox.RoleObs.Golden", Flags)
bool FBoxRoleObsGolden::RunTest(const FString&)
{
	// training/golden_export.py writes UNITE's golden_role_obs.npz for this creature as JSON into Saved/ (never tracked)
	const FString Path = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("PoBox/golden_unitree_r1_a5.json"));
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		AddError(FString::Printf(TEXT("no golden at %s: run training/golden_export.py first"), *Path));
		return false;
	}
	TSharedPtr<FJsonObject> J;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), J);
	const TArray<TSharedPtr<FJsonValue>>* Samples = nullptr;
	if (!J || !J->TryGetArrayField(TEXT("samples"), Samples)) { AddError(TEXT("golden JSON has no 'samples'")); return false; }
	TestEqual(TEXT("golden interface"), J->GetStringField(TEXT("interface_sha256_16")), FString(BoxContract::InterfaceSha16));
	double Worst = 0.0;
	for (const TSharedPtr<FJsonValue>& V : *Samples)
	{
		const FJsonObject& S = *V->AsObject();
		double Q[BoxContract::NRoles] = {}, Qd[BoxContract::NRoles] = {}, Quat[4], W[3];
		float Prev[BoxContract::NRoles], Cmd[3], Out[BoxContract::NObs];
		const TSharedPtr<FJsonObject>& Jp = S.GetObjectField(TEXT("joint_pos"));
		const TSharedPtr<FJsonObject>& Jv = S.GetObjectField(TEXT("joint_vel"));
		for (int32 i = 0; i < BoxContract::NRoles; ++i)
			if (BoxContract::Joint[i])
			{
				Jp->TryGetNumberField(BoxContract::Joint[i], Q[i]);
				Jv->TryGetNumberField(BoxContract::Joint[i], Qd[i]);
			}
		const TArray<TSharedPtr<FJsonValue>>& Pq = S.GetArrayField(TEXT("pelvis_quat"));
		const TArray<TSharedPtr<FJsonValue>>& Pw = S.GetArrayField(TEXT("pelvis_angvel"));
		const TArray<TSharedPtr<FJsonValue>>& Pa = S.GetArrayField(TEXT("prev_action"));
		const TArray<TSharedPtr<FJsonValue>>& Pc = S.GetArrayField(TEXT("command"));
		const TArray<TSharedPtr<FJsonValue>>& Po = S.GetArrayField(TEXT("obs"));
		for (int32 k = 0; k < 4; ++k) Quat[k] = Pq[k]->AsNumber();
		for (int32 k = 0; k < 3; ++k) { W[k] = Pw[k]->AsNumber(); Cmd[k] = (float)Pc[k]->AsNumber(); }
		for (int32 k = 0; k < BoxContract::NRoles; ++k) Prev[k] = (float)Pa[k]->AsNumber();
		BoxRoleObs::Build(Q, Qd, Quat, W, Prev, Cmd, S.GetNumberField(TEXT("gait_phase")), Out);
		for (int32 k = 0; k < BoxContract::NObs; ++k) Worst = FMath::Max(Worst, FMath::Abs((double)Out[k] - Po[k]->AsNumber()));
	}
	AddInfo(FString::Printf(TEXT("%d golden states, worst |native - golden| = %.3g (tolerance 1e-5)"), Samples->Num(), Worst));
	TestTrue(TEXT("100 states"), Samples->Num() == 100);
	TestTrue(TEXT("native builder reproduces the golden to 1e-5"), Worst <= 1e-5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBoxPolicyRefusal, "PoBox.Policy.Refusal", Flags)
bool FBoxPolicyRefusal::RunTest(const FString&)
{
	FBoxBrainStatus S;
	const FString Empty = EmptyRegistry();

	// control: an own brain (listed in the registry) with a correct sidecar is accepted
	const FString Own = MakeBrain(TEXT("own_ok"), false);
	TestTrue(TEXT("own, correct sidecar: accepted"), FBoxPolicy::Verify(Own, GoodLock(), RegistryWith(Own), S) && S.bOwn);

	// R14: a corrupted sidecar hash is refused
	const FString Bad = MakeBrain(TEXT("corrupt"), true, [](FJsonObject& Sc) { Sc.SetStringField(TEXT("interface_sha256"), TEXT("0000000000000000deadbeef")); });
	TestFalse(TEXT("corrupted interface_sha256: refused"), FBoxPolicy::Verify(Bad, GoodLock(), RegistryWith(Bad), S));
	TestTrue(TEXT("...and says which hash"), Mentions(S, TEXT("interface_sha256")));
	const FString BadPhys = MakeBrain(TEXT("corrupt_phys"), true, [](FJsonObject& Sc) { Sc.SetStringField(TEXT("physics_sha256"), TEXT("ffff")); });
	TestFalse(TEXT("corrupted physics_sha256: refused"), FBoxPolicy::Verify(BadPhys, GoodLock(), Empty, S));

	// R14: bytes changed after the sidecar was written
	const FString Edited = MakeBrain(TEXT("edited"), true);
	TArray<uint8> B;
	FFileHelper::LoadFileToArray(B, *Edited);
	B[10] ^= 0xFF;
	FFileHelper::SaveArrayToFile(B, *Edited);
	TestFalse(TEXT("edited .onnx: refused"), FBoxPolicy::Verify(Edited, GoodLock(), Empty, S));
	TestTrue(TEXT("...on policy_sha256"), Mentions(S, TEXT("policy_sha256")));

	// R10: no sidecar
	const FString Bare = FPaths::Combine(TestDir(), TEXT("bare.onnx"));
	FFileHelper::SaveStringToFile(TEXT("x"), *Bare);
	IFileManager::Get().Delete(*FBoxPolicy::SidecarPathFor(Bare));
	TestFalse(TEXT("no sidecar: refused"), FBoxPolicy::Verify(Bare, GoodLock(), Empty, S));

	// R41: a foreign brain that is not portable is refused; a foreign portable one is accepted
	const FString Foreign = MakeBrain(TEXT("foreign_dev"), false);
	TestFalse(TEXT("foreign, not portable: refused"), FBoxPolicy::Verify(Foreign, GoodLock(), Empty, S));
	TestTrue(TEXT("...citing R41"), Mentions(S, TEXT("R41")));
	const FString ForeignOk = MakeBrain(TEXT("foreign_portable"), true);
	TestTrue(TEXT("foreign, portable: accepted"), FBoxPolicy::Verify(ForeignOk, GoodLock(), Empty, S) && !S.bOwn);

	// a stale build (lock and header disagree) refuses everything
	FBoxLock Stale = GoodLock();
	Stale.bMatchesHeader = false;
	Stale.Error = TEXT("lock and header disagree");
	TestFalse(TEXT("stale lock: refused"), FBoxPolicy::Verify(Own, Stale, RegistryWith(Own), S));

	// the real lock in this repo agrees with the generated header
	const FBoxLock Real = FBoxLock::Load();
	TestTrue(FString::Printf(TEXT("contracts.lock.json matches BoxContract.gen.h (%s)"), *Real.Error), Real.bMatchesHeader);

	// a real foreign brain: UNITE's conforming R1 stand brain (no 'portable' in its sidecar) must be refused (R41)
	const FString Unite = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("../PoPunkouterSoftware/docs/unite/runs/ppo-r1-edu-stand/policy.onnx")));
	if (FPaths::FileExists(Unite))
	{
		TestFalse(TEXT("UNITE ppo-r1-edu-stand (foreign, not portable): refused"), FBoxPolicy::Verify(Unite, Real, FBoxPolicy::DefaultRegistryPath(), S));
		AddInfo(FString::Printf(TEXT("ppo-r1-edu-stand refused: %s"), *FString::Join(S.Problems, TEXT("; "))));
	}
	else AddWarning(TEXT("UNITE is not beside this checkout: the real-foreign-brain case was skipped"));
	return true;
}

#endif
