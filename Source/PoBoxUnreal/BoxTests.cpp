// Unreal automation tests (run headless: UnrealEditor-Cmd PoBoxUnreal.uproject -ExecCmds="Automation RunTests PoBox; Quit"
// -unattended -nullrhi). They cover the native halves of the checks the Python tests cover on the trainer side.

#include "BoxBout.h"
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
	const double UeYaw = BoxConvert::QuatToUE(Yaw90).Rotator().Yaw;
	TestTrue(FString::Printf(TEXT("+90 deg MuJoCo yaw is -90 deg in UE (got %.9f)"), UeYaw), FMath::IsNearlyEqual(UeYaw, -90.0, 1e-4));

	// the property that matters: rotating in MuJoCo then converting == converting then rotating in UE
	double WorstR = 0.0;
	for (int32 i = 0; i < 1000; ++i)
	{
		FQuat Rq(R.FRandRange(-1, 1), R.FRandRange(-1, 1), R.FRandRange(-1, 1), R.FRandRange(-1, 1));
		Rq.Normalize();
		const double Q[4] = { Rq.W, Rq.X, Rq.Y, Rq.Z };	// a MuJoCo quaternion (w, x, y, z)
		const double P[3] = { R.FRandRange(-2, 2), R.FRandRange(-2, 2), R.FRandRange(-2, 2) };
		// MuJoCo-side rotation of P by Q (right-handed): v' = q v q*
		const FQuat4d Qm(Q[1], Q[2], Q[3], Q[0]);
		const FVector Pm = Qm.RotateVector(FVector(P[0], P[1], P[2]));	// quaternion algebra is handedness-free
		const double Rp[3] = { Pm.X, Pm.Y, Pm.Z };
		const FVector Ue = BoxConvert::QuatToUE(Q).RotateVector(BoxConvert::PosToUE(P));
		WorstR = FMath::Max(WorstR, FVector::Dist(Ue, BoxConvert::PosToUE(Rp)));
	}
	AddInfo(FString::Printf(TEXT("conv(R p) vs conv(R) conv(p) over 1000 cases: %.3g cm"), WorstR));
	TestTrue(TEXT("the conversion commutes with rotation (<= 1e-6 m)"), WorstR <= 1e-4);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBoxBoutRules, "PoBox.Bout.Rules", Flags)
bool FBoxBoutRules::RunTest(const FString&)
{
	// a TKO: red goes down 3 times in round 1; each count runs to ten and resets red in its corner
	FBoxBout B;
	B.Start(TEXT("Red R1"), TEXT("Blue R1"));
	const bool Up[2] = { false, false }, RedDown[2] = { true, false };
	FBoxBoutEvents E = B.Tick(B.WalkOnS + 0.01f, Up);
	TestTrue(TEXT("walk-on ends with the bell and both in their corners"), E.bBell && E.bResetFighter[0] && E.bResetFighter[1] && B.Phase == EBoutPhase::Round);
	int32 Resets = 0, Counts = 0;
	for (int32 Kd = 0; Kd < 3; ++Kd)
	{
		E = B.Tick(0.1f, RedDown);
		TestTrue(TEXT("a fall is a knockdown"), E.bKnockdown && B.Phase == EBoutPhase::Knockdown);
		const float Clock = B.RoundLeftS;
		for (int32 t = 0; t < 120 && B.Phase == EBoutPhase::Knockdown; ++t)
		{
			E = B.Tick(0.1f, RedDown);
			Counts += E.Count ? 1 : 0;
			Resets += E.bResetFighter[0] ? 1 : 0;
		}
		TestEqual(TEXT("the round clock stops during the count"), B.RoundLeftS, Clock);
		if (Kd < 2) { TestTrue(TEXT("back to the round after ten"), B.Phase == EBoutPhase::Round); B.Tick(0.1f, Up); }
	}
	TestEqual(TEXT("three counts of ten"), Counts, 30);
	TestEqual(TEXT("red reset at each ten"), Resets, 3);
	TestTrue(TEXT("3 knockdowns in a round = TKO for blue"), B.Phase == EBoutPhase::Result && B.Winner == 1 && B.Method == TEXT("TKO"));

	// a decision: 3 rounds, blue down once, red never
	FBoxBout D;
	D.Start(TEXT("Red R1"), TEXT("Blue R1"));
	const bool BlueDown[2] = { false, true };
	D.Tick(D.WalkOnS + 0.01f, Up);
	D.Tick(0.1f, BlueDown);
	for (int32 t = 0; t < 2000 && D.Phase != EBoutPhase::Result; ++t) D.Tick(0.1f, D.Phase == EBoutPhase::Knockdown ? BlueDown : Up);
	TestTrue(TEXT("3 rounds then a decision for red"), D.Phase == EBoutPhase::Result && D.Winner == 0 && D.Method == TEXT("decision") && D.Round == 3);

	// Elo: K 32, both start at 1000, the winner gains exactly what the loser loses (16 at equal ratings)
	FBoxBout L;
	L.Rate(TEXT("Red R1"), TEXT("Blue R1"), 1.0);
	TestTrue(TEXT("winner 1016"), FMath::IsNearlyEqual(L.Entry(TEXT("Red R1")).Elo, 1016.0, 1e-9));
	TestTrue(TEXT("loser 984"), FMath::IsNearlyEqual(L.Entry(TEXT("Blue R1")).Elo, 984.0, 1e-9));
	L.Rate(TEXT("Red R1"), TEXT("Blue R1"), 0.5);
	TestTrue(TEXT("a draw moves the favourite down"), L.Entry(TEXT("Red R1")).Elo < 1016.0 && L.Entry(TEXT("Red R1")).Draws == 1);

	// the cup: two entrants + six BYEs; seeds 1v8, 4v5, 2v7, 3v6; the only fought bout is the final
	L.StartCup({ TEXT("Blue R1"), TEXT("Red R1") });
	TestEqual(TEXT("seed 1 (higher Elo) in slot 0"), L.CupSlotsSeeded[0], FString(TEXT("Red R1")));
	TestEqual(TEXT("seed 2 in slot 4"), L.CupSlotsSeeded[4], FString(TEXT("Blue R1")));
	FString A, Bn;
	TestTrue(TEXT("a pairing exists"), L.NextCupBout(A, Bn));
	TestTrue(TEXT("BYEs settled: the final is Red v Blue"), A == TEXT("Red R1") && Bn == TEXT("Blue R1") && L.CupStage().Contains(TEXT("final")));
	L.RecordCupBout(A, Bn, -1);
	TestEqual(TEXT("a drawn cup bout goes to the higher seed"), L.Champion, FString(TEXT("Red R1")));

	// the ladder survives a save and a load
	const FString Path = FPaths::Combine(TestDir(), TEXT("ladder_test.json"));
	TestTrue(TEXT("saved"), L.Save(Path));
	FBoxBout R;
	TestTrue(TEXT("loaded"), R.Load(Path));
	TestTrue(TEXT("same ratings"), FMath::IsNearlyEqual(R.Entry(TEXT("Red R1")).Elo, L.Entry(TEXT("Red R1")).Elo, 1e-6) && R.CupsPlayed == 1);
	return true;
}

#endif
