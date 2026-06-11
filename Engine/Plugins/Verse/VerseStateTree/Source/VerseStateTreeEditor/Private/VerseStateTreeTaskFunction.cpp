// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseStateTreeTaskFunction.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseStateTreeTaskFunction)

namespace UE::VerseStateTree
{

UFunction* FTaskFunction::FindFunction() const
{
	if (!FunctionName.IsNone())
	{
		UObject* Owner = FindObject<UObject>(FunctionOwner);
		if (const UClass* Class = Cast<UClass>(Owner))
		{
			return Class->FindFunctionByName(FunctionName);
		}
	}
	return nullptr;
}

void FTaskFunction::SetFunction(const UFunction* Function)
{
	if (Function)
	{
		FunctionOwner = FTopLevelAssetPath(Function->GetOwnerClass());
		FunctionName = Function->GetFName();
	}
	else
	{
		FunctionOwner = FTopLevelAssetPath();
		FunctionName = FName();
	}
}

} // namespace
