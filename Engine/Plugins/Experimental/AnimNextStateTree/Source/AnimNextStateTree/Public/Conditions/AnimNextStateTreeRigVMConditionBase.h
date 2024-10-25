// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNextStateTreeContext.h"
#include "DataInterface/AnimNextDataInterface.h"
#include "RigVMCore/RigVMExternalVariable.h"
#include "RigVMCore/RigVMGraphFunctionDefinition.h"
#include "RigVMCore/RigVMMemoryStorageStruct.h"
#include "StateTreeConditionBase.h"
#include "StateTreeReference.h"
#include "Templates/SubclassOf.h"

#include "AnimNextStateTreeRigVMConditionBase.generated.h"

class UAnimNextDataInterface;
class UAnimNextDataInterface_EditorData;
class URigVMGraph;

struct FStateTreeExecutionContext;
struct FRigVMClient;

USTRUCT()
struct ANIMNEXTSTATETREE_API FAnimNextStateTreeRigVMConditionInstanceData
{
	GENERATED_BODY()

public:

	/** Per instance copy of ST function arguments we will copy into our RigVM before execution */
	UPROPERTY(EditAnywhere, Category = "Parameter", Meta = (FixedLayout, ShowOnlyInnerProperties))
	FRigVMMemoryStorageStruct ParamData = FRigVMMemoryStorageStruct();

public:

	/** True if VM variables are indexed */
	bool IsIndexCacheInitialized() const;

	/** True if successfully populated index cache from Data Interface, or already populated*/
	bool TryPopulateIndexCache(TObjectPtr<UAnimNextDataInterface> InDataInterface, FName InResultName, FName InFunctionName);

	/** Gets Argument Indexes, you are responsible for checking if initialized first */
	TArrayView<const uint8> GetVMArgumentIndexes() const;

	/** Gets Result Index, you are responsible for checking if initialized first */
	uint8 GetVMResultIndex() const;

protected:

	struct FRigVariableIndexCache
	{
		TArray<uint8, TInlineAllocator<8>> ArgumentIndexes = {};
		uint8 ResultIndex = 0;
		bool bInitialized = false;
	};

	/** Helper struct to store parent RigVM variable indicies, */
	FRigVariableIndexCache VariableIndexCache = FRigVariableIndexCache();
};

/**
 * Wrapper for RigVM based Conditions. 
 */
USTRUCT()
struct ANIMNEXTSTATETREE_API FAnimNextStateTreeRigVMConditionBase : public FStateTreeConditionBase
{
	GENERATED_BODY()

	using FInstanceDataType = FAnimNextStateTreeRigVMConditionInstanceData;

	static const FName InternalEventPrefixName;
	static const FName InternalVariablePrefixName;
	static FName MakeInternalEventName(const FName InName, const FName InFunctionName);
	static FName MakeInternalVariableName(const FName InName, const FName InFunctionName);

public:

	//~ Begin FStateTreeConditionBase Interface
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
	//~ End FStateTreeConditionBase Interface

	//~ Begin FStateTreeNodeBase Interface
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
#if WITH_EDITOR
	virtual FText GetDescription(const FGuid& ID, FStateTreeDataView InstanceDataView, const IStateTreeBindingLookup& BindingLookup, EStateTreeNodeFormatting Formatting = EStateTreeNodeFormatting::Text) const override;
	virtual void PostEditNodeChangeChainProperty(const FPropertyChangedChainEvent& PropertyChangedEvent, FStateTreeDataView InstanceDataView) override;
#endif
	//~ End FStateTreeNodeBase Interface
	
#if WITH_EDITOR
	/** Adds condition graphs to parent StateTree RigVM */
	virtual void GetProgrammaticGraphs(UAnimNextDataInterface_EditorData* EditorData, FRigVMClient& RigVMClient, TArray<URigVMGraph*>& OutGraphs) const;
#endif

public:

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, Category = "Parameter", Meta = (GetOptions = "AnimNextStateTreeUncookedOnly.AnimNextStateTreeFunctionLibraryHelper.GetExposedAnimNextFunctionNames"))
	FName ConditionFunctionName = NAME_None;

	/** Name of the Result of function */
	UPROPERTY()
	FName ResultName = NAME_None;
#endif

	UPROPERTY()
	FRigVMGraphFunctionHeader RigVMFunctionHeader = FRigVMGraphFunctionHeader();

	UPROPERTY()
	FName InternalEventName = NAME_None;

	UPROPERTY()
	FName InternalResultName = NAME_None;

public:
	TStateTreeExternalDataHandle<FAnimNextStateTreeTraitContext> TraitContextHandle;
};