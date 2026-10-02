// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolsetDefinition.h"
#include "ToolsetRegistry/Module.h"

#if WITH_METADATA
namespace UE::ToolsetRegistry
{

TValueOrError<bool, FString> IsFunctionAICallable(const TObjectPtr<const UFunction>& Function)
{
	check(Function);

	static const FName AIIgnoreName(TEXT("AIIgnore"));
	if (Function->HasMetaData(AIIgnoreName))
	{
		return MakeValue<bool>(false);
	}

	if (!Function->HasAllFunctionFlags(FUNC_Static))
	{
		// A non-static tool needs an object to run on, and only a class that opts into instance
		// dispatch has one.
		const UClass* OwnerClass = Function->GetOwnerClass();
		const IToolsetProvider* Definition =
			OwnerClass ? Cast<IToolsetProvider>(OwnerClass->GetDefaultObject()) : nullptr;
		if (!Definition || !Definition->UsesInstanceDispatch())
		{
			return MakeError<FString>(TEXT(
				"is not static on a class that does not opt into instance dispatch "
				"(UsesInstanceDispatch)"));
		}
	}

	if (!IsFunctionMarkedAsTool(Function))
	{
		return MakeError<FString>(TEXT("is not AICallable or AIRuntimeCallable"));
	}
	return MakeValue<bool>(true);
}

bool IsFunctionMarkedAsTool(const TObjectPtr<const UFunction>& Function)
{
	check(Function);
	static const FName AICallableName(TEXT("AICallable"));
	return Function->HasMetaData(AICallableName) || IsFunctionAIRuntimeCallable(Function);
}

bool IsFunctionAIRuntimeCallable(const TObjectPtr<const UFunction>& Function)
{
	check(Function);
	static const FName AIRuntimeCallableName(TEXT("AIRuntimeCallable"));
	return Function->HasMetaData(AIRuntimeCallableName);
}

EToolAccessMode GetFunctionAccessMode(const TObjectPtr<const UFunction>& Function)
{
	check(Function);
	static const FName AIAccessModeName(TEXT("AIAccessMode"));
	if (!Function->HasMetaData(AIAccessModeName))
	{
		return EToolAccessMode::Execute;
	}

	const FString Value = Function->GetMetaData(AIAccessModeName);
	const TOptional<EToolAccessMode> Mode = ParseAccessMode(Value);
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

}

// Qualified on purpose: unqualified names would resolve back to these same statics.
TValueOrError<bool, FString> UToolsetDefinition::IsFunctionAICallable(
	const TObjectPtr<const UFunction>& Function)
{
	return UE::ToolsetRegistry::IsFunctionAICallable(Function);
}

bool UToolsetDefinition::IsFunctionAIRuntimeCallable(const TObjectPtr<const UFunction>& Function)
{
	return UE::ToolsetRegistry::IsFunctionAIRuntimeCallable(Function);
}

EToolAccessMode UToolsetDefinition::GetFunctionAccessMode(
	const TObjectPtr<const UFunction>& Function)
{
	return UE::ToolsetRegistry::GetFunctionAccessMode(Function);
}
#endif
