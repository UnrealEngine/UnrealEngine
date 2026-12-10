// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimParityPoseDiff.h"
#include "AnimParityTrack.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"

struct FAnimParityFrameResult;

namespace UE::AnimParity::Editor
{

/** One row of the bone table. */
struct FAnimParityBoneRow
{
	int32 BoneIndex = INDEX_NONE;
	FName Name;
	FBoneDivergence Divergence;

	/** Set when this bone's own local error makes it a place where the difference starts. */
	bool bStartsHere = false;
};

/**
 * Details view of a comparison at the scrubbed frame: every bone's error in component, local and root-relative space.
 * Bones can be pinned to get their own tracks.
 */
class SAnimParityFrameDetails : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAnimParityFrameDetails)
		: _FocusMetric(EPoseMetric::MaxMarkerError)
	{}
		/** The curve the details were opened from. The table sorts by the column that curve plots. */
		SLATE_ARGUMENT(EPoseMetric, FocusMetric)

		/** Starts the include filter on one bone, for a pinned bone's tracks. */
		SLATE_ARGUMENT(FName, FocusBone)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const FDetailsContext& InContext);

private:
	using FBoneRowPtr = TSharedPtr<FAnimParityBoneRow>;

	EActiveTimerReturnType Refresh(double InCurrentTime, float InDeltaTime);
	void RefreshNow();
	void RebuildRows(const FAnimParityFrameResult& InResult);
	void ApplyFilterAndSort();

	TSharedRef<ITableRow> GenerateRow(FBoneRowPtr InRow, const TSharedRef<STableViewBase>& InOwnerTable);
	EColumnSortMode::Type GetSortMode(FName InColumn) const;
	void OnSortModeChanged(EColumnSortPriority::Type InPriority, const FName& InColumn, EColumnSortMode::Type InMode);
	void OnRowSelected(FBoneRowPtr InRow, ESelectInfo::Type InSelectInfo);

	uint64 SubjectId = 0;
	TWeakPtr<FAnimParityScrubState> ScrubState;

	TArray<FBoneRowPtr> AllRows;
	TArray<FBoneRowPtr> VisibleRows;
	TSharedPtr<SListView<FBoneRowPtr>> ListView;

	FText FrameText;
	// Space or comma separated terms. A bone shows when it matches any include term, or there are none, and no exclude term.
	TArray<FString> IncludeTerms;
	TArray<FString> ExcludeTerms;
	FName SortColumn;
	EColumnSortMode::Type SortMode = EColumnSortMode::Descending;

	double LastScrubTime = -1.0;
	double LastAnalyzedDuration = 0.0;
	uint64 NamesMeshId = 0;
	TArray<FName> BoneNames;
};

} // namespace UE::AnimParity::Editor
