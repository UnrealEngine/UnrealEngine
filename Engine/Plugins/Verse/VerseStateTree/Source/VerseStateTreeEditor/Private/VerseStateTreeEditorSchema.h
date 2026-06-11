// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateTreeEditorSchema.h"
#include "VersePropertyBagSchema.h"
#include "VerseStateTreeEditorSchema.generated.h"

namespace UE::VerseStateTree
{
UCLASS(MinimalAPI)
class UEditorSchema : public UStateTreeEditorSchema
{
	GENERATED_BODY()

public:
	virtual TOptional<FString> GetParametersSchemaClass() const override
	{
		return UVersePropertyBagSchema::StaticClass()->GetPathName();
		// return TEXT("/Script/VerseStateTreeEditor.PropertyBagSchema");
	}
};
}

#undef UE_API
