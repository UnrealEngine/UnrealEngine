// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "MetaHumanCharacterEditorSubTools.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "Tools/MetaHumanCharacterEditorBodyEditingTools.h"
#include "Tools/MetaHumanCharacterEditorMeshEditingTools.h"
#include "Tools/MetaHumanCharacterEditorMeshTarget3DKeyPointMechanic.h"
#include "Tools/MetaHumanCharacterEditorMeshTargetContourMechanic.h"
#include "MetaHumanCharacterEditorMeshImportTargetScene.h"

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
	UPROPERTY(EditAnywhere, Category = "Import Meshes")
	bool bUseCharacterParts = false;
	
	// Static/skeletal mesh used as target for mesh/skeleton.
	UPROPERTY(EditAnywhere, Category = "Import Meshes", meta = (AllowedClasses = "/Script/Engine.StaticMesh, /Script/Engine.SkeletalMesh", EditCondition = "bUseCharacterParts==false", EditConditionHides))
	TSoftObjectPtr<UObject> CombinedMesh;
	
	UPROPERTY(EditAnywhere, Category = "Import Meshes", meta = (AllowedClasses = "/Script/Engine.StaticMesh, /Script/Engine.SkeletalMesh", EditCondition = "bUseCharacterParts==true", EditConditionHides))
	TSoftObjectPtr<UObject> BodyMesh;
	
	UPROPERTY(EditAnywhere, Category = "Import Meshes", meta = (AllowedClasses = "/Script/Engine.StaticMesh, /Script/Engine.SkeletalMesh", EditCondition = "bUseCharacterParts==true", EditConditionHides))
	TSoftObjectPtr<UObject> HeadMesh;

	UPROPERTY(EditAnywhere, Category = "Visualization")
	FVector MeshOffset = {0.0, 0.0, 0.0};

	UPROPERTY(EditAnywhere, Category = "Visualization")
	bool bUseTranslucencyMaterial = false;
	
	UPROPERTY(EditAnywhere, Category = "Visualization", meta = (UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0", EditCondition = "bUseTranslucencyMaterial==true", EditConditionHides))
	float MeshTranslucency = 0.0f;

public:
	void StartMeshConform();
	bool CanStartMeshConform() const;
	
	void OnAsyncConformComplete(bool bInSuccess);
	
	TMap<int32, FVector3f> GetKeyPointCorrespondencesFromCharacter() const;
	
	FMetaHumanCharacterTargetMeshKey GetTargetMeshKey() const;
	
	void TrackFace();
	bool CanTrackFace() const;
	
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
	void UpdateMeshLocationFromOffset() const;
	void OnCharacterStateChanged();
	void Initialize3DKeyPoints();

private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorMeshImportToolProperties> MeshImportProperties;
	
	UPROPERTY()
	TObjectPtr<UMeshTarget3DKeyPointMechanic> KeyPointsMechanic3D;
	
	UPROPERTY()
	TObjectPtr<UMeshTargetContourMechanic> ContourMechanic;
	
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorMeshImportTargetScene> MeshTargetScene;

	UPROPERTY()
	TObjectPtr<UMetaHumanCharacter> MetaHumanCharacter = nullptr;

	FDelegateHandle OnAsyncConformIterationDelegateHandle;
	FDelegateHandle OnAsyncConformCompleteDelegateHandle;
	FDelegateHandle OnBodyStateChangedDelegateHandle;
	
	FMetaHumanTargetHitResult LastHitResult;

	friend class UMetaHumanCharacterEditorMeshImportToolProperties;
};