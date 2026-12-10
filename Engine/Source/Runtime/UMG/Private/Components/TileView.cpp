// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/TileView.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TileView)

/////////////////////////////////////////////////////
// UTileView

UTileView::UTileView(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bIsVariable = true;
}

TSharedRef<STableViewBase> UTileView::RebuildListWidget()
{
	return ConstructTileView<STileView>();
}

FMargin UTileView::GetDesiredEntryPadding(UObject* Item) const
{
	return FMargin(GetHorizontalEntrySpacing() * 0.5f, GetVerticalEntrySpacing() * 0.5f);
}

float UTileView::GetTotalEntryHeight() const
{
	if (IsAligned() && !bEntrySizeIncludesEntrySpacing)
	{
		return EntryHeight + GetVerticalEntrySpacing();
	}
	else
	{
		// Matches the size given at construction, so evenly sized tiles keep the EntryWidth to EntryHeight ratio.
		return EntryHeight;
	}
}

float UTileView::GetTotalEntryWidth() const
{
	if (IsAligned() && !bEntrySizeIncludesEntrySpacing)
	{
		return EntryWidth + GetHorizontalEntrySpacing();
	}
	else
	{
		return EntryWidth;
	}
}

void UTileView::SetEntryHeight(float NewHeight)
{
	EntryHeight = NewHeight;
	if (MyTileView.IsValid())
	{
		MyTileView->SetItemHeight(GetTotalEntryHeight());
	}
}

void UTileView::SetEntryWidth(float NewWidth)
{
	EntryWidth = NewWidth;
	if (MyTileView.IsValid())
	{
		MyTileView->SetItemWidth(GetTotalEntryWidth());
	}
}

void UTileView::SynchronizeProperties()
{
	Super::SynchronizeProperties();

	// UListView pushes EntryAlignment for lists; tiles are aligned by TileAlignment.
	if (MyTileView.IsValid())
	{
		MyTileView->SetItemAlignment(TileAlignment);
	}
}

void UTileView::BP_SetTileAlignment(EListItemAlignment NewAlignment)
{
	TileAlignment = NewAlignment;
	if (MyTileView.IsValid())
	{
		MyTileView->SetItemAlignment(NewAlignment);
	}
}

bool UTileView::IsAligned() const
{
	return TileAlignment == EListItemAlignment::LeftAligned
		|| TileAlignment == EListItemAlignment::RightAligned
		|| TileAlignment == EListItemAlignment::CenterAligned;
}

void UTileView::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);

	MyTileView.Reset();
}


/////////////////////////////////////////////////////
