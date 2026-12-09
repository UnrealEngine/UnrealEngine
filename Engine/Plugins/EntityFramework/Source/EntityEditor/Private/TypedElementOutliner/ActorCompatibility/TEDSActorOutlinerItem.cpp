// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TEDSActorOutlinerItem.h"

#include "TedsTableViewerUtils.h"
#include "Columns/SlateDelegateColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "LevelInstance/LevelInstanceInterface.h"

const FSceneOutlinerTreeItemType FTEDSActorOutlinerTreeItem::Type(&FActorTreeItem::Type);

FTEDSActorOutlinerTreeItem::FTEDSActorOutlinerTreeItem(const UE::Editor::DataStorage::RowHandle& InRowHandle, AActor* InActor,
	const TSharedRef<UE::Editor::Outliner::FTedsOutlinerImpl>& InTedsOutlinerImpl)
	: FActorTreeItem(Type, InActor)
	, RowHandle(InRowHandle)
	, TedsOutlinerImpl(InTedsOutlinerImpl)
{
	UpdateDisplayStringInternal();
}

UE::Editor::DataStorage::RowHandle FTEDSActorOutlinerTreeItem::GetRowHandle() const
{
	return RowHandle;
}

void FTEDSActorOutlinerTreeItem::UpdateDisplayString()
{
	if (!UpdateDisplayStringInternal())
	{
		// Fallback to the old impl if the column or data storage is not present
		FActorTreeItem::UpdateDisplayString();
	}
}

bool FTEDSActorOutlinerTreeItem::UpdateDisplayStringInternal()
{
	using namespace UE::Editor::DataStorage;

	if (TSharedPtr<UE::Editor::Outliner::FTedsOutlinerImpl> TedsOutlinerImplPin = TedsOutlinerImpl.Pin())
	{
		if (ICoreProvider* Storage = TedsOutlinerImplPin->GetStorage())
		{
			if (FTypedElementLabelColumn* LabelColumn = Storage->GetColumn<FTypedElementLabelColumn>(RowHandle))
			{
				// If the label is update the processor to sync it to the actor label might not have run yet, so we want to fallback to the AActor
				if (!LabelColumn->Label.IsEmpty())
				{
					DisplayString = LabelColumn->Label;
					return true;
				}
			}
		}
	}
	

	return false;
}

TSharedRef<SWidget> FTEDSActorOutlinerTreeItem::GenerateLabelWidget(ISceneOutliner& Outliner, const STableRow<FSceneOutlinerTreeItemPtr>& InRow)
{
	using namespace UE::Editor::DataStorage;
	if (TSharedPtr<UE::Editor::Outliner::FTedsOutlinerImpl> TedsOutlinerImplPin = TedsOutlinerImpl.Pin())
	{
		const bool bInteractive = !IsLabelReadOnly();

		return TedsOutlinerImplPin->CreateLabelWidgetForItem(RowHandle, *this, InRow, bInteractive);
	}

	return SNullWidget::NullWidget;
}

bool FTEDSActorOutlinerTreeItem::IsLabelReadOnly() const
{
	// TODO: We have to specifically check IsActorLabelEditable() here for actors which isn't ideal - that should probably be a tag/column on actors in TEDS in the future.

	bool CanExecuteRenameRequest = false;
	if (const TSharedPtr<ISceneOutliner> SceneOutliner = WeakSceneOutliner.Pin())
	{
		CanExecuteRenameRequest = SceneOutliner->CanExecuteRenameRequest(*this);
	}

	AActor* ActorPtr = Actor.Get();
	return !(ActorPtr && ActorPtr->IsActorLabelEditable() && CanExecuteRenameRequest && CanInteract());
}