#pragma once

// The game shell: two R1s in the ring (red_, blue_) on one shared footwork brain, a PoBox bout around them (BoxBout),
// a broadcast camera director, the venue's sounds, the HUD and /diag.
//   W/S, A/D, Q/E  red's forward / lateral / turn commands (inside the skill's command ranges)
//   Left click     shove red (a velocity change <= 0.8 m/s, the envelope's push)
//   B              red on autopilot too (demo; also after 30 s without input)    R reset    H PD hold / brain
//   C              camera: auto broadcast cuts <-> manual (RMB drag orbits, wheel zooms; auto resumes after 15 s idle)
//   M / P          Mannequin display mesh / sim proxy          Tab or F1  /diag
// Home overlay (fleet rule): title upper-left, settings gear upper-right (no sign-in: no email), version YYMMDD
// lower-right, and the ladder + cup in the middle. Enter, a click or a command dismisses it.

#include "CoreMinimal.h"
#include "BoxBout.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "BoxGame.generated.h"

class ABoxCreatureVisual;
class ABoxWormActor;
class UBoxController;
class USoundBase;
class UAudioComponent;

UCLASS()
class POBOXUNREAL_API ABoxGameMode : public AGameModeBase
{
	GENERATED_BODY()
public:
	ABoxGameMode();
};

enum class EBoxShot : uint8 { Wide, Ringside, TwoShot };

UCLASS()
class POBOXUNREAL_API ABoxPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	ABoxPlayerController();
	virtual void PlayerTick(float DeltaTime) override;

	bool bShowDiag = false;
	bool bShowHome = true;
	bool bShowSettings = false;
	ABoxCreatureVisual* GetVisual() const { return Visual.Get(); }
	UBoxController* GetBoxController() const;
	const FBoxBout& GetBout() const { return Bout; }
	bool IsBoutRunning() const { return bBoutRunning; }
	bool IsWormMode() const { return bWormMode; }
	ABoxWormActor* GetWormActor() const { return WormActor.Get(); }
	bool IsCameraAuto() const { return bCamAuto; }
	EBoxShot GetShot() const { return Shot; }
	int32 GetSoundsPlayed() const { return SoundsPlayed; }

	// frame-time profile (game thread), over the session after a warm-up
	double FrameMsAvg() const { return FrameN ? FrameSum / FrameN : 0.0; }
	double FrameMsP95() const;
	double FrameMsMax() const { return FrameMax; }
	/** Engine thread times (stat unit's game / draw / GPU), averaged over the same frames. */
	double GameMsAvg() const { return FrameN ? GameSum / FrameN : 0.0; }
	double RenderMsAvg() const { return FrameN ? RenderSum / FrameN : 0.0; }
	double GpuMsAvg() const { return FrameN ? GpuSum / FrameN : 0.0; }

protected:
	virtual void BeginPlay() override;
	virtual void SetupInputComponent() override;

private:
	void Shove();
	void ToggleDiag() { bShowDiag = !bShowDiag; }
	void ToggleHold();
	void Reset();
	void ToggleDisplay();
	void ToggleProxy();
	void ToggleDemo() { bDemo = !bDemo; }
	void ToggleCamera() { bCamAuto = !bCamAuto; ManualIdleS = 0.0; NextCutS = 0.0; }
	void Autopilot(int32 Me, int32 Other, float DeltaTime);
	ABoxCreatureVisual* VisualOf(const TCHAR* Prefix) const;
	void ClickHome();
	void DismissHome() { bShowHome = false; bShowSettings = false; }
	void ZoomIn() { Distance = FMath::Clamp(Distance - 40.f, 150.f, 1400.f); bCamAuto = false; ManualIdleS = 0.0; }
	void ZoomOut() { Distance = FMath::Clamp(Distance + 40.f, 150.f, 1400.f); bCamAuto = false; ManualIdleS = 0.0; }
	void UpdateCamera(float DeltaTime);
	void TickBout(float DeltaTime);
	void TickSounds();
	void Play(USoundBase* S, const FVector& At, float Volume);
	void RunSelfTest(float DeltaTime);
	void UpdateWormCamera(float DeltaTime);
	void RunWormDemo();
	FVector FighterUE(int32 i) const;

	TWeakObjectPtr<ABoxCreatureVisual> Visual;	// red (the player's fighter)
	TArray<TWeakObjectPtr<ABoxCreatureVisual>> Visuals;
	bool bDemo = false;
	double IdleS = 0.0;
	double CircleSign[2] = { 1.0, -1.0 };
	double CircleFlipS[2] = { 4.0, 6.0 };

	// broadcast camera
	TWeakObjectPtr<class ACameraActor> Camera;
	bool bCamAuto = true;
	EBoxShot Shot = EBoxShot::Wide;
	double NextCutS = 0.0, ManualIdleS = 0.0;
	float ShotYaw = -115.f;
	float Yaw = -115.f, Pitch = -24.f, Distance = 640.f;
	FVector Focus = FVector(0, 0, 90);

	// the bout, ladder and cup
	FBoxBout Bout;
	bool bBoutRunning = false;
	FString CupA, CupB;

	// sounds (CC0, /Game/Project/Audio) and the contact counters already played
	UPROPERTY() TObjectPtr<USoundBase> SndBell;
	UPROPERTY() TObjectPtr<USoundBase> SndBed;
	UPROPERTY() TObjectPtr<USoundBase> SndSwell;
	UPROPERTY() TObjectPtr<USoundBase> SndApplause;
	UPROPERTY() TObjectPtr<USoundBase> SndCount;
	UPROPERTY() TArray<TObjectPtr<USoundBase>> SndPunch;
	UPROPERTY() TArray<TObjectPtr<USoundBase>> SndThud;
	UPROPERTY() TArray<TObjectPtr<USoundBase>> SndStep;
	UPROPERTY() TObjectPtr<UAudioComponent> Bed;
	int32 SeenSteps[2] = { 0, 0 }, SeenImpacts[2] = { 0, 0 }, SeenThuds[2] = { 0, 0 };
	int32 SoundsPlayed = 0;

	// frame times
	double FrameSum = 0.0, FrameMax = 0.0, GameSum = 0.0, RenderSum = 0.0, GpuSum = 0.0;
	double SkipUntilS = 0.0;	// a HighResShot capture stalls the game for a while: those frames are not gameplay
	int64 FrameN = 0;
	double SessionS = 0.0;
	float FrameRing[600] = {};
	int32 FrameRingN = 0;

	// -BoxSelfTest
	bool bSelfTest = false;
	double SelfTestT = 0.0;
	int32 SelfTestStage = 0;
	int32 ShotIndex = 0;

	// -BoxWorm / -BoxWormDemo
	bool bWormMode = false;
	bool bWormDemo = false;
	TWeakObjectPtr<ABoxWormActor> WormActor;
	int32 WormWarmupFrames = 0;
	int32 WormCapturedFrames = 0;
	int32 WormTotalFrames = 300;
	bool bWormShotPending = false;
	FString WormCaptureDir;
};

UCLASS()
class POBOXUNREAL_API ABoxHUD : public AHUD
{
	GENERATED_BODY()
public:
	virtual void DrawHUD() override;

	/** The /diag lines (also logged by the self-test). */
	static TArray<FString> DiagLines(const UBoxController* C, const TArray<const ABoxCreatureVisual*>& V, const ABoxPlayerController* PC);

private:
	void DrawCorners();
	void DrawDiag();
	void DrawControls();
	void DrawBout();
	void DrawWormHUD();
	void Panel(float X, float Y, float W, float H, const FLinearColor& C);
	void Text(const FString& S, float X, float Y, const FLinearColor& C, float Scale = 1.f);
	void TextC(const FString& S, float Cx, float Y, const FLinearColor& C, float Scale = 1.f);
};
