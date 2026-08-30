// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolsetDefinition.h"
#include "ToolsetRegistry/Module.h"

#if WITH_METADATA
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

EToolAccessMode UToolsetDefinition::GetFunctionAccessMode(const TObjectPtr<const UFunction>& Function)
{
	check(Function);
	static const FName AIAccessModeName(TEXT("AIAccessMode"));
	if (!Function->HasMetaData(AIAccessModeName))
	{
		return EToolAccessMode::Execute;
	}

	const FString Value = Function->GetMetaData(AIAccessModeName);
	const TOptional<EToolAccessMode> Mode = UE::ToolsetRegistry::ParseAccessMode(Value);
	if (!Mode.IsSet())
	{
		UE_LOGF(LogToolsetRegistry, Warning,
			"UFunction '%ls' has meta=(AIAccessMode=\"%ls\") which is not one of "
			"Read/Write/Execute; defaulting to Execute.",
			*Function->GetPathName(), *Value);
		return EToolAccessMode::Execute;
	}
	return Mode.GetValue();
}
#endif
