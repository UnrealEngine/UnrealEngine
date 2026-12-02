// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateTreeEditorSchema.h"

#include "UAFStateTreeEditorSchema.generated.h"

UCLASS(MinimalAPI)
class UUAFStateTreeEditorSchema : public UStateTreeEditorSchema
{
	GENERATED_BODY()

	virtual EStateTreeTransitionEditingRules GetTransitionEditingRules(TNotNull<UStateTreeEditorData*> StateTree) const override
	{
		return EStateTreeTransitionEditingRules::AllowReactivation;
	}

	/** Adds the execution runtime data that a node declares but its editor node lacks, such as a task that gained it after the asset was saved. */
	virtual void PreValidate(TNotNull<UStateTree*> StateTree) override;
};
