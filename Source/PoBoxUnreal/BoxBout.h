#pragma once

// A boxing bout, a ladder and a cup, ported from PoBox's DESIGN (README "A bout", "Tournament standard"), not its code.
//   Bout: a walk-on, 3 rounds of 45 s, a stool between rounds. A fall (the controller's R36 fall rule) is a knockdown:
//         the referee counts to ten (the round clock stops). The R1 has no get-up skill yet, so at ten it is reset in its
//         corner and the round goes on. 3 knockdowns in a round is a TKO; otherwise the decision goes to the fighter
//         with fewer knockdowns over the bout (equal = a draw).
//   Ladder: Elo, every fighter starts at 1000, K 32, a draw is half a win each. Saved to Saved/PoBox/ladder.json.
//   Cup: 8 slots, single elimination, seeded by rating 1v8, 4v5, 2v7, 3v6; BYEs take the bottom seeds; a BYE's
//        opponent goes through unfought; BYE v BYE sends a BYE on; a drawn cup bout goes to the higher seed.
// Pure game-thread logic with no engine dependency beyond containers and JSON, so it is unit-tested (BoxTests.cpp).

#include "CoreMinimal.h"

enum class EBoutPhase : uint8 { WalkOn, Round, Knockdown, Stool, Result };

struct FBoxLadderEntry
{
	FString Name;
	double Elo = 1000.0;
	int32 Wins = 0, Losses = 0, Draws = 0;
};

struct FBoxBoutEvents
{
	bool bResetFighter[2] = { false, false };	// put this fighter back in its corner
	bool bBell = false;							// a round starts or ends
	bool bKnockdown = false;					// a new knockdown this tick
	int32 Count = 0;							// the referee just said this number (0 = nothing this tick)
	bool bBoutOver = false;
};

class POBOXUNREAL_API FBoxBout
{
public:
	float WalkOnS = 3.f, RoundS = 45.f, StoolS = 15.f, ResultS = 8.f, CountStepS = 1.f;
	int32 Rounds = 3, TkoKnockdowns = 3;
	static constexpr double K = 32.0;
	static constexpr double StartElo = 1000.0;
	static constexpr int32 CupSlots = 8;

	/** Two fighters: index 0 = red corner, 1 = blue corner. */
	void Start(const FString& Red, const FString& Blue);
	/** Advance by Dt. bFallen = the controller's fall flag per fighter. */
	FBoxBoutEvents Tick(float Dt, const bool bFallen[2]);

	EBoutPhase Phase = EBoutPhase::WalkOn;
	int32 Round = 1;
	float PhaseLeftS = 0.f;			// seconds left in the walk-on / round / stool / result
	float RoundLeftS = 45.f;		// the round clock (stops during a count)
	int32 CountValue = 0;			// the referee's count during a knockdown
	bool bDown[2] = { false, false };
	int32 RoundKnockdowns[2] = { 0, 0 };
	int32 TotalKnockdowns[2] = { 0, 0 };
	FString Names[2];
	int32 Winner = -1;				// after the bout: 0, 1, or -1 for a draw
	FString Method;					// "TKO", "decision", "draw"

	// --- ladder ---
	TArray<FBoxLadderEntry> Ladder;
	FBoxLadderEntry& Entry(const FString& Name);
	static double Expected(double Ra, double Rb) { return 1.0 / (1.0 + FMath::Pow(10.0, (Rb - Ra) / 400.0)); }
	/** Elo after a bout between A and B: Score 1 = A won, 0 = B won, 0.5 = draw. */
	void Rate(const FString& A, const FString& B, double Score);

	// --- cup ---
	TArray<FString> CupSlotsSeeded;		// 8 names, "BYE" for empty, in bracket order (1v8, 4v5, 2v7, 3v6)
	TArray<TArray<FString>> CupRounds;	// survivors after each round (index 0 = the seeded slots)
	FString Champion;
	int32 CupsPlayed = 0;
	/** Seeds a new cup from the entrants by rating. */
	void StartCup(const TArray<FString>& Entrants);
	/** Settles every BYE match; returns the next real pairing (false when the cup is over). */
	bool NextCupBout(FString& OutA, FString& OutB);
	/** Records a fought cup bout (Winner -1 = draw: the higher seed goes through). */
	void RecordCupBout(const FString& A, const FString& B, int32 WinnerIndex);
	FString CupStage() const;

	bool Load(const FString& Path);
	bool Save(const FString& Path) const;
	static FString DefaultPath();

private:
	void Decide();
	int32 SeedOf(const FString& Name) const;
};
