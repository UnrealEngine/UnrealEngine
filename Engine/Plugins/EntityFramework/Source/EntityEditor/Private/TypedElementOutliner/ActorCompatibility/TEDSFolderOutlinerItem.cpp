// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TEDSFolderOutlinerItem.h"

#include "Columns/SlateDelegateColumns.h"

const FSceneOutlinerTreeItemType FTEDSFolderOutlinerTreeItem::Type(&FActorFolderTreeItem::Type);

FTEDSFolderOutlinerTreeItem::FTEDSFolderOutlinerTreeItem(const UE::Editor::DataStorage::RowHandle& InRowHandle, const FFolder& InFolder,
	const TWeakObjectPtr<UWorld>& InWorld, const TSharedRef<UE::Editor::Outliner::FTedsOutlinerImpl>& InTedsOutlinerImpl)
		: FActorFolderTreeItem(InFolder, InWorld)
		, RowHandle(InRowHandle)
		, TedsOutlinerImpl(InTedsOutlinerImpl)
{
	
}

bool FTEDSFolderOutlinerTreeItem::IsLabelReadOnly() const
{
	bool CanExecuteRenameRequest = false;
	if (const TSharedPtr<ISceneOutliner> SceneOutliner = WeakSceneOutliner.Pin())
	{
		CanExecuteRenameRequest = SceneOutliner->CanExecuteRenameRequest(*this);
	}

	return CanExecuteRenameRequest && CanInteract();
}

TSharedRef<SWidget> FTEDSFolderOutlinerTreeItem::GenerateLabelWidget(ISceneOutliner& Outliner, const STableRow<FSceneOutlinerTreeItemPtr>& InRow)
{
	const bool bInteractive = Outliner.GetMode()->IsInteractive();
	
	return TedsOutlinerImpl.IsValid()? TedsOutlinerImpl.Pin()->CreateLabelWidgetForItem(RowHandle, *this, InRow, bInteractive) : SNullWidget::NullWidget;
}

UE::Editor::DataStorage::RowHandle FTEDSFolderOutlinerTreeItem::GetRowHandle() const
{
	return RowHandle;
}
