// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavigationPathfindingViewModel.h"
#include "NavigationStateModel.h"
#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Input/SButton.h"

class SWidget;
class STableViewBase;

/** Shared action sizing for recorded pathfind cards, lists, and menus. */
class SNavigationPathfindingAction : public SButton
{
public:
	void Construct(const FArguments& Arguments);
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
};

/** Query and item rows share pointer and keyboard preview behavior. */
class SNavigationPathfindingPreviewRow : public SButton
{
public:
	SLATE_BEGIN_ARGS(SNavigationPathfindingPreviewRow)
	{
	}
		SLATE_ARGUMENT(TSharedPtr<FNavigationEventReadModel>, Model)
		SLATE_ARGUMENT(FNavigationPathfindingTarget, Target)
		SLATE_EVENT(FSimpleDelegate, OnSelected)
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()

	void Construct(const FArguments& Arguments);
	bool IsQuerySelected() const;
	virtual ~SNavigationPathfindingPreviewRow() override;
	virtual FReply OnFocusReceived(const FGeometry& Geometry, const FFocusEvent& Event) override;
	virtual void OnFocusLost(const FFocusEvent& Event) override;

private:
	TSharedPtr<FNavigationEventReadModel> Model;
	FNavigationPathfindingTarget Target;
};

/** Highlights a recorded item in the viewport while the pointer is over the row, without taking clicks. */
class SNavigationPathfindingHoverRow : public SBorder
{
public:
	SLATE_BEGIN_ARGS(SNavigationPathfindingHoverRow)
	{
	}
		SLATE_ARGUMENT(TSharedPtr<FNavigationEventReadModel>, Model)
		SLATE_ARGUMENT(FNavigationPathfindingTarget, Target)
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()

	void Construct(const FArguments& Arguments);
	virtual ~SNavigationPathfindingHoverRow() override;
	virtual void OnMouseEnter(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual void OnMouseLeave(const FPointerEvent& Event) override;

private:
	TSharedPtr<FNavigationEventReadModel> Model;
	FNavigationPathfindingTarget Target;
};

namespace UE::Navigation::Rewind
{
	/** True when a row for this target has an item to highlight. */
	bool CanPreviewTarget(const FNavigationPathfindingTarget& Target);
	/** Wraps a row so hovering it highlights the target; the row is returned as is when there is nothing to highlight. */
	TSharedRef<SWidget> MakeHoverPreviewRow(TSharedRef<FNavigationEventReadModel> Model,
		const FNavigationPathfindingTarget& Target, TSharedRef<SWidget> Content);
	/** Places detail actions beside the wrapping label and value at the row's center. */
	TSharedRef<SWidget> MakePathfindingDetailRow(const FText& Label, const FText& Value,
		const FText& ToolTip, TAttribute<float> ValueWrapWidth,
		TSharedPtr<SWidget> Actions = nullptr);
	TSharedRef<SWidget> MakeQueryFocus(TSharedRef<FNavigationEventReadModel> Model,
		FNavigationPathfindingQueryKey Key, FSimpleDelegate OnSelected);
	TSharedRef<SWidget> MakePathfindingItemActions(TSharedRef<FNavigationEventReadModel> Model,
		const FNavigationPathfindingTarget& Target, const FBox& Bounds);
	TSharedRef<SWidget> MakePathfindingIssueCard(TSharedRef<FNavigationEventReadModel> Model,
		const FNavigationPathfindingIssue& Issue);
	/** A nonzero WorldId excludes requests with missing or different recorded mesh worlds. */
	TSharedRef<SWidget> MakeDirtyPathfindingMenu(TSharedRef<FNavigationEventReadModel> Model,
		const FString& Source, uint64 NavDataId, TOptional<FNavigationTileKey> Tile, double Time, double Begin, uint64 WorldId = 0);
	TSharedRef<SWidget> MakeQueryDirtyList(TSharedRef<FNavigationEventReadModel> Model,
		FNavigationPathfindingQueryKey Key, double Time);
}
