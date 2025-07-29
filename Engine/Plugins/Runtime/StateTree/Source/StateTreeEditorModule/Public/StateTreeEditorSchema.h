// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "StateTreeEditorSchema.generated.h"

#define UE_API STATETREEEDITORMODULE_API

class UStateTree;

/**
 * Schema describing how a StateTree is edited.
 */
UCLASS(MinimalAPI)
class UStateTreeEditorSchema : public UObject
{
	GENERATED_BODY()
	
public:
	/*
	 * Validates and applies the schema restrictions on the StateTree.
	 * Also serves as the "safety net" of fixing up editor data following an editor operation.
	 */
	UE_API virtual void Validate(TNotNull<UStateTree*> StateTree);
};

#undef UE_API
