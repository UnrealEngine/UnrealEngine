// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Input/Reply.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SBox;

namespace UE::AssetProvenanceUI
{
class FProvenanceViewerApp;

/**
 * The provenance viewer: a navigation bar above the lineage of the manifest it displays. Keeps InApp alive. Handles the
 * viewer's commands for itself and its children, including the mouse's back and forward buttons.
 *
 * Each history entry gets a lineage widget of its own, kept for as long as Back or Forward can reach the entry, so
 * returning to it shows it exactly as it was left.
 */
class SProvenanceViewer : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SProvenanceViewer) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<FProvenanceViewerApp>& InApp);

	//~ Begin SWidget Interface
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	//~ End SWidget Interface

private:

	TSharedPtr<FProvenanceViewerApp> App;

	/** Shows the lineage widget of the displayed history entry. */
	TSharedPtr<SBox> LineageSlot;

	/** The lineage widget of each history entry still in the history, by FProvenanceNavigationViewModel location id. */
	TMap<int32, TSharedRef<SWidget>> LineagesByLocation;

	/** Shows the displayed entry's lineage, building it if it has none yet, and drops those of entries no longer in the history. */
	void ShowCurrentLineage();

	void OnLocationChanged();
};
}
