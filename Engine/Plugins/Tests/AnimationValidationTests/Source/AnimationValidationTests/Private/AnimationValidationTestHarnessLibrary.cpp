// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidationTestHarnessLibrary.h"

#include "AnimationValidationTestHelpers.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Containers/Set.h"
#include "IMessageLogListing.h"
#include "Logging/TokenizedMessage.h"
#include "MessageLogModule.h"
#include "Misc/AssertionMacros.h"
#include "Modules/ModuleManager.h"
#include "Templates/UniquePtr.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimationValidationTestHarnessLibrary)

namespace UE::AnimationValidation::Tests::Private
{
	// The capture BeginLogCapture opens for a script, one at a time; EndLogCapture hands its lines over and closes it
	static TUniquePtr<FScopedLogCategoryCapture> ScriptedLogCapture;
}

void UAnimationValidationTestHarnessLibrary::DestroyTestAssets(const TArray<UObject*>& Assets)
{
	TSet<UPackage*> Packages;
	for (UObject* Asset : Assets)
	{
		if (!Asset)
		{
			continue;
		}

		if (Asset->IsAsset())
		{
			FAssetRegistryModule::AssetDeleted(Asset);
		}

		UPackage* Package = Asset->GetPackage();
		if (Package && Package != GetTransientPackage())
		{
			Packages.Add(Package);
		}

		Asset->ClearFlags(RF_Public | RF_Standalone);
		Asset->MarkAsGarbage();
	}

	for (UPackage* Package : Packages)
	{
		Package->ClearFlags(RF_Public | RF_Standalone);
		Package->MarkAsGarbage();
	}
}

TArray<FString> UAnimationValidationTestHarnessLibrary::GetExposedFunctionNames(UClass* Class)
{
	TArray<FString> Names;
	if (!Class)
	{
		return Names;
	}

	for (TFieldIterator<UFunction> It(Class, EFieldIteratorFlags::ExcludeSuper); It; ++It)
	{
		if (It->HasAnyFunctionFlags(FUNC_BlueprintCallable))
		{
			Names.Add(It->GetName());
		}
	}
	Names.Sort();

	return Names;
}

void UAnimationValidationTestHarnessLibrary::BeginLogCapture(const FName Category)
{
	TUniquePtr<UE::AnimationValidation::Tests::FScopedLogCategoryCapture>& Capture = UE::AnimationValidation::Tests::Private::ScriptedLogCapture;

	// The first capture stays: replacing it would lose its lines without a trace
	if (Capture.IsValid())
	{
		ensureMsgf(false, TEXT("BeginLogCapture(%s) while the capture of %s is open; call EndLogCapture first"), *Category.ToString(), *Capture->GetCategory().ToString());
		return;
	}

	Capture = MakeUnique<UE::AnimationValidation::Tests::FScopedLogCategoryCapture>(Category);
}

TArray<FString> UAnimationValidationTestHarnessLibrary::EndLogCapture()
{
	TUniquePtr<UE::AnimationValidation::Tests::FScopedLogCategoryCapture>& Capture = UE::AnimationValidation::Tests::Private::ScriptedLogCapture;

	TArray<FString> Lines;
	if (Capture.IsValid())
	{
		Lines = Capture->TakeLines();
		Capture.Reset();
	}

	return Lines;
}

TArray<FString> UAnimationValidationTestHarnessLibrary::GetMessageLogLines(const FName LogName)
{
	TArray<FString> Lines;
	FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
	if (!MessageLogModule.IsRegisteredLogListing(LogName))
	{
		return Lines;
	}

	for (const TSharedRef<FTokenizedMessage>& Message : MessageLogModule.GetLogListing(LogName)->GetFilteredMessages())
	{
		Lines.Add(Message->ToText().ToString());
	}

	return Lines;
}
