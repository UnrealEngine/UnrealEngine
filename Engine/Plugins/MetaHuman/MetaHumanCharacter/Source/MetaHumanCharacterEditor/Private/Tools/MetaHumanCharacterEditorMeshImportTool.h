// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "MetaHumanCharacterEditorSubTools.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "Tools/MetaHumanCharacterEditorBodyEditingTools.h"
#include "Tools/MetaHumanCharacterEditorMeshEditingTools.h"
#include "Tools/MetaHumanCharacterEditorMeshTarget3DKeyPointMechanic.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"

#include "MetaHumanCharacterEditorMeshImportTool.generated.h"

class AInternalToolFrameworkActor;
class UDynamicMeshComponent;
namespace UE::Geometry{class FDynamicMesh3;}

UCLASS()
class UMetaHumanCharacterEditorMeshImportToolBuilder : public UMetaHumanCharacterEditorToolWithToolTargetsBuilder
{
	GENERATED_BODY()

public:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& InSceneState) const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface

protected:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface
};

UCLASS()
class UMetaHumanCharacterEditorMeshImportToolProperties : public UInteractiveToolPropertySet, public FMetaHumanCharacterClothVisibilityBase
{
	GENERATED_BODY()

public:
	// Static/skeletal mesh used as target for mesh/skeleton.
	UPROPERTY(EditAnywhere, Category = "Import Meshes", meta = (AllowedClasses = "/Script/Engine.StaticMesh, /Script/Engine.SkeletalMesh"))
	TSoftObjectPtr<UObject> Mesh;

	UPROPERTY(EditAnywhere, Category = "Visualization")
	FVector MeshOffset = {-100.0, 0.0, 0.0};

	UPROPERTY(EditAnywhere, Category = "Visualization", meta = (UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0"))
	float MeshTranslucency = 0.0f;

public:
	void StartMeshConform();

	bool CanStartMeshConform() const;
	
	void OnAsyncConformComplete(bool bInSuccess);
	
	TMap<int32, FVector3f> GetKeyPointCorrespondencesFromCharacter() const;
	
private:
	bool GetErrorMessageText(EImportErrorCode InErrorCode, FText& OutErrorMessage) const;
	void DisplayError(const FText& InErrorMessage) const;
};
	

UCLASS()
class UMetaHumanCharacterEditorMeshImportTool : public UMeshSurfacePointTool
{
	GENERATED_BODY()

public:
	//~Begin UMeshSurfacePointTool interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType InShutdownType) override;
	
	virtual bool HitTest(const FRay& InRay, FHitResult& OutHit) override;
	virtual void OnBeginDrag(const FRay& InRay) override;
	virtual void OnUpdateDrag(const FRay& InRay) override;
	virtual void OnEndDrag(const FRay& InRay) override;


	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	virtual bool CanAccept() const override { return true; }
	//~End UMeshSurfacePointTool interface

	virtual void OnPropertyModified(UObject* InPropertySet, FProperty* InProperty) override;
	UMetaHumanCharacterEditorMeshImportToolProperties* GetMeshImportProperties() const { return MeshImportProperties; }
	
protected:
	virtual void OnTick(float InDeltaTime) override;
	virtual void Render(IToolsContextRenderAPI* InRenderAPI) override;
	virtual void DrawHUD(FCanvas* InCanvas, IToolsContextRenderAPI* InRenderAPI) override;
	
private:
	void OnTargetMeshChange();
	void OnTargetMeshTranslucencyChanged();
	void UpdateMeshLocationFromOffset() const;
	void OnCharacterStateChanged();
	void Initialize3DKeyPoints();
	
	bool HitTestMesh(const FRay& InRay, bool bInTestTarget, bool bInTestCharacter, FMetaHumanTargetHitResult& OutHitResult);
	
	void RebuildCharacterDynamicMeshes(const TArray<FVector3f>& InBodyVertices, const TArray<FVector3f>& InFaceVertices);
	
private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorMeshImportToolProperties> MeshImportProperties;
	
	UPROPERTY()
	TObjectPtr<UMeshTarget3DKeyPointMechanic> KeyPointsMechanic3D;

	UPROPERTY()
	TObjectPtr<AInternalToolFrameworkActor> PreviewMeshActor = nullptr;

	UPROPERTY()
	TObjectPtr<UDynamicMeshComponent> DynamicMeshComponent = nullptr;
	
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacter> MetaHumanCharacter = nullptr;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> ImportMeshMaterial = nullptr;
	
	TUniquePtr<UE::Geometry::FDynamicMesh3> CharacterBodyDynamicMesh;
	TUniquePtr<UE::Geometry::FDynamicMesh3> CharacterFaceDynamicMesh;
	
	TUniquePtr<UE::Geometry::FDynamicMeshAABBTree3> TargetMeshAABBTree;
	TUniquePtr<UE::Geometry::FDynamicMeshAABBTree3> CharacterBodyAABBTree;
	TUniquePtr<UE::Geometry::FDynamicMeshAABBTree3> CharacterFaceAABBTree;
	
	FDelegateHandle OnAsyncConformIterationDelegateHandle;
	FDelegateHandle OnAsyncConformCompleteDelegateHandle;
	FDelegateHandle OnBodyStateChangedDelegateHandle;
	
	FMetaHumanTargetHitResult LastHitResult;
};