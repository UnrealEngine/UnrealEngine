// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "MetaHumanCharacterEditorSubTools.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "Tools/MetaHumanCharacterEditorBodyEditingTools.h"
#include "BaseTools/MeshSurfacePointTool.h"

#include "MetaHumanCharacterEditorMeshImportTool.generated.h"

class AInternalToolFrameworkActor;
class UDynamicMeshComponent;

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
	// Static/skeletal mesh used as source for mesh/skeleton.
	UPROPERTY(EditAnywhere, Category = "Import Meshes", meta = (AllowedClasses = "/Script/Engine.StaticMesh, /Script/Engine.SkeletalMesh"))
	TSoftObjectPtr<UObject> Mesh;

	UPROPERTY(EditAnywhere, Category = "Visualization")
	FVector MeshOffset = {-100.0, 0.0, 0.0};

public:
	void StartMeshConform();

	bool CanStartMeshConform() const;
	
	void OnAsyncConformComplete(bool bInSuccess);
	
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
	// virtual void OnTick(float InDeltaTime) override;
	//
	// virtual bool HitTest(const FRay& InRay, FHitResult& OutHit) override;
	// virtual void OnClickPress(const FInputDeviceRay& InClickPos) override;
	// virtual void OnClickDrag(const FInputDeviceRay& InDragPos) override;
	// virtual void OnBeginDrag(const FRay& InRay) override;
	// virtual void OnUpdateDrag(const FRay& InRay) override;
	// virtual void OnEndDrag(const FRay& InRay) override;

	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	virtual bool CanAccept() const override { return true; }
	//~End UMeshSurfacePointTool interface

	virtual void OnPropertyModified(UObject* InPropertySet, FProperty* InProperty) override;
	UMetaHumanCharacterEditorMeshImportToolProperties* GetMeshImportProperties() const { return MeshImportProperties; }

private:
	void OnSourceMeshChange();
	void UpdateMeshLocationFromOffset() const;

private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorMeshImportToolProperties> MeshImportProperties;

	UPROPERTY()
	TObjectPtr<AInternalToolFrameworkActor> PreviewMeshActor = nullptr;

	UPROPERTY()
	TObjectPtr<UDynamicMeshComponent> DynamicMeshComponent = nullptr;
	
	FDelegateHandle OnAsyncConformCompleteDelegateHandle;
};