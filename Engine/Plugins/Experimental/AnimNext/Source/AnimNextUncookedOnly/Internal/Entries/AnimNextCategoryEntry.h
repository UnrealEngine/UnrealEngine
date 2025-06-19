// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnimNextRigVMAssetEntry.h"

#include "AnimNextCategoryEntry.generated.h"

namespace UE::AnimNext::Editor
{
struct FVariablesOutlinerCategoryItem;
class FVariablesOutlinerHierarchy;
}

UCLASS(MinimalAPI, DisplayName = "Category")
class UAnimNextCategoryEntry : public UAnimNextRigVMAssetEntry
{
	GENERATED_BODY()

	friend class UAnimNextRigVMAssetEditorData;
	friend UE::AnimNext::Editor::FVariablesOutlinerCategoryItem;
	friend UE::AnimNext::Editor::FVariablesOutlinerHierarchy;

	// UAnimNextRigVMAssetEntry interface
	virtual void Initialize(UAnimNextRigVMAssetEditorData* InEditorData) override;	
	virtual FName GetEntryName() const override { return CategoryName; }
	virtual void SetEntryName(FName InName, bool bSetupUndoRedo = true) override;

protected:
	UPROPERTY(VisibleAnywhere, Category = "Category")
	FName CategoryName;
};