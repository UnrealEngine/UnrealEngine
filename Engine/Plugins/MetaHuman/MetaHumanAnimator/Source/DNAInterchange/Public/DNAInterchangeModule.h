// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

#define UE_API DNAINTERCHANGE_API

class FDNAInterchangeModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	UE_API virtual void StartupModule() override;
	UE_API virtual void ShutdownModule() override;

	static UE_API FDNAInterchangeModule& GetModule();

	/** DNAInterchangeModule implementation */

	UE_API class USkeletalMesh* ImportSync(const FString& InNewRigAssetName, const FString& InNewRigPath);

private:

	UE_API void PopulateSkelMeshData(class USkeletalMesh* InSkelMesh, const FString& InPathToDNA);
	UE_API void PopulateSkeletonData(class USkeleton* InSkeleton, const FString& InPluginDir);
};

#undef UE_API
