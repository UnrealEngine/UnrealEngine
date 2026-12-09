// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "CoreMinimal.h"
#include "NaniteAssemblyDataBuilder.h"

#include "Engine/EngineTypes.h"

class UPackage;
class USkeletalMesh;
class UStaticMesh;

namespace PV::Export
{
	struct FPVNaniteAssemblyBuilderOptions
	{
		// Transform for each Part Mesh
		TArray<TArray<FTransform>> PartInstances;

		// Path to clone the assembly meshes in
		FString ClonePath;

		// Shape preservation to use for foliage meshes
		ENaniteShapePreservation ShapePreservation = ENaniteShapePreservation::Voxelize;

		// Parent Bone for the root bone of each Part Mesh in the Source Mesh
		TArray<TArray<int32>> PartBoneParents;
	};

	class FPVNaniteAssemblyBuilder
	{
	public:
		FPVNaniteAssemblyBuilder(
			TObjectPtr<UStaticMesh> InSourceMesh,
			const TArray<FSoftObjectPath>& InPartMeshes,
			const FPVNaniteAssemblyBuilderOptions& InBuilderOptions
		);
		FPVNaniteAssemblyBuilder(
			TObjectPtr<USkeletalMesh> InSourceMesh,
			const TArray<FSoftObjectPath>& InPartMeshes,
			const FPVNaniteAssemblyBuilderOptions& InBuilderOptions
		);

		bool Build();

		const TArray<TObjectPtr<UPackage>>& GetCreatedPackages();

	protected:
		TObjectPtr<UObject> CachePartMesh(const FSoftObjectPath& InPartPath, const FString& InClonePath);

		bool SetupSkeleton(TObjectPtr<USkeletalMesh> InMesh, const FString& InClonePath);

		bool ApplyBuildSettingsAndBuild(TObjectPtr<UStaticMesh> InMesh);
		bool ApplyBuildSettingsAndBuild(TObjectPtr<USkeletalMesh> InMesh);

		FString ResolveClonePath() const;
		void MakeClonePackageName(
			const TObjectPtr<UObject>& InPartObject,
			const FString& InPrefix,
			const FString& InClonePath,
			const bool bInAllowPartPackage,
			FString& OutPackagePath,
			FString& OutAssetName
		);

		bool SaveClonedPackages();
		void DeleteClonedMeshes();

	private:
		static bool ConvertStaticMeshToSkeletalMesh(
			const TObjectPtr<USkeletalMesh> OutSkeletalMesh,
			const TObjectPtr<UStaticMesh> InStaticMesh,
			const int32 LODIndex = 0
		);
		static bool ConvertSkeletalMeshToStaticMesh(
			const TObjectPtr<UStaticMesh> OutStaticMesh,
			const TObjectPtr<USkeletalMesh> InSkeletalMesh,
			const int32 LODIndex = 0
		);
		static bool CopyStaticMeshGeometry(
			const TObjectPtr<UStaticMesh> OutMesh,
			const TObjectPtr<UStaticMesh> InMesh,
			const int32 LODIndex = 0
		);
		static bool CopySkeletalMeshGeometry(
			const TObjectPtr<USkeletalMesh> OutMesh,
			const TObjectPtr<USkeletalMesh> InMesh,
			const int32 LODIndex = 0
		);

		// True when the clone was generated from the given part and its package on disk is at least as recent
		static bool IsCloneUpToDate(const TObjectPtr<UObject>& InPartObject, const TObjectPtr<UObject>& InCloneObject);

		static TArray<TObjectPtr<UMaterialInterface>> GetMeshMaterials(const TObjectPtr<UObject>& InMesh);

	private:
		FNaniteAssemblyDataBuilder AssemblyBuilder;

		TObjectPtr<UObject> SourceObject = nullptr;
		TObjectPtr<UStaticMesh> SourceStaticMesh = nullptr;
		TObjectPtr<USkeletalMesh> SourceSkeletalMesh = nullptr;

		TArray<FSoftObjectPath> PartMeshes;

		FPVNaniteAssemblyBuilderOptions BuilderOptions;

		TArray<TObjectPtr<UPackage>> CreatedPackages;

		TMap<FSoftObjectPath, FString> CloneAssetNamesByPath;
		TSet<FString> UsedCloneAssetNames;
	};
}

#endif // WITH_EDITOR
