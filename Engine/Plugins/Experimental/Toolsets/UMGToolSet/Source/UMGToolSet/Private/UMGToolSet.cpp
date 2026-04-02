// Copyright Epic Games, Inc. All Rights Reserved.

#include "UMGToolSet.h"
#include "WidgetBlueprint.h"
#include "Blueprint/WidgetTree.h"
#include "Blueprint/UserWidget.h"
#include "Components/CanvasPanel.h"
#include "Components/ContentWidget.h"
#include "Components/NamedSlotInterface.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet2/CompilerResultsLog.h"
#include "IMessageLogListing.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/AssetData.h"
#include "ScopedTransaction.h"
#include "Kismet/KismetSystemLibrary.h"
#include "UObject/UObjectIterator.h"
#include "EdGraph/EdGraph.h"
#include "Engine/BlueprintGeneratedClass.h"

// ============================================================================
// Internal helpers
// ============================================================================

namespace
{

/**
 * Returns an FSoftClassPath that round-trips through TSubclassOf.
 * Native classes: /Script/UMG.TextBlock (works as-is).
 * Blueprint classes: FSoftClassPath(GeneratedClass) produces a _C subobject path
 * that ToolsetRegistry's FSoftObjectPath::TryLoad can't resolve. Use the Blueprint
 * asset path instead — ToolsetRegistry loads the Blueprint and extracts the class.
 */
FSoftClassPath GetResolvableClassPath(UClass* Class)
{
	if (Class && Class->ClassGeneratedBy)
	{
		return FSoftClassPath(Class->ClassGeneratedBy->GetPathName());
	}
	return FSoftClassPath(Class);
}

/**
 * Returns true if WidgetName matches any UPROPERTY on the blueprint's parent class.
 * GUID registration is skipped for these names — the compiler maps them to the
 * existing C++ property (BindWidget, BindWidgetOptional, or any other UPROPERTY).
 */
bool IsParentClassPropertyName(UWidgetBlueprint* BP, FName WidgetName)
{
	if (!BP || WidgetName.IsNone())
	{
		return false;
	}

	UClass* ParentClass = BP->ParentClass;
	if (!ParentClass)
	{
		return false;
	}

	// Check if ANY property with this name exists on the parent class
	return FindFProperty<FProperty>(ParentClass, WidgetName) != nullptr;
}

/** Depth-first walk of widget tree, appending FUMGWidgetInfo entries. NamedSlotHostWidget is set when recursing into named slot content. */
void CollectWidgets(UWidget* Widget, UPanelWidget* Parent, UWidget* NamedSlotHostWidget, UWidgetBlueprint* BP, TArray<FUMGWidgetInfo>& OutWidgets)
{
	if (!Widget)
	{
		return;
	}

	FUMGWidgetInfo Info;
	Info.Widget = Widget;
	Info.Parent = Parent;
	Info.Slot = Widget->Slot;

	Info.NamedSlotHost = NamedSlotHostWidget;
	Info.WidgetClassPath = GetResolvableClassPath(Widget->GetClass());
	Info.WidgetName = Widget->GetFName();
	Info.bInherited = IsParentClassPropertyName(BP, Widget->GetFName());
	Info.bIsVariable = Widget->bIsVariable;
	OutWidgets.Add(MoveTemp(Info));

	if (UPanelWidget* Panel = Cast<UPanelWidget>(Widget))
	{
		for (int32 i = 0; i < Panel->GetChildrenCount(); i++)
		{
			CollectWidgets(Panel->GetChildAt(i), Panel, nullptr, BP, OutWidgets);
		}
	}

	// Recurse into named slot content on widget instances
	if (INamedSlotInterface* SlotHost = Cast<INamedSlotInterface>(Widget))
	{
		TArray<FName> SlotNames;
		SlotHost->GetSlotNames(SlotNames);
		for (const FName& SlotName : SlotNames)
		{
			if (UWidget* Content = SlotHost->GetContentForSlot(SlotName))
			{
				CollectWidgets(Content, nullptr, Widget, BP, OutWidgets);
			}
		}
	}
}

/** Build FUMGWidgetInfo for a single widget. Used by AddWidget, SetNamedSlotContent, RenameWidget. */
FUMGWidgetInfo MakeWidgetInfo(UWidget* Widget, UPanelWidget* Parent, UWidgetBlueprint* BP)
{
	FUMGWidgetInfo Info;
	if (!Widget)
	{
		return Info;
	}
	Info.Widget = Widget;
	Info.Parent = Parent;
	Info.Slot = Widget->Slot;

	Info.WidgetClassPath = GetResolvableClassPath(Widget->GetClass());
	Info.WidgetName = Widget->GetFName();
	Info.bIsVariable = Widget->bIsVariable;
	Info.bInherited = false;
	return Info;
}

/** Register GUIDs for any widget missing one. Prevents ensure at compile time. */
void RegisterMissingGUIDs(UWidgetBlueprint* BP)
{
	if (!BP || !BP->WidgetTree)
	{
		return;
	}
	BP->WidgetTree->ForEachWidget([&](UWidget* Widget)
	{
		if (Widget && !BP->WidgetVariableNameToGuidMap.Contains(Widget->GetFName()))
		{
			BP->OnVariableAdded(Widget->GetFName());
		}
	});
}

} // anonymous namespace

// ============================================================================
// Creation
// ============================================================================

UWidgetBlueprint* UUMGToolSet::CreateWidgetBlueprint(
	const FString& FolderPath,
	const FString& AssetName,
	TSubclassOf<UUserWidget> ParentClass,
	TSubclassOf<UWidget> RootWidgetClass)
{
	if (FolderPath.IsEmpty() || AssetName.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CreateWidgetBlueprint: FolderPath and AssetName are required."));
		return nullptr;
	}

	if (!ParentClass)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CreateWidgetBlueprint: ParentClass is required."));
		return nullptr;
	}

	FString NormalizedPath = FolderPath;
	if (!NormalizedPath.StartsWith(TEXT("/")))
	{
		NormalizedPath = TEXT("/") + NormalizedPath;
	}
	NormalizedPath.RemoveFromEnd(TEXT("/"));

	FString PackagePath = NormalizedPath / AssetName;

	if (FindPackage(nullptr, *PackagePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("CreateWidgetBlueprint: An asset named '%s' already exists at '%s'."), *AssetName, *NormalizedPath));
		return nullptr;
	}

	UPackage* Package = CreatePackage(*PackagePath);
	if (!Package)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("CreateWidgetBlueprint: Failed to create package at '%s'."), *PackagePath));
		return nullptr;
	}

	// TODO: Move blueprint creation + WidgetTree setup to a UMG API.
	UWidgetBlueprint* BP = Cast<UWidgetBlueprint>(
		FKismetEditorUtilities::CreateBlueprint(
			ParentClass, Package, FName(*AssetName),
			BPTYPE_Normal, UWidgetBlueprint::StaticClass(),
			UBlueprintGeneratedClass::StaticClass()));

	if (!BP)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("CreateWidgetBlueprint: Failed to create blueprint '%s'."), *AssetName));
		return nullptr;
	}

	if (!BP->WidgetTree)
	{
		BP->WidgetTree = NewObject<UWidgetTree>(BP, UWidgetTree::StaticClass(), TEXT("WidgetTree"));
	}

	if (RootWidgetClass && !RootWidgetClass->HasAnyClassFlags(CLASS_Abstract))
	{
		UWidget* Root = BP->WidgetTree->ConstructWidget<UWidget>(RootWidgetClass, FName(TEXT("RootWidget")));
		if (Root)
		{
			BP->WidgetTree->RootWidget = Root;
			if (!BP->WidgetVariableNameToGuidMap.Contains(Root->GetFName()))
			{
				BP->OnVariableAdded(Root->GetFName());
			}
		}
	}

	BP->MarkPackageDirty();
	RegisterMissingGUIDs(BP);
	FKismetEditorUtilities::CompileBlueprint(BP);
	FAssetRegistryModule::AssetCreated(BP);

	return BP;
}

FUMGWidgetInfo UUMGToolSet::AddWidget(
	UWidgetBlueprint* WidgetBlueprint,
	TSubclassOf<UWidget> WidgetClass,
	FName WidgetName,
	UWidget* ParentWidget,
	int32 ChildIndex)
{
	FUMGWidgetInfo EmptyInfo;

	if (!WidgetBlueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("AddWidget: WidgetBlueprint is required."));
		return EmptyInfo;
	}

	if (!WidgetClass)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("AddWidget: WidgetClass is required."));
		return EmptyInfo;
	}

	if (WidgetName.IsNone())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("AddWidget: WidgetName is required."));
		return EmptyInfo;
	}

	if (WidgetClass->HasAnyClassFlags(CLASS_Abstract))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("AddWidget: '%s' is abstract and cannot be instantiated."), *WidgetClass->GetName()));
		return EmptyInfo;
	}

	// TODO: Move BindWidget logic to UMG Designer code.
	// Check if this name matches a BindWidget property on the parent class.
	// If so, validate the class is compatible and skip OnVariableAdded below
	// (the compiler maps BindWidget names to parent properties automatically).
	bool bIsBindWidgetName = false;
	if (IsParentClassPropertyName(WidgetBlueprint, WidgetName))
	{
		bIsBindWidgetName = true;
		// Find the BindWidget property and validate class compatibility
		if (UClass* ParentClass = WidgetBlueprint->ParentClass)
		{
			FObjectProperty* BindProp = FindFProperty<FObjectProperty>(ParentClass, WidgetName);
			if (BindProp && BindProp->PropertyClass && !WidgetClass->IsChildOf(BindProp->PropertyClass))
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("AddWidget: '%s' is a BindWidget property expecting a subclass of %s. The provided class '%s' is not compatible."),
					*WidgetName.ToString(), *BindProp->PropertyClass->GetName(), *WidgetClass->GetName()));
				return EmptyInfo;
			}
		}
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("AddWidget: WidgetBlueprint has no WidgetTree."));
		return EmptyInfo;
	}

	if (WidgetTree->FindWidget(WidgetName) || FindObject<UWidget>(WidgetTree, FStringView(*WidgetName.ToString())))
	{
		if (IsParentClassPropertyName(WidgetBlueprint, WidgetName))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("AddWidget: Widget named '%s' already exists. This is a BindWidget property from the parent class."), *WidgetName.ToString()));
		}
		else
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("AddWidget: Widget named '%s' already exists in this blueprint."), *WidgetName.ToString()));
		}
		return EmptyInfo;
	}

	WidgetBlueprint->Modify();

	UWidget* NewWidget = WidgetTree->ConstructWidget<UWidget>(WidgetClass, WidgetName);
	if (!NewWidget)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("AddWidget: Failed to construct widget '%s'."), *WidgetName.ToString()));
		return EmptyInfo;
	}

	// Skip OnVariableAdded for BindWidget names — the compiler maps them to the
	// parent class property directly (WidgetBlueprintCompiler.cpp:559-566).
	if (!bIsBindWidgetName && !WidgetBlueprint->WidgetVariableNameToGuidMap.Contains(NewWidget->GetFName()))
	{
		WidgetBlueprint->OnVariableAdded(NewWidget->GetFName());
	}

	UPanelWidget* TargetPanel = nullptr;

	if (!ParentWidget)
	{
		if (!WidgetTree->RootWidget)
		{
			WidgetTree->RootWidget = NewWidget;
			WidgetBlueprint->MarkPackageDirty();
			return MakeWidgetInfo(NewWidget, nullptr, WidgetBlueprint);
		}
		TargetPanel = Cast<UPanelWidget>(WidgetTree->RootWidget);
	}
	else
	{
		TargetPanel = Cast<UPanelWidget>(ParentWidget);
	}

	if (!TargetPanel)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("AddWidget: Parent '%s' (%s) is not a panel widget. Panels include Overlay, VerticalBox, HorizontalBox, CanvasPanel, Border, SizeBox, etc."),
			ParentWidget ? *ParentWidget->GetName() : TEXT("RootWidget"),
			ParentWidget ? *ParentWidget->GetClass()->GetName() : TEXT("null")));
		return EmptyInfo;
	}

	if (ChildIndex >= 0)
	{
		UPanelSlot* Slot = TargetPanel->InsertChildAt(ChildIndex, NewWidget);
		if (!Slot)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("AddWidget: Parent '%s' (%s) rejected child '%s' at index %d."),
				*TargetPanel->GetName(), *TargetPanel->GetClass()->GetName(), *WidgetName.ToString(), ChildIndex));
			return EmptyInfo;
		}
	}
	else if (!TargetPanel->AddChild(NewWidget))
	{
		if (TargetPanel->IsA<UContentWidget>())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("AddWidget: Parent '%s' (%s) already has a child. ContentWidgets (Border, SizeBox, SafeZone, ScaleBox, Button, etc.) accept only 1 child."),
				*TargetPanel->GetName(), *TargetPanel->GetClass()->GetName()));
		}
		else
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("AddWidget: Parent '%s' (%s) rejected child '%s'."),
				*TargetPanel->GetName(), *TargetPanel->GetClass()->GetName(), *WidgetName.ToString()));
		}
		return EmptyInfo;
	}

	WidgetBlueprint->MarkPackageDirty();
	return MakeWidgetInfo(NewWidget, TargetPanel, WidgetBlueprint);
}

FUMGWidgetInfo UUMGToolSet::SetNamedSlotContent(
	UWidgetBlueprint* WidgetBlueprint,
	UWidget* HostWidget,
	FName SlotName,
	TSubclassOf<UWidget> WidgetClass,
	FName WidgetName)
{
	FUMGWidgetInfo EmptyInfo;

	if (!WidgetBlueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SetNamedSlotContent: WidgetBlueprint is required."));
		return EmptyInfo;
	}

	if (SlotName.IsNone() || !WidgetClass || WidgetName.IsNone())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SetNamedSlotContent: SlotName, WidgetClass, and WidgetName are required."));
		return EmptyInfo;
	}

	if (WidgetClass->HasAnyClassFlags(CLASS_Abstract))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("SetNamedSlotContent: '%s' is abstract and cannot be instantiated."), *WidgetClass->GetName()));
		return EmptyInfo;
	}

	if (IsParentClassPropertyName(WidgetBlueprint, WidgetName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("SetNamedSlotContent: '%s' conflicts with a C++ property on the parent class."), *WidgetName.ToString()));
		return EmptyInfo;
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SetNamedSlotContent: WidgetBlueprint has no WidgetTree."));
		return EmptyInfo;
	}

	INamedSlotInterface* SlotHost = nullptr;
	if (!HostWidget)
	{
		SlotHost = WidgetTree;
	}
	else
	{
		SlotHost = Cast<INamedSlotInterface>(HostWidget);
		if (!SlotHost)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("SetNamedSlotContent: HostWidget '%s' (%s) does not implement INamedSlotInterface."),
				*HostWidget->GetName(), *HostWidget->GetClass()->GetName()));
			return EmptyInfo;
		}
	}

	// If widget already exists in the tree, reparent it into the named slot
	UWidget* ExistingWidget = WidgetTree->FindWidget(WidgetName);
	if (ExistingWidget)
	{
		WidgetBlueprint->Modify();

		// Unparent from current panel if needed
		if (ExistingWidget->Slot && ExistingWidget->Slot->Parent)
		{
			ExistingWidget->Slot->Parent->RemoveChild(ExistingWidget);
		}

		SlotHost->SetContentForSlot(SlotName, ExistingWidget);
		WidgetBlueprint->MarkPackageDirty();

		return MakeWidgetInfo(ExistingWidget, nullptr, WidgetBlueprint);
	}

	WidgetBlueprint->Modify();

	UWidget* NewWidget = WidgetTree->ConstructWidget<UWidget>(WidgetClass, WidgetName);
	if (!NewWidget)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("SetNamedSlotContent: Failed to construct widget '%s'."), *WidgetName.ToString()));
		return EmptyInfo;
	}

	if (!WidgetBlueprint->WidgetVariableNameToGuidMap.Contains(NewWidget->GetFName()))
	{
		WidgetBlueprint->OnVariableAdded(NewWidget->GetFName());
	}

	SlotHost->SetContentForSlot(SlotName, NewWidget);
	WidgetBlueprint->MarkPackageDirty();

	return MakeWidgetInfo(NewWidget, nullptr, WidgetBlueprint);
}

// ============================================================================
// Query
// ============================================================================

FUMGWidgetTreeInfo UUMGToolSet::GetWidgets(UWidgetBlueprint* WidgetBlueprint)
{
	FUMGWidgetTreeInfo Result;

	if (!WidgetBlueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("GetWidgets: WidgetBlueprint is required."));
		return Result;
	}

	if (!WidgetBlueprint->WidgetTree)
	{
		return Result;
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;

	// Populate blueprint info
	Result.Info.ParentClass = TSubclassOf<UUserWidget>(WidgetBlueprint->ParentClass);

	if (WidgetTree->RootWidget)
	{
		Result.Info.RootWidgetClass = WidgetTree->RootWidget->GetClass();
	}

	// Collect tree hierarchy
	if (WidgetTree->RootWidget)
	{
		CollectWidgets(WidgetTree->RootWidget, nullptr, nullptr, WidgetBlueprint, Result.Widgets);
	}

	// Collect inherited named slot content
	for (const auto& Binding : WidgetTree->NamedSlotBindings)
	{
		if (Binding.Value)
		{
			CollectWidgets(Binding.Value, nullptr, nullptr, WidgetBlueprint, Result.Widgets);
		}
	}

	// Collect any remaining widgets not reached by the tree walk (e.g. named slot
	// content on inherited C++ host widgets outside the panel hierarchy).
	TSet<UWidget*> Visited;
	for (const FUMGWidgetInfo& Info : Result.Widgets)
	{
		Visited.Add(Info.Widget.Get());
	}
	WidgetTree->ForEachWidget([&](UWidget* Widget)
	{
		if (Widget && !Visited.Contains(Widget))
		{
			FUMGWidgetInfo Info;
			Info.Widget = Widget;
			Info.Parent = Widget->Slot ? Cast<UPanelWidget>(Widget->Slot->Parent) : nullptr;
			Info.Slot = Widget->Slot;
			Info.WidgetClassPath = GetResolvableClassPath(Widget->GetClass());
			Info.WidgetName = Widget->GetFName();
			Info.bInherited = IsParentClassPropertyName(WidgetBlueprint, Widget->GetFName());
			Info.bIsVariable = Widget->bIsVariable;
			Result.Widgets.Add(MoveTemp(Info));
		}
	});

	// Add placeholder entries for unbound BindWidget properties from parent class.
	// These widgets are defined in C++ but don't exist in the WidgetTree yet.
	// Widget pointer is null — callers see the expected name and class.
	// Only add when the tree has content (skip empty/uninitialized blueprints).
	TSet<FName> WidgetNamesInTree;
	for (const FUMGWidgetInfo& Info : Result.Widgets)
	{
		WidgetNamesInTree.Add(Info.WidgetName);
	}
	if (WidgetTree->RootWidget && WidgetBlueprint->ParentClass)
	{
		UClass* ParentClass = WidgetBlueprint->ParentClass;
		for (TFieldIterator<FObjectProperty> It(ParentClass, EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			// Only include properties tagged with BindWidget or BindWidgetOptional
			if (It->PropertyClass && It->PropertyClass->IsChildOf(UWidget::StaticClass())
				&& (It->HasMetaData(TEXT("BindWidget")) || It->HasMetaData(TEXT("BindWidgetOptional"))))
			{
				FName PropName = It->GetFName();
				if (!WidgetNamesInTree.Contains(PropName))
				{
					FUMGWidgetInfo Placeholder;
					// Widget is null — not in the tree
					Placeholder.WidgetClassPath = FSoftClassPath(It->PropertyClass);
					Placeholder.WidgetName = PropName;
					Placeholder.bInherited = true;
					Result.Widgets.Add(MoveTemp(Placeholder));
				}
			}
		}
	}

	// Populate counts from collected widgets
	Result.Info.WidgetCount = Result.Widgets.Num();
	for (const FUMGWidgetInfo& WidgetInfo : Result.Widgets)
	{
		if (WidgetInfo.bInherited)
		{
			Result.Info.InheritedWidgetCount++;
		}
	}

	// Count named slot bindings
	Result.Info.NamedSlotCount = WidgetTree->NamedSlotBindings.Num();
	WidgetTree->ForEachWidget([&](UWidget* Widget)
	{
		if (INamedSlotInterface* SlotHost = Cast<INamedSlotInterface>(Widget))
		{
			TArray<FName> SlotNames;
			SlotHost->GetSlotNames(SlotNames);
			for (const FName& SlotName : SlotNames)
			{
				if (SlotHost->GetContentForSlot(SlotName))
				{
					Result.Info.NamedSlotCount++;
				}
			}
		}
	});

	return Result;
}

TArray<FUMGNamedSlotEntry> UUMGToolSet::GetNamedSlots(UWidgetBlueprint* WidgetBlueprint)
{
	TArray<FUMGNamedSlotEntry> Result;

	if (!WidgetBlueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("GetNamedSlots: WidgetBlueprint is required."));
		return Result;
	}

	if (!WidgetBlueprint->WidgetTree)
	{
		return Result;
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;

	// Inherited named slots (from parent class)
	for (const auto& Binding : WidgetTree->NamedSlotBindings)
	{
		if (Binding.Value)
		{
			FUMGNamedSlotEntry Entry;
			Entry.SlotName = Binding.Key;
			// HostWidget nullptr = inherited from parent class
			Entry.ContentWidget = Binding.Value;
			Result.Add(MoveTemp(Entry));
		}
	}

	// Named slots on widget instances in the tree
	WidgetTree->ForEachWidget([&](UWidget* Widget)
	{
		if (INamedSlotInterface* SlotHost = Cast<INamedSlotInterface>(Widget))
		{
			TArray<FName> SlotNames;
			SlotHost->GetSlotNames(SlotNames);
			for (const FName& SlotName : SlotNames)
			{
				if (UWidget* Content = SlotHost->GetContentForSlot(SlotName))
				{
					FUMGNamedSlotEntry Entry;
					Entry.SlotName = SlotName;
					Entry.HostWidget = Widget;
					Entry.ContentWidget = Content;
					Result.Add(MoveTemp(Entry));
				}
			}
		}
	});

	return Result;
}

TArray<FSoftObjectPath> UUMGToolSet::ListWidgetBlueprints(const FString& FolderPath)
{
	TArray<FSoftObjectPath> Result;

	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();

	FARFilter Filter;
	Filter.ClassPaths.Add(UWidgetBlueprint::StaticClass()->GetClassPathName());
	Filter.bRecursivePaths = true;
	Filter.bRecursiveClasses = true;

	FString NormalizedPath = FolderPath;
	if (!NormalizedPath.StartsWith(TEXT("/")))
	{
		NormalizedPath = TEXT("/") + NormalizedPath;
	}
	if (!NormalizedPath.EndsWith(TEXT("/")))
	{
		NormalizedPath += TEXT("/");
	}
	Filter.PackagePaths.Add(FName(*NormalizedPath));

	TArray<FAssetData> AssetDataList;
	AssetRegistry.GetAssets(Filter, AssetDataList);

	for (const FAssetData& AssetData : AssetDataList)
	{
		Result.Add(AssetData.GetSoftObjectPath());
	}

	return Result;
}

TArray<FUMGWidgetClassEntry> UUMGToolSet::ListWidgetClasses(const FString& Filter)
{
	TArray<FUMGWidgetClassEntry> Result;

	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* Class = *It;
		if (!Class->IsChildOf(UWidget::StaticClass()))
		{
			continue;
		}
		if (Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
		{
			continue;
		}

		if (!Filter.IsEmpty() && !Class->GetName().Contains(Filter))
		{
			continue;
		}

		FUMGWidgetClassEntry Entry;
		Entry.WidgetClass = Class;
		Entry.bIsPanel = Class->IsChildOf(UPanelWidget::StaticClass());
		Result.Add(MoveTemp(Entry));
	}

	return Result;
}

// ============================================================================
// Modification
// ============================================================================

FUMGWidgetInfo UUMGToolSet::MoveWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, UPanelWidget* NewParent, int32 ChildIndex)
{
	FUMGWidgetInfo EmptyInfo;

	if (!WidgetBlueprint || !Widget)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("MoveWidget: WidgetBlueprint and Widget are required."));
		return EmptyInfo;
	}

	if (!NewParent)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("MoveWidget: NewParent is required."));
		return EmptyInfo;
	}

	// Prevent moving a widget into its own descendant
	UWidget* Ancestor = NewParent;
	while (Ancestor)
	{
		if (Ancestor == Widget)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("MoveWidget: Cannot move '%s' into its own descendant '%s'."),
				*Widget->GetName(), *NewParent->GetName()));
			return EmptyInfo;
		}
		Ancestor = Ancestor->Slot ? Cast<UWidget>(Ancestor->Slot->Parent) : nullptr;
	}

	// Check content widget child limit
	if (NewParent->IsA<UContentWidget>() && NewParent->GetChildrenCount() > 0)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("MoveWidget: NewParent '%s' (%s) already has a child. ContentWidgets accept only 1 child."),
			*NewParent->GetName(), *NewParent->GetClass()->GetName()));
		return EmptyInfo;
	}

	WidgetBlueprint->Modify();

	// Remove from current parent
	if (Widget->Slot && Widget->Slot->Parent)
	{
		Widget->Slot->Parent->RemoveChild(Widget);
	}

	// Add to new parent at specified index
	if (ChildIndex >= 0)
	{
		UPanelSlot* Slot = NewParent->InsertChildAt(ChildIndex, Widget);
		if (!Slot)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("MoveWidget: NewParent '%s' (%s) rejected widget '%s' at index %d."),
				*NewParent->GetName(), *NewParent->GetClass()->GetName(), *Widget->GetName(), ChildIndex));
			return EmptyInfo;
		}
	}
	else if (!NewParent->AddChild(Widget))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("MoveWidget: NewParent '%s' (%s) rejected widget '%s'."),
			*NewParent->GetName(), *NewParent->GetClass()->GetName(), *Widget->GetName()));
		return EmptyInfo;
	}

	WidgetBlueprint->MarkPackageDirty();
	return MakeWidgetInfo(Widget, NewParent, WidgetBlueprint);
}

bool UUMGToolSet::RemoveWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget)
{
	if (!WidgetBlueprint || !Widget)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("RemoveWidget: WidgetBlueprint and Widget are required."));
		return false;
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		return false;
	}

	// Check widget belongs to this blueprint — FindWidget searches the active tree,
	// but orphaned widgets (removed from panel but still in WidgetTree outer) need
	// to be removable too. Accept if the widget's outer is the WidgetTree.
	if (!WidgetTree->FindWidget(Widget->GetFName()) && Widget->GetOuter() != WidgetTree)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("RemoveWidget: Widget '%s' not found in this blueprint."), *Widget->GetName()));
		return false;
	}

	WidgetBlueprint->Modify();

	if (Widget == WidgetTree->RootWidget)
	{
		WidgetTree->RootWidget = nullptr;
	}

	if (Widget->Slot)
	{
		if (UPanelWidget* Parent = Widget->Slot->Parent)
		{
			Parent->RemoveChild(Widget);
		}
	}

	// Follows WidgetBlueprintEditorUtils::DeleteWidgets pattern: disconnect, reparent
	// to transient package (so ForEachSourceWidget no longer finds it), then clean GUID.
	FName WidgetName = Widget->GetFName();
	WidgetTree->RemoveWidget(Widget);
	Widget->Rename(nullptr, GetTransientPackage());

	if (WidgetBlueprint->WidgetVariableNameToGuidMap.Contains(WidgetName))
	{
		WidgetBlueprint->OnVariableRemoved(WidgetName);
	}

	WidgetBlueprint->MarkPackageDirty();

	return true;
}

FUMGWidgetInfo UUMGToolSet::RenameWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, FName NewName)
{
	FUMGWidgetInfo EmptyInfo;

	if (!WidgetBlueprint || !Widget || NewName.IsNone())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("RenameWidget: WidgetBlueprint, Widget, and NewName are required."));
		return EmptyInfo;
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		return EmptyInfo;
	}

	if (Widget->GetFName() == NewName)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("RenameWidget: Widget already has name '%s'."), *NewName.ToString()));
		return EmptyInfo;
	}

	if (WidgetTree->FindWidget(NewName) || FindObject<UObject>(WidgetTree, FStringView(*NewName.ToString())))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("RenameWidget: An object named '%s' already exists in the widget tree."), *NewName.ToString()));
		return EmptyInfo;
	}

	if (IsParentClassPropertyName(WidgetBlueprint, NewName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("RenameWidget: '%s' conflicts with a C++ property on the parent class."), *NewName.ToString()));
		return EmptyInfo;
	}

	// TODO: Move rename to a WidgetBlueprint API.
	WidgetBlueprint->Modify();

	FName OldName = Widget->GetFName();
	Widget->Rename(*NewName.ToString(), WidgetTree);

	// Always update GUID map — all widgets get GUIDs (not just variables)
	if (WidgetBlueprint->WidgetVariableNameToGuidMap.Contains(OldName))
	{
		WidgetBlueprint->OnVariableRenamed(OldName, NewName);
	}

	WidgetBlueprint->MarkPackageDirty();

	// Determine parent from Slot
	UPanelWidget* Parent = Widget->Slot ? Cast<UPanelWidget>(Widget->Slot->Parent) : nullptr;
	return MakeWidgetInfo(Widget, Parent, WidgetBlueprint);
}

bool UUMGToolSet::SetWidgetAsVariable(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, bool bIsVariable)
{
	if (!WidgetBlueprint || !Widget)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SetWidgetAsVariable: WidgetBlueprint and Widget are required."));
		return false;
	}

	if (Widget->bIsVariable == bIsVariable)
	{
		return true; // Already in desired state
	}

	WidgetBlueprint->Modify();

	Widget->bIsVariable = bIsVariable;

	// Ensure GUID exists — all widgets need GUIDs regardless of bIsVariable.
	// Only toggle the flag; never remove the GUID here (that's RemoveWidget's job).
	if (!WidgetBlueprint->WidgetVariableNameToGuidMap.Contains(Widget->GetFName()))
	{
		WidgetBlueprint->OnVariableAdded(Widget->GetFName());
	}

	WidgetBlueprint->MarkPackageDirty();
	return true;
}

UWidgetBlueprint* UUMGToolSet::ReparentWidgetBlueprint(
	UWidgetBlueprint* WidgetBlueprint,
	TSubclassOf<UUserWidget> NewParentClass)
{
	if (!WidgetBlueprint || !NewParentClass)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("ReparentWidgetBlueprint: WidgetBlueprint and NewParentClass are required."));
		return nullptr;
	}

	if (WidgetBlueprint->ParentClass == NewParentClass.Get())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("ReparentWidgetBlueprint: Already parented to '%s'."), *NewParentClass->GetName()));
		return nullptr;
	}

	WidgetBlueprint->Modify();

	WidgetBlueprint->ParentClass = NewParentClass;
	WidgetBlueprint->MarkPackageDirty();
	RegisterMissingGUIDs(WidgetBlueprint);
	FKismetEditorUtilities::CompileBlueprint(WidgetBlueprint);

	return WidgetBlueprint;
}

// ============================================================================
// Lifecycle
// ============================================================================

bool UUMGToolSet::CompileWidgetBlueprint(UWidgetBlueprint* WidgetBlueprint)
{
	if (!WidgetBlueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CompileWidgetBlueprint: WidgetBlueprint is required."));
		return false;
	}

	RegisterMissingGUIDs(WidgetBlueprint);

	// Clear bIsNewlyCreated so BindWidget validation reports errors (not just warnings).
	// The UMG compiler treats missing BindWidgets as warnings on newly-created BPs
	// (WidgetBlueprintCompiler.cpp:1284), which hides real errors from the AI.
	WidgetBlueprint->bIsNewlyCreated = false;

	// Compile — matches BlueprintEditorLibrary::CompileBlueprint pattern.
	FKismetEditorUtilities::CompileBlueprint(WidgetBlueprint, EBlueprintCompileOptions::SkipSave);

	// If compile succeeded, exit early (same check as BlueprintEditorLibrary)
	if (WidgetBlueprint->Status != BS_Error)
	{
		return true;
	}

	// Walk all graphs and collect error messages from nodes — same pattern as
	// BlueprintTools.compile_blueprint which uses ListNodesWithErrors.
	FString Errors;
	TArray<UEdGraph*> AllGraphs;
	AllGraphs.Append(WidgetBlueprint->UbergraphPages);
	AllGraphs.Append(WidgetBlueprint->FunctionGraphs);
	for (UEdGraph* Graph : AllGraphs)
	{
		if (!Graph) continue;
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (Node && Node->bHasCompilerMessage && Node->ErrorType <= (int32)EMessageSeverity::Error)
			{
				if (!Errors.IsEmpty()) Errors += TEXT("; ");
				Errors += Node->ErrorMsg;
			}
		}
	}

	// Widget-specific: BindWidget errors come through the compiler MessageLog,
	// not graph nodes. Check the blueprint's message log for those.
	if (Errors.IsEmpty())
	{
		TSharedRef<IMessageLogListing> LogListing = FCompilerResultsLog::GetBlueprintMessageLog(WidgetBlueprint);
		const TArray<TSharedRef<FTokenizedMessage>>& Messages = LogListing->GetFilteredMessages();
		for (const TSharedRef<FTokenizedMessage>& Msg : Messages)
		{
			if (Msg->GetSeverity() <= EMessageSeverity::Error)
			{
				if (!Errors.IsEmpty()) Errors += TEXT("; ");
				Errors += Msg->ToText().ToString();
			}
		}
	}

	if (Errors.IsEmpty())
	{
		Errors = TEXT("Blueprint has compile errors.");
	}

	UKismetSystemLibrary::RaiseScriptError(FString::Printf(
		TEXT("CompileWidgetBlueprint: Compilation failed. %s"), *Errors));
	return false;
}
