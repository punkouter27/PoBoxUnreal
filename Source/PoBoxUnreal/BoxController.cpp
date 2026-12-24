#include "BoxController.h"

#include "BoxAlloc.h"
#include "BoxRoleObs.h"
#include "Dom/JsonObject.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PoBoxUnreal.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
POBOX_MUJOCO_INCLUDES_START
#include "MuJoCo/Core/MjArticulation.h"
POBOX_MUJOCO_INCLUDES_END
#include <cmath>

TArray<TWeakObjectPtr<UBoxController>> UBoxController::Live;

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

	int32 Find(const mjModel* m, mjtObj Type, const FString& Name) { return mj_name2id(m, Type, TCHAR_TO_UTF8(*Name)); }

	bool Put(const FJsonObject& O, const TCHAR* Key, mjtNum* Out, int32 N)
	{
		const TArray<TSharedPtr<FJsonValue>>* A;
		if (!O.TryGetArrayField(Key, A) || A->Num() < N) return false;
		for (int32 k = 0; k < N; ++k) Out[k] = (*A)[k]->AsNumber();
		return true;
	}

	FString ProjectPath(const FString& Rel)
	{
		return FPaths::IsRelative(Rel) ? FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), Rel)) : Rel;
	}
}

void UBoxController::BeginPlay() { Super::BeginPlay(); Live.AddUnique(this); }
void UBoxController::EndPlay(const EEndPlayReason::Type Reason) { Live.Remove(this); Super::EndPlay(Reason); }

int32 UBoxController::FindFighter(const FString& FighterPrefix) const
{
	for (int32 i = 0; i < Fighters.Num(); ++i) if (Fighters[i]->Prefix == FighterPrefix) return i;
	return INDEX_NONE;
}

void UBoxController::SetCommand(int32 i, float Vx, float Vy, float Wz)
{
	if (!Fighters.IsValidIndex(i)) return;
	FBoxFighter& F = *Fighters[i];
	// the loaded brain's own skill ranges (its card) win: a stand brain is only ever commanded zero
	const FBoxBrainStatus& B = Policy.GetStatus();
	const bool bCard = B.bLoaded && B.bHasCmdRanges;
	const float Lo[3] = { bCard ? B.CmdLo[0] : BoxContract::CmdVx[0], bCard ? B.CmdLo[1] : BoxContract::CmdVy[0], bCard ? B.CmdLo[2] : BoxContract::CmdWz[0] };
	const float Hi[3] = { bCard ? B.CmdHi[0] : BoxContract::CmdVx[1], bCard ? B.CmdHi[1] : BoxContract::CmdVy[1], bCard ? B.CmdHi[2] : BoxContract::CmdWz[1] };
	F.CmdVx.store(FMath::Clamp(Vx, Lo[0], Hi[0]));
	F.CmdVy.store(FMath::Clamp(Vy, Lo[1], Hi[1]));
	F.CmdWz.store(FMath::Clamp(Wz, Lo[2], Hi[2]));
}

void UBoxController::RequestPush(int32 i, const FVector& MjDeltaV)
{
	if (!Fighters.IsValidIndex(i) || Fighters[i]->bPushRequested.load()) return;
	Fighters[i]->PendingPush = MjDeltaV.GetClampedToMaxSize(0.8);	// the envelope's push_max_mps
	Fighters[i]->bPushRequested.store(true);
}

void UBoxController::RequestReset(int32 i) { if (Fighters.IsValidIndex(i)) Fighters[i]->bResetRequested.store(true); }

bool UBoxController::IsCountingAllocs() const { return BoxAlloc::IsActive(); }

FString UBoxController::ResolveBrainPath() const
{
	FString Path;
	if (FParse::Value(FCommandLine::Get(), TEXT("BoxBrain="), Path)) return ProjectPath(Path);
	if (!BrainPath.IsEmpty()) return ProjectPath(BrainPath);
	if (const TSharedPtr<FJsonObject> Reg = ReadJson(FBoxPolicy::DefaultRegistryPath()))
	{
		const TArray<TSharedPtr<FJsonValue>>* Agents = nullptr;
		if (Reg->TryGetArrayField(TEXT("agents"), Agents) || Reg->TryGetArrayField(TEXT("policies"), Agents))
			for (int32 i = Agents->Num() - 1; i >= 0; --i)	// the newest current own brain or portable R1 release brain; legacy ones are fenced (R22)
			{
				const TSharedPtr<FJsonObject> O = (*Agents)[i]->AsObject();
				FString App, P, Status, Creature;
				bool bPortable = false;
				if (!O.IsValid()) continue;
				if (O->TryGetStringField(TEXT("status"), Status) && Status == TEXT("legacy")) continue;
				if (O->TryGetStringField(TEXT("app"), App) && App == TEXT("PoBoxUnreal") && O->TryGetStringField(TEXT("path"), P))
					return ProjectPath(P);
				if (O->TryGetStringField(TEXT("creature"), Creature) && Creature == BoxContract::Creature
					&& O->TryGetBoolField(TEXT("portable"), bPortable) && bPortable && O->TryGetStringField(TEXT("path"), P))
					return ProjectPath(P);
			}
	}
	return FString();
}

bool UBoxController::ApplyFingerprint(mjModel* m, FString& Report)
{
	// 1. the contract's physics.option (BoxContract.gen.h): URLab drops the MJCF's <option> block
	m->opt.timestep = BoxContract::Timestep;
	m->opt.integrator = BoxContract::Integrator;
	m->opt.cone = BoxContract::Cone;
	m->opt.solver = BoxContract::Solver;
	m->opt.jacobian = BoxContract::Jacobian;
	m->opt.iterations = BoxContract::Iterations;
	m->opt.ls_iterations = BoxContract::LsIterations;
	m->opt.impratio = BoxContract::Impratio;
	m->opt.tolerance = BoxContract::Tolerance;
	for (int32 k = 0; k < 3; ++k) m->opt.gravity[k] = BoxContract::Gravity[k];
	for (int32 k = 0; k < 2; ++k) m->opt.o_solref[k] = BoxContract::OSolref[k];
	for (int32 k = 0; k < 5; ++k) m->opt.o_solimp[k] = BoxContract::OSolimp[k];
	for (int32 k = 0; k < 5; ++k) m->opt.o_friction[k] = BoxContract::OFriction[k];

	// 2. the single-R1 fingerprint (MuJoCo's own compile of ring.xml), written onto each fighter by prefix
	const TSharedPtr<FJsonObject> Fp = ReadJson(ProjectPath(FingerprintPath));
	if (!Fp) { Report = FString::Printf(TEXT("no fingerprint at %s"), *FingerprintPath); return false; }
	FString FpInterface;
	if (!Fp->TryGetStringField(TEXT("interface_sha256"), FpInterface) || FpInterface != BoxContract::InterfaceSha256)
	{
		Report = TEXT("fingerprint was made against a different contract: rerun tools/fingerprint.py");
		return false;
	}
	double FpMass = 0.0;
	Fp->TryGetNumberField(TEXT("total_mass"), FpMass);
	int32 Missing = 0, GeomMissing = 0, GeomRepaired = 0, Written = 0;
	const TSharedPtr<FJsonObject>* Bodies = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Joints = nullptr;
	const TSharedPtr<FJsonObject>* Acts = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Geoms = nullptr;
	const bool bShape = Fp->TryGetObjectField(TEXT("bodies"), Bodies) && Fp->TryGetArrayField(TEXT("joints"), Joints)
		&& Fp->TryGetObjectField(TEXT("actuators"), Acts) && Fp->TryGetArrayField(TEXT("geoms"), Geoms);
	if (!bShape) { Report = TEXT("fingerprint is malformed"); return false; }

	TArray<FString> MassReport;
	for (const TUniquePtr<FBoxFighter>& FPtr : Fighters)
	{
		const FString P = ScenePrefix + FPtr->Prefix;
		for (const auto& B : (*Bodies)->Values)
		{
			const int32 b = Find(m, mjOBJ_BODY, P + B.Key);
			if (b < 0) { ++Missing; continue; }
			const FJsonObject& O = *B.Value->AsObject();
			m->body_mass[b] = O.GetNumberField(TEXT("mass"));
			Put(O, TEXT("inertia"), m->body_inertia + 3 * b, 3);
			Put(O, TEXT("ipos"), m->body_ipos + 3 * b, 3);
			Put(O, TEXT("iquat"), m->body_iquat + 4 * b, 4);
			++Written;
		}
		for (const TSharedPtr<FJsonValue>& V : *Joints)
		{
			const FJsonObject& O = *V->AsObject();
			const int32 j = Find(m, mjOBJ_JOINT, P + O.GetStringField(TEXT("name")));
			if (j < 0) { ++Missing; continue; }
			const int32 Nd = m->jnt_type[j] == mjJNT_FREE ? 6 : m->jnt_type[j] == mjJNT_BALL ? 3 : 1;
			const int32 D0 = m->jnt_dofadr[j];
			Put(O, TEXT("range"), m->jnt_range + 2 * j, 2);
			Put(O, TEXT("damping"), m->dof_damping + D0, Nd);		// incl. the free joint's 0.05 (R15)
			Put(O, TEXT("armature"), m->dof_armature + D0, Nd);
			Put(O, TEXT("frictionloss"), m->dof_frictionloss + D0, Nd);
			++Written;
		}
		for (const auto& A : (*Acts)->Values)
		{
			const int32 a = Find(m, mjOBJ_ACTUATOR, P + A.Key);
			if (a < 0) { ++Missing; continue; }
			const FJsonObject& O = *A.Value->AsObject();
			Put(O, TEXT("gainprm"), m->actuator_gainprm + mjNGAIN * a, mjNGAIN);
			Put(O, TEXT("biasprm"), m->actuator_biasprm + mjNBIAS * a, mjNBIAS);
			Put(O, TEXT("ctrlrange"), m->actuator_ctrlrange + 2 * a, 2);
			Put(O, TEXT("forcerange"), m->actuator_forcerange + 2 * a, 2);
			Put(O, TEXT("gear"), m->actuator_gear + 6 * a, 6);
			++Written;
		}
		double Mass = 0.0;
		const int32 Root = Find(m, mjOBJ_BODY, P + BoxContract::RootBody);
		for (int32 b = 1; b < m->nbody; ++b) if (Root >= 0 && m->body_rootid[b] == Root) Mass += m->body_mass[b];
		if (FMath::Abs(Mass - FpMass) > 1e-6) ++Missing;
		MassReport.Add(FString::Printf(TEXT("%s%.3f kg"), *FPtr->Prefix, Mass));
	}
	// geoms: the creature's by body + order (prefixed per fighter), the ring's (world body) by name
	for (const TSharedPtr<FJsonValue>& V : *Geoms)
	{
		const FJsonObject& O = *V->AsObject();
		const FString Body = O.GetStringField(TEXT("body"));
		TArray<int32, TInlineAllocator<2>> Targets;
		if (Body == TEXT("world"))
		{
			const FString Name = O.GetStringField(TEXT("name"));
			int32 g = Name.IsEmpty() ? -1 : Find(m, mjOBJ_GEOM, ScenePrefix + Name);
			if (g < 0 && !Name.IsEmpty()) g = Find(m, mjOBJ_GEOM, Name);
			Targets.Add(g);
		}
		else
			for (const TUniquePtr<FBoxFighter>& FPtr : Fighters)
			{
				// a named creature geom by its prefixed name; otherwise by its body and its order inside that body
				const FString Name = O.GetStringField(TEXT("name"));
				int32 g = Name.IsEmpty() ? -1 : Find(m, mjOBJ_GEOM, ScenePrefix + FPtr->Prefix + Name);
				if (g < 0)
				{
					const int32 b = Find(m, mjOBJ_BODY, ScenePrefix + FPtr->Prefix + Body);
					const int32 k = (int32)O.GetNumberField(TEXT("index"));
					g = b >= 0 && k < m->body_geomnum[b] ? m->body_geomadr[b] + k : -1;
				}
				Targets.Add(g);
			}
		bool bVisual = false;
		O.TryGetBoolField(TEXT("visual"), bVisual);
		const int32 Type = (int32)O.GetNumberField(TEXT("type"));
		for (const int32 g : Targets)
		{
			if (g < 0)
			{
				if (GeomMissing++ < 12)
					UE_LOG(LogPoBox, Warning, TEXT("fingerprint geom unmatched: '%s' body %s index %d"), *O.GetStringField(TEXT("name")), *Body, (int32)O.GetNumberField(TEXT("index")));
				continue;
			}
			if (bVisual) continue;	// drawing only: never collides, carries no mass; its pose stays URLab's
			if (m->geom_type[g] != Type)
			{
				// URLab rebuilt this collision geom as another shape (the R1's fromto foot capsules come back as spheres):
				// write MuJoCo's own shape back, with the broadphase bounds it derived from it (R15)
				UE_LOG(LogPoBox, Log, TEXT("R15: geom %d '%s' rebuilt by URLab as type %d, restored to type %d"), g, *O.GetStringField(TEXT("name")), m->geom_type[g], Type);
				m->geom_type[g] = Type;
				++GeomRepaired;
			}
			Put(O, TEXT("size"), m->geom_size + 3 * g, 3);
			Put(O, TEXT("pos"), m->geom_pos + 3 * g, 3);
			Put(O, TEXT("quat"), m->geom_quat + 4 * g, 4);
			Put(O, TEXT("aabb"), m->geom_aabb + 6 * g, 6);
			double Rbound = 0.0;
			if (O.TryGetNumberField(TEXT("rbound"), Rbound)) m->geom_rbound[g] = Rbound;
			Put(O, TEXT("friction"), m->geom_friction + 3 * g, 3);
			Put(O, TEXT("solref"), m->geom_solref + mjNREF * g, mjNREF);
			Put(O, TEXT("solimp"), m->geom_solimp + mjNIMP * g, mjNIMP);
			m->geom_condim[g] = (int)O.GetNumberField(TEXT("condim"));
			m->geom_priority[g] = (int)O.GetNumberField(TEXT("priority"));
			m->geom_margin[g] = O.GetNumberField(TEXT("margin"));
			m->geom_gap[g] = O.GetNumberField(TEXT("gap"));
			++Written;
		}
	}
	const TArray<TSharedPtr<FJsonValue>>* Home;
	if (Fp->TryGetArrayField(TEXT("home_qpos"), Home) && Home->Num() > 2) HomeZ = (*Home)[2]->AsNumber();
	const bool bOk = Missing == 0 && GeomMissing == 0;
	Report = FString::Printf(TEXT("R15: option + %d fingerprint entries; %d names missing, %d geoms unmatched, %d geom shapes restored; mass %s (fingerprint %.3f) -> %s"),
		Written, Missing, GeomMissing, GeomRepaired, *FString::Join(MassReport, TEXT(", ")), FpMass, bOk ? TEXT("fingerprint OK") : TEXT("FINGERPRINT MISMATCH"));
	return bOk;
}

bool UBoxController::BindFighter(const mjModel* m, FBoxFighter& F, FString& Report)
{
	const FString P = ScenePrefix + F.Prefix;
	int32 Unresolved = 0;
	for (int32 i = 0; i < BoxContract::NRoles; ++i)
	{
		F.RoleQ[i] = F.RoleV[i] = F.RoleCtrl[i] = -1;
		if (BoxContract::Mask[i] == 0.f || !BoxContract::Joint[i]) continue;
		const int32 j = Find(m, mjOBJ_JOINT, P + BoxContract::Joint[i]);
		const int32 a = BoxContract::Actuator[i] ? Find(m, mjOBJ_ACTUATOR, P + BoxContract::Actuator[i]) : -1;
		if (j < 0 || a < 0) { ++Unresolved; continue; }
		F.RoleQ[i] = m->jnt_qposadr[j];
		F.RoleV[i] = m->jnt_dofadr[j];
		F.RoleCtrl[i] = a;
	}
	F.RootBody = Find(m, mjOBJ_BODY, P + BoxContract::RootBody);
	if (F.RootBody >= 0 && m->body_jntnum[F.RootBody] > 0 && m->jnt_type[m->body_jntadr[F.RootBody]] == mjJNT_FREE)
	{
		F.RootQ = m->jnt_qposadr[m->body_jntadr[F.RootBody]];
		F.RootV = m->jnt_dofadr[m->body_jntadr[F.RootBody]];
		for (int32 k = 0; k < 7; ++k) F.Home[k] = m->qpos0[F.RootQ + k];	// the corner (frame) the scene placed it in
		F.Home[2] = HomeZ;
	}
	F.bBound = Unresolved == 0 && F.RootQ >= 0;
	Report += FString::Printf(TEXT("%s%s "), *F.Prefix, F.bBound ? TEXT("bound") : *FString::Printf(TEXT("FAILED (%d roles, root %d)"), Unresolved, F.RootQ));
	return F.bBound;
}

void UBoxController::Bind(mjModel* m, mjData* d, const TMap<int32, UMjActuator*>& ActuatorIdMap)
{
	Super::Bind(m, d, ActuatorIdMap);
	bReady = false;
	const AMjArticulation* Art = Cast<AMjArticulation>(GetOwner());
	ScenePrefix = Art ? Art->GetPrefixForDiagnostics() : FString();
	Fighters.Reset();
	for (const FString& P : FighterPrefixes) { Fighters.Add(MakeUnique<FBoxFighter>()); Fighters.Last()->Prefix = P; }

	double LatencyMs = 10.0;	// world.json action_latency_ms (inside the envelope's 20 ms world limit)
	if (const TSharedPtr<FJsonObject> W = ReadJson(ProjectPath(TEXT("world.json")))) W->TryGetNumberField(TEXT("action_latency_ms"), LatencyMs);
	LatencySteps = FMath::Clamp((int32)FMath::RoundToInt(LatencyMs / 1000.0 / BoxContract::Timestep), 0, FBoxFighter::MaxDelay - 1);

	FString Report;
	const bool bPrint = ApplyFingerprint(m, Report);
	mj_setConst(m, d);
	FString Fighting;
	bool bAll = true;
	for (TUniquePtr<FBoxFighter>& F : Fighters) bAll &= BindFighter(m, *F, Fighting);

	// contact classification for sound: which fighter owns each geom, and which geoms are feet (allocated here, once)
	GeomOwner.Init(-1, m->ngeom);
	GeomFoot.Init(0, m->ngeom);
	for (int32 g = 0; g < m->ngeom; ++g)
	{
		const int32 Root = m->body_rootid[m->geom_bodyid[g]];
		for (int32 i = 0; i < Fighters.Num(); ++i)
			if (Fighters[i]->RootBody >= 0 && Root == Fighters[i]->RootBody) GeomOwner[g] = (int8)i;
		const char* N = mj_id2name(m, mjOBJ_GEOM, g);
		const FString Name = N ? UTF8_TO_TCHAR(N) : TEXT("");
		if (GeomOwner[g] >= 0 && Name.Contains(TEXT("foot")) && Name.Contains(TEXT("collision")))
			GeomFoot[g] = Name.Contains(TEXT("left_")) ? 1 : (Name.Contains(TEXT("right_")) ? 2 : 0);
	}

	const FString Brain = ResolveBrainPath();
	bool bBrain = !Brain.IsEmpty() && Policy.Load(Brain, FBoxLock::Load(), FBoxPolicy::DefaultRegistryPath());
#if PLATFORM_ANDROID
	if (!bBrain)
	{
		const FString BinPath = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Data/unitree_r1_a5_footwork_v1.bin"));
		bBrain = Policy.LoadAndroidBin(BinPath, TEXT("unitree_r1_a5_footwork_v1"), TEXT("footwork"));
	}
#endif
	if (!bBrain && Brain.IsEmpty()) UE_LOG(LogPoBox, Warning, TEXT("no brain configured: PD hold"));
	Mode.store(bBrain ? EBoxControlMode::Policy : EBoxControlMode::Hold);

	bReady = bPrint && bAll && Fighters.Num() > 0;
	BindReport = FString::Printf(TEXT("%s; %s; latency %d steps; %s"), *Report, *Fighting, LatencySteps, *Policy.GetStatus().Summary());
	UE_LOG(LogPoBox, Log, TEXT("bind (scene prefix '%s'): %s"), *ScenePrefix, *BindReport);
	if (bReady) for (TUniquePtr<FBoxFighter>& F : Fighters) ResetFighter(m, d, *F);
	if (bReady) mj_forward(m, d);
}

void UBoxController::ResetFighter(const mjModel* m, mjData* d, FBoxFighter& F)
{
	for (int32 k = 0; k < 7; ++k) d->qpos[F.RootQ + k] = F.Home[k];
	for (int32 k = 0; k < 6; ++k) d->qvel[F.RootV + k] = 0.0;
	for (int32 i = 0; i < BoxContract::NRoles; ++i)
	{
		if (F.RoleQ[i] >= 0) { d->qpos[F.RoleQ[i]] = BoxContract::Default[i]; d->qvel[F.RoleV[i]] = 0.0; }
		F.Target[i] = BoxContract::Default[i];
		for (int32 s = 0; s < FBoxFighter::MaxDelay; ++s) F.DelayLine[s][i] = BoxContract::Default[i];
	}
	for (int32 i = 0; i < BoxContract::NAction; ++i) F.PrevAction[i] = F.Action[i] = 0.f;
	F.ResetTime = d->time;
	F.FallTime = -1.0;
	F.bFallen.store(false);
}

void UBoxController::StepFighter(const mjModel* m, mjData* d, FBoxFighter& F, bool bPolicyTick)
{
	if (F.bResetRequested.exchange(false)) ResetFighter(m, d, F);
	if (F.bPushRequested.load())
	{
		for (int32 k = 0; k < 3; ++k) d->qvel[F.RootV + k] += F.PendingPush[k];
		F.bPushRequested.store(false);
	}

	// fall rule (R36: height < 0.55 x home, or |g_z| < 0.3); a fallen R1 goes back to its corner after ResetAfterFallS
	double G[3];
	BoxRoleObs::ProjectedGravity(d->qpos + F.RootQ + 3, G);
	if ((d->qpos[F.RootQ + 2] < 0.55 * HomeZ || FMath::Abs(G[2]) < 0.3) && F.FallTime < 0.0) { F.FallTime = d->time; F.Falls.fetch_add(1); }
	F.bFallen.store(F.FallTime >= 0.0);
	if (bAutoReset.load() && F.FallTime >= 0.0 && d->time - F.FallTime > ResetAfterFallS) ResetFighter(m, d, F);

	if (bPolicyTick)
	{
		if (Mode.load() == EBoxControlMode::Policy && Policy.IsLoaded())
		{
			double Q[BoxContract::NRoles], V[BoxContract::NRoles];
			for (int32 i = 0; i < BoxContract::NRoles; ++i)
			{
				Q[i] = F.RoleQ[i] >= 0 ? d->qpos[F.RoleQ[i]] : 0.0;
				V[i] = F.RoleV[i] >= 0 ? d->qvel[F.RoleV[i]] : 0.0;
			}
			const float Cmd[3] = { F.CmdVx.load(), F.CmdVy.load(), F.CmdWz.load() };
			const double Phase = FMath::Fmod((d->time - F.ResetTime) / (double)BoxContract::GaitPeriodS, 1.0);
			BoxRoleObs::Build(Q, V, d->qpos + F.RootQ + 3, d->qvel + F.RootV + 3, F.PrevAction, Cmd, Phase, F.Obs);
			if (Policy.Run(F.Obs, F.Action))
				for (int32 i = 0; i < BoxContract::NRoles; ++i)
				{
					F.PrevAction[i] = F.Action[i];	// the raw policy output (slot rule)
					if (F.RoleCtrl[i] < 0) { F.Target[i] = BoxContract::Default[i]; continue; }	// masked: PD hold
					const float A = FMath::Clamp(F.Action[i], BoxContract::ActionClipLo, BoxContract::ActionClipHi);
					F.Target[i] = FMath::Clamp((double)BoxContract::Default[i] + (double)A * BoxContract::ActionScale[i],
						(double)BoxContract::SoftLo[i], (double)BoxContract::SoftHi[i]);
				}
			F.PolicySteps.fetch_add(1);
		}
		else for (int32 i = 0; i < BoxContract::NRoles; ++i) F.Target[i] = BoxContract::Default[i];
	}

	// the world's actuation latency as a delay line, then the position servos' targets
	for (int32 i = 0; i < BoxContract::NRoles; ++i) F.DelayLine[F.DelayHead][i] = F.Target[i];
	const int32 Out = (F.DelayHead - LatencySteps + FBoxFighter::MaxDelay) % FBoxFighter::MaxDelay;
	for (int32 i = 0; i < BoxContract::NRoles; ++i) if (F.RoleCtrl[i] >= 0) d->ctrl[F.RoleCtrl[i]] = F.DelayLine[Out][i];
	F.DelayHead = (F.DelayHead + 1) % FBoxFighter::MaxDelay;

	const double* Qr = d->qpos + F.RootQ;
	F.PelvisZ.store(Qr[2]);
	F.X.store(Qr[0]);
	F.Y.store(Qr[1]);
	F.Yaw.store(std::atan2(2.0 * (Qr[3] * Qr[6] + Qr[4] * Qr[5]), 1.0 - 2.0 * (Qr[5] * Qr[5] + Qr[6] * Qr[6])));
}

void UBoxController::ScanContacts(const mjModel* m, const mjData* d)
{
	// 50 Hz: footsteps (a foot's first contact with the ring), robot-robot impacts and body thuds by normal force.
	// mj_contactForce writes into a stack array: nothing here allocates.
	uint8 Feet[8] = {};
	for (int32 k = 0; k < d->ncon; ++k)
	{
		const mjContact& Con = d->contact[k];
		if (Con.geom1 < 0 || Con.geom2 < 0 || Con.geom1 >= GeomOwner.Num() || Con.geom2 >= GeomOwner.Num()) continue;
		const int32 A = GeomOwner[Con.geom1], B = GeomOwner[Con.geom2];
		mjtNum F6[6];
		mj_contactForce(m, d, k, F6);
		const double N = FMath::Abs(F6[0]);
		if (A >= 0 && B >= 0 && A != B)
		{
			for (const int32 Who : { A, B })
			{
				FBoxFighter& F = *Fighters[Who];
				if (N > 150.0 && d->time - F.LastImpactT > 0.25) { F.LastImpactT = d->time; F.Impacts.fetch_add(1); F.LastImpactN.store((float)N); }
			}
		}
		else if ((A >= 0) != (B >= 0))
		{
			const int32 G = A >= 0 ? Con.geom1 : Con.geom2;
			const int32 Who = A >= 0 ? A : B;
			if (Who >= 8) continue;
			if (GeomFoot[G]) Feet[Who] |= GeomFoot[G];
			else if (N > 400.0 && d->time - Fighters[Who]->LastThudT > 0.3)
			{
				Fighters[Who]->LastThudT = d->time;
				Fighters[Who]->Thuds.fetch_add(1);
			}
		}
	}
	for (int32 i = 0; i < Fighters.Num() && i < 8; ++i)
	{
		FBoxFighter& F = *Fighters[i];
		const uint8 NewDown = Feet[i] & ~F.FeetDown;
		if (NewDown & 1) F.Footsteps.fetch_add(1);
		if (NewDown & 2) F.Footsteps.fetch_add(1);
		F.FeetDown = Feet[i];
	}
}

void UBoxController::ComputeAndApply(mjModel* m, mjData* d, uint8 Source)
{
	if (!bReady) return;
	const uint64 A0 = BoxAlloc::ThreadCount();
	const uint64 C0 = FPlatformTime::Cycles64();
	const bool bPolicyTick = StepCount % BoxContract::Decimation == 0;
	for (TUniquePtr<FBoxFighter>& F : Fighters) StepFighter(m, d, *F, bPolicyTick);
	if (bPolicyTick) ScanContacts(m, d);
	++StepCount;
	PhysicsSteps.fetch_add(1);
	SimTime.store(d->time);

	// profiling: this whole path (observation, policy, mapping, contacts) per physics step
	const double Us = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - C0) * 1000.0;
	const uint64 Allocs = BoxAlloc::ThreadCount() - A0;
	if (StepCount > 200)	// after warm-up (first brain calls set up ORT's own scratch)
	{
		TickUsSum.store(TickUsSum.load() + Us);
		if (Us > TickUsMax.load()) TickUsMax.store(Us);
		TickAllocsTotal.fetch_add(Allocs);
		if (Allocs > TickAllocsMax.load()) TickAllocsMax.store(Allocs);
		TickCount.fetch_add(1);
	}
}
