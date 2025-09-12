// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Facades/PVRenderingFacade.h"

class UInstancedStaticMeshComponent;
class UMeshComponent;
class FFoliageFacade;
class AActor;
struct FAssetData;

namespace PV::Utilities
{
	bool PROCEDURALVEGETATION_API DebugModeEnabled();

	DECLARE_DELEGATE_OneParam(FFoliageComponentCreatedCallback, UMeshComponent*);
	DECLARE_DELEGATE_OneParam(FFoliageInstanceAddedCallback, int32);
	
	void PROCEDURALVEGETATION_API AddFoliageInstancesToActor(const Facades::FFoliageFacade& InFoliageFacade, AActor* InActor, TMap<FString, TObjectPtr<UMeshComponent>>& OutInstancedComponentMap);
	void PROCEDURALVEGETATION_API AddFoliageInstances(const Facades::FFoliageFacade& InFoliageFacade, const UObject* InParent, FFoliageComponentCreatedCallback InCallback, TMap<FString, TObjectPtr<UMeshComponent>>& OutInstancedComponentMap);

	bool PROCEDURALVEGETATION_API ValidateMeshPathAndName(FString MeshName, FString Path, UClass* InClass, FString& OutError);
	
	bool IsFileNameValid(FName FileName, FText& Reason);

	bool CanOverwriteAsset(FString PackageName, UClass* InClass, FAssetData& OutAsset, FString& OutError);
}
