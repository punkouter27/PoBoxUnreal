#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "BoxEditorLibrary.generated.h"

class UPhysicsAsset;
class USkeletalMesh;

UCLASS()
class POBOXUNREALEDITOR_API UBoxEditorLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * The proxy's query-only Physics Asset (UNREAL-HUMANOID.md §6, R33): bodies fitted to the mesh by the engine's own
	 * FPhysicsAssetUtils, then every body made kinematic with QueryOnly collision and no constraints, so it can serve
	 * traces and overlaps but never simulates. Assigned to the mesh. Returns null on failure (OutMessage says why).
	 * Python: unreal.BoxEditorLibrary.create_query_physics_asset(mesh, "/Game/Creatures/unitree_r1_a5", "PHYS_...")
	 */
	UFUNCTION(BlueprintCallable, Category = "PoBox|Editor")
	static UPhysicsAsset* CreateQueryPhysicsAsset(USkeletalMesh* Mesh, const FString& PackagePath, const FString& Name, FString& OutMessage);

	/** Bodies in the asset, and how many would simulate (must be 0). */
	UFUNCTION(BlueprintCallable, Category = "PoBox|Editor")
	static void CountSimulatingBodies(UPhysicsAsset* Asset, int32& OutBodies, int32& OutSimulating);
};
