// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorTreeItem.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TypedElementOutliner/ActorCompatibility/TEDSActorOutlinerMode.h"
#include "TedsOutlinerImpl.h"

/* A hybrid item that keeps compatibility with existing FActorTreeItem features, but also stores the row handle to
 * support TEDS columns
 * Inherits from ISceneOutlinerItem - which determines what type of item you are looking at. E.G FActorTreeItem for actors
 */
struct FTEDSActorOutlinerTreeItem : public FActorTreeItem
{
public:
	
	FTEDSActorOutlinerTreeItem(const UE::Editor::DataStorage::RowHandle& InRowHandle, AActor* InActor, const TSharedRef<UE::Editor::Outliner::FTedsOutlinerImpl>& InTedsOutlinerImpl);

	/* Begin ISceneOutlinerTreeItem Implementation */
	virtual TSharedRef<SWidget> GenerateLabelWidget(ISceneOutliner& Outliner, const STableRow<FSceneOutlinerTreeItemPtr>& InRow) override;
	/* End ISceneOutlinerTreeItem Implementation */

	static const FSceneOutlinerTreeItemType Type;

	UE::Editor::DataStorage::RowHandle GetRowHandle() const;

protected:
	
	virtual void UpdateDisplayString() override;

private:

	bool UpdateDisplayStringInternal();

	// Is this item's label editable
	bool IsLabelReadOnly() const;

	const UE::Editor::DataStorage::RowHandle RowHandle;
	TWeakPtr<UE::Editor::Outliner::FTedsOutlinerImpl> TedsOutlinerImpl;
};