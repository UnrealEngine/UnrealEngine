// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

class STextBlock;
class STableViewBase;
class ITableRow;
class SHeaderRow;
template <typename ItemType> class SListView;

namespace UE::Mass::Trace
{
struct FFragmentInfo;
class FEntityEventCache;
}

/**
 * Details widget for a single Mass entity.
 * Shows a diff-style table of fragments between previous and current archetype.
 */
class SMassEntityDetailsView : public SCompoundWidget
{
public:
	enum class EDiffStatus : uint8
	{
		Unchanged,
		Added,
		Removed,
		Readded
	};

	struct FFragmentEntry
	{
		const UE::Mass::Trace::FFragmentInfo* Info = nullptr;
		EDiffStatus Status = EDiffStatus::Unchanged;
		int32 StepIndex = 0;
		bool bHasPrevious = false;
	};

	SLATE_BEGIN_ARGS(SMassEntityDetailsView) {}
		SLATE_ARGUMENT(uint64, EntityId)
		SLATE_ARGUMENT(const UE::Mass::Trace::FEntityEventCache*, Cache)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void SetScrubTime(double Time);

private:
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	void RebuildFragmentList();
	void ResolveArchetypesAtScrubTime(uint64& OutCurrentArchetype, uint64& OutPreviousArchetype,
		int32& OutMergeCount, TArray<uint64>& OutBatchArchetypeIds) const;

	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FFragmentEntry> Entry, const TSharedRef<STableViewBase>& OwnerTable);

	uint64 EntityId = 0;
	const UE::Mass::Trace::FEntityEventCache* Cache = nullptr;
	double CurrentScrubTime = 0.0;
	uint64 LastDisplayedArchetypeId = 0;
	uint64 LastDisplayedPreviousArchetypeId = 0;
	int32 LastDisplayedMergeCount = 0;
	TArray<uint64> LastBatchArchetypeIds;

	TArray<TSharedPtr<FFragmentEntry>> FragmentEntries;
	TSharedPtr<SListView<TSharedPtr<FFragmentEntry>>> ListView;
	TSharedPtr<SHeaderRow> HeaderRow;
	TSharedPtr<STextBlock> MergeInfoText;
};
