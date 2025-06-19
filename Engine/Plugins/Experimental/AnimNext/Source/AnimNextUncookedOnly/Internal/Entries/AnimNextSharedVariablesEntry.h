// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnimNextRigVMAssetEntry.h"
#include "Param/ParamType.h"
#include "AnimNextSharedVariablesEntry.generated.h"

class UAnimNextSharedVariables;
class UAnimNextRigVMAssetEditorData;
class UAssetDefinition_AnimNextSharedVariablesEntry;

namespace UE::AnimNext::Editor
{
	class FVariablesOutlinerHierarchy;
	struct FVariablesOutlinerStructSharedVariablesItem;
	class SVariablesOutlinerStructSharedVariablesLabel;
	class SVariablesOutlinerValue;
	class FVariableProxyCustomization;
	class SAddVariablesDialog;
	class SVariableOverride;
	class FVariablesOutlinerMode;
	class SVariablesOutliner;
}

namespace UE::AnimNext::UncookedOnly
{
	struct FUtils;
}


UENUM()
enum class EAnimNextSharedVariablesType : uint8
{
	Asset,
	Struct
};

UCLASS(MinimalAPI, Category = "Shared Variables", DisplayName = "Shared Variables")
class UAnimNextSharedVariablesEntry : public UAnimNextRigVMAssetEntry
{
	GENERATED_BODY()

	friend class UAnimNextRigVMAssetEditorData;
	friend class UAssetDefinition_AnimNextSharedVariablesEntry;
	friend class UE::AnimNext::Editor::FVariablesOutlinerHierarchy;
	friend struct UE::AnimNext::Editor::FVariablesOutlinerStructSharedVariablesItem;
	friend struct UE::AnimNext::UncookedOnly::FUtils;
	friend class UE::AnimNext::Editor::SVariablesOutlinerStructSharedVariablesLabel;
	friend class UE::AnimNext::Editor::SVariablesOutlinerValue;
	friend class UE::AnimNext::Editor::FVariableProxyCustomization;
	friend class UE::AnimNext::Editor::SAddVariablesDialog;
	friend class UE::AnimNext::Editor::SVariableOverride;
	friend class UE::AnimNext::Editor::SVariablesOutliner;
	friend UE::AnimNext::Editor::FVariablesOutlinerMode;
	friend class UAnimNextAssetFindReplaceVariables;

	// UAnimNextRigVMAssetEntry interface
	virtual void Initialize(UAnimNextRigVMAssetEditorData* InEditorData) override;
	virtual FName GetEntryName() const override;
	virtual void SetEntryName(FName InName, bool bSetupUndoRedo = true) override {}
	virtual FText GetDisplayName() const override;
	virtual FText GetDisplayNameTooltip() const override;

	// Get the type of this shared variables entry
	EAnimNextSharedVariablesType GetType() const
	{
		return Type;
	}

	// Set this entry to use an asset (rather than a struct)
	ANIMNEXTUNCOOKEDONLY_API void SetAsset(const UAnimNextSharedVariables* InAsset, bool bSetupUndoRedo = true);

	// Get the asset that this entry represents. If this entry uses a struct, this call will return nullptr
	ANIMNEXTUNCOOKEDONLY_API const UAnimNextSharedVariables* GetAsset() const;

	// Get the path to the asset/struct path that this entry represents, if any
	ANIMNEXTUNCOOKEDONLY_API FSoftObjectPath GetObjectPath() const;

	// Set this entry to use a struct (rather than an asset)
	ANIMNEXTUNCOOKEDONLY_API void SetStruct(const UScriptStruct* InStruct, bool bSetupUndoRedo = true);

	// Get the struct that this entry represents. If this entry uses an asset, this call will return nullptr
	ANIMNEXTUNCOOKEDONLY_API const UScriptStruct* GetStruct() const;

	// Recompiles this asset when the linked asset is modified
	void HandleAssetModified(UAnimNextRigVMAssetEditorData* InEditorData, EAnimNextEditorDataNotifType InType, UObject* InSubject);

#if WITH_LIVE_CODING
	// Recompiles this asset when live coding is run (potentially modifying the struct we reference)
	void HandlePatchComplete();
#endif

	/** The asset whose variables we share */
	UPROPERTY(VisibleAnywhere, Category = "Asset")
	TObjectPtr<const UAnimNextSharedVariables> Asset;

	/** Soft reference to the asset/struct for error reporting */
	UPROPERTY()
	FSoftObjectPath ObjectPath;

	/** The struct whose variables we use */
	UPROPERTY(VisibleAnywhere, Category = "Asset")
	TObjectPtr<const UScriptStruct> Struct;

	UPROPERTY()
	EAnimNextSharedVariablesType Type;
};
