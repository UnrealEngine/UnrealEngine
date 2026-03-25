// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/IItemsSource.h"

// InsightsCore
#include "InsightsCore/ViewModels/IBarGraphSegment.h"

#define UE_API TRACEINSIGHTSCORE_API

namespace UE::Insights
{

////////////////////////////////////////////////////////////////////////////////////////////////////

class SSegmentedBarGraph;

class FSharedObservableSegmentArray : public UE::Slate::ItemsSource::IItemsSource<IBarGraphSegment>
{
public:
	explicit FSharedObservableSegmentArray(TSharedRef<SSegmentedBarGraph> InGraph, TSharedRef<::UE::Slate::Containers::TObservableArray<IBarGraphSegment>> InItemsSource)
		: ItemsSource(InItemsSource)
		, GraphOwner(InGraph.ToWeakPtr())
	{
		ArrayChangedHandle = InItemsSource->OnArrayChanged().AddRaw(this, &FSharedObservableSegmentArray::HandleArrayChanged);
	}

	virtual ~FSharedObservableSegmentArray()
	{
		ItemsSource->OnArrayChanged().Remove(ArrayChangedHandle);
	}

	virtual const TArrayView<const IBarGraphSegment> GetItems() const override
	{
		return TArrayView<const IBarGraphSegment>(ItemsSource->GetData(), ItemsSource->Num());
	}

	virtual bool IsSame(const void* RawPointer) const override
	{
		UE::Slate::Containers::TObservableArray<IBarGraphSegment>* ValueToTest = &(ItemsSource.Get());
		return RawPointer == reinterpret_cast<const void*>(ValueToTest);
	}

private:
	void HandleArrayChanged(typename ::UE::Slate::Containers::TObservableArray<IBarGraphSegment>::ObservableArrayChangedArgsType Args);

private:
	TSharedRef<UE::Slate::Containers::TObservableArray<IBarGraphSegment>> ItemsSource;
	TWeakPtr<SSegmentedBarGraph> GraphOwner;
	FDelegateHandle ArrayChangedHandle;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * A widget that displays a segmented bar graph.
 */
class SSegmentedBarGraph : public SCompoundWidget
{
public:
	/** Default constructor. */
	UE_API SSegmentedBarGraph();

	/** Virtual destructor. */
	UE_API virtual ~SSegmentedBarGraph();

	SLATE_BEGIN_ARGS(SSegmentedBarGraph) {}
		SLATE_ITEMS_SOURCE_ARGUMENT(IBarGraphSegment, SegmentsSource)
	SLATE_END_ARGS()

	/**
	 * Construct this widget.
	 * @param InArgs - The declaration data for this widget
	 */
	UE_API void Construct(const FArguments& InArgs);

	UE_API void RequestGraphRefresh();

	/**
	 * Set the SegmentsSource. The graph bar will generate widgets to represent these segments.
	 * @param InSegmentsSource A pointer to the array of segments that should be observed by this widget.
	*/
	void SetSegmentsSource(const TArray<IBarGraphSegment>* InSegmentsSource)
	{
		ensureMsgf(InSegmentsSource, TEXT("The SegmentsSource is invalid."));
		if (SegmentsSource == nullptr || !SegmentsSource->IsSame(reinterpret_cast<const void*>(InSegmentsSource)))
		{
			if (InSegmentsSource)
			{
				SetSegmentsSource(MakeUnique<UE::Slate::ItemsSource::FArrayPointer<IBarGraphSegment>>(InSegmentsSource));
			}
			else
			{
				ClearSegmentsSource();
			}
		}
	}

	void SetSegmentsSource(TSharedRef<UE::Slate::Containers::TObservableArray<IBarGraphSegment>> InSegmentsSource)
	{
		if (SegmentsSource == nullptr || !SegmentsSource->IsSame(reinterpret_cast<const void*>(&InSegmentsSource.Get())))
		{
			SetSegmentsSource(MakeUnique<FSharedObservableSegmentArray>(this->SharedThis(this), MoveTemp(InSegmentsSource)));
		}
	}

	void SetSegmentsSource(TUniquePtr<UE::Slate::ItemsSource::IItemsSource<IBarGraphSegment>> Provider)
	{
		SegmentsSource = MoveTemp(Provider);
		RequestGraphRefresh();
	}

	void ClearSegmentsSource()
	{
		SetSegmentsSource(TUniquePtr<UE::Slate::ItemsSource::IItemsSource<IBarGraphSegment>>());
	}

	bool HasValidSegmentsSource() const
	{
		return SegmentsSource != nullptr;
	}

	TArrayView<const IBarGraphSegment> GetSegments() const
	{
		return SegmentsSource ? SegmentsSource->GetItems() : TArrayView<const IBarGraphSegment>();
	}

private:
	void AddHorizontalSegment(TSharedRef<SHorizontalBox> Box, int32 SegmentIndex);
	float GetSegmentSize(int32 SegmentIndex) const;
	FText GetSegmentText(int32 SegmentIndex) const;
	FText GetSegmentToolTipText(int32 SegmentIndex) const;
	FSlateColor GetSegmentColor(int32 SegmentIndex) const;
	FSlateColor GetSegmentTextColor(int32 SegmentIndex) const;
	FLinearColor GetSegmentBorderColor(int32 SegmentIndex) const;

private:
	/** Pointer to the source data that we are observing */
	TUniquePtr<UE::Slate::ItemsSource::IItemsSource<IBarGraphSegment>> SegmentsSource;
	TSharedPtr<SHorizontalBox> HorizontalBox;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights

#undef UE_API
