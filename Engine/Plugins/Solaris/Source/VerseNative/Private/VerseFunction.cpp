// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseFunction.h"
#include "Misc/StringBuilder.h"
#include "uLang/Common/Text/CppMangling.h"
#include "ULangUEUtils.h"
#include "VerseVM/VVMObjectPrinting.h"
#include "VerseVM/VVMVerseFunction.h"
#include "VerseVM/VVMValuePrinting.h"

#if WITH_VERSE_BPVM

FVerseFunction::FVerseFunction(verse::FExecutionContext ExecContext, UObject* InContext, FUtf8StringView DecoratedFunctionName)
	: FVerseFunction(InContext, FULangConversionUtils::ULangStrToFName(uLang::CppMangling::Mangle(FULangConversionUtils::FUtf8StringViewToULangStringView(DecoratedFunctionName))))
{
}

void FVerseFunction::AppendDiagnosticString(FUtf8StringBuilderBase& Builder, uint32 RecursionDepth) const
{
	if (UObject* Object = GetUObject())
	{
		// Assume that if the object is a CDO, that this is a global function.
		if (!Object->HasAnyFlags(RF_ClassDefaultObject))
		{
			TSet<const void*> VisitedObjects;
			::Verse::AppendToString(Builder, Object, ::Verse::EValueStringFormat::Diagnostic, VisitedObjects, RecursionDepth + 1);
			Builder << UTF8TEXT(".");
		}
	}
	const FName MangledFunctionName = GetFunctionName();
	const FUtf8String DemangledFunctionName = FULangConversionUtils::ULangStrToFUtf8String(uLang::CppMangling::Demangle(FULangConversionUtils::FNameToULangStr(MangledFunctionName)));
	Builder << DemangledFunctionName;
}

#else

bool FVerseFunction::IsValid() const
{
	return Function.Get() && Function->Self.Get();
}

UObject* FVerseFunction::GetUObject() const
{
	V_DIE_UNLESS(Function);
	return Function->Self.Get().AsUObject();
}

bool FVerseFunction::CanBeCalledFromPredicts() const
{
	if (Function)
	{
		if (UObject* AsUObject = Function->Self.Get().ExtractUObject())
		{
			if (UVerseClass* VerseClass = Cast<UVerseClass>(AsUObject->GetClass()))
			{
				return VerseClass->CanMemberFunctionBeCalledFromPredicts(GetUFunctionName());
			}
		}
	}
	return false;
}

#endif
