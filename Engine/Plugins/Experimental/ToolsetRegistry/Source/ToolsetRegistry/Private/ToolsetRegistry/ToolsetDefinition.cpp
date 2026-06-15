// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolsetDefinition.h"
#include "ToolsetRegistry/Module.h"

#if WITH_EDITOR
TValueOrError<bool, FString>
UToolsetDefinition::IsFunctionAICallable(const TObjectPtr<const UFunction>& Function)
{
	check(Function);

	static const FName AIIgnoreName(TEXT("AIIgnore"));
	if (Function->HasMetaData(AIIgnoreName))
	{
		return MakeValue<bool>(false);
	}

	if (!Function->HasAllFunctionFlags(FUNC_Static))
	{
		return MakeError<FString>(TEXT("is not static"));
	}

	static const FName AICallableName(TEXT("AICallable"));
	if (!Function->HasMetaData(AICallableName) && !IsFunctionAIRuntimeCallable(Function))
	{
		return MakeError<FString>(TEXT("is not AICallable or AIRuntimeCallable"));
	}
	return MakeValue<bool>(true);
}

bool UToolsetDefinition::IsFunctionAIRuntimeCallable(const TObjectPtr<const UFunction>& Function)
{
	check(Function);
	static const FName AIRuntimeCallableName(TEXT("AIRuntimeCallable"));
	return Function->HasMetaData(AIRuntimeCallableName);
}
#endif
