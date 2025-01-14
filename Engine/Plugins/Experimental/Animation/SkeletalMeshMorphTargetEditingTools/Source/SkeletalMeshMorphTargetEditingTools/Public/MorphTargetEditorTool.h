// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MorphTargetModifier.h"
#include "MeshVertexSculptTool.h"
#include "SkeletalMesh/SkeletalMeshEditionInterface.h"
#include "BaseTools/MultiSelectionMeshEditingTool.h"

#include "MorphTargetEditorTool.generated.h"

UENUM()
enum class EMorphTargetEditorOperation
{
	Add,  // Adds New MorphTarget
	Edit, // Edit existing MorphTarget
};

UENUM()
enum class EMorphTargetManagerToolActions
{
	NoAction,
	Rename,    // Renames MorphTarget with new Name
	Remove,    // Removes existing MorphTarget
	RemoveAll  // Removes all MorphTargets
};
/**
 * MorphTaget Editor Tool Builder
 */
UCLASS()
class SKELETALMESHMORPHTARGETEDITINGTOOLS_API UMorphTargetEditorToolBuilder : public UMeshVertexSculptToolBuilder
{
	GENERATED_BODY()

public:
	virtual UMeshSurfacePointTool* CreateNewTool(const FToolBuilderState& SceneState) const override;
};

/**
* MorphTarget Editor Tool
*/
UCLASS()
class SKELETALMESHMORPHTARGETEDITINGTOOLS_API UMorphTargetEditorTool : 
	public UMeshVertexSculptTool, 
	public ISkeletalMeshEditingInterface
{
	GENERATED_BODY()

public:	
	// UMeshVertexSculptTool overridess
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;

public:
	// modifier functions
	void AddMorphTarget();
	void SetupEditMorphTarget();
	void CommitEditMorphTarget();

	void SetMorphTargetName(FName InName);
protected:

	virtual void CommitResult(UBaseDynamicMeshComponent* Component, bool bModifiedTopology) override;

	// ISkeletalMeshEditionInterface override
	// TODO: add ESkeletalMeshNotifyType::AddMorphTarget
	virtual void HandleSkeletalMeshModified(const TArray<FName>& BoneNames, const ESkeletalMeshNotifyType InNotifyType) override;

	UPROPERTY()
	TObjectPtr<UMorphTargetEditorProperties> Properties;

	UPROPERTY()
	TObjectPtr<UMorphTargetModifier> Modifier;

};

// ---------------------------------------------------------------------------------------------------------------------

/**
* MorphTarget Manager Tool Builder
*/
UCLASS()
class SKELETALMESHMORPHTARGETEDITINGTOOLS_API UMorphTargetManagerToolBuilder : public UMultiSelectionMeshEditingToolBuilder
{
	GENERATED_BODY()

public:
	virtual UMultiSelectionMeshEditingTool* CreateNewTool(const FToolBuilderState& SceneState) const override;
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
};

/**
 * MorphTarget Manager Tool
 */
UCLASS()
class SKELETALMESHMORPHTARGETEDITINGTOOLS_API UMorphTargetManagerTool :
	public UMultiSelectionMeshEditingTool,
	public ISkeletalMeshEditingInterface
{
	GENERATED_BODY()

public:

	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void OnTick(float DeltaTime) override;

	virtual bool HasCancel() const override { return false; }
	virtual bool HasAccept() const override { return false; }
	virtual bool CanAccept() const override { return false; }

	void RequestAction(const EMorphTargetManagerToolActions& ActionType);

protected:

	EMorphTargetManagerToolActions PendingAction = EMorphTargetManagerToolActions::NoAction;

	// Modifier functions
	void RenameMorphTarget();
	void RemoveMorphTarget();
	void RemoveAllMorphTargets();

	// ISkeletalMeshEditionInterface overrides
	// TODO: Add MorphTarget Notifiers
	virtual void HandleSkeletalMeshModified(const TArray<FName>& BoneNames, const ESkeletalMeshNotifyType InNotifyType) override;

	UPROPERTY()
	TObjectPtr<UMorphTargetModifier> Modifier;
	
	UPROPERTY()
	TObjectPtr<UMorphTargetManagerProperties> Properties;
};

// ---------------------------------------------------------------------------------------
//									PROPERTIES
// ---------------------------------------------------------------------------------------

UCLASS()
class SKELETALMESHMORPHTARGETEDITINGTOOLS_API UMorphTargetEditorProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()
public:

	UPROPERTY(EditAnywhere, Category = "MorphTarget")
	EMorphTargetEditorOperation Operation;

	UPROPERTY(EditAnywhere, Category = "MorphTarget", meta = (DisplayName = "Name", EditCondition = "Operation == EMorphTargetEditorOperation::Add", EditConditionHides))
	FName NewMorphTargetName;
	
	UPROPERTY(EditAnywhere, Category = "MorphTarget", meta = (GetOptions = GetMorphTargetNames, NoResetToDefault, DisplayName = "Name", EditCondition = "Operation == EMorphTargetEditorOperation::Edit", EditConditionHides))
	FName EditMorphTargetName;

	UPROPERTY(EditAnywhere, Category = "MorphTarget", meta = (DisplayName = "Weight", EditCondition = "Operation == EMorphTargetEditorOperation::Edit", EditConditionHides, ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float EditMorphTargetWeight = 1.f;

	TWeakObjectPtr<UMorphTargetEditorTool> ParentTool;

	void Initialize(UMorphTargetEditorTool* ParentToolIn);

	UFUNCTION()
	TArray<FName> GetMorphTargetNames();

	UPROPERTY()
	TArray<FName> MorphTargetNames;

	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& Event) override;
	
	UPROPERTY()
    TObjectPtr<UPreviewMesh> MorphTargetPreviewMesh = nullptr;
    UPROPERTY()
    TObjectPtr<UToolTarget> MorphTargetTarget = nullptr;
};

UCLASS()
class SKELETALMESHMORPHTARGETEDITINGTOOLS_API UMorphTargetManagerProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	TWeakObjectPtr<UMorphTargetManagerTool> ParentTool;

	void Initialize(UMorphTargetManagerTool* ParentToolIn);
	void PostAction(const EMorphTargetManagerToolActions& Action);

	UPROPERTY(EditAnywhere, Category = "RenameMorphTarget", meta = (GetOptions = GetMorphTargetNames, NoResetToDefault, DisplayName="OldName"))
	FName RenameOldName;

	UPROPERTY(EditAnywhere, Category = "RenameMorphTarget", meta = (DisplayName = "NewName"))
	FName RenameNewName;

	UPROPERTY(EditAnywhere, Category = "RemoveMorphTarget", meta = (GetOptions = GetMorphTargetNames, NoResetToDefault, DisplayName = "Name"))
	FName RemoveName;

	UFUNCTION()
	TArray<FName> GetMorphTargetNames();

	UPROPERTY()
	TArray<FName> MorphTargetNames;

	UFUNCTION(CallInEditor, Category = "RenameMorphTarget")
	void RenameMorphTarget()
	{
		PostAction(EMorphTargetManagerToolActions::Rename);
	}

	UFUNCTION(CallInEditor, Category = "RemoveMorphTarget")
	void RemoveMorphTarget()
	{
		PostAction(EMorphTargetManagerToolActions::Remove);
	}

	UFUNCTION(CallInEditor, Category = "RemoveAllMorphTargets")
		void RemoveAllMorphTargets()
	{
		PostAction(EMorphTargetManagerToolActions::RemoveAll);
	}
};
