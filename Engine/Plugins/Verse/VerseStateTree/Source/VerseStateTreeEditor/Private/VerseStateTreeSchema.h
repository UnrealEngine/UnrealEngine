// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateTreeSchema.h"
#include "StateTreeTypes.h"
#include "VerseStateTreeSchema.generated.h"

namespace UE::VerseStateTree
{
	
UCLASS(MinimalAPI, DisplayName="Verse State Tree Schema")
class USchema : public UStateTreeSchema
{
	GENERATED_BODY()

public:
	virtual bool IsStructAllowed(const UScriptStruct* InScriptStruct) const override;

	virtual bool IsStateSelectionAllowed(EStateTreeStateSelectionBehavior InBehavior) const override
	{
		return InBehavior == EStateTreeStateSelectionBehavior::TrySelectChildrenInOrder;
	}

	virtual bool IsStateTypeAllowed(EStateTreeStateType InStateType) const override
	{
		return InStateType == EStateTreeStateType::State;
	}

	UPROPERTY(EditAnywhere, Category="Verse")
	TArray<FString> ExtraUsing;

#if WITH_EDITOR
	virtual bool AllowUtilityConsiderations() const
	{
		return false;
	}

	virtual bool AllowEvaluators() const
	{
		return false;
	}

	virtual bool AllowTasksCompletion() const
	{
		return false;
	}
#endif
};

} // namespace
