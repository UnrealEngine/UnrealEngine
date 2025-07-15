// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Columns/NavigationToolTakeColumn.h"
#include "NavigationToolDefines.h"
#include "ScopedTransaction.h"
#include "SNavigationToolTakeEntry.h"
#include "Templates/UniquePtr.h"
#include "Widgets/SCompoundWidget.h"

class UMovieSceneSequence;

namespace UE::SequenceNavigator
{

class INavigationTool;
class INavigationToolView;
class SNavigationToolTreeRow;

/** Column widget that displays a combo box dropdown list of takes for a specific sequence */
class SNavigationToolTake : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigationToolTake) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs
		, const FNavigationToolItemWeakPtr& InWeakItem
		, const TSharedRef<INavigationToolView>& InView
		, const TSharedRef<SNavigationToolTreeRow>& InRowWidget);

private:
	FSlateColor GetBorderColor() const;

	FReply OnTakeEntrySelected(const TSharedRef<FSequenceTakeEntry> InTakeInfo);

	TSharedRef<SWidget> GenerateTakeWidget(const TSharedPtr<FSequenceTakeEntry> InTakeInfo
		, const bool bShowTakeIndex, const bool bShowNumberedOf);

	void OnSelectionChanged(const TSharedPtr<FSequenceTakeEntry> InTakeInfo, const ESelectInfo::Type InSelectType);

	void CacheTakes();
	void SetActiveTake(const TSharedPtr<FSequenceTakeEntry>& InTakeInfo);

	FNavigationToolItemWeakPtr WeakItem;

	TWeakPtr<INavigationToolView> WeakView;

	TWeakPtr<SNavigationToolTreeRow> WeakRowWidget;

	TWeakPtr<INavigationTool> WeakTool;

	TArray<TSharedPtr<FSequenceTakeEntry>> CachedTakes;

	TSharedPtr<FSequenceTakeEntry> ActiveTakeInfo;

	TUniquePtr<FScopedTransaction> UndoTransaction;
};

} // namespace UE::SequenceNavigator
