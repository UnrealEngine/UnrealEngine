// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "MVVMPropertyPath.h"
#include "MVVMRowHelper.generated.h"

class FBlueprintEditor;
class FDragDropEvent;
class UWidgetBlueprint;
class UMVVMBlueprintView;
struct FMVVMBlueprintViewBinding;
class UMVVMBlueprintViewEvent;
class UMVVMBlueprintViewCondition;
class UMVVMWidgetBlueprintExtension_View;

namespace UE::MVVM { struct FBindingEntry; }


namespace UE::MVVM::BindingEntry
{

USTRUCT()
struct FBindingClipboardData
{
	UPROPERTY()
	TObjectPtr<UWidgetBlueprint> Blueprint = nullptr;

	using Type = TVariant<FMVVMBlueprintViewBinding, UMVVMBlueprintViewCondition*, UMVVMBlueprintViewEvent*>;
	TArray<Type> Items;

	/* 
	* When copy/pasting the following import objects are the target outer chain when importing condition and event objects.
	*/
	UPROPERTY()
	TObjectPtr<UWidgetBlueprint> ImportBlueprint = nullptr;
	UPROPERTY()
	TObjectPtr<UMVVMBlueprintView> ImportView = nullptr;
	UPROPERTY()
	TObjectPtr<UMVVMWidgetBlueprintExtension_View> ImportExtensionView = nullptr;
};


DECLARE_DELEGATE_OneParam(FOnContextMenuEntryCallback, TConstArrayView<const TSharedPtr<FBindingEntry>> /*Entries*/);

struct FRowHelper
{
	static void GatherAllChildBindings(UMVVMBlueprintView* BlueprintView, const TConstArrayView<TSharedPtr<FBindingEntry>> Entries, TArray<FGuid>& OutBindingIds, TArray<UMVVMBlueprintViewEvent*>& OutEvents, TArray<UMVVMBlueprintViewCondition*>& OutConditions, bool bRecurse = true);

	static void DeleteEntries(const UWidgetBlueprint* WidgetBlueprint, UMVVMBlueprintView* BlueprintView, TArrayView<const TSharedPtr<FBindingEntry>> Selection);
	static void DuplicateEntries(const UWidgetBlueprint* WidgetBlueprint, UMVVMBlueprintView* BlueprintView, TArrayView<const TSharedPtr<FBindingEntry>> Selection, TArray<const TSharedPtr<FBindingEntry>>& OutSelection);

	static void CopyEntries(UWidgetBlueprint* WidgetBlueprint, UMVVMBlueprintView* BlueprintView, const TArray<TSharedPtr<FBindingEntry>>& Entries);
	static void PasteEntries(UWidgetBlueprint* WidgetBlueprint, UMVVMBlueprintView* BlueprintView, const TArray<TSharedPtr<FBindingEntry>>& Entries);

	static bool HasBlueprintGraph(UMVVMBlueprintView* BlueprintView, const TSharedPtr<FBindingEntry> Entry);
	static void ShowBlueprintGraph(FBlueprintEditor* Editor, UWidgetBlueprint* WidgetBlueprint, UMVVMBlueprintView* BlueprintView, TArrayView<const TSharedPtr<FBindingEntry>> Selection);

	static TOptional<FMVVMBlueprintPropertyPath> DropFieldSelector(const UWidgetBlueprint* WidgetBlueprint, const FDragDropEvent& DragDropEvent, bool bIsSource);
	static FReply DragOverFieldSelector(const UWidgetBlueprint* WidgetBlueprint, const FDragDropEvent& DragDropEvent, bool bIsSource);

	static FMenuBuilder CreateContextMenu(UWidgetBlueprint* WidgetBlueprint, UMVVMBlueprintView* View, TConstArrayView<TSharedPtr<FBindingEntry>> Entries, FOnContextMenuEntryCallback OnSelectionChanged = FOnContextMenuEntryCallback());
};

} // namespace UE::MVVM
