// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterEditorMeshTargetHitResult.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Materials/MaterialInstanceDynamic.h"

#include "MetaHumanCharacterEditorMeshImportTargetScene.generated.h"

class AInternalToolFrameworkActor;
class UDynamicMeshComponent;
class UMetaHumanCharacter;
namespace UE::Geometry{class FDynamicMesh3;}

UCLASS()
class UMetaHumanCharacterEditorMeshImportTargetScene : public UObject
{
	GENERATED_BODY()

public:
	void Initialize(TObjectPtr<UMetaHumanCharacter> InMetaHumanCharacter, UWorld* InWorld);
	void Shutdown();
	
	void BuildCharacterDynamicMeshes(const TArray<FVector3f>& InBodyVertices, const TArray<FVector3f>& InFaceVertices, bool bShowCharacterMesh);
	bool BuildTargetDynamicMeshes(UObject* InCombinedMesh, const FVector& InLocation, bool bSetTranslucentMaterial);
	bool BuildTargetDynamicMeshes(UObject* InBodyMesh, UObject* InHeadMesh, const FVector& InLocation, bool bSetTranslucentMaterial);
	
	void SetTargetTranslucentMaterial();
	void SetMaterialTranslucency(float InTranslucency);
	void SetMaterialColor(FLinearColor InColor);
	void SetTargetMaterialFromMesh(UObject* InMesh);
	void SetTargetMaterialsFromMeshes(UObject* InBodyMesh, UObject* InHeadMesh);
	void SetMeshOverlay(bool bShouldOverlay);
	
	bool HitTestMesh(const FRay& InRay, bool bInTestTarget, bool bInTestCharacter, bool bSelectVertexId, FMetaHumanTargetHitResult& OutHitResult);
	
	void SetMeshLocation(const FVector& InLocation);
	void SetMeshTransform(const FTransform& InTransform);
	
	bool IsUsingCharacterParts() const;	
	const FTransform& GetBodyComponentTransform() const;
	const FTransform& GetHeadComponentTransform() const;

	FBox GetTargetMeshBounds() const;
    UDynamicMeshComponent* GetHeadDynamicMeshComponent() const { return HeadDynamicMeshComponent; }
    UDynamicMeshComponent* GetBodyDynamicMeshComponent() const { return BodyDynamicMeshComponent; }

	UPROPERTY()
	TObjectPtr<AInternalToolFrameworkActor> PreviewMeshActor;


	UPROPERTY()
	TObjectPtr<UMetaHumanCharacter> MetaHumanCharacter;
	
	UPROPERTY()
	TObjectPtr<UMaterialInterface> ImportMeshFaceMaterial;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> ImportMeshBodyMaterial;
	
	UPROPERTY()
	TObjectPtr<UMaterialInterface> CharacterGuideMaterial;
	
private:
	UPROPERTY()
	TObjectPtr<UDynamicMeshComponent> BodyDynamicMeshComponent;
	
	UPROPERTY()
	TObjectPtr<UDynamicMeshComponent> HeadDynamicMeshComponent;
	
	UPROPERTY()
	TObjectPtr<UDynamicMeshComponent> DebugBodyModelDynamicMeshComponent;
	
	bool bUsingCharacterParts = false;
	TUniquePtr<UE::Geometry::FDynamicMesh3> CharacterBodyDynamicMesh;
	TUniquePtr<UE::Geometry::FDynamicMesh3> CharacterHeadDynamicMesh;
	
	TUniquePtr<UE::Geometry::FDynamicMeshAABBTree3> TargetBodyMeshAABBTree;
	TUniquePtr<UE::Geometry::FDynamicMeshAABBTree3> TargetHeadMeshAABBTree;
	TUniquePtr<UE::Geometry::FDynamicMeshAABBTree3> CharacterBodyAABBTree;
	TUniquePtr<UE::Geometry::FDynamicMeshAABBTree3> CharacterHeadAABBTree;
};