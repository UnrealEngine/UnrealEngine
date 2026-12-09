// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGScannerExtensions.h"

#include "Blueprint/UserWidget.h"
#include "Components/Widget.h"
#include "Components/WidgetSwitcher.h"
#include "Containers/Array.h"
#include "Logging/LogMacros.h"
#include "Misc/Optional.h"
#include "UMGScannerRegistry.h"
#include "UMGScannerStepReader.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogUMGScanner, Log, All);

namespace UE::UMGScanner
{
namespace
{
	struct FRegisteredContributor
	{
		int32 Id = INDEX_NONE;
		const UClass* Class = nullptr;
		FWidgetContributor Contributor;
	};

	struct FRegisteredExtension
	{
		int32 Id = INDEX_NONE;
		FScanExtension Extension;
	};

	struct FRegistry
	{
		TArray<FRegisteredContributor> Contributors;
		TArray<FRegisteredExtension> Extensions;
		int32 NextId = 0;

		static FRegistry& Get()
		{
			static FRegistry Registry;
			return Registry;
		}
	};
}

FScannerExtensionHandle RegisterWidgetContributor(const UClass& WidgetClass, FWidgetContributor Contributor)
{
	FRegistry& Registry = FRegistry::Get();
	if (Registry.Contributors.ContainsByPredicate([&WidgetClass](const FRegisteredContributor& Entry) { return Entry.Class == &WidgetClass; }))
	{
		UE_LOGF(LogUMGScanner, Warning, "RegisterWidgetContributor: '%ls' already has a contributor; ignoring the second one.",
			*WidgetClass.GetName());
		return FScannerExtensionHandle();
	}

	const int32 Id = Registry.NextId++;
	Registry.Contributors.Add({ Id, &WidgetClass, MoveTemp(Contributor) });
	return FScannerExtensionHandle{ Id };
}

FScannerExtensionHandle RegisterScanExtension(FScanExtension Extension)
{
	FRegistry& Registry = FRegistry::Get();
	const int32 Id = Registry.NextId++;
	Registry.Extensions.Add({ Id, MoveTemp(Extension) });
	return FScannerExtensionHandle{ Id };
}

void UnregisterScannerExtension(const FScannerExtensionHandle Handle)
{
	if (!Handle.IsValid())
	{
		return;
	}
	FRegistry& Registry = FRegistry::Get();
	Registry.Contributors.RemoveAll([Handle](const FRegisteredContributor& Entry) { return Entry.Id == Handle.Id; });
	Registry.Extensions.RemoveAll([Handle](const FRegisteredExtension& Entry) { return Entry.Id == Handle.Id; });
}

namespace Private
{
	const FWidgetContributor* FindWidgetContributor(const UClass& Class)
	{
		const TArray<FRegisteredContributor>& Contributors = FRegistry::Get().Contributors;
		for (const UClass* Current = &Class; Current; Current = Current->GetSuperClass())
		{
			if (const FRegisteredContributor* Entry = Contributors.FindByPredicate([Current](const FRegisteredContributor& Candidate)
			{
				return Candidate.Class == Current;
			}))
			{
				return &Entry->Contributor;
			}
		}
		return nullptr;
	}

	void ForEachScanExtension(TFunctionRef<void(const FScanExtension& Extension)> Visit)
	{
		for (const FRegisteredExtension& Entry : FRegistry::Get().Extensions)
		{
			Visit(Entry.Extension);
		}
	}
}

FUMGScannerActionAvailability FScanContext::ReadAvailability(const UWidget& Widget)
{
	FUMGScannerActionAvailability Availability;
	// Visibility and enabled state are cached Slate attributes, so reading them runs no property binding.
	Availability.Visibility = Widget.GetVisibility();
	Availability.bIsEnabled = Widget.GetIsEnabled();

	bool bAncestorBlocks = false;
	const UWidget* Previous = &Widget;
	for (const UWidget* Current = GetParentWidget(Widget); Current; Previous = Current, Current = GetParentWidget(*Current))
	{
		bAncestorBlocks |= BlocksHitTesting(*Current);
		// A switcher shows only its active child.
		if (const UWidgetSwitcher* Switcher = Cast<UWidgetSwitcher>(Current))
		{
			bAncestorBlocks |= Switcher->GetActiveWidget() != Previous;
		}
		Availability.bParentDisabled |= !Current->GetIsEnabled();
	}

	if (const FWidgetContributor* Contributor = Private::FindWidgetContributor(*Widget.GetClass()); Contributor && Contributor->ReadStates)
	{
		Contributor->ReadStates(Widget, *this, Availability.States);
	}
	Private::ForEachScanExtension([&Widget, &Availability, this](const FScanExtension& Extension)
	{
		if (Extension.ReadStates)
		{
			Extension.ReadStates(Widget, *this, Availability.States);
		}
	});

	// A click goes to the hit-testable widget under the cursor and bubbles up through its parents. A user widget takes its input
	// through the widgets in its tree, so it only has to let them take input; any other widget has to be hit-testable itself.
	const EVisibility OwnVisibility = UWidget::ConvertSerializedVisibilityToRuntime(Availability.Visibility);
	const bool bTakesInput = Widget.IsA<UUserWidget>() ? OwnVisibility.AreChildrenHitTestVisible() : OwnVisibility.IsHitTestVisible();

	Availability.bAvailable = bTakesInput && !bAncestorBlocks
		&& Availability.bIsEnabled && !Availability.bParentDisabled
		&& !Availability.States.ContainsByPredicate([](const FUMGScannerWidgetState& State) { return State.bBlocksActions; });
	return Availability;
}

TOptional<FInstancedPropertyBag> Private::MakeArgument(
	const UClass& Class,
	const FName FunctionName,
	const FFieldClass& PropertyClass,
	const void* Value)
{
	const UFunction* Function = Class.FindFunctionByName(FunctionName);
	if (!Function)
	{
		return {};
	}
	for (TFieldIterator<FProperty> It(Function); It; ++It)
	{
		if (!It->HasAnyPropertyFlags(CPF_Parm) || It->HasAnyPropertyFlags(CPF_ReturnParm))
		{
			continue;
		}
		// The bag copies the value as the parameter's type, so a getter returning another type is refused rather than misread.
		if (!ensureMsgf(It->GetClass() == &PropertyClass, TEXT("MakeArgument: %s's parameter %s is a %s, the value a %s."),
			*Function->GetName(), *It->GetName(), *It->GetClass()->GetName(), *PropertyClass.GetName()))
		{
			return {};
		}

		FInstancedPropertyBag Bag;
		Bag.AddProperty(It->GetFName(), *It);
		const FPropertyBagPropertyDesc* Desc = Bag.FindPropertyDescByName(It->GetFName());
		if (!Desc || !Desc->CachedProperty)
		{
			return {};
		}
		Desc->CachedProperty->CopyCompleteValue(Desc->CachedProperty->ContainerPtrToValuePtr<void>(Bag.GetMutableValue().GetMemory()), Value);
		return Bag;
	}
	return {};
}
}
