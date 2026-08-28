// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "CoreMinimal.h"

#include "UObject/ObjectMacros.h"

class UProceduralVegetation;
enum class EPVAssetReplacePolicy : uint8;

namespace PV::Utilities
{
	constexpr auto NewObjectFlags = RF_Public | RF_Standalone;

	enum class EGetValidAssetPathResult
	{
		Success,
		InvalidPath,
		ConflictingPackageExist,
		SkipAsset
	};

	EGetValidAssetPathResult GetValidAssetPath(
		const EPVAssetReplacePolicy AssetReplacePolicy,
		UClass* AssetClass,
		FString& InOutPackageName,
		FString& InOutAssetName
	);

	void CleanupPackages(const TArray<UPackage*>& Packages);
	void DeletePackage(const UPackage* InPackage);
	UPackage* CreateAssetPackage(const FString& LongPackageName);
	void ReplaceAssetInPackage(const TObjectPtr<UObject>& NewObject);

	void AttachProceduralVegetationLink(UObject* InExportedMesh, const TObjectPtr<UProceduralVegetation>& InProceduralVegetation);

	bool IsEngineContentPath(const FString& InPackageOrObjectPath);
	
	bool IsNaniteSupported();
}

#endif // WITH_EDITOR
