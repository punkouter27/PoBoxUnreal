#include "BoxGame.h"

#include "BoxContract.gen.h"
#include "BoxController.h"
#include "BoxConvert.h"
#include "BoxCreatureVisual.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "GameFramework/SpectatorPawn.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "PoBoxUnreal.h"

ABoxGameMode::ABoxGameMode()
{
	PlayerControllerClass = ABoxPlayerController::StaticClass();
	HUDClass = ABoxHUD::StaticClass();
	DefaultPawnClass = ASpectatorPawn::StaticClass();
}

// ----------------------------------------------------------------------------------------------------------- controller

ABoxPlayerController::ABoxPlayerController()
{
	bShowMouseCursor = true;
	bEnableClickEvents = true;
}

void ABoxPlayerController::BeginPlay()
{
	Super::BeginPlay();
	Visual = VisualOf(TEXT("red_"));
	FActorSpawnParameters P;
	P.Name = TEXT("BroadcastCamera");
	Camera = GetWorld()->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FTransform::Identity, P);
	if (Camera.IsValid())
	{
		Camera->GetCameraComponent()->SetFieldOfView(55.f);
		Camera->GetCameraComponent()->bConstrainAspectRatio = false;
		SetViewTarget(Camera.Get());
	}
	bSelfTest = FParse::Param(FCommandLine::Get(), TEXT("BoxSelfTest"));
	if (bSelfTest || FParse::Param(FCommandLine::Get(), TEXT("BoxDiag"))) { bShowDiag = true; bShowHome = false; }
	SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));
}

void ABoxPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();
	InputComponent->BindKey(EKeys::Tab, IE_Pressed, this, &ABoxPlayerController::ToggleDiag);
	InputComponent->BindKey(EKeys::F1, IE_Pressed, this, &ABoxPlayerController::ToggleDiag);
	InputComponent->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &ABoxPlayerController::Shove);
	InputComponent->BindKey(EKeys::R, IE_Pressed, this, &ABoxPlayerController::Reset);
	InputComponent->BindKey(EKeys::H, IE_Pressed, this, &ABoxPlayerController::ToggleHold);
	InputComponent->BindKey(EKeys::M, IE_Pressed, this, &ABoxPlayerController::ToggleDisplay);
	InputComponent->BindKey(EKeys::P, IE_Pressed, this, &ABoxPlayerController::ToggleProxy);
	InputComponent->BindKey(EKeys::B, IE_Pressed, this, &ABoxPlayerController::ToggleDemo);
	InputComponent->BindKey(EKeys::Enter, IE_Pressed, this, &ABoxPlayerController::DismissHome);
	InputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &ABoxPlayerController::DismissHome);
	InputComponent->BindKey(EKeys::MouseScrollUp, IE_Pressed, this, &ABoxPlayerController::ZoomIn);
	InputComponent->BindKey(EKeys::MouseScrollDown, IE_Pressed, this, &ABoxPlayerController::ZoomOut);
}

ABoxCreatureVisual* ABoxPlayerController::VisualOf(const TCHAR* Prefix) const
{
	for (TActorIterator<ABoxCreatureVisual> It(GetWorld()); It; ++It) if (It->FighterPrefix == Prefix) return *It;
	return nullptr;
}

UBoxController* ABoxPlayerController::GetBoxController() const
{
	return Visual.IsValid() ? Visual->GetController() : nullptr;
}

void ABoxPlayerController::Shove()
{
	if (bShowHome)
	{
		// the gear (upper right) opens the settings card; anywhere else dismisses the home overlay
		float X, Y; int32 W, H;
		GetMousePosition(X, Y);
		GetViewportSize(W, H);
		if (X > W - 90 && Y < 90) { bShowSettings = !bShowSettings; return; }
		DismissHome();
		return;
	}
	UBoxController* C = GetBoxController();
	if (!C || !Camera.IsValid()) return;
	FVector Dir = Camera->GetActorForwardVector();
	Dir.Z = 0;
	Dir = Dir.GetSafeNormal() * 0.6;	// m/s, inside the envelope's 0.8
	double Mj[3];
	BoxConvert::DirToMj(Dir, Mj);
	C->RequestPush(Visual->GetFighterIndex(), FVector(Mj[0], Mj[1], Mj[2]));
}

void ABoxPlayerController::ToggleHold()
{
	if (UBoxController* C = GetBoxController())
		C->SetMode(C->GetMode() == EBoxControlMode::Hold && C->GetPolicy().IsLoaded() ? EBoxControlMode::Policy : EBoxControlMode::Hold);
}

void ABoxPlayerController::Reset()
{
	if (UBoxController* C = GetBoxController()) for (int32 i = 0; i < C->NumFighters(); ++i) C->RequestReset(i);
}

void ABoxPlayerController::Autopilot(int32 Me, int32 Other, float DeltaTime)
{
	// The opponent: close to ~1.2 m, then circle while facing (heading-frame commands, inside the skill's ranges).
	UBoxController* C = GetBoxController();
	const FBoxFighter* A = C ? C->GetFighter(Me) : nullptr;
	const FBoxFighter* B = C ? C->GetFighter(Other) : nullptr;
	if (!A || !B || Me > 1) return;
	const double Dx = B->X.load() - A->X.load(), Dy = B->Y.load() - A->Y.load();
	const double Dist = FMath::Sqrt(Dx * Dx + Dy * Dy);
	const double Bearing = FMath::UnwindRadians(FMath::Atan2(Dy, Dx) - A->Yaw.load());
	CircleFlipS[Me] -= DeltaTime;
	if (CircleFlipS[Me] < 0.0) { CircleSign[Me] = -CircleSign[Me]; CircleFlipS[Me] = FMath::FRandRange(3.0, 7.0); }
	const float Wz = (float)FMath::Clamp(1.5 * Bearing, -1.0, 1.0);
	const float Vx = Dist > 1.4 ? (float)FMath::Clamp(0.6 * (Dist - 1.2), 0.0, 0.6) * (FMath::Abs(Bearing) < 0.8 ? 1.f : 0.f) : (Dist < 0.9 ? -0.3f : 0.f);
	const float Vy = Dist <= 1.6 ? (float)(0.2 * CircleSign[Me]) : 0.f;
	C->SetCommand(Me, Vx, Vy, Wz);
}
void ABoxPlayerController::ToggleDisplay() { if (Visual.IsValid()) Visual->SetShowDisplay(!Visual->IsShowingDisplay()); }
void ABoxPlayerController::ToggleProxy() { if (Visual.IsValid()) Visual->SetShowProxy(!Visual->IsShowingProxy()); }

void ABoxPlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	if (!Visual.IsValid()) Visual = VisualOf(TEXT("red_"));
	if (Visuals.Num() < 2) { Visuals.Reset(); for (TActorIterator<ABoxCreatureVisual> It(GetWorld()); It; ++It) Visuals.Add(*It); }

	// commands: camera-independent, robot-frame (heading frame, as the slot rule says); blue is always the autopilot
	UBoxController* C = GetBoxController();
	const int32 Red = Visual.IsValid() ? Visual->GetFighterIndex() : INDEX_NONE;
	const int32 Blue = C ? C->FindFighter(TEXT("blue_")) : INDEX_NONE;
	if (C && Blue != INDEX_NONE && Red != INDEX_NONE && !bSelfTest) Autopilot(Blue, Red, DeltaTime);
	const bool bAnyKey = IsInputKeyDown(EKeys::W) || IsInputKeyDown(EKeys::A) || IsInputKeyDown(EKeys::S) || IsInputKeyDown(EKeys::D)
		|| IsInputKeyDown(EKeys::Q) || IsInputKeyDown(EKeys::E);
	IdleS = bAnyKey ? 0.0 : IdleS + DeltaTime;
	if (C && Red != INDEX_NONE && Blue != INDEX_NONE && !bSelfTest && (bDemo || IdleS > 30.0)) Autopilot(Red, Blue, DeltaTime);
	else if (C && Red != INDEX_NONE && !bSelfTest)
	{
		const float Vx = (IsInputKeyDown(EKeys::W) ? BoxContract::CmdVx[1] : 0.f) + (IsInputKeyDown(EKeys::S) ? BoxContract::CmdVx[0] : 0.f);
		const float Vy = (IsInputKeyDown(EKeys::A) ? BoxContract::CmdVy[1] : 0.f) + (IsInputKeyDown(EKeys::D) ? BoxContract::CmdVy[0] : 0.f);
		const float Wz = (IsInputKeyDown(EKeys::Q) ? BoxContract::CmdWz[1] : 0.f) + (IsInputKeyDown(EKeys::E) ? BoxContract::CmdWz[0] : 0.f);
		C->SetCommand(Red, Vx, Vy, Wz);
		if (bShowHome && (Vx != 0.f || Vy != 0.f || Wz != 0.f)) DismissHome();
	}
	if (IsInputKeyDown(EKeys::RightMouseButton))
	{
		float Dx, Dy;
		GetInputMouseDelta(Dx, Dy);
		Yaw += Dx * 2.f;
		Pitch = FMath::Clamp(Pitch + Dy * 2.f, -60.f, 5.f);
	}
	UpdateCamera(DeltaTime);
	if (bSelfTest) RunSelfTest(DeltaTime);
}

void ABoxPlayerController::UpdateCamera(float DeltaTime)
{
	if (!Camera.IsValid()) return;
	// broadcast framing: the midpoint of the fighters' pelvises
	FVector Sum = FVector::ZeroVector;
	int32 N = 0;
	for (const TWeakObjectPtr<ABoxCreatureVisual>& V : Visuals)
	{
		const int32 Pelvis = V.IsValid() && V->Proxy->GetNumBones() > 0 ? V->Proxy->GetBoneIndex(TEXT("pelvis")) : INDEX_NONE;
		if (Pelvis != INDEX_NONE) { Sum += V->Proxy->GetBoneTransform(Pelvis).GetLocation(); ++N; }
	}
	if (N > 0)
	{
		const FVector P = Sum / N;
		Focus = FMath::VInterpTo(Focus, FVector(P.X, P.Y, FMath::Max(P.Z, 40.0)), DeltaTime, 3.f);
	}
	const FRotator R(Pitch, Yaw, 0.f);
	Camera->SetActorLocationAndRotation(Focus - R.Vector() * Distance, R);
}

void ABoxPlayerController::RunSelfTest(float DeltaTime)
{
	// Scripted: 5 s standing (proxy measured), walk command 3 s, a shove, then report and quit.
	SelfTestT += DeltaTime;
	UBoxController* C = GetBoxController();
	if (!C || !C->IsReady())
	{
		if (SelfTestT > 60.0) { UE_LOG(LogPoBox, Error, TEXT("[BoxSelfTest] FAIL: the R1 never bound within 60 s")); FPlatformMisc::RequestExit(false); }
		return;
	}
	if (SelfTestStage == 0) { SelfTestT = 0.0; SelfTestStage = 1; }
	if (SelfTestStage == 1 && SelfTestT > 5.0) { for (int32 i = 0; i < C->NumFighters(); ++i) C->SetCommand(i, 0.5f, 0.f, 0.f); SelfTestStage = 2; }
	if (SelfTestStage == 2 && SelfTestT > 8.0) { for (int32 i = 0; i < C->NumFighters(); ++i) C->SetCommand(i, 0.f, 0.f, 0.f); Shove(); SelfTestStage = 3; }
	if (SelfTestStage == 3 && SelfTestT > 10.0)
	{
		TArray<const ABoxCreatureVisual*> Vs;
		for (const TWeakObjectPtr<ABoxCreatureVisual>& V : Visuals) if (V.IsValid()) Vs.Add(V.Get());
		for (const FString& L : ABoxHUD::DiagLines(C, Vs)) UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] %s"), *L);
		for (const TWeakObjectPtr<ABoxCreatureVisual>& V : Visuals)
		{
			if (!V.IsValid()) continue;
			const bool bProxy = V->ProxyFrames > 100 && V->ProxyErrMm <= 1.0 && V->ProxyErrDeg <= 0.5;
			UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] %s proxy vs MuJoCo over %d frames: max %.4f mm, %.4f deg -> %s (R34: <= 1 mm, <= 0.5 deg)"),
				*V->FighterPrefix, V->ProxyFrames, V->ProxyErrMm, V->ProxyErrDeg, bProxy ? TEXT("PASS") : TEXT("FAIL"));
		}
		for (int32 i = 0; i < C->NumFighters(); ++i)
			UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] %s policy %s, %llu policy steps, %d falls"), *C->GetFighter(i)->Prefix,
				C->GetPolicy().IsLoaded() ? TEXT("loaded") : TEXT("NOT loaded"), (unsigned long long)C->GetFighter(i)->PolicySteps.load(), C->GetFighter(i)->Falls.load());
		UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] done"));
		SelfTestStage = 4;
		FPlatformMisc::RequestExit(false);
	}
}

// ----------------------------------------------------------------------------------------------------------- HUD

void ABoxHUD::Panel(float X, float Y, float W, float H, const FLinearColor& C)
{
	FCanvasTileItem T(FVector2D(X, Y), FVector2D(W, H), C);
	T.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(T);
}

void ABoxHUD::Text(const FString& S, float X, float Y, const FLinearColor& C, float Scale)
{
	FCanvasTextItem T(FVector2D(X, Y), FText::FromString(S), GEngine->GetMediumFont(), C);
	T.Scale = FVector2D(Scale, Scale);
	T.EnableShadow(FLinearColor(0, 0, 0, 0.8f));
	Canvas->DrawItem(T);
}

TArray<FString> ABoxHUD::DiagLines(const UBoxController* C, const TArray<const ABoxCreatureVisual*>& Vs)
{
	TArray<FString> L;
	L.Add(FString::Printf(TEXT("contract  %s  interface %s  MuJoCo %s"), BoxContract::Creature, BoxContract::InterfaceSha16, BoxContract::MuJoCoVersion));
	if (!C) { L.Add(TEXT("simulation  not bound yet")); return L; }
	const FBoxBrainStatus& B = C->GetBrainStatus();
	L.Add(FString::Printf(TEXT("policy    %s"), *B.Summary()));
	L.Add(FString::Printf(TEXT("tier      %s   portable %s   robot-ready %s   %s"), *B.Tier, B.bPortable ? TEXT("yes") : TEXT("no"),
		B.bRobotReady ? TEXT("yes") : TEXT("no"), B.bOwn ? TEXT("own brain") : TEXT("foreign brain")));
	for (int32 i = 0; i < FMath::Min(B.NotPortableReasons.Num(), 3); ++i) L.Add(FString::Printf(TEXT("  not portable: %s"), *B.NotPortableReasons[i]));
	for (int32 i = 0; i < FMath::Min(B.Problems.Num(), 3); ++i) L.Add(FString::Printf(TEXT("  refused: %s"), *B.Problems[i]));
	const double T = C->GetSimTime();
	const double Hz = T > 0.0 ? (double)C->GetPhysicsSteps() / T : 0.0;
	const double PHz = T > 0.0 && C->GetFighter(0) ? (double)C->GetFighter(0)->PolicySteps.load() / T : 0.0;
	const int32 Calls = C->GetPolicy().InferenceCalls.load();
	const double Us = Calls ? FPlatformTime::ToMilliseconds64(C->GetPolicy().InferenceCycles.load()) * 1000.0 / Calls : 0.0;
	L.Add(FString::Printf(TEXT("sim       %.0f Hz physics, %.1f Hz policy (contract %.0f / %.0f), latency %d steps, inference %.0f us"),
		Hz, PHz, 1.0 / BoxContract::Timestep, 1.0 / BoxContract::ControlDt, C->GetLatencySteps(), Us));
	for (int32 i = 0; i < C->NumFighters(); ++i)
	{
		const FBoxFighter& F = *C->GetFighter(i);
		L.Add(FString::Printf(TEXT("%-9s %s  t %.1f s  pelvis %.3f m  falls %d  cmd (%.2f, %.2f, %.2f)%s"), *F.Prefix,
			C->GetMode() == EBoxControlMode::Policy ? TEXT("POLICY") : TEXT("PD HOLD"), T, F.PelvisZ.load(), F.Falls.load(),
			F.CmdVx.load(), F.CmdVy.load(), F.CmdWz.load(), F.bFallen.load() ? TEXT("  DOWN") : TEXT("")));
	}
	L.Add(FString::Printf(TEXT("bind      %s"), *C->GetBindReport().Left(150)));
	for (const ABoxCreatureVisual* V : Vs)
		L.Add(FString::Printf(TEXT("render    %s | display %s%s"), *V->GetSetupReport().Left(90), V->IsShowingDisplay() ? TEXT("on") : TEXT("off"),
			V->IsShowingDisplay() ? (V->IsDisplayRetargeting() ? TEXT(" (retargeting)") : TEXT(" (NOT retargeting)")) : TEXT("")));
	return L;
}

void ABoxHUD::DrawCorners()
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	Panel(0, 0, W, H, FLinearColor(0.01f, 0.01f, 0.02f, 0.55f));
	Text(TEXT("PoBox"), 28, 22, FLinearColor::White, 2.2f);
	Text(TEXT("Unreal"), 30, 74, FLinearColor(0.85f, 0.2f, 0.2f), 1.1f);
	Text(TEXT("⚙"), W - 62, 20, FLinearColor::White, 2.0f);	// settings gear (upper right)
	Text(TEXT(POBOX_BUILD_VERSION), W - 92, H - 44, FLinearColor(0.75f, 0.75f, 0.8f), 1.1f);	// version (lower right)
	Text(TEXT("Two Unitree R1s on MuJoCo, one shared UNITE brain"), W * 0.5f - 230, H * 0.45f, FLinearColor::White, 1.2f);
	Text(TEXT("Click or press Enter to step into the ring"), W * 0.5f - 200, H * 0.45f + 40, FLinearColor(0.7f, 0.7f, 0.75f), 1.f);
	const ABoxPlayerController* PC = Cast<ABoxPlayerController>(GetOwningPlayerController());
	if (PC && PC->bShowSettings)
	{
		Panel(W - 380, 80, 350, 150, FLinearColor(0.05f, 0.05f, 0.08f, 0.92f));
		Text(TEXT("Settings"), W - 360, 92, FLinearColor::White, 1.2f);
		Text(TEXT("M  Mannequin display mesh"), W - 360, 130, FLinearColor(0.8f, 0.8f, 0.85f));
		Text(TEXT("P  sim proxy (the R1)"), W - 360, 156, FLinearColor(0.8f, 0.8f, 0.85f));
		Text(TEXT("Tab  /diag"), W - 360, 182, FLinearColor(0.8f, 0.8f, 0.85f));
	}
}

void ABoxHUD::DrawDiag()
{
	const ABoxPlayerController* PC = Cast<ABoxPlayerController>(GetOwningPlayerController());
	TArray<const ABoxCreatureVisual*> Vs;
	for (TActorIterator<ABoxCreatureVisual> It(GetWorld()); It; ++It) Vs.Add(*It);
	const TArray<FString> L = DiagLines(PC ? PC->GetBoxController() : nullptr, Vs);
	const float W = FMath::Min(Canvas->ClipX - 40.f, 1180.f);
	Panel(20, 20, W, 44 + 24.f * L.Num(), FLinearColor(0.02f, 0.02f, 0.04f, 0.85f));
	Text(TEXT("/diag  System status"), 34, 28, FLinearColor(0.95f, 0.8f, 0.3f), 1.05f);
	for (int32 i = 0; i < L.Num(); ++i)
	{
		const bool bBad = L[i].Contains(TEXT("refused")) || L[i].Contains(TEXT("incompatible")) || L[i].Contains(TEXT("MISMATCH"));
		Text(L[i], 34, 58 + 24.f * i, bBad ? FLinearColor(1.f, 0.4f, 0.35f) : FLinearColor(0.88f, 0.9f, 0.95f), 0.85f);
	}
}

void ABoxHUD::DrawControls()
{
	Text(TEXT("Red: WASD move  Q/E turn  click shove   R reset  H hold  B demo  M mannequin  Tab diag"), 24, Canvas->ClipY - 36, FLinearColor(0.85f, 0.85f, 0.9f, 0.85f), 0.8f);
}

void ABoxHUD::DrawHUD()
{
	Super::DrawHUD();
	const ABoxPlayerController* PC = Cast<ABoxPlayerController>(GetOwningPlayerController());
	if (!PC || !Canvas) return;
	if (PC->bShowHome) { DrawCorners(); return; }
	if (PC->bShowDiag) DrawDiag();
	DrawControls();
}
