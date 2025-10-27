// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsOutlinerMode.h"

#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementSelectionColumns.h"
#include "FolderTreeItem.h"
#include "TedsDragDropOp.h"
#include "TedsDropOperationsColumnsHelpers.h"
#include "TedsDropOperationsFactory.h"
#include "TedsDropOperationsUtility.h"
#include "TedsOutlinerHierarchy.h"
#include "TedsOutlinerItem.h"
#include "ToolMenus.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TedsOutlinerMode)

#define LOCTEXT_NAMESPACE "TedsOutlinerMode"

namespace UE::Editor::Outliner
{
	namespace Private
	{
		static FName ContextMenuName("TedsOutlinerContextMenu");
	} // namespace Private

FTedsOutlinerMode::FTedsOutlinerMode(const FTedsOutlinerParams& InParams)
	: ISceneOutlinerMode(InParams.SceneOutliner)
{	
	TedsOutlinerImpl = MakeShared<FTedsOutlinerImpl>(InParams, this, false /* bHybridMode */);
	TedsOutlinerImpl->Init();
	TedsOutlinerImpl->OnSelectionChanged().AddRaw(this, &FTedsOutlinerMode::OnSelectionChanged);
	
	TedsOutlinerImpl->IsItemCompatible().BindLambda([](const ISceneOutlinerTreeItem& Item)
	{
		return Item.IsA<FTedsOutlinerTreeItem>();
	});
}

FTedsOutlinerMode::~FTedsOutlinerMode()
{
	if (TedsOutlinerImpl)
	{
		TedsOutlinerImpl->OnSelectionChanged().RemoveAll(this);
		TedsOutlinerImpl->UnregisterQueries();
	}
}

void FTedsOutlinerMode::Rebuild()
{
	Hierarchy = CreateHierarchy();
}

void FTedsOutlinerMode::OnSelectionChanged()
{
	TOptional<FName> SelectionSetName = TedsOutlinerImpl->GetSelectionSetName();
	DataStorage::ICoreProvider* Storage = TedsOutlinerImpl->GetStorage();
	
	// The selection in TEDS was changed, update the outliner to respond
	SceneOutliner->SetSelection([SelectionSetName, Storage](ISceneOutlinerTreeItem& InItem) -> bool
	{
		if(const FTedsOutlinerTreeItem* TedsItem = InItem.CastTo<FTedsOutlinerTreeItem>())
		{
			const DataStorage::RowHandle RowHandle = TedsItem->GetRowHandle();

			if(const FTypedElementSelectionColumn* SelectionColumn = Storage->GetColumn<FTypedElementSelectionColumn>(RowHandle))
			{
				return SelectionColumn->SelectionSet == SelectionSetName;
			}
		}
		return false;
	});

	if (FTedsOutlinerSelectionChangeColumn* SelectionChangeColumn = Storage->GetColumn<FTedsOutlinerSelectionChangeColumn>(TedsOutlinerImpl->GetOutlinerRowHandle()))
	{
		SelectionChangeColumn->OnSelectionChanged.Broadcast();
	}
}

void FTedsOutlinerMode::SynchronizeSelection()
{
	OnSelectionChanged();
}

void FTedsOutlinerMode::OnItemSelectionChanged(FSceneOutlinerTreeItemPtr Item, ESelectInfo::Type SelectionType, const FSceneOutlinerItemSelection& Selection)
{
	if(SelectionType == ESelectInfo::Direct)
	{
		return; // Direct selection means we selected from outside the Outliner i.e through TEDS, so we don't need to redo the column addition
	}

	TArray<DataStorage::RowHandle> RowHandles;
	
	// The selection in the Outliner changed, update TEDS
	Selection.ForEachItem([&RowHandles](FSceneOutlinerTreeItemPtr& Item)
	{
		if(FTedsOutlinerTreeItem* TedsItem = Item->CastTo<FTedsOutlinerTreeItem>())
		{
			RowHandles.Add(TedsItem->GetRowHandle());
		}
	});

	TedsOutlinerImpl->SetSelection(RowHandles);
}

TSharedPtr<FDragDropOperation> FTedsOutlinerMode::CreateDragDropOperation(const FPointerEvent& MouseEvent, const TArray<FSceneOutlinerTreeItemPtr>& InTreeItems) const
{
	FRowHandleArray DraggedRowHandles;

	for(const FSceneOutlinerTreeItemPtr& Item :InTreeItems)
	{
		const FTedsOutlinerTreeItem* TedsItem = Item->CastTo<FTedsOutlinerTreeItem>();
		if(ensureMsgf(TedsItem, TEXT("We should only have TEDS items in the TEDS Outliner")))
		{
			DraggedRowHandles.Add(TedsItem->GetRowHandle());
		}
	}

	return Widgets::FTedsDragDropOp::New(MoveTemp(DraggedRowHandles));
}

bool FTedsOutlinerMode::ParseDragDrop(FSceneOutlinerDragDropPayload& OutPayload, const FDragDropOperation& Operation) const
{
	if (Operation.IsOfType<Widgets::FTedsDragDropOp>())
	{
		const Widgets::FTedsDragDropOp& TedsOperation = static_cast<const Widgets::FTedsDragDropOp&>(Operation);

		for (RowHandle SourceRow : TedsOperation.GetRows())
		{
			if (FSceneOutlinerTreeItemPtr Item = SceneOutliner->GetTreeItem(SourceRow))
			{
				OutPayload.DraggedItems.Add(Item);
			}
		}
	}
	return true; // Always return true since we support external drops as well
}

FSceneOutlinerDragValidationInfo FTedsOutlinerMode::ValidateDrop(const ISceneOutlinerTreeItem& DropTarget, const FSceneOutlinerDragDropPayload& Payload) const
{
	ICoreProvider* Storage = TedsOutlinerImpl->GetStorage();
	FRowHandleArray DraggedRowHandles;

	// External drop
	if (Payload.DraggedItems.IsEmpty())
	{
		DragAndDrop::GetRowsFromData(DraggedRowHandles, Payload.SourceOperation);
	}
	else
	{
		Payload.ForEachItem<FTedsOutlinerTreeItem>([&DraggedRowHandles](FTedsOutlinerTreeItem& TedsItem)
		{
			DraggedRowHandles.Add(TedsItem.GetRowHandle());
		});
	}

	// TODO: The Outliner considers a drop onto empty area as a drop onto an empty FFolderTreeItem, we need to handle that case by providing
	// that info to the operations somehow
	if (const FTedsOutlinerTreeItem* TedsDropTarget = DropTarget.CastTo<FTedsOutlinerTreeItem>())
	{
		if (UDropOperationsFactory* DropFactory = Storage->FindFactory<UDropOperationsFactory>())
		{
			FText Description;
			
			for (RowHandle SourceRow : DraggedRowHandles.GetRows())
			{
				FScopedRow InputRow = DropFactory->CreateInputRowScoped(TedsDropTarget->GetRowHandle(), SourceRow, true);
 
				bool bResult = DropFactory->Test(InputRow.GetRow()) != InvalidRowHandle;

				// Currently the description of the last operation will take precedence, we might want support for batched tests in the future
				if (FText* DescriptionPtr = DragAndDrop::Helpers::GetDescription(*Storage, InputRow.GetRow()))
				{
					Description = *DescriptionPtr;
				}

				// Currently only accept drops if all the rows are compatible with an operation
				if (!bResult)
				{
					return FSceneOutlinerDragValidationInfo(ESceneOutlinerDropCompatibility::IncompatibleGeneric, Description);
				}
			}
			return FSceneOutlinerDragValidationInfo(ESceneOutlinerDropCompatibility::CompatibleGeneric, Description);
		}
	}

	return FSceneOutlinerDragValidationInfo(ESceneOutlinerDropCompatibility::IncompatibleGeneric, LOCTEXT("InvalidDrop", "Invalid Drop target"));
}

void FTedsOutlinerMode::OnDrop(ISceneOutlinerTreeItem& DropTarget, const FSceneOutlinerDragDropPayload& Payload, const FSceneOutlinerDragValidationInfo& ValidationInfo) const
{
	ICoreProvider* Storage = TedsOutlinerImpl->GetStorage();

	FRowHandleArray DraggedRowHandles;

	if (Payload.DraggedItems.IsEmpty())
	{
		DragAndDrop::GetRowsFromData(DraggedRowHandles, Payload.SourceOperation);
	}
	else
	{
		Payload.ForEachItem<FTedsOutlinerTreeItem>([&DraggedRowHandles](FTedsOutlinerTreeItem& TedsItem)
		{
			DraggedRowHandles.Add(TedsItem.GetRowHandle());
		});
	}

	if (const FTedsOutlinerTreeItem* TedsItem = DropTarget.CastTo<FTedsOutlinerTreeItem>())
	{
		if (ValidationInfo.CompatibilityType == ESceneOutlinerDropCompatibility::CompatibleGeneric)
		{
			if (UDropOperationsFactory* DropFactory = Storage->FindFactory<UDropOperationsFactory>())
			{
				for (RowHandle SourceRow : DraggedRowHandles.GetRows())
				{
					FScopedRow InputRow = DropFactory->CreateInputRowScoped(TedsItem->GetRowHandle(), SourceRow, false);
					(void)DropFactory->Apply(InputRow.GetRow());
				}
			}
		}
	}
}

TSharedPtr<SWidget> FTedsOutlinerMode::CreateContextMenu()
{
	UToolMenus* ToolMenus = UToolMenus::Get();

	if (!ToolMenus->IsMenuRegistered(Private::ContextMenuName))
	{
		UToolMenu* Menu = ToolMenus->RegisterMenu(Private::ContextMenuName);
		Menu->AddDynamicSection("DynamicHierarchySection", FNewToolMenuDelegate::CreateLambda([](UToolMenu* InMenu)
		{
			if(UTedsOutlinerMenuContext* TedsOutlinerMenuContext = InMenu->FindContext<UTedsOutlinerMenuContext>())
			{
				if(SSceneOutliner* SceneOutliner = TedsOutlinerMenuContext->OwningSceneOutliner)
				{
					TArray<FSceneOutlinerTreeItemPtr> Selection = SceneOutliner->GetTree().GetSelectedItems();

					if(Selection.Num() == 1)
					{
						Selection[0]->GenerateContextMenu(InMenu, *SceneOutliner);
					}
				}
			}
			
		}));
	}

	UTedsOutlinerMenuContext* TedsOutlinerMenuContext = NewObject<UTedsOutlinerMenuContext>();
	TedsOutlinerMenuContext->OwningSceneOutliner = SceneOutliner;
	
	FToolMenuContext MenuContext;
	MenuContext.AddObject(TedsOutlinerMenuContext);

	return UToolMenus::Get()->GenerateWidget(Private::ContextMenuName, MenuContext);
}

void FTedsOutlinerMode::Tick()
{
	TedsOutlinerImpl->Tick();
}

TUniquePtr<ISceneOutlinerHierarchy> FTedsOutlinerMode::CreateHierarchy()
{
	return MakeUnique<FTedsOutlinerHierarchy>(this, TedsOutlinerImpl.ToSharedRef());
}
} // namespace UE::Editor::Outliner

#undef LOCTEXT_NAMESPACE
