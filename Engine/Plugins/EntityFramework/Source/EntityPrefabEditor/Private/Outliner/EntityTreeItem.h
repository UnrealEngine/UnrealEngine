// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ActorTreeItem.h"

class FEntityTreeItem : public FActorTreeItem
{
public:
	using FActorTreeItem::FActorTreeItem;

	virtual TSharedRef<SWidget> GenerateLabelWidget(ISceneOutliner& Outliner, const STableRow<FSceneOutlinerTreeItemPtr>& InRow) override;

};
