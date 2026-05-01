// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsOutlinerItem.h"

#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "HAL/PlatformApplicationMisc.h"
#include "TedsOutlinerImpl.h"
#include "TedsTableViewerUtils.h"

#include "UObject/PropertyBagRepository.h"

#include "Columns/TedsOutlinerColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"


#include "UObject/InstanceDataObjectUtils.h"

#define LOCTEXT_NAMESPACE "TedsOutliner"

namespace UE::Editor::Outliner
{
const FSceneOutlinerTreeItemType FTedsOutlinerTreeItem::Type(&ISceneOutlinerTreeItem::Type);

FTedsOutlinerTreeItem::FTedsOutlinerTreeItem(const DataStorage::RowHandle& InRowHandle,
	const TWeakPtr<const FTedsOutlinerImpl>& InTedsOutlinerImpl)
	: ISceneOutlinerTreeItem(Type)
	, RowHandle(InRowHandle)
	, TedsOutlinerImpl(InTedsOutlinerImpl)
{
	if (const TSharedPtr<const FTedsOutlinerImpl> TedsOutlinerImplPin = TedsOutlinerImpl.Pin())
	{
		const FTedsOutlinerExpansionStateBridge& Bridge = TedsOutlinerImplPin->GetExpansionStateBridge();
		
		if (Bridge.GetExpansionState.IsSet())
		{
			Flags.bIsExpanded = Bridge.GetExpansionState(RowHandle);
		}
	
	}
}

bool FTedsOutlinerTreeItem::IsValid() const
{
	return true; // TEDS-Outliner TODO: check with TEDS if the item is valid?
}

FSceneOutlinerTreeItemID FTedsOutlinerTreeItem::GetID() const
{
	return FSceneOutlinerTreeItemID(RowHandle);
}

FString FTedsOutlinerTreeItem::GetDisplayString() const
{
	using namespace UE::Editor::DataStorage;

	if (const TSharedPtr<const FTedsOutlinerImpl> TedsOutlinerImplPin = TedsOutlinerImpl.Pin())
	{
		if (const FTypedElementLabelColumn* LabelColumn = TedsOutlinerImplPin->GetStorage()->GetColumn<FTypedElementLabelColumn>(RowHandle))
		{
			return LabelColumn->Label;
		}
		if (const FUObjectIdNameColumn* NameColumn = TedsOutlinerImplPin->GetStorage()->GetColumn<FUObjectIdNameColumn>(RowHandle))
		{
			return NameColumn->IdName.ToString();
		}
	}
	

	return TEXT("TEDS Item");
}

bool FTedsOutlinerTreeItem::CanInteract() const
{
	return Flags.bInteractive;
}

TSharedRef<SWidget> FTedsOutlinerTreeItem::GenerateLabelWidget(ISceneOutliner& Outliner,
	const STableRow<FSceneOutlinerTreeItemPtr>& InRow)
{
	if (TSharedPtr TedsOutlinerImplPin = TedsOutlinerImpl.Pin())
	{
		return TedsOutlinerImplPin->CreateLabelWidgetForItem(RowHandle, *this, InRow, CanInteract());
	}
	return SNullWidget::NullWidget;
}

void FTedsOutlinerTreeItem::GenerateContextMenu(UToolMenu* Menu, SSceneOutliner& Outliner)
{
	using namespace UE::Editor::DataStorage;
	ICoreProvider* DataStorageInterface = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	FToolMenuSection& Section = Menu->FindOrAddSection("Options", LOCTEXT("Options Section", "Options"));
	// Favorites
	{
		if (DataStorageInterface->HasColumns<FFavoriteTag>(RowHandle))
		{
			Section.AddMenuEntry
			(
				"RemoveFromFavorites",
				LOCTEXT("RemoveFromFavorites_Title", "Remove From Favorites"),
				LOCTEXT("RemoveFromFavorites_ToolTip", "Removes the item from Favorites"),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "PropertyWindow.Favorites_Disabled"),
				FUIAction
				(
					FExecuteAction::CreateLambda([this, DataStorageInterface]()
						{
							if (!DataStorageInterface)
							{
								return;
							}
							DataStorageInterface->AddColumn<FTypedElementSyncFromWorldTag>(RowHandle);
							DataStorageInterface->RemoveColumn<FFavoriteTag>(RowHandle);
						})
				)
			);
		}
		else
		{
			Section.AddMenuEntry
			(
				"AddToFavorites",
				LOCTEXT("AddToFavorites_Title", "Add To Favorites"),
				LOCTEXT("AddToFavorites_ToolTip", "Adds the item to Favorites"),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Star"),
				FUIAction
				(
					FExecuteAction::CreateLambda([this, DataStorageInterface]()
						{
							if (!DataStorageInterface)
							{
								return;
							}
							DataStorageInterface->AddColumn<FTypedElementSyncFromWorldTag>(RowHandle);
							DataStorageInterface->AddColumn<FFavoriteTag>(RowHandle);
						})
				)
			);
		}
		Section.InsertPosition = FToolMenuInsert(NAME_None, EToolMenuInsertType::First);
	}

	if (FTedsOutlinerContextMenuColumn* Column = DataStorageInterface->GetColumn<FTedsOutlinerContextMenuColumn>(RowHandle))
	{
		if (Column->OnCreateContextMenu && Column->OnCreateContextMenu->IsBound())
		{
			Column->OnCreateContextMenu->Execute(Menu, Outliner);
		}
	}
}

void FTedsOutlinerTreeItem::OnExpansionChanged()
{
	if (TSharedPtr<const FTedsOutlinerImpl> TedsOutlinerImplPin = TedsOutlinerImpl.Pin())
	{
		const FTedsOutlinerExpansionStateBridge& Bridge = TedsOutlinerImplPin->GetExpansionStateBridge();
		
		if (Bridge.SetExpansionState.IsSet())
		{
			Bridge.SetExpansionState(RowHandle, Flags.bIsExpanded);
		}
	}
}

DataStorage::RowHandle FTedsOutlinerTreeItem::GetRowHandle() const
{
	return RowHandle;
}
} // namespace UE::Editor::Outliner

#undef LOCTEXT_NAMESPACE