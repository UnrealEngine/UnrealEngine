// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Verse/VersePathLibrary.h"

#include "Blueprint/BlueprintExceptionInfo.h"
#include "Misc/StringBuilder.h"
#include "UObject/Package.h"
#include "UObject/Script.h"
#include "UObject/Stack.h"
#include "UObject/StructOpsTypeTraits.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VersePathLibrary)

template<>
struct TStructOpsTypeTraits<UE::Core::FVersePath> : public TStructOpsTypeTraitsBase2<UE::Core::FVersePath>
{
	enum
	{
		WithIdenticalViaEquality = true,
		WithExportTextItem = true,
		WithImportTextItem = true,
	};
};
// UE_IMPLEMENT_STRUCT cannot name a type in a namespace, so this is its expansion.
static UScriptStruct::TAutoCppStructOps<UE::Core::FVersePath> VersePath_Ops(FTopLevelAssetPath(TEXT("/Script/CoreUObject"), TEXT("VersePath")));

UScriptStruct* TBaseStructure<UE::Core::FVersePath>::Get()
{
	static UScriptStruct* ScriptStruct = []()
	{
		UScriptStruct* Found = FindObject<UScriptStruct>(FTopLevelAssetPath(TEXT("/Script/CoreUObject"), TEXT("VersePath")));
		checkf(Found, TEXT("Failed to find native struct '/Script/CoreUObject.VersePath'"));
		return Found;
	}();
	return ScriptStruct;
}

namespace UE::VersePathLibrary::Private
{
	/** Raises an error in the script that called the current function, such as a Python exception. */
	void RaiseScriptError(const FText& Message)
	{
#if !(UE_BUILD_TEST || UE_BUILD_SHIPPING) || WITH_EDITOR
		if (FFrame* TopFrame = FFrame::GetThreadLocalTopStackFrame())
		{
			const FBlueprintExceptionInfo ExceptionInfo(EBlueprintExceptionType::UserRaisedError, Message);
			FBlueprintCoreDelegates::ThrowScriptException(TopFrame->Object, *TopFrame, ExceptionInfo);
		}
#endif
	}
}

UE::Core::FVersePath UVersePathLibrary::MakeVersePath(const FString& Path)
{
	UE::Core::FVersePath VersePath;
	FText ErrorMessage;
	if (!Path.IsEmpty() && !UE::Core::FVersePath::TryMake(VersePath, Path, &ErrorMessage))
	{
		UE::VersePathLibrary::Private::RaiseScriptError(ErrorMessage);
	}
	return VersePath;
}

void UVersePathLibrary::BreakVersePath(const UE::Core::FVersePath& VersePath, FString& Path)
{
	Path = VersePath.ToString();
}

bool UVersePathLibrary::IsValid(const UE::Core::FVersePath& VersePath)
{
	return VersePath.IsValid();
}

FString UVersePathLibrary::ToString(const UE::Core::FVersePath& VersePath)
{
	return VersePath.ToString();
}

bool UVersePathLibrary::Equals(const UE::Core::FVersePath& VersePath, const UE::Core::FVersePath& Other)
{
	return VersePath == Other;
}

bool UVersePathLibrary::NotEqual(const UE::Core::FVersePath& VersePath, const UE::Core::FVersePath& Other)
{
	return VersePath != Other;
}

FString UVersePathLibrary::GetVerseDomain(const UE::Core::FVersePath& VersePath)
{
	return VersePath.GetVerseDomain();
}

FString UVersePathLibrary::GetPathExceptVerseDomain(const UE::Core::FVersePath& VersePath)
{
	if (!VersePath.IsValid())
	{
		return FString();
	}
	return VersePath.GetPathExceptVerseDomain();
}

bool UVersePathLibrary::IsBaseOf(const UE::Core::FVersePath& VersePath, const UE::Core::FVersePath& Other)
{
	return VersePath.IsBaseOf(Other);
}

UE::Core::FVersePath UVersePathLibrary::Append(const UE::Core::FVersePath& VersePath, const FString& Subpath)
{
	if (!VersePath.IsValid())
	{
		UE::VersePathLibrary::Private::RaiseScriptError(NSLOCTEXT("VersePathLibrary", "AppendToEmpty", "Cannot append to a Verse path that holds no path"));
		return UE::Core::FVersePath();
	}

	FText ErrorMessage;
	if (!UE::Core::FVersePath::IsValidSubpath(*Subpath, Subpath.Len(), &ErrorMessage))
	{
		UE::VersePathLibrary::Private::RaiseScriptError(ErrorMessage);
		return UE::Core::FVersePath();
	}

	UE::Core::FVersePath Result;
	ensureAlways(UE::Core::FVersePath::TryMake(Result, FStringView(WriteToString<256>(VersePath.ToString(), TEXT("/"), Subpath))));
	return Result;
}

FString UVersePathLibrary::ValidateFullPath(const FString& String)
{
	FText Error;
	return UE::Core::FVersePath::IsValidFullPath(*String, String.Len(), &Error) ? FString() : Error.ToString();
}

FString UVersePathLibrary::ValidateDomain(const FString& String)
{
	FText Error;
	return UE::Core::FVersePath::IsValidDomain(*String, String.Len(), &Error) ? FString() : Error.ToString();
}

FString UVersePathLibrary::ValidateSubpath(const FString& String)
{
	FText Error;
	return UE::Core::FVersePath::IsValidSubpath(*String, String.Len(), &Error) ? FString() : Error.ToString();
}

FString UVersePathLibrary::ValidateIdentifier(const FString& String)
{
	FText Error;
	return UE::Core::FVersePath::IsValidIdent(*String, String.Len(), &Error) ? FString() : Error.ToString();
}

FString UVersePathLibrary::MakeValidIdentifier(const FString& String)
{
	return UE::Core::MakeValidVerseIdentifier(String);
}
