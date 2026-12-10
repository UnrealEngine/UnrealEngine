// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UserInterface/PropertyEditor/SPropertyMenuComponentPicker.h"
#include "UserInterface/PropertyEditor/SPropertyMenuComponentPicker.h"

#include "Modules/ModuleManager.h"
#include "Textures/SlateIcon.h"
#include "Framework/Commands/UIAction.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Styling/AppStyle.h"
#include "GameFramework/Actor.h"
#include "AssetRegistry/AssetData.h"
#include "PropertyEditorEditorHooks.h"
#include "ISceneOutlinerActorPickerProvider.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "HAL/PlatformApplicationMisc.h"

#define LOCTEXT_NAMESPACE "PropertyEditor"

void SPropertyMenuComponentPicker::Construct(const FArguments& InArgs)
{
	InitialComponent = InArgs._InitialComponent;
	bAllowClear = InArgs._AllowClear;
	ActorFilter = InArgs._ActorFilter;
	ComponentFilter = InArgs._ComponentFilter;
	OnSet = InArgs._OnSet;
	OnClose = InArgs._OnClose;

	FMenuBuilder MenuBuilder(true, NULL);

	MenuBuilder.BeginSection(NAME_None, LOCTEXT("CurrentComponentOperationsHeader", "Current Component"));
	{
		if (InitialComponent)
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("EditComponent", "Edit"),
				LOCTEXT("EditComponent_Tooltip", "Edit this component"),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateSP(this, &SPropertyMenuComponentPicker::OnEdit)));
		}

		MenuBuilder.AddMenuEntry(
			LOCTEXT("CopyComponent", "Copy"),
			LOCTEXT("CopyComponent_Tooltip", "Copies the component to the clipboard"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SPropertyMenuComponentPicker::OnCopy))
			);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("PasteComponent", "Paste"),
			LOCTEXT("PasteComponent_Tooltip", "Pastes an component from the clipboard to this field"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SPropertyMenuComponentPicker::OnPaste),
				FCanExecuteAction::CreateSP(this, &SPropertyMenuComponentPicker::CanPaste))
			);

		if (bAllowClear)
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("ClearComponent", "Clear"),
				LOCTEXT("ClearComponent_ToolTip", "Clears the component set on this field"),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateSP(this, &SPropertyMenuComponentPicker::OnClear))
			);
		}
	}
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection(NAME_None, LOCTEXT("BrowseHeader", "Browse"));
	{
		// Ensure the SceneOutliner module is loaded so it can register the picker provider (loaded by name string - no link dependency).
		FModuleManager::Get().LoadModule(TEXT("SceneOutliner"));

		if (ISceneOutlinerActorPickerProvider* Provider = ISceneOutlinerActorPickerProvider::Get())
		{
			TSharedRef<SWidget> MenuContent = Provider->CreateComponentPickerTree(
				InArgs._PickerWorld,
				InArgs._ShowTransient,
				ActorFilter,
				ComponentFilter,
				FOnComponentSelected::CreateSP(this, &SPropertyMenuComponentPicker::OnItemSelected));

			MenuBuilder.AddWidget(MenuContent, FText::GetEmpty(), true);
		}
	}
	MenuBuilder.EndSection();

	ChildSlot
	[
		MenuBuilder.MakeWidget()
	];
}

void SPropertyMenuComponentPicker::OnEdit()
{
	if (InitialComponent)
	{
		GetPropertyEditorHooks().EditObject.ExecuteIfBound(InitialComponent);
	}
	OnClose.ExecuteIfBound();
}

void SPropertyMenuComponentPicker::OnCopy()
{
	if (InitialComponent)
	{
		FPlatformApplicationMisc::ClipboardCopy(*FString::Printf(TEXT("%s %s"), *InitialComponent->GetClass()->GetPathName(), *InitialComponent->GetPathName()));
	}
	OnClose.ExecuteIfBound();
}

void SPropertyMenuComponentPicker::OnPaste()
{
	FString ClipboardText;
	FPlatformApplicationMisc::ClipboardPaste(ClipboardText);

	bool bFound = false;

	int32 SpaceIndex = INDEX_NONE;
	if (ClipboardText.FindChar(TEXT(' '), SpaceIndex))
	{
		FString ClassPath = ClipboardText.Left(SpaceIndex);
		FString PossibleObjectPath = ClipboardText.Mid(SpaceIndex);

		if (UClass* ClassPtr = LoadClass<UActorComponent>(nullptr, *ClassPath))
		{
			UActorComponent* Component = FindObject<UActorComponent>(nullptr, *PossibleObjectPath);
			if (Component && Component->IsA(ClassPtr) && Component->GetOwner() && (!ComponentFilter.IsBound() || ComponentFilter.Execute(Component)))
			{
				if (!ActorFilter.IsBound() || ActorFilter.Execute(Component->GetOwner()))
				{
					SetValue(Component);
					bFound = true;
				}
			}
		}
	}

	if (!bFound)
	{
		SetValue(nullptr);
	}

	OnClose.ExecuteIfBound();
}

bool SPropertyMenuComponentPicker::CanPaste()
{
	FString ClipboardText;
	FPlatformApplicationMisc::ClipboardPaste(ClipboardText);

	bool bCanPaste = false;

	int32 SpaceIndex = INDEX_NONE;
	if (ClipboardText.FindChar(TEXT(' '), SpaceIndex))
	{
		FString Class = ClipboardText.Left(SpaceIndex);
		FString PossibleObjectPath = ClipboardText.Mid(SpaceIndex);

		bCanPaste = !Class.IsEmpty() && !PossibleObjectPath.IsEmpty()
					&& !Class.Contains(TEXT("//")); // LoadClass does not tolerate '//'
		if (bCanPaste)
		{
			bCanPaste = LoadClass<UActorComponent>(nullptr, *Class, nullptr, LOAD_Quiet | LOAD_NoWarn) != nullptr;
		}
		if (bCanPaste)
		{
			bCanPaste = FindObject<UActorComponent>(nullptr, *PossibleObjectPath) != nullptr;
		}
	}

	return bCanPaste;
}

void SPropertyMenuComponentPicker::OnClear()
{
	SetValue(nullptr);
	OnClose.ExecuteIfBound();
}

void SPropertyMenuComponentPicker::OnItemSelected(const UActorComponent* Component)
{
	SetValue(Component);
	OnClose.ExecuteIfBound();
}

void SPropertyMenuComponentPicker::SetValue(const UActorComponent* InComponent)
{
	OnSet.ExecuteIfBound(InComponent);
}

#undef LOCTEXT_NAMESPACE
