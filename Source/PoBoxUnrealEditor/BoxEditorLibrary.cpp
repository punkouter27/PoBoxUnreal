#include "BoxEditorLibrary.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "PhysicsAssetUtils.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, PoBoxUnrealEditor);

UPhysicsAsset* UBoxEditorLibrary::CreateQueryPhysicsAsset(USkeletalMesh* Mesh, const FString& PackagePath, const FString& Name, FString& OutMessage)
{
	if (!Mesh) { OutMessage = TEXT("no mesh"); return nullptr; }
	const FString PackageName = PackagePath / Name;
	UPackage* Pkg = CreatePackage(*PackageName);
	UPhysicsAsset* PA = FindObject<UPhysicsAsset>(Pkg, *Name);
	if (!PA) PA = NewObject<UPhysicsAsset>(Pkg, *Name, RF_Public | RF_Standalone | RF_Transactional);

	FPhysAssetCreateParams Params;
	Params.MinBoneSize = 1.f;			// the R1's links are short: give every body a shape
	Params.bCreateConstraints = false;	// query only: nothing to hold together, nothing simulates
	Params.bBodyForAll = true;
	FText Err;
	if (!FPhysicsAssetUtils::CreateFromSkeletalMesh(PA, Mesh, Params, Err, /*bSetToMesh*/ true, /*bShowProgress*/ false))
	{
		OutMessage = Err.ToString();
		return nullptr;
	}
	for (USkeletalBodySetup* BS : PA->SkeletalBodySetups)
	{
		if (!BS) continue;
		BS->PhysicsType = EPhysicsType::PhysType_Kinematic;
		BS->DefaultInstance.SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		BS->DefaultInstance.SetInstanceSimulatePhysics(false);
	}
	PA->UpdateBodySetupIndexMap();
	PA->UpdateBoundsBodiesArray();
	Mesh->SetPhysicsAsset(PA);
	Mesh->MarkPackageDirty();
	PA->MarkPackageDirty();
	FAssetRegistryModule::AssetCreated(PA);

	FSavePackageArgs Save;
	Save.TopLevelFlags = RF_Public | RF_Standalone;
	const FString File = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	UPackage::SavePackage(Pkg, PA, *File, Save);
	int32 Bodies = 0, Sim = 0;
	CountSimulatingBodies(PA, Bodies, Sim);
	OutMessage = FString::Printf(TEXT("%s: %d bodies, %d simulating, query only"), *Name, Bodies, Sim);
	return PA;
}

void UBoxEditorLibrary::CountSimulatingBodies(UPhysicsAsset* Asset, int32& OutBodies, int32& OutSimulating)
{
	OutBodies = OutSimulating = 0;
	if (!Asset) return;
	for (const USkeletalBodySetup* BS : Asset->SkeletalBodySetups)
	{
		if (!BS) continue;
		++OutBodies;
		const bool bSim = BS->PhysicsType == EPhysicsType::PhysType_Simulated || BS->DefaultInstance.bSimulatePhysics
			|| BS->DefaultInstance.GetCollisionEnabled() == ECollisionEnabled::QueryAndPhysics
			|| BS->DefaultInstance.GetCollisionEnabled() == ECollisionEnabled::PhysicsOnly;
		if (bSim) ++OutSimulating;
	}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBoxQueryPhysicsTest, "PoBox.Render.QueryOnlyPhysicsAsset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBoxQueryPhysicsTest::RunTest(const FString&)
{
	// UNREAL-HUMANOID.md §9: "No Chaos on the creature: Simulate Physics false on every body of PHYS_<id>_Query"
	UPhysicsAsset* PA = LoadObject<UPhysicsAsset>(nullptr, TEXT("/Game/Creatures/unitree_r1_a5/PHYS_unitree_r1_a5_Query.PHYS_unitree_r1_a5_Query"));
	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Creatures/unitree_r1_a5/SK_unitree_r1_a5_Proxy.SK_unitree_r1_a5_Proxy"));
	if (!TestNotNull(TEXT("PHYS_unitree_r1_a5_Query exists"), PA)) return false;
	int32 Bodies = 0, Sim = 0;
	UBoxEditorLibrary::CountSimulatingBodies(PA, Bodies, Sim);
	AddInfo(FString::Printf(TEXT("%d bodies, %d simulating, %d constraints"), Bodies, Sim, PA->ConstraintSetup.Num()));
	TestTrue(TEXT("has bodies"), Bodies > 0);
	TestEqual(TEXT("no body simulates"), Sim, 0);
	TestEqual(TEXT("no constraints"), PA->ConstraintSetup.Num(), 0);
	TestTrue(TEXT("assigned to the proxy"), Mesh && Mesh->GetPhysicsAsset() == PA);
	return true;
}
#endif
