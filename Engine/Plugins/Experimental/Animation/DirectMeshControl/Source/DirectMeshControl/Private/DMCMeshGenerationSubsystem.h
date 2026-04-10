// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"
#include "DirectMeshControlUtilities.h"

#include "DMCMeshGenerationSubsystem.generated.h"

#define UE_API DIRECTMESHCONTROL_API

class USkeletalMesh;
class UMaterialInstanceDynamic;
class UOptimusDeformer;

namespace UE::Geometry
{
	class FDynamicMesh3;
}

/**
 *
 */

UCLASS(MinimalAPI)
class UDMCMeshGenerationManager : public UObject
{
	GENERATED_BODY()

public:
	UE_API virtual void Shutdown();

	UE_API const FGroupSubMeshes& GetSubMeshes(USkeletalMesh* InSkeletalMesh, const UE::Geometry::FDynamicMesh3* Mesh, const FName LayerName);
	
protected:
	
	UPROPERTY()
	TSet<FSubSkeletalMeshData> SubSkeletalMeshes;
};
	
/**
 *
 */

UCLASS(MinimalAPI)
class UDMCMeshGenerationSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	static UDMCMeshGenerationSubsystem* Get();
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;

	UPROPERTY()
	TObjectPtr<UDMCMeshGenerationManager> GenerationManager = nullptr;
	
protected:
	UE_API virtual void OnShutdown();

private:
	static UE_API bool bIsShuttingDown;
};
	
#undef UE_API
