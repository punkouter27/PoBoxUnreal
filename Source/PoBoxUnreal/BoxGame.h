#pragma once

// The first-attempt game shell: two R1s in the ring (red_, blue_) on one shared footwork brain, filmed by a broadcast
// camera. The player steers red; blue's autopilot closes in and circles (B: both on autopilot, a demo).
//   W/S, A/D   forward / lateral velocity command (inside the skill's command ranges)
//   Q/E        yaw rate command
//   B          autopilot for red too (demo; also after 30 s without input)
//   Left click shove red away from the camera (a velocity change <= 0.8 m/s, the envelope's push)
//   R          reset to the home pose      H   PD hold / policy
//   M          show the Mannequin display mesh (IK Retargeter)    P   show the sim proxy
//   Tab / F1   /diag                        RMB drag + wheel: orbit / zoom
// Home corners (fleet rule): title upper-left, settings gear upper-right (no sign-in: no email), version YYMMDD
// lower-right. They show on the home overlay at start; Enter or any command dismisses it.

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "BoxGame.generated.h"

class ABoxCreatureVisual;
class UBoxController;

UCLASS()
class POBOXUNREAL_API ABoxGameMode : public AGameModeBase
{
	GENERATED_BODY()
public:
	ABoxGameMode();
};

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
	void Autopilot(int32 Me, int32 Other, float DeltaTime);
	ABoxCreatureVisual* VisualOf(const TCHAR* Prefix) const;
	void DismissHome() { bShowHome = false; bShowSettings = false; }
	void ZoomIn() { Distance = FMath::Clamp(Distance - 40.f, 150.f, 1400.f); }
	void ZoomOut() { Distance = FMath::Clamp(Distance + 40.f, 150.f, 1400.f); }
	void UpdateCamera(float DeltaTime);
	void RunSelfTest(float DeltaTime);

	TWeakObjectPtr<ABoxCreatureVisual> Visual;		// red (the player's fighter)
	TArray<TWeakObjectPtr<ABoxCreatureVisual>> Visuals;
	bool bDemo = false;
	double IdleS = 0.0;
	double CircleSign[2] = { 1.0, -1.0 };
	double CircleFlipS[2] = { 4.0, 6.0 };
	TWeakObjectPtr<class ACameraActor> Camera;
	float Yaw = -140.f, Pitch = -12.f, Distance = 520.f;
	FVector Focus = FVector(0, 0, 90);

	// -BoxSelfTest: drive a scripted session, measure, log one result line, quit
	bool bSelfTest = false;
	double SelfTestT = 0.0;
	int32 SelfTestStage = 0;
};

UCLASS()
class POBOXUNREAL_API ABoxHUD : public AHUD
{
	GENERATED_BODY()
public:
	virtual void DrawHUD() override;

	/** The /diag lines (also logged by the self-test). */
	static TArray<FString> DiagLines(const UBoxController* C, const TArray<const ABoxCreatureVisual*>& V);

private:
	void DrawCorners();
	void DrawDiag();
	void DrawControls();
	void Panel(float X, float Y, float W, float H, const FLinearColor& C);
	void Text(const FString& S, float X, float Y, const FLinearColor& C, float Scale = 1.f);
};
