// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseInteropTypes.h"

UScriptStruct* FVniTypeRegistration::GetBoundScriptStruct() const
{
	UScriptStruct* Result = Cast<UScriptStruct>(BoundType.Get());
	ensureAlwaysMsgf(Result, TEXT("Missing script struct binding for `%s` (did any script fail to compile?). Unsafe to instantiate without the struct from script."), TypeDesc.UEName);
	return Result;
}

UClass* FVniTypeRegistration::GetBoundClass() const
{
	UClass* Result = Cast<UClass>(BoundType.Get());
	ensureAlwaysMsgf(Result, TEXT("Missing script class binding for `%s` (did any script fail to compile?). Unsafe to instantiate without the class from script."), TypeDesc.UEName);
	return Result;
}

UEnum* FVniTypeRegistration::GetBoundEnum() const
{
	UEnum* Result = Cast<UEnum>(BoundType.Get());
	ensureAlwaysMsgf(Result, TEXT("Missing script enum binding for `%s` (did any script fail to compile?). Unsafe to instantiate without the enum from script."), TypeDesc.UEName);
	return Result;
}

#if WITH_VERSE_BPVM || defined(__INTELLISENSE__)
/** Ensures if the associated runtime is not linked -- for catching unsafe execution at VM entry points. */
UObject* FVniTypeRegistration::SafeContext(UObject* TargetObj) const
{
	if (!TargetObj)
	{
		return nullptr;
	}
	const FName& ContextName = TargetObj->GetFName();
	if (!ensureAlwaysMsgf(BoundRuntime.IsValid(), TEXT("Script runtime is unbound for '%s' (did any script fail to compile or did you invoke %s::StaticClass before it was compiled?) -- it's unsafe to execute script without a fully linked runtime."), *ContextName.ToString(), *ContextName.ToString()))
	{
		return nullptr;
	}
	bool bIsSafeToExecute = IsSafeToExecute();
#if WITH_EDITOR
	ensureAlwaysMsgf(bIsSafeToExecute, TEXT("Script linking is incomplete (is it stuck unable to resolve?) -- unsafe to execute into script. As a workaround, you can try running the `sol.ForceLink` command."));
#else 
	ensureAlwaysMsgf(bIsSafeToExecute, TEXT("Script linking is incomplete (is it stuck unable to resolve?) -- unsafe to execute into script."));
#endif
	if (!bIsSafeToExecute)
	{
		return nullptr;
	}
	return TargetObj;
}
#endif // WITH_VERSE_BPVM || defined(__INTELLISENSE__)
