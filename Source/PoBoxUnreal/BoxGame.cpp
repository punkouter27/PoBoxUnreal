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
	for (TActorIterator<ABoxCreatureVisual> It(GetWorld()); It; ++It) { Visual = *It; break; }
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
	InputComponent->BindKey(EKeys::Enter, IE_Pressed, this, &ABoxPlayerController::DismissHome);
	InputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &ABoxPlayerController::DismissHome);
	InputComponent->BindKey(EKeys::MouseScrollUp, IE_Pressed, this, &ABoxPlayerController::ZoomIn);
	InputComponent->BindKey(EKeys::MouseScrollDown, IE_Pressed, this, &ABoxPlayerController::ZoomOut);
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
	C->RequestPush(FVector(Mj[0], Mj[1], Mj[2]));
}

void ABoxPlayerController::ToggleHold()
{
	if (UBoxController* C = GetBoxController())
		C->SetMode(C->GetMode() == EBoxControlMode::Hold && C->GetPolicy().IsLoaded() ? EBoxControlMode::Policy : EBoxControlMode::Hold);
}

void ABoxPlayerController::Reset() { if (UBoxController* C = GetBoxController()) C->RequestReset(); }
void ABoxPlayerController::ToggleDisplay() { if (Visual.IsValid()) Visual->SetShowDisplay(!Visual->IsShowingDisplay()); }
void ABoxPlayerController::ToggleProxy() { if (Visual.IsValid()) Visual->SetShowProxy(!Visual->IsShowingProxy()); }

void ABoxPlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	if (!Visual.IsValid()) for (TActorIterator<ABoxCreatureVisual> It(GetWorld()); It; ++It) { Visual = *It; break; }

	// commands: camera-independent, robot-frame (heading frame, as the slot rule says)
	if (UBoxController* C = GetBoxController(); C && !bSelfTest)
	{
		const float Vx = (IsInputKeyDown(EKeys::W) ? BoxContract::CmdVx[1] : 0.f) + (IsInputKeyDown(EKeys::S) ? BoxContract::CmdVx[0] : 0.f);
		const float Vy = (IsInputKeyDown(EKeys::A) ? BoxContract::CmdVy[1] : 0.f) + (IsInputKeyDown(EKeys::D) ? BoxContract::CmdVy[0] : 0.f);
		const float Wz = (IsInputKeyDown(EKeys::Q) ? BoxContract::CmdWz[1] : 0.f) + (IsInputKeyDown(EKeys::E) ? BoxContract::CmdWz[0] : 0.f);
		C->SetCommand(Vx, Vy, Wz);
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
	if (Visual.IsValid() && Visual->Proxy->GetNumBones() > 0)
	{
		const int32 Pelvis = Visual->Proxy->GetBoneIndex(TEXT("pelvis"));
		if (Pelvis != INDEX_NONE)
		{
			const FVector P = Visual->Proxy->GetBoneTransform(Pelvis).GetLocation();
			Focus = FMath::VInterpTo(Focus, FVector(P.X, P.Y, FMath::Max(P.Z, 40.0)), DeltaTime, 3.f);
		}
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
	if (SelfTestStage == 1 && SelfTestT > 5.0) { C->SetCommand(0.5f, 0.f, 0.f); SelfTestStage = 2; }
	if (SelfTestStage == 2 && SelfTestT > 8.0) { C->SetCommand(0.f, 0.f, 0.f); Shove(); SelfTestStage = 3; }
	if (SelfTestStage == 3 && SelfTestT > 10.0)
	{
		for (const FString& L : ABoxHUD::DiagLines(C, Visual.Get())) UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] %s"), *L);
		const bool bProxy = Visual.IsValid() && Visual->ProxyFrames > 100 && Visual->ProxyErrMm <= 1.0 && Visual->ProxyErrDeg <= 0.5;
		UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] proxy vs MuJoCo over %d frames: max %.4f mm, %.4f deg -> %s (R34: <= 1 mm, <= 0.5 deg)"),
			Visual.IsValid() ? Visual->ProxyFrames : 0, Visual.IsValid() ? Visual->ProxyErrMm : -1.0, Visual.IsValid() ? Visual->ProxyErrDeg : -1.0,
			bProxy ? TEXT("PASS") : TEXT("FAIL"));
		UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] done: policy %s, %llu policy steps, %d falls"),
			C->GetPolicy().IsLoaded() ? TEXT("loaded") : TEXT("NOT loaded"), (unsigned long long)C->GetStats().PolicySteps.load(), C->GetStats().Falls.load());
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

TArray<FString> ABoxHUD::DiagLines(const UBoxController* C, const ABoxCreatureVisual* V)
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
	const FBoxRuntimeStats& S = C->GetStats();
	const double T = S.SimTime.load();
	const double Hz = T > 0.0 ? (double)S.PhysicsSteps.load() / T : 0.0;
	const double PHz = T > 0.0 ? (double)S.PolicySteps.load() / T : 0.0;
	const int32 Calls = C->GetPolicy().InferenceCalls.load();
	const double Us = Calls ? FPlatformTime::ToMilliseconds64(C->GetPolicy().InferenceCycles.load()) * 1000.0 / Calls : 0.0;
	L.Add(FString::Printf(TEXT("sim       %.0f Hz physics, %.1f Hz policy (contract %.0f / %.0f), latency %d steps, inference %.0f us"),
		Hz, PHz, 1.0 / BoxContract::Timestep, 1.0 / BoxContract::ControlDt, C->GetLatencySteps(), Us));
	float Cmd[3];
	C->GetCommand(Cmd);
	L.Add(FString::Printf(TEXT("state     %s  t %.1f s  pelvis %.3f m  falls %d  cmd (%.2f, %.2f, %.2f)"),
		C->GetMode() == EBoxControlMode::Policy ? TEXT("POLICY") : TEXT("PD HOLD"), T, S.PelvisZ.load(), S.Falls.load(), Cmd[0], Cmd[1], Cmd[2]));
	L.Add(FString::Printf(TEXT("bind      %s"), *C->GetBindReport().Left(150)));
	if (V)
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
	Text(TEXT("Unitree R1 on MuJoCo, driven by a UNITE brain"), W * 0.5f - 230, H * 0.45f, FLinearColor::White, 1.2f);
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
	const TArray<FString> L = DiagLines(PC ? PC->GetBoxController() : nullptr, PC ? PC->GetVisual() : nullptr);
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
	Text(TEXT("WASD move  Q/E turn  click shove  R reset  H hold  M mannequin  Tab diag"), 24, Canvas->ClipY - 36, FLinearColor(0.85f, 0.85f, 0.9f, 0.85f), 0.8f);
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
