// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnimNextExecuteContext.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "AnimNextSharedVariables_EditorData.generated.h"

class UAnimNextSharedVariablesFactory;

namespace UE::AnimNext::UncookedOnly
{
	struct FUtils;
}

/** Editor data for AnimNext data interfaces */
UCLASS()
class ANIMNEXTUNCOOKEDONLY_API UAnimNextSharedVariables_EditorData : public UAnimNextRigVMAssetEditorData
{
	GENERATED_BODY()

protected:
	// UAnimNextRigVMAssetEditorData interface
	virtual UScriptStruct* GetExecuteContextStruct() const override { return FAnimNextExecuteContext::StaticStruct(); }
	virtual TConstArrayView<TSubclassOf<UAnimNextRigVMAssetEntry>> GetEntryClasses() const override;
	virtual void CustomizeNewAssetEntry(UAnimNextRigVMAssetEntry* InNewEntry) const override;

	friend class UAnimNextSharedVariablesFactory;
	friend UE::AnimNext::UncookedOnly::FUtils;
};
