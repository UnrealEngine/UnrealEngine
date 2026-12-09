// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGScannerStepReader.h"

#include "Blueprint/IUserListEntry.h"
#include "Blueprint/IUserObjectListEntry.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/DynamicEntryBoxBase.h"
#include "Components/ListView.h"
#include "Components/ListViewBase.h"
#include "Components/NamedSlotInterface.h"
#include "Components/PanelWidget.h"
#include "Components/WidgetContainer.h"
#include "UMGScannerExtensions.h"
#include "UObject/UnrealType.h"

namespace UE::UMGScanner
{
void GetChildWidgets(const UWidget& Widget, TArray<const UWidget*>& OutChildren, bool bIncludeEntries)
{
	if (const UPanelWidget* Panel = Cast<UPanelWidget>(&Widget))
	{
		for (int32 Index = 0; Index < Panel->GetChildrenCount(); ++Index)
		{
			OutChildren.Add(Panel->GetChildAt(Index));
		}
	}
	else if (const INamedSlotInterface* NamedSlots = Cast<INamedSlotInterface>(&Widget))
	{
		// A user widget, or a plain widget with named slots such as UExpandableArea.
		const UUserWidget* UserWidget = Cast<UUserWidget>(&Widget);
		if (UserWidget && UserWidget->WidgetTree && UserWidget->WidgetTree->RootWidget)
		{
			OutChildren.Add(UserWidget->WidgetTree->RootWidget);
		}
		TArray<FName> SlotNames;
		NamedSlots->GetSlotNames(SlotNames);
		for (const FName SlotName : SlotNames)
		{
			OutChildren.AddUnique(NamedSlots->GetContentForSlot(SlotName));
		}
	}
	else if (bIncludeEntries)
	{
		if (const IWidgetContainer* Container = Cast<IWidgetContainer>(&Widget))
		{
			Container->ForEachContainedWidget([&OutChildren](UWidget& Child)
			{
				OutChildren.Add(&Child);
			});
		}
	}
	OutChildren.RemoveAll([](const UWidget* Child) { return Child == nullptr; });
}

const UWidget* GetParentWidget(const UWidget& Widget)
{
	if (const UPanelWidget* Parent = Widget.GetParent())
	{
		return Parent;
	}
	if (const IUserListEntry* Entry = Cast<IUserListEntry>(&Widget))
	{
		if (const UListViewBase* List = Entry->GetOwningListView())
		{
			return List;
		}
	}
	if (const UWidgetTree* Tree = Cast<UWidgetTree>(Widget.GetOuter()))
	{
		// A dynamic entry is created in the tree of the user widget that holds the box (its pool is outered there)
		// and keeps no reference back to the box.
		if (const UUserWidget* EntryWidget = Cast<UUserWidget>(&Widget))
		{
			const UDynamicEntryBoxBase* OwningBox = nullptr;
			Tree->ForEachWidget([EntryWidget, &OwningBox](UWidget* Candidate)
			{
				const UDynamicEntryBoxBase* Box = Cast<UDynamicEntryBoxBase>(Candidate);
				if (!OwningBox && Box && Box->GetAllEntries().Contains(EntryWidget))
				{
					OwningBox = Box;
				}
			});
			if (OwningBox)
			{
				return OwningBox;
			}
		}
		return Cast<UUserWidget>(Tree->GetOuter());
	}
	return nullptr;
}

bool IsAuthoredName(const UWidget& Widget)
{
	const FName Name = Widget.GetFName();
	return Name.GetNumber() == NAME_NO_NUMBER_INTERNAL || Name.GetComparisonIndex() != Widget.GetClass()->GetFName().GetComparisonIndex();
}

bool BlocksHitTesting(const UWidget& Widget)
{
	return !UWidget::ConvertSerializedVisibilityToRuntime(Widget.GetVisibility()).AreChildrenHitTestVisible();
}

bool IsPropertyBound(const UWidget& Widget, const FName DelegateName)
{
	// Some delegate members are deprecated for direct access, so they are read by name, the way UWidgetBlueprintGeneratedClass binds them.
	const FDelegateProperty* BindingProperty = FindFProperty<FDelegateProperty>(Widget.GetClass(), DelegateName);
	return BindingProperty && BindingProperty->GetPropertyValuePtr_InContainer(&Widget)->IsBound();
}

const UObject* GetEntryItem(const UWidget& Widget)
{
	if (const IUserObjectListEntry* ObjectEntry = Cast<IUserObjectListEntry>(&Widget))
	{
		return ObjectEntry->GetListItem<UObject>();
	}
	// An entry that is not an object entry still has an item in its list.
	const UUserWidget* UserWidget = Cast<UUserWidget>(&Widget);
	const IUserListEntry* Entry = Cast<IUserListEntry>(UserWidget);
	if (const UListView* List = Entry ? Cast<UListView>(Entry->GetOwningListView()) : nullptr)
	{
		if (const TObjectPtr<UObject>* Item = List->ItemFromEntryWidget(*UserWidget))
		{
			return *Item;
		}
	}
	return nullptr;
}

}
