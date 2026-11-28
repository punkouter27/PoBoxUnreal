#include "BoxBout.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

static const TCHAR* Bye = TEXT("BYE");

void FBoxBout::Start(const FString& Red, const FString& Blue)
{
	Names[0] = Red;
	Names[1] = Blue;
	Phase = EBoutPhase::WalkOn;
	PhaseLeftS = WalkOnS;
	Round = 1;
	RoundLeftS = RoundS;
	CountValue = 0;
	bDown[0] = bDown[1] = false;
	RoundKnockdowns[0] = RoundKnockdowns[1] = 0;
	TotalKnockdowns[0] = TotalKnockdowns[1] = 0;
	Winner = -1;
	Method.Reset();
}

void FBoxBout::Decide()
{
	if (TotalKnockdowns[0] != TotalKnockdowns[1]) { Winner = TotalKnockdowns[0] < TotalKnockdowns[1] ? 0 : 1; Method = TEXT("decision"); }
	else { Winner = -1; Method = TEXT("draw"); }
}

FBoxBoutEvents FBoxBout::Tick(float Dt, const bool bFallen[2])
{
	FBoxBoutEvents E;
	switch (Phase)
	{
	case EBoutPhase::WalkOn:
		PhaseLeftS -= Dt;
		if (PhaseLeftS <= 0.f)
		{
			Phase = EBoutPhase::Round;
			E.bBell = true;
			E.bResetFighter[0] = E.bResetFighter[1] = true;
		}
		break;

	case EBoutPhase::Round:
	case EBoutPhase::Knockdown:
	{
		// a new fall is a knockdown (also one that happens while the referee is already counting the other fighter)
		for (int32 i = 0; i < 2; ++i)
			if (bFallen[i] && !bDown[i])
			{
				bDown[i] = true;
				++RoundKnockdowns[i];
				++TotalKnockdowns[i];
				E.bKnockdown = true;
				if (Phase == EBoutPhase::Round) { Phase = EBoutPhase::Knockdown; CountValue = 0; PhaseLeftS = CountStepS; }
			}
		if (Phase == EBoutPhase::Round)
		{
			RoundLeftS -= Dt;
			if (RoundLeftS <= 0.f)
			{
				E.bBell = true;
				E.bResetFighter[0] = E.bResetFighter[1] = true;
				if (Round >= Rounds) { Decide(); Phase = EBoutPhase::Result; PhaseLeftS = ResultS; E.bBoutOver = true; }
				else { Phase = EBoutPhase::Stool; PhaseLeftS = StoolS; }
			}
			break;
		}
		// the referee's count, one number a second; at ten the downed R1 goes back to its corner (no get-up skill yet)
		PhaseLeftS -= Dt;
		if (PhaseLeftS <= 0.f)
		{
			++CountValue;
			E.Count = CountValue;
			PhaseLeftS = CountStepS;
			if (CountValue >= 10)
			{
				for (int32 i = 0; i < 2; ++i) if (bDown[i]) { E.bResetFighter[i] = true; bDown[i] = false; }
				const bool bTko0 = RoundKnockdowns[0] >= TkoKnockdowns, bTko1 = RoundKnockdowns[1] >= TkoKnockdowns;
				if (bTko0 || bTko1)
				{
					if (bTko0 && bTko1) Decide();
					else { Winner = bTko0 ? 1 : 0; Method = TEXT("TKO"); }
					Phase = EBoutPhase::Result;
					PhaseLeftS = ResultS;
					E.bBell = true;
					E.bBoutOver = true;
				}
				else Phase = EBoutPhase::Round;
			}
		}
		break;
	}

	case EBoutPhase::Stool:
		PhaseLeftS -= Dt;
		if (PhaseLeftS <= 0.f)
		{
			++Round;
			RoundLeftS = RoundS;
			RoundKnockdowns[0] = RoundKnockdowns[1] = 0;
			bDown[0] = bDown[1] = false;
			Phase = EBoutPhase::Round;
			E.bBell = true;
			E.bResetFighter[0] = E.bResetFighter[1] = true;
		}
		break;

	case EBoutPhase::Result:
		PhaseLeftS -= Dt;
		break;
	}
	return E;
}

// ------------------------------------------------------------------------------------------------------------ ladder

FBoxLadderEntry& FBoxBout::Entry(const FString& Name)
{
	for (FBoxLadderEntry& L : Ladder) if (L.Name == Name) return L;
	FBoxLadderEntry& L = Ladder.AddDefaulted_GetRef();
	L.Name = Name;
	L.Elo = StartElo;
	return L;
}

void FBoxBout::Rate(const FString& A, const FString& B, double Score)
{
	Entry(A);
	Entry(B);	// both exist before taking references (adding one may move the array)
	FBoxLadderEntry& Ea = Entry(A);
	FBoxLadderEntry& Eb = Entry(B);
	const double Xa = Expected(Ea.Elo, Eb.Elo);
	Ea.Elo += K * (Score - Xa);
	Eb.Elo += K * ((1.0 - Score) - (1.0 - Xa));
	if (Score > 0.75) { ++Ea.Wins; ++Eb.Losses; }
	else if (Score < 0.25) { ++Eb.Wins; ++Ea.Losses; }
	else { ++Ea.Draws; ++Eb.Draws; }
}

// ------------------------------------------------------------------------------------------------------------ cup

int32 FBoxBout::SeedOf(const FString& Name) const
{
	const int32 Slot = CupSlotsSeeded.IndexOfByKey(Name);
	static const int32 SlotToSeed[8] = { 1, 8, 4, 5, 2, 7, 3, 6 };
	return Slot == INDEX_NONE ? 99 : SlotToSeed[Slot];
}

void FBoxBout::StartCup(const TArray<FString>& Entrants)
{
	TMap<FString, double> Rating;
	for (const FString& N : Entrants) Rating.Add(N, Entry(N).Elo);	// every entrant on the ladder (new ones at 1000)
	TArray<FString> BySeed = Entrants;
	BySeed.Sort([&Rating](const FString& A, const FString& B) { return Rating[A] != Rating[B] ? Rating[A] > Rating[B] : A < B; });
	while (BySeed.Num() < CupSlots) BySeed.Add(Bye);	// BYEs take the bottom seeds
	// bracket order 1v8, 4v5, 2v7, 3v6 (seed n is BySeed[n-1])
	static const int32 Order[8] = { 1, 8, 4, 5, 2, 7, 3, 6 };
	CupSlotsSeeded.Reset();
	for (int32 s : Order) CupSlotsSeeded.Add(BySeed[s - 1]);
	CupRounds.Reset();
	CupRounds.Add(CupSlotsSeeded);
	Champion.Reset();
}

bool FBoxBout::NextCupBout(FString& OutA, FString& OutB)
{
	while (CupRounds.Num() && CupRounds.Last().Num() > 1)
	{
		const TArray<FString>& Cur = CupRounds.Last();
		TArray<FString> NextRound;
		bool bPending = false;
		for (int32 m = 0; m + 1 < Cur.Num(); m += 2)
		{
			const FString& A = Cur[m];
			const FString& B = Cur[m + 1];
			if (A == Bye || B == Bye) { NextRound.Add(A == Bye ? B : A); continue; }	// unfought (BYE v BYE sends a BYE on)
			OutA = A;
			OutB = B;
			bPending = true;
			break;
		}
		if (bPending) return true;
		CupRounds.Add(NextRound);
	}
	if (CupRounds.Num() && CupRounds.Last().Num() == 1) Champion = CupRounds.Last()[0];
	return false;
}

void FBoxBout::RecordCupBout(const FString& A, const FString& B, int32 WinnerIndex)
{
	if (!CupRounds.Num()) return;
	const TArray<FString> Cur = CupRounds.Last();
	TArray<FString> NextRound;
	for (int32 m = 0; m + 1 < Cur.Num(); m += 2)
	{
		const FString& X = Cur[m];
		const FString& Y = Cur[m + 1];
		if (X == Bye || Y == Bye) { NextRound.Add(X == Bye ? Y : X); continue; }
		if ((X == A && Y == B) || (X == B && Y == A))
		{
			FString W = WinnerIndex == 0 ? A : (WinnerIndex == 1 ? B : (SeedOf(A) < SeedOf(B) ? A : B));	// draw: higher seed
			NextRound.Add(W);
		}
		else return;	// an earlier pairing is still unfought: not this round's bout
	}
	CupRounds.Add(NextRound);
	FString Dummy1, Dummy2;
	if (!NextCupBout(Dummy1, Dummy2)) ++CupsPlayed;
}

FString FBoxBout::CupStage() const
{
	if (!Champion.IsEmpty()) return FString::Printf(TEXT("PoBox Cup %d: champion %s"), CupsPlayed, *Champion);
	const int32 Left = CupRounds.Num() ? CupRounds.Last().Num() : 0;
	return FString::Printf(TEXT("PoBox Cup %d: %s"), CupsPlayed + 1, Left <= 2 ? TEXT("final") : Left <= 4 ? TEXT("semi-finals") : TEXT("quarter-finals"));
}

// ------------------------------------------------------------------------------------------------------------ save

FString FBoxBout::DefaultPath() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("PoBox/ladder.json")); }

bool FBoxBout::Save(const FString& Path) const
{
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FBoxLadderEntry& L : Ladder)
	{
		TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("name"), L.Name);
		O->SetNumberField(TEXT("elo"), L.Elo);
		O->SetNumberField(TEXT("wins"), L.Wins);
		O->SetNumberField(TEXT("losses"), L.Losses);
		O->SetNumberField(TEXT("draws"), L.Draws);
		Rows.Add(MakeShared<FJsonValueObject>(O));
	}
	Root->SetStringField(TEXT("_comment"), TEXT("PoBoxUnreal ladder (Elo K 32, start 1000) and cup; written by the game"));
	Root->SetArrayField(TEXT("ladder"), Rows);
	Root->SetNumberField(TEXT("cups_played"), CupsPlayed);
	Root->SetStringField(TEXT("last_champion"), Champion);
	FString S;
	FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&S));
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
	return FFileHelper::SaveStringToFile(S, *Path);
}

bool FBoxBout::Load(const FString& Path)
{
	FString S;
	if (!FFileHelper::LoadFileToString(S, *Path)) return false;
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(S), Root) || !Root) return false;
	Ladder.Reset();
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (Root->TryGetArrayField(TEXT("ladder"), Rows))
		for (const TSharedPtr<FJsonValue>& V : *Rows)
		{
			const TSharedPtr<FJsonObject> O = V->AsObject();
			if (!O) continue;
			FBoxLadderEntry& L = Ladder.AddDefaulted_GetRef();
			L.Name = O->GetStringField(TEXT("name"));
			L.Elo = O->GetNumberField(TEXT("elo"));
			L.Wins = (int32)O->GetNumberField(TEXT("wins"));
			L.Losses = (int32)O->GetNumberField(TEXT("losses"));
			L.Draws = (int32)O->GetNumberField(TEXT("draws"));
		}
	Root->TryGetNumberField(TEXT("cups_played"), CupsPlayed);
	Root->TryGetStringField(TEXT("last_champion"), Champion);
	return true;
}
