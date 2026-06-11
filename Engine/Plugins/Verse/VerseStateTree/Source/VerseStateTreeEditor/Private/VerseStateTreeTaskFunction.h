// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateTreeTaskBase.h"
#include "VerseStateTreeTaskFunction.generated.h"

namespace UE::VerseStateTree
{

USTRUCT()
struct FTaskFunctionInstanceData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Param", meta=(FixedLayout))
	FInstancedPropertyBag FunctionParam;
};

/**
 * Wrapper for verse based Tasks.
 */
USTRUCT()
struct FTaskFunction : public FStateTreeTaskBase
{
	GENERATED_BODY()

	using FInstanceDataType = FTaskFunctionInstanceData;

	virtual const UStruct* GetInstanceDataType() const override
	{
		return FInstanceDataType::StaticStruct();
	};

	UFunction* FindFunction() const;
	void SetFunction(const UFunction* Function);

#if WITH_EDITOR
	//UE_API virtual FText GetDescription(const FGuid& ID, FStateTreeDataView InstanceDataView, const IStateTreeBindingLookup& BindingLookup, EStateTreeNodeFormatting Formatting = EStateTreeNodeFormatting::Text) const override;
	//UE_API virtual FName GetIconName() const override;
	//UE_API virtual FColor GetIconColor() const override;
#endif	

	UPROPERTY()
	FTopLevelAssetPath FunctionOwner;
	UPROPERTY()
	FName FunctionName;
};

} // namespace
