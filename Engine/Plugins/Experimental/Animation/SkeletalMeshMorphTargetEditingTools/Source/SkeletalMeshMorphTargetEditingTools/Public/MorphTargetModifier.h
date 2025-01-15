// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/MathFwd.h"
#include "Containers/Array.h"
#include "Templates/UniquePtr.h"
#include "MeshDescription.h"

#include "MorphTargetModifier.generated.h"

class USkeletalMesh;
class UMorphTarget;
class FName;
struct FMorphTargetDelta;

UCLASS(BlueprintType, Blueprintable)
class SKELETALMESHMORPHTARGETEDITINGTOOLS_API UMorphTargetModifier : public UObject
{
	GENERATED_BODY()
	
public:

	UFUNCTION(BlueprintCallable, Category = "Mesh")
	bool Init(USkeletalMesh* InSkeletalMesh, const int32 InLODIndex=0);

	/**
	* Returns MorphTargets in SkeletalMesh
	*/
	UFUNCTION(BlueprintCallable, Category = "MorphTarget")
	UMorphTarget* FindMorphTarget(const FName& Name) const;

	UFUNCTION(BlueprintCallable, Category = "MorphTarget")
	bool GetMorphTargetNames(TArray<FName>& OutNames) const;
	UFUNCTION(BlueprintCallable, Category = "MorphTarget")
	bool GetMorphTargets(TArray<UMorphTarget*>& OutMorphTargets) const;

	/**
	* Add MorphTargets from MeshDescription
	*/
	bool AddMorphTarget(const FName& Name, const FMeshDescription& Target) const;
	bool UpdateMorphTarget(const FName& Name, const FMeshDescription& Target) const;

	/***
	* Apply MorphTarget to MeshDescription
	*/
	bool ApplyMorphTarget(const FName& Name, FMeshDescription& OutMesh, 
		const float Weight = 1.0) const;

	/***
	* Apply MorphTarget to MeshDescription
	*/
	//bool ApplyMorphTarget(const FName& Name, UE::Geometry::FDynamicMesh3* OutMesh,
	//	const float Weight = 1.0) const;

	/**
	* Remove MorphTargets from SkeletalMesh
	*/
	UFUNCTION(BlueprintCallable, Category = "MorphTarget")
	bool RemoveMorphTarget(const FName& Name) const;
	bool RemoveAllMorphTargets() const;

	UFUNCTION(BlueprintCallable, Category = "MorphTarget")
	bool RenameMorphTarget(const FName& InOldName, const FName& InNewName);
	
	/**
	 * Actually applies the skeleton modifications to the skeletal mesh.
	 * @return true if commit succeeded.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mesh")
	bool CommitMorphTargetsToSkeletalMesh();

private:

	bool SetMorphTarget(const FName& Name, const FMeshDescription& Target) const;
	static TArray<FMorphTargetDelta> ComputeDeltas(USkeletalMesh* InSkeletalMesh, int32 InLodIndex, const FMeshDescription& TargetMesh, const FMeshDescription& BaseMesh);

	int32 LODIndex = 0;

	UPROPERTY()
	TObjectPtr<USkeletalMesh> SkeletalMesh = nullptr;

	TUniquePtr<FMeshDescription> MeshDescription;
};

