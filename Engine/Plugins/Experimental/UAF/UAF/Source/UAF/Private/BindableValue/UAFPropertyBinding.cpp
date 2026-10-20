// Copyright Epic Games, Inc. All Rights Reserved.

#include "BindableValue/UAFPropertyBinding.h"

#include "UObject/PropertyPortFlags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFPropertyBinding)

#if WITH_EDITORONLY_DATA
void FUAFPropertyBinding::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading())
	{
		UpgradeDeprecatedFunction();
	}
}

bool FUAFPropertyBinding::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	// Skip the native callback to avoid recursion.
	const TCHAR* Result = StaticStruct()->ImportText(Buffer, this, Parent, PortFlags | PPF_UseDeprecatedProperties, ErrorText, StaticStruct()->GetName(), /*bAllowNativeOverride*/ false);
	if (Result == nullptr)
	{
		return false;
	}

	Buffer = Result;
	UpgradeDeprecatedFunction();
	return true;
}

void FUAFPropertyBinding::UpgradeDeprecatedFunction()
{
	if (!SourceFunction_DEPRECATED.IsNone())
	{
		FunctionCall = FUAFFunctionCall(SourceFunction_DEPRECATED);
		SourceFunction_DEPRECATED.Reset();
	}
}
#endif
