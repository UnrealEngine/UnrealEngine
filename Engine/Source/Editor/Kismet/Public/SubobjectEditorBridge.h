// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BlueprintEditor.h"	// FGetSelectedObjectsDelegate
#include "Framework/Commands/UIAction.h"
#include "ISubobjectEditorWidget.h"
#include "Misc/Attribute.h"

class AActor;
class FMenuBuilder;
class FTypedElementCommonActionsCustomization;
class IClassViewerFilter;
class SSubobjectBlueprintEditor;
class SSubobjectEditor;
class UBlueprint;
class UClass;
class UObject;

/** Construction arguments for the blueprint subobject editor widget, mirroring its slate arguments. */
struct FSubobjectBlueprintEditorArgs
{
	TAttribute<UObject*> ObjectContext = nullptr;
	TAttribute<AActor*> PreviewActor = nullptr;
	TAttribute<bool> AllowEditing = true;
	TAttribute<bool> HideComponentClassCombo = false;
	ISubobjectEditorWidget::FOnSelectionUpdated OnSelectionUpdated;
	ISubobjectEditorWidget::FOnItemDoubleClicked OnItemDoubleClicked;
	FOnSubobjectEditorHighlightPropertyInDetailsView OnHighlightPropertyInDetailsView;
	TArray<TSharedRef<IClassViewerFilter>> SubobjectClassListFilters;
	TSharedPtr<ISCSEditorUICustomization> SCSEditorUICustomization;
};

/**
 * Factory bridge into the SubobjectEditor module for the pieces of it that Kismet cannot reach
 * through ISubobjectEditorWidget. Registered by the SubobjectEditor module in its StartupModule.
 */
class ISubobjectEditorBridge
{
public:
	virtual ~ISubobjectEditorBridge() = default;

	/** Construct the blueprint subobject editor widget. */
	virtual TSharedRef<SSubobjectBlueprintEditor> CreateSubobjectBlueprintEditor(const FSubobjectBlueprintEditorArgs& InArgs) const = 0;

	/** Create the component-element common-actions customization that duplicates components via the given subobject editor. */
	virtual TUniquePtr<FTypedElementCommonActionsCustomization> CreateComponentElementCommonActionsCustomization(const TSharedPtr<SSubobjectEditor>& InSubobjectEditor) const = 0;

	/** Fills out an events section in ui for the given component class. */
	virtual void BuildComponentEventsSection(FMenuBuilder& Menu, UBlueprint* Blueprint, UClass* SelectedClass, FCanExecuteAction CanExecuteActionDelegate, FGetSelectedObjectsDelegate GetSelectedObjectsDelegate) const = 0;
};

KISMET_API void SetSubobjectEditorBridge(ISubobjectEditorBridge* InBridge);

/** Returns the registered bridge, name-loading the SubobjectEditor module on first use. */
KISMET_API ISubobjectEditorBridge* GetSubobjectEditorBridge();
