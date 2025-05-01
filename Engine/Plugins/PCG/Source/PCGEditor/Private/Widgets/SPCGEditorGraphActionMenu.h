// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SGraphActionMenu.h"
#include "SGraphEditorActionMenu.h"
#include "SPCGEditorGraphActionWidget.h"

class SPCGEditorGraphActionMenu : public SGraphEditorActionMenu
{
	SLATE_BEGIN_ARGS(SPCGEditorGraphActionMenu)
			: _GraphObj(nullptr)
			, _NewNodePosition(FVector2f::ZeroVector)
			, _AutoExpandActionMenu(false) {}

		SLATE_ARGUMENT(UEdGraph*, GraphObj)
		SLATE_ARGUMENT(FDeprecateSlateVector2D, NewNodePosition)
		SLATE_ARGUMENT(TArray<UEdGraphPin*>, DraggedFromPins)
		SLATE_ARGUMENT(SGraphEditor::FActionMenuClosed, OnClosedCallback)
		SLATE_ARGUMENT(bool, AutoExpandActionMenu)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		GraphObj = InArgs._GraphObj;
		DraggedFromPins = InArgs._DraggedFromPins;
		NewNodePosition = InArgs._NewNodePosition;
		OnClosedCallback = InArgs._OnClosedCallback;
		AutoExpandActionMenu = InArgs._AutoExpandActionMenu;

		// This mirrors the default SGraphActionMenu
		SBorder::Construct(SBorder::FArguments()
			.BorderImage(FAppStyle::GetBrush("Menu.Background"))
			.Padding(5.0f)
			[
				SNew(SBox)
				.WidthOverride(400.0f)
				.HeightOverride(400.0f)
				[
					SAssignNew(GraphActionMenu, SGraphActionMenu)
					.GraphObj(GraphObj)
					.OnActionSelected(this, &SPCGEditorGraphActionMenu::OnActionSelected)
					.OnCollectAllActions(this, &SPCGEditorGraphActionMenu::CollectAllActions)
					.AutoExpandActionMenu(AutoExpandActionMenu)
					.DraggedFromPins(DraggedFromPins)
					.OnCreateWidgetForAction(this, &SPCGEditorGraphActionMenu::OnCreateWidgetForAction)
				]
			]
		);
	}

	TSharedRef<SWidget> OnCreateWidgetForAction(FCreateWidgetForActionData* const Data) const
	{
		return SNew(SPCGGraphActionWidget, Data);
	}
};
