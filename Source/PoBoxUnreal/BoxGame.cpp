#include "BoxGame.h"

#include "BoxAlloc.h"
#include "BoxContract.gen.h"
#include "BoxController.h"
#include "BoxConvert.h"
#include "BoxCreatureVisual.h"
#include "BoxWormActor.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "Components/LightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Light.h"
#include "EngineUtils.h"
#include "GameFramework/SpectatorPawn.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PoBoxThirdParty.h"
#include "PoBoxUnreal.h"
#include "RenderCore.h"
#include "RHI.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"
#include "UnrealClient.h"
POBOX_MUJOCO_INCLUDES_START
#include "MuJoCo/Core/AMjManager.h"
#include "MuJoCo/Core/MjArticulation.h"
#include "MuJoCo/Core/MjPhysicsEngine.h"
POBOX_MUJOCO_INCLUDES_END

namespace
{
	const FString RedName = TEXT("Red R1");
	const FString BlueName = TEXT("Blue R1");
	const FLinearColor RedCol(1.f, 0.25f, 0.2f), BlueCol(0.3f, 0.55f, 1.f), Ink(0.9f, 0.92f, 0.96f), Dim(0.65f, 0.67f, 0.72f);

	USoundBase* LoadSound(const TCHAR* Path) { return LoadObject<USoundBase>(nullptr, Path); }
	FString Clock(float S) { const int32 T = FMath::Max(0, FMath::CeilToInt(S)); return FString::Printf(TEXT("%d:%02d"), T / 60, T % 60); }
}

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
#if PLATFORM_ANDROID
	if (GEngine)
	{
		GEngine->bEnableOnScreenDebugMessages = false;
	}
	ConsoleCommand(TEXT("DisableAllScreenMessages"));
	ConsoleCommand(TEXT("r.BloomQuality 0"));
	for (TActorIterator<ALight> It(GetWorld()); It; ++It)
	{
		if (USpotLightComponent* Spot = It->FindComponentByClass<USpotLightComponent>())
		{
			Spot->SetIntensity(FMath::Min(Spot->Intensity * 0.02f, 800.f));
		}
		else if (URectLightComponent* Rect = It->FindComponentByClass<URectLightComponent>())
		{
			Rect->SetIntensity(FMath::Min(Rect->Intensity * 0.25f, 4.f));
		}
	}
#endif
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
	bWormDemo = FParse::Param(FCommandLine::Get(), TEXT("BoxWormDemo"));
	bWormMode = bWormDemo || FParse::Param(FCommandLine::Get(), TEXT("BoxWorm"));
	if (FParse::Param(FCommandLine::Get(), TEXT("BoxDiag"))) { bShowDiag = true; bShowHome = false; }
	SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));

	if (bWormMode)
	{
		bShowHome = false;
		bCamAuto = false;
		bShowMouseCursor = !bWormDemo;
		// Pause the R1 duel simulation and hide the R1s so the boxing ring canvas belongs to worm3.
		if (AAMjManager* Mgr = AAMjManager::Instance; Mgr && Mgr->PhysicsEngine)
		{
			Mgr->PhysicsEngine->bIsPaused = true;
		}
		for (TActorIterator<AMjArticulation> It(GetWorld()); It; ++It) It->SetActorHiddenInGame(true);
		for (TActorIterator<ABoxCreatureVisual> It(GetWorld()); It; ++It)
		{
			It->SetShowProxy(false);
			It->SetShowDisplay(false);
			It->SetActorHiddenInGame(true);
		}
		FActorSpawnParameters WP;
		WP.Name = TEXT("UniteWorm3");
		WormActor = GetWorld()->SpawnActor<ABoxWormActor>(ABoxWormActor::StaticClass(), FTransform::Identity, WP);
		if (WormActor.IsValid() && bWormDemo)
		{
			WormActor->bExternalStep = true;
			int32 FramesOverride = 0;
			if (FParse::Value(FCommandLine::Get(), TEXT("WormFrames="), FramesOverride) && FramesOverride > 0)
			{
				WormTotalFrames = FramesOverride;
			}
			WormCaptureDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("WormCapture")));
			IFileManager::Get().DeleteDirectory(*WormCaptureDir, false, true);
			IFileManager::Get().MakeDirectory(*WormCaptureDir, true);
			UE_LOG(LogPoBox, Display, TEXT("[BoxWormDemo] recording %d frames (25 fps = %.1f s) into %s"),
				WormTotalFrames, WormTotalFrames * 0.04, *WormCaptureDir);
		}
		if (Camera.IsValid())
		{
			Camera->GetCameraComponent()->SetFieldOfView(50.f);
		}
	}

	// the venue's sounds (CC0: Kenney, Freesound via PoBox; credits in Art/Source)
	SndBell = LoadSound(TEXT("/Game/Project/Audio/Real/A_lapBell.A_lapBell"));
	SndBed = LoadSound(TEXT("/Game/Project/Audio/Real/A_crowdBed.A_crowdBed"));
	SndSwell = LoadSound(TEXT("/Game/Project/Audio/Real/A_crowdSwell.A_crowdSwell"));
	SndApplause = LoadSound(TEXT("/Game/Project/Audio/Real/A_crowdApplause.A_crowdApplause"));
	SndCount = LoadSound(TEXT("/Game/Project/Audio/Real/A_countBeep.A_countBeep"));
	for (int32 k = 0; k < 5; ++k)
	{
		if (USoundBase* S = LoadSound(*FString::Printf(TEXT("/Game/Project/Audio/Kenney/impactPunch_heavy_%03d.impactPunch_heavy_%03d"), k, k))) SndPunch.Add(S);
		if (USoundBase* S = LoadSound(*FString::Printf(TEXT("/Game/Project/Audio/Kenney/impactSoft_heavy_%03d.impactSoft_heavy_%03d"), k, k))) SndThud.Add(S);
		if (USoundBase* S = LoadSound(*FString::Printf(TEXT("/Game/Project/Audio/Kenney/footstep_carpet_%03d.footstep_carpet_%03d"), k, k))) SndStep.Add(S);
	}
	if (USoundWave* W = Cast<USoundWave>(SndBed)) W->bLooping = true;
	if (SndBed) Bed = UGameplayStatics::SpawnSound2D(this, SndBed, 0.35f, 1.f, 0.f, nullptr, false, false);

	Bout.Load(FBoxBout::DefaultPath());
	Bout.Entry(RedName);
	Bout.Entry(BlueName);
	if (bSelfTest) Bout.WalkOnS = 0.2f;
}

void ABoxPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();
	InputComponent->BindKey(EKeys::Tab, IE_Pressed, this, &ABoxPlayerController::ToggleDiag);
	InputComponent->BindKey(EKeys::F1, IE_Pressed, this, &ABoxPlayerController::ToggleDiag);
	// No robot input yet: both R1s run themselves. Only view keys (diag, camera, display) are bound.
	InputComponent->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &ABoxPlayerController::ClickHome);
	InputComponent->BindKey(EKeys::M, IE_Pressed, this, &ABoxPlayerController::ToggleDisplay);
	InputComponent->BindKey(EKeys::P, IE_Pressed, this, &ABoxPlayerController::ToggleProxy);
	InputComponent->BindKey(EKeys::C, IE_Pressed, this, &ABoxPlayerController::ToggleCamera);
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

FVector ABoxPlayerController::FighterUE(int32 i) const
{
	const UBoxController* C = GetBoxController();
	const FBoxFighter* F = C ? C->GetFighter(i) : nullptr;
	if (!F) return FVector(0, 0, 90);
	const double P[3] = { F->X.load(), F->Y.load(), F->PelvisZ.load() };
	return BoxConvert::PosToUE(P);
}

void ABoxPlayerController::ClickHome()
{
	IdleS = 0.0;
	if (bDemo) bDemo = false;
	if (!bShowHome) return;
	// the gear (upper right) opens the settings card; anywhere else dismisses the home overlay
	float X, Y; int32 W, H;
	GetMousePosition(X, Y);
	GetViewportSize(W, H);
	if (X > W - 90 && Y < 90) { bShowSettings = !bShowSettings; return; }
	DismissHome();
}

void ABoxPlayerController::Shove()
{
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

double ABoxPlayerController::FrameMsP95() const
{
	const int32 N = FMath::Min(FrameRingN, 600);
	if (N == 0) return 0.0;
	TArray<float, TInlineAllocator<600>> V(FrameRing, N);
	V.Sort();
	return V[FMath::Clamp(FMath::FloorToInt(0.95f * (N - 1)), 0, N - 1)];
}

void ABoxPlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	if (bWormMode)
	{
		for (TActorIterator<AMjArticulation> It(GetWorld()); It; ++It) It->SetActorHiddenInGame(true);
		for (TActorIterator<ABoxCreatureVisual> It(GetWorld()); It; ++It)
		{
			It->SetShowProxy(false);
			It->SetShowDisplay(false);
			It->SetActorHiddenInGame(true);
		}
		UpdateWormCamera(DeltaTime);
		if (bWormDemo) RunWormDemo();
		return;
	}
	if (!Visual.IsValid()) Visual = VisualOf(TEXT("red_"));
	if (Visuals.Num() < 2) { Visuals.Reset(); for (TActorIterator<ABoxCreatureVisual> It(GetWorld()); It; ++It) Visuals.Add(*It); }

	// frame time (after a 2 s warm-up: shader and asset streaming)
	SessionS += DeltaTime;
	if (SessionS > 2.0 && SessionS > SkipUntilS)
	{
		GameSum += FPlatformTime::ToMilliseconds(GGameThreadTime);
		RenderSum += FPlatformTime::ToMilliseconds(GRenderThreadTime);
		GpuSum += FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0));
		const double Ms = 1000.0 * DeltaTime;
		FrameSum += Ms;
		FrameMax = FMath::Max(FrameMax, Ms);
		++FrameN;
		FrameRing[FrameRingN++ % 600] = (float)Ms;
	}

	// commands: both R1s are self-driven (autopilot within the loaded brain's skill ranges); no user robot input yet
	UBoxController* C = GetBoxController();
	const int32 Red = Visual.IsValid() ? Visual->GetFighterIndex() : INDEX_NONE;
	const int32 Blue = C ? C->FindFighter(TEXT("blue_")) : INDEX_NONE;
	if (C && Blue != INDEX_NONE && Red != INDEX_NONE && !bSelfTest)
	{
		Autopilot(Red, Blue, DeltaTime);
		Autopilot(Blue, Red, DeltaTime);
	}
	// 30 s idle attract mode: automatically enter demo mode when no input arrives
	if (WasInputKeyJustPressed(EKeys::AnyKey))
	{
		IdleS = 0.0;
		if (bDemo) bDemo = false;
	}
	else
	{
		IdleS += DeltaTime;
		if (IdleS >= 30.0 && !bDemo && !bSelfTest) bDemo = true;
	}
	// the home overlay steps aside by itself so the simulation is visible without a click
	if (bShowHome && !bSelfTest && SessionS > 5.0) DismissHome();
	TickBout(DeltaTime);
	TickSounds();
	UpdateCamera(DeltaTime);
	if (bSelfTest) RunSelfTest(DeltaTime);
}

// ----------------------------------------------------------------------------------------------------------- bout

void ABoxPlayerController::TickBout(float DeltaTime)
{
	UBoxController* C = GetBoxController();
	if (!C || !C->IsReady() || C->NumFighters() < 2) return;
	if (!bBoutRunning)
	{
		// the cup decides who boxes next (with two R1s it is always the final: the other six slots are BYEs)
		if (Bout.CupRounds.Num() == 0 || !Bout.Champion.IsEmpty()) Bout.StartCup({ RedName, BlueName });
		if (!Bout.NextCupBout(CupA, CupB)) { Bout.StartCup({ RedName, BlueName }); Bout.NextCupBout(CupA, CupB); }
		Bout.Start(RedName, BlueName);	// red corner is red_, blue corner is blue_
		C->SetAutoReset(false);			// the referee counts a knockdown; the bout resets the R1 at ten
		bBoutRunning = true;
	}
	const bool Fallen[2] = { C->GetFighter(0)->bFallen.load(), C->GetFighter(1)->bFallen.load() };
	const FBoxBoutEvents E = Bout.Tick(DeltaTime, Fallen);
	for (int32 i = 0; i < 2; ++i) if (E.bResetFighter[i]) C->RequestReset(i);
	const FVector Mid = 0.5 * (FighterUE(0) + FighterUE(1));
	if (E.bBell) Play(SndBell, Mid, 0.9f);
	if (E.bKnockdown) Play(SndSwell, Mid, 0.8f);
	if (E.Count) Play(SndCount, Mid, 0.5f);
	if (E.bBoutOver)
	{
		Bout.Rate(RedName, BlueName, Bout.Winner == 0 ? 1.0 : Bout.Winner == 1 ? 0.0 : 0.5);
		const int32 CupWinner = Bout.Winner < 0 ? -1 : (Bout.Names[Bout.Winner] == CupA ? 0 : 1);
		Bout.RecordCupBout(CupA, CupB, CupWinner);
		Bout.Save(FBoxBout::DefaultPath());
		Play(SndApplause, Mid, 0.8f);
		UE_LOG(LogPoBox, Log, TEXT("bout over: %s (%s); %s"), Bout.Winner < 0 ? TEXT("draw") : *Bout.Names[Bout.Winner], *Bout.Method, *Bout.CupStage());
	}
	if (Bout.Phase == EBoutPhase::Result && Bout.PhaseLeftS <= 0.f) bBoutRunning = false;	// the next bout
}

// ----------------------------------------------------------------------------------------------------------- sound

void ABoxPlayerController::Play(USoundBase* S, const FVector& At, float Volume)
{
	if (!S) return;
	UGameplayStatics::PlaySoundAtLocation(this, S, At, Volume);
	++SoundsPlayed;
}

void ABoxPlayerController::TickSounds()
{
	const UBoxController* C = GetBoxController();
	if (!C) return;
	for (int32 i = 0; i < FMath::Min(2, C->NumFighters()); ++i)
	{
		const FBoxFighter& F = *C->GetFighter(i);
		const FVector At = FighterUE(i);
		const int32 Steps = F.Footsteps.load(), Impacts = F.Impacts.load(), Thuds = F.Thuds.load();
		if (Steps > SeenSteps[i] && SndStep.Num()) Play(SndStep[FMath::RandRange(0, SndStep.Num() - 1)], At - FVector(0, 0, At.Z), 0.3f);
		if (Impacts > SeenImpacts[i] && SndPunch.Num()) Play(SndPunch[FMath::RandRange(0, SndPunch.Num() - 1)], At, FMath::Clamp(F.LastImpactN.load() / 600.f, 0.4f, 1.f));
		if (Thuds > SeenThuds[i] && SndThud.Num()) Play(SndThud[FMath::RandRange(0, SndThud.Num() - 1)], At - FVector(0, 0, At.Z), 0.8f);
		SeenSteps[i] = Steps;
		SeenImpacts[i] = Impacts;
		SeenThuds[i] = Thuds;
	}
}

// ----------------------------------------------------------------------------------------------------------- camera

void ABoxPlayerController::UpdateCamera(float DeltaTime)
{
	if (!Camera.IsValid()) return;
	const FVector A = FighterUE(0), B = FighterUE(1);
	const FVector Mid = 0.5 * (A + B);
	Focus = FMath::VInterpTo(Focus, FVector(Mid.X, Mid.Y, FMath::Clamp(Mid.Z, 40.0, 110.0)), DeltaTime, 3.f);

	if (IsInputKeyDown(EKeys::RightMouseButton))
	{
		float Dx, Dy;
		GetInputMouseDelta(Dx, Dy);
		if (FMath::Abs(Dx) + FMath::Abs(Dy) > 0.f) { bCamAuto = false; ManualIdleS = 0.0; }
		Yaw += Dx * 2.f;
		Pitch = FMath::Clamp(Pitch + Dy * 2.f, -60.f, 5.f);
	}
	if (!bCamAuto)
	{
		ManualIdleS += DeltaTime;
		if (ManualIdleS > 15.0 && !bSelfTest) { bCamAuto = true; NextCutS = 0.0; }
		const FRotator R(Pitch, Yaw, 0.f);
		Camera->SetActorLocationAndRotation(Focus - R.Vector() * Distance, R);
		return;
	}

	// broadcast director: hard cuts between shots every 6-10 s
	int32 VW = 0, VH = 0;
	GetViewportSize(VW, VH);
	const bool bPortrait = VH > VW && VW > 0;
	NextCutS -= DeltaTime;
	if (NextCutS <= 0.0)
	{
		const EBoxShot Was = Shot;
		do { Shot = (EBoxShot)FMath::RandRange(0, bPortrait ? 1 : 2); } while (Shot == Was && !bPortrait);
		if (bPortrait && Shot == EBoxShot::Ringside) Shot = EBoxShot::TwoShot;
		NextCutS = FMath::FRandRange(6.0, 10.0);
		ShotYaw = FMath::FRandRange(-160.f, -40.f) + (FMath::RandBool() ? 0.f : 180.f);
	}
	FVector Pos;
	FVector Look = Focus;
	const EBoxShot ActiveShot = (bPortrait && Shot == EBoxShot::Ringside) ? EBoxShot::Wide : Shot;
	switch (ActiveShot)
	{
	case EBoxShot::Wide:
	{
		const FRotator R(bPortrait ? -28.f : -26.f, ShotYaw, 0.f);
		Pos = Focus - R.Vector() * (bPortrait ? 1275.0 : 880.0);
		break;
	}
	case EBoxShot::Ringside:	// low, from the apron, looking up at the fighters
	{
		const FVector Dir = FRotator(0.f, ShotYaw, 0.f).Vector();
		Pos = FVector(Focus.X, Focus.Y, 0.0) - Dir * 430.0 + FVector(0, 0, 55.0);
		Look = Focus + FVector(0, 0, 35.0);
		break;
	}
	case EBoxShot::TwoShot:	// side-on to the line between the fighters, tight
	{
		FVector Line = B - A;
		Line.Z = 0.0;
		const double Sep = Line.Size();
		FVector Perp = FVector::CrossProduct(Line.GetSafeNormal(), FVector::UpVector);
		if (Perp.IsNearlyZero()) Perp = FVector(0, 1, 0);
		if (FVector::DotProduct(Perp, FRotator(0.f, ShotYaw, 0.f).Vector()) > 0.0) Perp = -Perp;
		const double Dist = FMath::Clamp(0.9 * Sep + 230.0, 260.0, 520.0) * (bPortrait ? 1.45 : 1.0);
		Pos = FVector(Focus.X, Focus.Y, 0.0) + Perp * Dist + FVector(0, 0, bPortrait ? 210.0 : 165.0);
		Look = FVector(Focus.X, Focus.Y, FMath::Max(Focus.Z, 40.0) + 10.0);	// follows them down to the canvas
		break;
	}
	}
	Camera->SetActorLocationAndRotation(Pos, FRotationMatrix::MakeFromX(Look - Pos).Rotator());
}

// ----------------------------------------------------------------------------------------------------------- self-test

void ABoxPlayerController::RunSelfTest(float DeltaTime)
{
	// Scripted: the bout starts at once; 5 s standing (proxy measured), walk 3 s, a shove; five engine-render shots
	// (home + ladder, the bell, the Mannequin path with foot IK, the referee's count, /diag); then report and quit.
	SelfTestT += DeltaTime;
	UBoxController* C = GetBoxController();
	if (!C || !C->IsReady())
	{
		if (SelfTestT > 60.0) { UE_LOG(LogPoBox, Error, TEXT("[BoxSelfTest] FAIL: the R1 never bound within 60 s")); FPlatformMisc::RequestExit(false); }
		return;
	}
	if (SelfTestStage == 0) { SelfTestT = 0.0; SelfTestStage = 1; bShowDiag = false; bShowHome = true; bCamAuto = false; Yaw = -115.f; Pitch = -24.f; Distance = 640.f; }
	auto ShotNow = [this](bool bUi) { ConsoleCommand(bUi ? TEXT("HighResShot 1920x1080 showui") : TEXT("HighResShot 1920x1080")); ++ShotIndex; SkipUntilS = SessionS + 0.75; };
	if (ShotIndex == 0 && SelfTestT > 0.05) ShotNow(true);						// home overlay: corners + ladder
	if (ShotIndex == 1 && SelfTestT > 0.3) bShowHome = false;
	if (ShotIndex == 1 && SelfTestT > 0.5) ShotNow(true);						// the opening bell (scoreboard)
	if (ShotIndex == 2 && SelfTestT > 2.5)
		for (const TWeakObjectPtr<ABoxCreatureVisual>& V : Visuals) if (V.IsValid()) { V->SetShowProxy(false); V->SetShowDisplay(true); }
	if (ShotIndex == 2 && SelfTestT > 2.8) ShotNow(false);						// Mannequin display + foot IK
	if (ShotIndex == 3 && SelfTestT > 3.2)
	{
		for (const TWeakObjectPtr<ABoxCreatureVisual>& V : Visuals) if (V.IsValid()) { V->SetShowProxy(true); V->SetShowDisplay(false); }
		bCamAuto = true;
		NextCutS = 0.0;
		if ((Bout.Phase == EBoutPhase::Knockdown && Bout.CountValue >= 2) || SelfTestT > 9.0) ShotNow(true);	// the count
	}
	if (ShotIndex == 4 && SelfTestT > 9.5) { bShowDiag = true; ShotNow(true); }	// /diag

	static bool bGpuProfiled = false;	// -BoxProfileGPU: the engine's ProfileGPU pass breakdown, into the log
	if (!bGpuProfiled && SelfTestT > 6.5 && FParse::Param(FCommandLine::Get(), TEXT("BoxProfileGPU"))) { bGpuProfiled = true; ConsoleCommand(TEXT("ProfileGPU")); }
	if (SelfTestStage == 1 && SelfTestT > 5.0) { for (int32 i = 0; i < C->NumFighters(); ++i) C->SetCommand(i, 0.5f, 0.f, 0.f); SelfTestStage = 2; }
	if (SelfTestStage == 2 && SelfTestT > 8.0) { for (int32 i = 0; i < C->NumFighters(); ++i) C->SetCommand(i, 0.f, 0.f, 0.f); Shove(); SelfTestStage = 3; }
	if (SelfTestStage == 3 && SelfTestT > 11.0 && ShotIndex >= 5)
	{
		TArray<const ABoxCreatureVisual*> Vs;
		for (const TWeakObjectPtr<ABoxCreatureVisual>& V : Visuals) if (V.IsValid()) Vs.Add(V.Get());
		for (const FString& L : ABoxHUD::DiagLines(C, Vs, this)) UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] %s"), *L);
		for (const TWeakObjectPtr<ABoxCreatureVisual>& V : Visuals)
		{
			if (!V.IsValid()) continue;
			const bool bProxy = V->ProxyFrames > 100 && V->ProxyErrMm <= 1.0 && V->ProxyErrDeg <= 0.5;
			UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] %s proxy vs MuJoCo over %d frames: max %.4f mm, %.4f deg -> %s (R34: <= 1 mm, <= 0.5 deg)"),
				*V->FighterPrefix, V->ProxyFrames, V->ProxyErrMm, V->ProxyErrDeg, bProxy ? TEXT("PASS") : TEXT("FAIL"));
			float Ik = 0.f; int32 Over = 0, Frames = 0;
			V->GetFootIk(Ik, Over, Frames);
			UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] %s display foot IK: max %.2f cm applied (cap 2.00) over %d frames, %d frames needed more -> %s; accent slots tinted %d"),
				*V->FighterPrefix, Ik, Frames, Over, Frames > 0 && Ik <= 2.0f + 1e-3f ? TEXT("PASS") : TEXT("FAIL"), V->TintedSlots);
		}
		// the allocation counter's own positive control: a known allocation on this thread must be seen
		const uint64 A0 = BoxAlloc::ThreadCount();
		{ TArray<int32> Probe; Probe.SetNum(1024); }
		const uint64 Seen = BoxAlloc::ThreadCount() - A0;
		// attribution: allocations inside the NNE/ONNX Runtime call vs this repo's observation + mapping + contacts code.
		// RunAllocs counts every call since load (incl. warm-up), so ours = total - min(total, inference).
		const uint64 Total = C->GetTickAllocsTotal();
		const uint64 Infer = C->GetPolicy().RunAllocs.load();
		const uint64 Calls = (uint64)FMath::Max(1, C->GetPolicy().InferenceCalls.load());
		const uint64 Ours = Total > Infer ? Total - Infer : 0;
		const bool bOurs = C->IsCountingAllocs() && Seen >= 1 && C->GetTicksMeasured() > 100 && Ours == 0;
		UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] allocations per physics tick: %llu total over %llu ticks (max %llu); inside NNE/ORT RunSync %llu over %llu calls (%.1f per call); this repo's observation/mapping/contact code %llu -> %s; whole path -> %s (R34: 0); counter self-check saw %llu"),
			(unsigned long long)Total, (unsigned long long)C->GetTicksMeasured(), (unsigned long long)C->GetTickAllocsMax(), (unsigned long long)Infer,
			(unsigned long long)Calls, (double)Infer / Calls, (unsigned long long)Ours, bOurs ? TEXT("PASS") : TEXT("FAIL"), Total == 0 && bOurs ? TEXT("PASS") : TEXT("FAIL"),
			(unsigned long long)Seen);
		UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] frame time over %lld frames: avg %.2f ms (%.0f fps), p95 %.2f ms, max %.2f ms -> %s (target 16.6 ms); game %.2f ms, draw %.2f ms, GPU %.2f ms; physics tick avg %.1f us, max %.1f us"),
			FrameN, FrameMsAvg(), FrameMsAvg() > 0 ? 1000.0 / FrameMsAvg() : 0.0, FrameMsP95(), FrameMsMax(), FrameMsAvg() <= 16.7 ? TEXT("PASS") : TEXT("FAIL"),
			GameMsAvg(), RenderMsAvg(), GpuMsAvg(), C->GetTickUsAvg(), C->GetTickUsMax());
		UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] bout: round %d, phase %d, knockdowns red %d blue %d; %s; sounds triggered %d"),
			Bout.Round, (int32)Bout.Phase, Bout.TotalKnockdowns[0], Bout.TotalKnockdowns[1], *Bout.CupStage(), SoundsPlayed);
		for (int32 i = 0; i < C->NumFighters(); ++i)
			UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] %s policy %s, %llu policy steps, %d falls, %d footsteps, %d impacts, %d thuds"), *C->GetFighter(i)->Prefix,
				C->GetPolicy().IsLoaded() ? TEXT("loaded") : TEXT("NOT loaded"), (unsigned long long)C->GetFighter(i)->PolicySteps.load(), C->GetFighter(i)->Falls.load(),
				C->GetFighter(i)->Footsteps.load(), C->GetFighter(i)->Impacts.load(), C->GetFighter(i)->Thuds.load());
		UE_LOG(LogPoBox, Display, TEXT("[BoxSelfTest] done"));
		SelfTestStage = 4;
		FPlatformMisc::RequestExit(false);
	}
}

// ----------------------------------------------------------------------------------------------------------- worm demo

void ABoxPlayerController::UpdateWormCamera(float DeltaTime)
{
	if (!Camera.IsValid() || !WormActor.IsValid()) return;
	const FVector WormPos = WormActor->GetWormPositionUE();
	// Low ringside 3/4 tracking camera: frames the crawling worm in the lower-center foreground with the
	// boxing ring canvas, all three rope lines, corner posts, and arena stands clearly visible behind it.
	const double T = WormActor->GetSimTime();
	const double SweepAlpha = FMath::Clamp(T / 12.0, 0.0, 1.0);
	const double AzimuthRad = FMath::DegreesToRadians(FMath::Lerp(34.0, 56.0, SweepAlpha));
	const double DistCm = 155.0;
	const FVector Offset(FMath::Cos(AzimuthRad) * DistCm, FMath::Sin(AzimuthRad) * DistCm, 26.0);
	const FVector CamPos = FVector(WormPos.X, WormPos.Y, 0.0) + Offset;
	const FVector LookAt = FVector(WormPos.X - 8.0, WormPos.Y, 22.0);
	Camera->SetActorLocationAndRotation(CamPos, FRotationMatrix::MakeFromX(LookAt - CamPos).Rotator());
}

void ABoxPlayerController::RunWormDemo()
{
	if (!WormActor.IsValid() || !WormActor->IsReady()) return;

	// Warm up rendered frames so auto-exposure, shaders, and textures settle before frame 0.
	if (WormWarmupFrames < 30)
	{
		++WormWarmupFrames;
		return;
	}

	if (bWormShotPending)
	{
		if (FScreenshotRequest::IsScreenshotRequested()) return;
		bWormShotPending = false;
		++WormCapturedFrames;
		if (WormCapturedFrames >= WormTotalFrames)
		{
			UE_LOG(LogPoBox, Display, TEXT("[BoxWormDemo] PASS: brain=%s policy_loaded=%d sim_s=%.2f moved_m=%.3f policy_steps=%llu frames=%d dir=%s"),
				*WormActor->GetBrainName(),
				WormActor->IsPolicyLoaded() ? 1 : 0,
				WormActor->GetSimTime(),
				WormActor->GetMovedMeters(),
				(unsigned long long)WormActor->GetPolicySteps(),
				WormCapturedFrames,
				*WormCaptureDir);
			FPlatformMisc::RequestExit(false);
			return;
		}
		// Advance exactly 0.04 s = 8 MuJoCo physics steps = 2 policy ticks -> 25 fps at 1.0x real-time speed.
		WormActor->StepFixed(0.04);
		UpdateWormCamera(0.04f);
		return;
	}

	const FString FramePath = FPaths::Combine(WormCaptureDir, FString::Printf(TEXT("frame_%04d.png"), WormCapturedFrames));
	FScreenshotRequest::RequestScreenshot(FramePath, true, false);
	bWormShotPending = true;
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

void ABoxHUD::TextC(const FString& S, float Cx, float Y, const FLinearColor& C, float Scale)
{
	float W = 0.f, H = 0.f;
	Canvas->TextSize(GEngine->GetMediumFont(), S, W, H, Scale, Scale);
	Text(S, Cx - 0.5f * W, Y, C, Scale);
}

TArray<FString> ABoxHUD::DiagLines(const UBoxController* C, const TArray<const ABoxCreatureVisual*>& Vs, const ABoxPlayerController* PC)
{
	TArray<FString> L;
	L.Add(FString::Printf(TEXT("contract  %s  interface %s  morphology %.16s  MuJoCo %s"), BoxContract::Creature, BoxContract::InterfaceSha16,
		BoxContract::MorphologySha256, BoxContract::MuJoCoVersion));
	if (!C) { L.Add(TEXT("simulation  not bound yet")); return L; }
	const FBoxBrainStatus& B = C->GetBrainStatus();
	L.Add(FString::Printf(TEXT("policy    %s"), *B.Summary()));
	L.Add(FString::Printf(TEXT("tier      %s   portable %s   robot-ready %s   %s"), *B.Tier, B.bPortable ? TEXT("yes") : TEXT("no"),
		B.bRobotReady ? TEXT("yes") : TEXT("no"), B.bOwn ? TEXT("own brain") : TEXT("foreign brain")));
	for (int32 i = 0; i < FMath::Min(B.NotPortableReasons.Num(), 2); ++i) L.Add(FString::Printf(TEXT("  not portable: %s"), *B.NotPortableReasons[i]));
	for (int32 i = 0; i < FMath::Min(B.Problems.Num(), 2); ++i) L.Add(FString::Printf(TEXT("  refused: %s"), *B.Problems[i].Left(140)));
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
	if (PC)
		L.Add(FString::Printf(TEXT("perf      frame %.2f ms avg (%.0f fps), p95 %.2f | game %.1f draw %.1f GPU %.1f ms | tick %.1f us avg, %.1f max | allocs/tick %s"),
			PC->FrameMsAvg(), PC->FrameMsAvg() > 0 ? 1000.0 / PC->FrameMsAvg() : 0.0, PC->FrameMsP95(), PC->GameMsAvg(), PC->RenderMsAvg(), PC->GpuMsAvg(),
			C->GetTickUsAvg(), C->GetTickUsMax(),
			C->IsCountingAllocs() ? *FString::Printf(TEXT("%llu total, %llu max over %llu ticks"), (unsigned long long)C->GetTickAllocsTotal(),
				(unsigned long long)C->GetTickAllocsMax(), (unsigned long long)C->GetTicksMeasured()) : TEXT("not counted (-BoxProfile)")));
	L.Add(FString::Printf(TEXT("bind      %s"), *C->GetBindReport().Left(150)));
	for (const ABoxCreatureVisual* V : Vs)
	{
		float Ik = 0.f; int32 Over = 0, Frames = 0;
		V->GetFootIk(Ik, Over, Frames);
		L.Add(FString::Printf(TEXT("render    %s | display %s%s | foot IK max %.2f cm (cap 2), %d frames needed more"), *V->GetSetupReport().Left(70),
			V->IsShowingDisplay() ? TEXT("on") : TEXT("off"), V->IsShowingDisplay() ? (V->IsDisplayRetargeting() ? TEXT(" (retargeting)") : TEXT(" (NOT retargeting)")) : TEXT(""), Ik, Over));
	}
	if (PC)
		L.Add(FString::Printf(TEXT("show      camera %s (%s) | sounds %d | %s"), PC->IsCameraAuto() ? TEXT("auto") : TEXT("manual"),
			PC->GetShot() == EBoxShot::Wide ? TEXT("wide") : PC->GetShot() == EBoxShot::Ringside ? TEXT("ringside") : TEXT("two-shot"),
			PC->GetSoundsPlayed(), *PC->GetBout().CupStage()));
	return L;
}

void ABoxHUD::DrawCorners()
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	Panel(0, 0, W, H, FLinearColor(0.01f, 0.01f, 0.02f, 0.62f));
	Text(TEXT("PoBox"), 28, 22, FLinearColor::White, 2.2f);	// title (upper left)
	Text(TEXT("Unreal"), 30, 74, FLinearColor(0.85f, 0.2f, 0.2f), 1.1f);
	{	// settings gear (upper right), drawn: the HUD font has no gear glyph
		const FVector2D G(W - 44.f, 42.f);
		for (int32 k = 0; k < 8; ++k)
		{
			const float A = k * PI / 4.f;
			FCanvasTileItem Tooth(G + FVector2D(FMath::Cos(A), FMath::Sin(A)) * 15.f - FVector2D(4.f, 4.f), FVector2D(8.f, 8.f), FLinearColor::White);
			Canvas->DrawItem(Tooth);
		}
		FCanvasNGonItem Ring(G, FVector2D(13.f, 13.f), 16, FLinearColor::White);
		Canvas->DrawItem(Ring);
		FCanvasNGonItem Hole(G, FVector2D(5.f, 5.f), 12, FLinearColor(0.05f, 0.05f, 0.08f));
		Canvas->DrawItem(Hole);
	}
	Text(TEXT(POBOX_BUILD_VERSION), W - 92, H - 44, FLinearColor(0.75f, 0.75f, 0.8f), 1.1f);	// version (lower right)

	const ABoxPlayerController* PC = Cast<ABoxPlayerController>(GetOwningPlayerController());
	const float Cx = W * 0.5f;
	TextC(TEXT("Two Unitree R1s on MuJoCo, one shared UNITE brain"), Cx, H * 0.2f, FLinearColor::White, 1.2f);
	if (PC)
	{
		// the ladder (Elo, K 32, start 1000) and the cup
		const FBoxBout& B = PC->GetBout();
		TArray<FBoxLadderEntry> Rows = B.Ladder;
		Rows.Sort([](const FBoxLadderEntry& A, const FBoxLadderEntry& Z) { return A.Elo > Z.Elo; });
		const float Tw = 520.f, Tx = Cx - 0.5f * Tw, Ty = H * 0.2f + 56.f;
		Panel(Tx, Ty, Tw, 64.f + 30.f * Rows.Num(), FLinearColor(0.04f, 0.04f, 0.07f, 0.85f));
		Text(TEXT("LADDER"), Tx + 18, Ty + 12, FLinearColor(0.95f, 0.8f, 0.3f), 1.0f);
		Text(TEXT("Elo     W  L  D"), Tx + 300, Ty + 12, Dim, 0.9f);
		for (int32 i = 0; i < Rows.Num(); ++i)
		{
			const FLinearColor Col = Rows[i].Name.StartsWith(TEXT("Blue")) ? BlueCol : RedCol;
			Text(FString::Printf(TEXT("%d. %s"), i + 1, *Rows[i].Name), Tx + 18, Ty + 44 + 30.f * i, Col, 1.0f);
			Text(FString::Printf(TEXT("%4.0f   %d  %d  %d"), Rows[i].Elo, Rows[i].Wins, Rows[i].Losses, Rows[i].Draws), Tx + 300, Ty + 44 + 30.f * i, Ink, 1.0f);
		}
		TextC(B.CupStage().IsEmpty() ? TEXT("PoBox Cup") : B.CupStage(), Cx, Ty + 74.f + 30.f * Rows.Num(), Dim, 0.95f);
	}
	TextC(TEXT("Click or press Enter to step into the ring"), Cx, H * 0.78f, FLinearColor(0.7f, 0.7f, 0.75f), 1.f);
	if (PC && PC->bShowSettings)
	{
		Panel(W - 380, 80, 350, 176, FLinearColor(0.05f, 0.05f, 0.08f, 0.92f));
		Text(TEXT("Settings"), W - 360, 92, FLinearColor::White, 1.2f);
		Text(TEXT("M  Mannequin display mesh"), W - 360, 130, FLinearColor(0.8f, 0.8f, 0.85f));
		Text(TEXT("P  sim proxy (the R1)"), W - 360, 156, FLinearColor(0.8f, 0.8f, 0.85f));
		Text(TEXT("C  broadcast / manual camera"), W - 360, 182, FLinearColor(0.8f, 0.8f, 0.85f));
		Text(TEXT("Tab  /diag"), W - 360, 208, FLinearColor(0.8f, 0.8f, 0.85f));
	}
}

void ABoxHUD::DrawBout()
{
	const ABoxPlayerController* PC = Cast<ABoxPlayerController>(GetOwningPlayerController());
	if (!PC || !PC->IsBoutRunning()) return;
	const FBoxBout& B = PC->GetBout();
	const float W = Canvas->ClipX, H = Canvas->ClipY, Cx = W * 0.5f;

	// the scoreboard (top centre, clamped for portrait viewports)
	const float Bw = FMath::Min(620.f, W - 32.f), Bx = Cx - 0.5f * Bw;
	const float By = (W < 760.f) ? 60.f : 14.f;
	Panel(Bx, By, Bw, 76, FLinearColor(0.03f, 0.03f, 0.05f, 0.82f));
	Panel(Bx, By, 8, 76, RedCol);
	Panel(Bx + Bw - 8, By, 8, 76, BlueCol);
	Text(B.Names[0].ToUpper(), Bx + 24, By + 8, RedCol, 1.05f);
	Text(FString::Printf(TEXT("KD %d"), B.TotalKnockdowns[0]), Bx + 24, By + 40, Ink, 0.9f);
	float Tw = 0.f, Th = 0.f;
	Canvas->TextSize(GEngine->GetMediumFont(), B.Names[1].ToUpper(), Tw, Th, 1.05f, 1.05f);
	Text(B.Names[1].ToUpper(), Bx + Bw - 24 - Tw, By + 8, BlueCol, 1.05f);
	Canvas->TextSize(GEngine->GetMediumFont(), TEXT("KD 0"), Tw, Th, 0.9f, 0.9f);
	Text(FString::Printf(TEXT("KD %d"), B.TotalKnockdowns[1]), Bx + Bw - 24 - Tw, By + 40, Ink, 0.9f);
	FString Mid;
	switch (B.Phase)
	{
	case EBoutPhase::WalkOn: Mid = TEXT("WALK-ON"); break;
	case EBoutPhase::Round: Mid = FString::Printf(TEXT("ROUND %d/%d  %s"), B.Round, B.Rounds, *Clock(B.RoundLeftS)); break;
	case EBoutPhase::Knockdown: Mid = FString::Printf(TEXT("ROUND %d/%d  %s"), B.Round, B.Rounds, *Clock(B.RoundLeftS)); break;
	case EBoutPhase::Stool: Mid = FString::Printf(TEXT("STOOL  %s"), *Clock(B.PhaseLeftS)); break;
	case EBoutPhase::Result: Mid = TEXT("RESULT"); break;
	}
	TextC(Mid, Cx, By + 12, FLinearColor::White, 1.05f);
	TextC(B.CupStage(), Cx, By + 44, Dim, 0.78f);

	if (B.Phase == EBoutPhase::Knockdown)
	{
		const bool bRedDown = B.bDown[0], bBlueDown = B.bDown[1];
		const FString Who = bRedDown && bBlueDown ? TEXT("BOTH DOWN") : bRedDown ? FString::Printf(TEXT("%s DOWN"), *B.Names[0].ToUpper()) : FString::Printf(TEXT("%s DOWN"), *B.Names[1].ToUpper());
		TextC(Who, Cx, H * 0.30f, bRedDown && !bBlueDown ? RedCol : (bBlueDown && !bRedDown ? BlueCol : Ink), 1.4f);
		{
			const FString N = FString::Printf(TEXT("%d"), FMath::Max(1, B.CountValue));
			float Nw = 0.f, Nh = 0.f;
			Canvas->TextSize(GEngine->GetLargeFont(), N, Nw, Nh, 4.f, 4.f);
			FCanvasTextItem T(FVector2D(Cx - 0.5f * Nw, H * 0.36f), FText::FromString(N), GEngine->GetLargeFont(), FLinearColor::White);
			T.Scale = FVector2D(4.f, 4.f);
			T.EnableShadow(FLinearColor(0, 0, 0, 0.9f));
			Canvas->DrawItem(T);
		}
		TextC(TEXT("The referee's count. No get-up skill yet: at ten the R1 is reset in its corner."), Cx, H * 0.36f + 150.f, Dim, 0.9f);
	}
	if (B.Phase == EBoutPhase::Result)
	{
		const FString R = B.Winner < 0 ? TEXT("A DRAW") : FString::Printf(TEXT("%s WINS BY %s"), *B.Names[B.Winner].ToUpper(), *B.Method.ToUpper());
		Panel(Cx - 360, H * 0.38f, 720, 90, FLinearColor(0.03f, 0.03f, 0.05f, 0.85f));
		TextC(R, Cx, H * 0.38f + 26, B.Winner == 0 ? RedCol : B.Winner == 1 ? BlueCol : Ink, 1.5f);
	}
}

void ABoxHUD::DrawDiag()
{
	const ABoxPlayerController* PC = Cast<ABoxPlayerController>(GetOwningPlayerController());
	TArray<const ABoxCreatureVisual*> Vs;
	for (TActorIterator<ABoxCreatureVisual> It(GetWorld()); It; ++It) Vs.Add(*It);
	const TArray<FString> L = DiagLines(PC ? PC->GetBoxController() : nullptr, Vs, PC);
	const float W = FMath::Min(Canvas->ClipX - 40.f, 1260.f);
	const float Y0 = 104.f;
	Panel(20, Y0, W, 44 + 22.f * L.Num(), FLinearColor(0.02f, 0.02f, 0.04f, 0.88f));
	Text(TEXT("/diag  System status"), 34, Y0 + 8, FLinearColor(0.95f, 0.8f, 0.3f), 1.0f);
	for (int32 i = 0; i < L.Num(); ++i)
	{
		const bool bBad = L[i].Contains(TEXT("refused")) || L[i].Contains(TEXT("incompatible")) || L[i].Contains(TEXT("MISMATCH"));
		Text(L[i], 34, Y0 + 38 + 22.f * i, bBad ? FLinearColor(1.f, 0.4f, 0.35f) : FLinearColor(0.88f, 0.9f, 0.95f), 0.78f);
	}
}

void ABoxHUD::DrawControls()
{
#if !PLATFORM_ANDROID
	Text(TEXT("Simulation: both R1s run themselves    C camera  M mannequin  P proxy  Tab diag"), 24, Canvas->ClipY - 36,
		FLinearColor(0.85f, 0.85f, 0.9f, 0.85f), 0.8f);
#endif
}

void ABoxHUD::DrawWormHUD()
{
	const ABoxPlayerController* PC = Cast<ABoxPlayerController>(GetOwningPlayerController());
	const ABoxWormActor* W = PC ? PC->GetWormActor() : nullptr;
	const float CanvasW = Canvas->ClipX, CanvasH = Canvas->ClipY;
	Panel(24, 20, 560, 102, FLinearColor(0.02f, 0.03f, 0.05f, 0.82f));
	Panel(24, 20, 6, 102, FLinearColor(0.22f, 0.78f, 0.60f, 1.f));
	Text(TEXT("PoBoxUnreal  ·  UNITE v4 WORM3"), 42, 28, FLinearColor::White, 1.15f);
	if (W)
	{
		Text(FString::Printf(TEXT("Brain: %s"), *W->GetStatusLine()), 42, 62, FLinearColor(0.75f, 0.92f, 0.86f), 0.85f);
		Text(FString::Printf(TEXT("Sim: %.1f s   ·   Crawled: %.2f m   ·   Policy: %llu steps (50 Hz)"),
			W->GetSimTime(), W->GetMovedMeters(), (unsigned long long)W->GetPolicySteps()),
			42, 88, Ink, 0.85f);
	}
	Text(TEXT(POBOX_BUILD_VERSION), CanvasW - 92, CanvasH - 42, FLinearColor(0.75f, 0.75f, 0.8f), 1.0f);
}

void ABoxHUD::DrawHUD()
{
	Super::DrawHUD();
	const ABoxPlayerController* PC = Cast<ABoxPlayerController>(GetOwningPlayerController());
	if (!PC || !Canvas) return;
	if (PC->IsWormMode()) { DrawWormHUD(); return; }
	if (PC->bShowHome) { DrawCorners(); return; }
	// persistent compact corner chrome (top-left title, top-right gear, bottom-right build stamp)
	{
		const float W = Canvas->ClipX, H = Canvas->ClipY;
		Text(TEXT("PoBoxUnreal"), 20, 18, FLinearColor::White, 1.0f);
		const FVector2D G(W - 36.f, 32.f);
		for (int32 k = 0; k < 8; ++k)
		{
			const float A = k * PI / 4.f;
			FCanvasTileItem Tooth(G + FVector2D(FMath::Cos(A), FMath::Sin(A)) * 12.f - FVector2D(3.f, 3.f), FVector2D(6.f, 6.f), FLinearColor::White);
			Canvas->DrawItem(Tooth);
		}
		FCanvasNGonItem Ring(G, FVector2D(10.f, 10.f), 16, FLinearColor::White);
		Canvas->DrawItem(Ring);
		FCanvasNGonItem Hole(G, FVector2D(4.f, 4.f), 12, FLinearColor(0.05f, 0.05f, 0.08f));
		Canvas->DrawItem(Hole);
		Text(TEXT(POBOX_BUILD_VERSION), W - 92, H - 36, FLinearColor(0.85f, 0.85f, 0.9f), 0.95f);
	}
	DrawBout();
	if (PC->bShowDiag) DrawDiag();
	DrawControls();
}
