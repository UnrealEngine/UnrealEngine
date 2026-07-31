// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/Constraints/ViewModels/BakeConstraintsViewModel.h"
#include "Input/Reply.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class IStructureDetailsView;
class ITableRow;
class STableViewBase;

namespace UE::ControlRigEditor
{
/**
 * Bake dialog content: a read-only list of the constraints being baked, the bake settings, and OK / Cancel buttons.
 * Driven entirely by an FBakeConstraintsViewModel. The hosting window is owned by whoever summons this view; the view
 * requests teardown through OnRequestClose rather than managing the window itself.
 */
class SBakeConstraintsView : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SBakeConstraintsView) {}
		/** Fired when the view wants its hosting window closed (OK after baking, or Cancel). */
		SLATE_EVENT(FSimpleDelegate, OnRequestClose)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<FBakeConstraintsViewModel>& InViewModel);

private:

	TSharedPtr<FBakeConstraintsViewModel> ViewModel;

	/** Structure details view editing the bake settings. */
	TSharedPtr<IStructureDetailsView> DetailsView;

	/** List view displaying the constraints to bake. */
	TSharedPtr<SListView<TSharedPtr<FConstraintListItem>>> ListView;

	/** Fired to request the hosting window be closed. */
	FSimpleDelegate OnRequestClose;

	/** Builds the read-only list of constraints to bake. */
	TSharedRef<SWidget> CreateConstraintListView();
	/** Generates a (non-interactive) row summarising a single constraint. */
	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FConstraintListItem> InItem, const TSharedRef<STableViewBase>& OwnerTable);
	/** Re-generates the rows after the view model's set of constraints to bake changes. */
	void OnItemsToBakeChanged();

	/** Builds the structure details view editing the bake settings. */
	TSharedRef<SWidget> CreateBakeSettingsView();

	/** Builds the OK / Cancel button row. */
	TSharedRef<SWidget> CreateButtonRow();

	/** Bakes via the view model then requests the window be closed. */
	FReply OnBakeClicked();
	/** Bakes and deletes the constraints via the view model then requests the window be closed. */
	FReply OnBakeAndDeleteClicked();
	/** Requests the window be closed without baking. */
	FReply OnCancelClicked();
};
}
