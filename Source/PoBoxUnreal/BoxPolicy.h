#pragma once

// The brain loader (RULES.md R14, R41). It REFUSES, never degrades: a sidecar that does not match the contract and the
// lock, an .onnx whose bytes changed after its sidecar was written, or a brain from another app that has not earned
// `portable` is never loaded, and nothing is reshaped to make it fit. Verify() needs only files and JSON, so the refusal
// tests run headless (BoxTests.cpp).

#include "CoreMinimal.h"
#include "BoxContract.gen.h"
#include <atomic>

namespace UE::NNE { class IModelInstanceCPU; }

/** What /diag shows about the loaded (or refused) brain. */
struct FBoxBrainStatus
{
	FString Path;
	FString Name;
	FString Tier = TEXT("?");
	FString Skill = TEXT("?");
	/** The skill's command ranges from the card (vx, vy, wz: lo, hi); the runtime never commands outside them. */
	float CmdLo[3] = { 0.f, 0.f, 0.f };
	float CmdHi[3] = { 0.f, 0.f, 0.f };
	bool bHasCmdRanges = false;
	bool bLoaded = false;
	bool bOwn = false;			// listed (by policy_sha256, app PoBoxUnreal) in this repo's agents/registry.json
	bool bPortable = false;		// sidecar "portable"
	bool bRobotReady = false;	// sidecar "robot_ready"
	TArray<FString> NotPortableReasons;
	TArray<FString> Problems;	// why it was refused (empty when it may load)
	FString SidecarInterface, SidecarMorphology, SidecarPhysics;

	FString Summary() const;
};

/** The pinned hashes this build runs against: the generated header, cross-checked against contracts.lock.json. */
struct FBoxLock
{
	FString Interface, Morphology, Physics, MuJoCo;
	bool bMatchesHeader = false;
	FString Error;

	/** Reads <project>/contracts.lock.json (or LockPath). */
	static FBoxLock Load(const FString& LockPath = FString());
};

class POBOXUNREAL_API FBoxPolicy
{
public:
	/** R14 + R41 checks only (no inference). Fills Out.Problems; true when the brain may be loaded. */
	static bool Verify(const FString& OnnxPath, const FBoxLock& Lock, const FString& RegistryPath, FBoxBrainStatus& Out);

	/** Verify, then create the NNE ORT-CPU instance and fix the tensor shapes. Allocates here, never in Run. */
	bool Load(const FString& OnnxPath, const FBoxLock& Lock, const FString& RegistryPath);
	/** Zero-allocation feed-forward ELU MLP loader for platforms without NNERuntimeORT (Android ARM64). */
	bool LoadAndroidBin(const FString& BinPath, const FString& Name = TEXT("unitree_r1_a5_footwork_v1"), const FString& Skill = TEXT("footwork"));
	void Unload();

	/** 131 floats in, 28 out. No allocation. Non-finite outputs are zeroed and counted. */
	bool Run(const float* Obs, float* Action) const;

	bool IsLoaded() const { return Net.IsValid() || bMlpLoaded; }
	const FBoxBrainStatus& GetStatus() const { return Status; }

	static FString DefaultRegistryPath();
	static FString SidecarPathFor(const FString& OnnxPath);
	static FString CardPathFor(const FString& OnnxPath);

	mutable std::atomic<uint64> InferenceCycles{ 0 };
	mutable std::atomic<int32> InferenceCalls{ 0 };
	mutable std::atomic<int32> NonFinite{ 0 };
	mutable std::atomic<uint64> RunAllocs{ 0 };	// allocations inside RunSync (NNE + ONNX Runtime), counted when BoxAlloc is on

private:
	struct FMlpLayer
	{
		int32 InDim = 0;
		int32 OutDim = 0;
		int32 Act = 0;	// 0 = linear, 1 = ELU
		float Alpha = 1.f;
		TArray<float> Weights;
		TArray<float> Bias;
	};
	TSharedPtr<UE::NNE::IModelInstanceCPU> Net;
	bool bMlpLoaded = false;
	TArray<FMlpLayer> MlpLayers;
	mutable TArray<float> MlpBufA;
	mutable TArray<float> MlpBufB;
	FBoxBrainStatus Status;
};
