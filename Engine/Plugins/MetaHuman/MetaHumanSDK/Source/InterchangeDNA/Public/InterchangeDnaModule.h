// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

class IDNAReader;


class INTERCHANGEDNA_API FInterchangeDnaModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	static FInterchangeDnaModule& GetModule();

	/** Set DNA asset user data and map joints for skeletal mesh */
	void SetSkelMeshDNAData(TNotNull<class USkeletalMesh*> InSkelMesh, TSharedPtr<IDNAReader> InDNAReader);

	/** DNAInterchangeModule implementation */
	class USkeletalMesh* ImportSync(const FString& InNewRigAssetName, const FString& InNewRigPath, TSharedPtr<IDNAReader> InDNAReader, TWeakObjectPtr<class USkeleton> InSkeleton);
	
};
