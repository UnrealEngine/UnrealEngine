// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseStateTreeSchema.h"

#include "VerseStateTreeTaskFunction.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseStateTreeSchema)

namespace UE::VerseStateTree
{

bool USchema::IsStructAllowed(const UScriptStruct* InScriptStruct) const
{
	return InScriptStruct->IsChildOf(FTaskFunction::StaticStruct());
}

} // namespace
