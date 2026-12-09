// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorFolderTreeItem.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsOutlinerImpl.h"


namespace UE::Editor::Outliner
{
	class FTedsOutlinerImpl;
}

/* A hybrid item that keeps compatibility with existing FActorFolderTreeItem features, but also stores the row handle to
 * support TEDS columns
 * Inherits from ISceneOutlinerItem - which determines what type of item you are looking at. E.G FActorTreeItem for actors
 */
struct FTEDSFolderOutlinerTreeItem : public FActorFolderTreeItem
{
public:
	
	FTEDSFolderOutlinerTreeItem(const UE::Editor::DataStorage::RowHandle& InRowHandle, const FFolder& InFolder, const TWeakObjectPtr<UWorld>& InWorld, const TSharedRef<UE::Editor::Outliner::FTedsOutlinerImpl>& InTedsOutlinerImpl);

	/* Begin ISceneOutlinerTreeItem Implementation */
	virtual TSharedRef<SWidget> GenerateLabelWidget(ISceneOutliner& Outliner, const STableRow<FSceneOutlinerTreeItemPtr>& InRow) override;
	/* End ISceneOutlinerTreeItem Implementation */

	static const FSceneOutlinerTreeItemType Type;

	UE::Editor::DataStorage::RowHandle GetRowHandle() const;

private:
	// Is this item's label editable
	bool IsLabelReadOnly() const;
	
private:
	const UE::Editor::DataStorage::RowHandle RowHandle;
	TWeakPtr<UE::Editor::Outliner::FTedsOutlinerImpl> TedsOutlinerImpl;
};