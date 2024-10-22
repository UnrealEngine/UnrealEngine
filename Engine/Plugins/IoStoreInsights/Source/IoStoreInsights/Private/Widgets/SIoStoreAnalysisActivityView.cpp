// Copyright Epic Games, Inc. All Rights Reserved.

#include "SIoStoreAnalysisActivityView.h"
#include "Model/IoStoreInsightsProvider.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SExpanderArrow.h"
#include "InsightsCore/Common/TimeUtils.h"
#include "IO/IoChunkId.h"

#define LOCTEXT_NAMESPACE "SIoStoreAnalysisActivityView"

namespace UE::IoStoreInsights
{
	namespace Private
	{
		const FName ColumnRequestPackage("Package");
		const FName ColumnRequestOffset("Offset");
		const FName ColumnRequestSize("Size");
		const FName ColumnRequestDuration("Duration");
		const FName ColumnRequestChunkId("ChunkId");
		const FName ColumnRequestChunkType("ChunkType");
		const FName ColumnRequestStartTime("StartTime");

		// anything in this range will be tinted yellow to red
		const double HeatColorMinDuration = 0.005;
		const double HeatColorMaxDuration = 0.01;

		struct SActivityInfoRow : public SMultiColumnTableRow<TSharedPtr<Private::FActivityInfo>>
		{
			SLATE_BEGIN_ARGS(SActivityInfoRow) {}
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable, TSharedPtr<Private::FActivityInfo> InInfo, const IIoStoreInsightsProvider* InIoStoreActivityProvider)
			{
				Info = InInfo;
				IoStoreActivityProvider = InIoStoreActivityProvider;
				SMultiColumnTableRow<TSharedPtr<Private::FActivityInfo>>::Construct(FSuperRowType::FArguments(), InOwnerTable);
			}

			TSharedRef<STextBlock> MakeColumnText(const FText& InText)
			{
				return SNew(STextBlock)
					.Text(InText)
					.TextStyle(FAppStyle::Get(), "TreeTable.Tooltip");
			}

			TSharedRef<STextBlock> MakeColumnTextWithHeatColor(const FText& InText, double Value, double MinValue, double MaxValue)
			{
				TSharedRef<STextBlock> TextBlock = MakeColumnText(InText);
				if (Value >= MinValue)
				{
					float Pct = FMath::GetRangePct(MinValue, MaxValue, Value);
					FLinearColor HeatColor = FMath::Lerp(FLinearColor::Yellow, FLinearColor::Red, Pct);
					TextBlock->SetColorAndOpacity(HeatColor);
				}

				return TextBlock;
			}


			TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column)
			{
				const FIoStoreRequest* IoStoreRequest = Info->IoStoreActivity->IoStoreRequest;

				if (Info->bIsParent)
				{
					// parent-only columns
					const Private::FActivityInfoParent* Parent = (const Private::FActivityInfoParent*)Info.Get();
					if (Column == Private::ColumnRequestPackage)
					{
						return SNew(SHorizontalBox)
							+SHorizontalBox::Slot()
							.AutoWidth()
							.HAlign(HAlign_Right)
							.VAlign(VAlign_Fill)
							[
								SNew(SExpanderArrow, SharedThis(this) )
								.StyleSet(ExpanderStyleSet)
							]

							+SHorizontalBox::Slot()
							.FillWidth(1)
							[
								SNew(STextBlock)
									.Text(FText::FromString(Parent->DisplayName))
							];
					}
					else if (Column == Private::ColumnRequestOffset && Parent->Children.Num() == 0)
					{
						return MakeColumnText(FText::AsNumber(IoStoreRequest->Offset));
					}
					else if (Column == Private::ColumnRequestSize)
					{
						return MakeColumnText(FText::AsMemory(Parent->TotalSize));
					}
					else if (Column == Private::ColumnRequestDuration)
					{
						return MakeColumnTextWithHeatColor(FText::FromString(*UE::Insights::FormatTimeAuto(Parent->Duration)), Parent->Duration, HeatColorMinDuration, HeatColorMaxDuration);
					}
					else if (Column == Private::ColumnRequestChunkId && Parent->Children.Num() == 0)
					{
						return MakeColumnText(FText::FromString(FString::Printf(TEXT("0x%X"), IoStoreRequest->ChunkIdHash)));
					}
					else if (Column == Private::ColumnRequestChunkType)
					{
						return MakeColumnText(FText::FromString(LexToString((EIoChunkType)IoStoreRequest->ChunkType)));
					}
				}
				else
				{
					// child-only columns
					if (Column == Private::ColumnRequestOffset)
					{
						return MakeColumnText(FText::AsNumber(IoStoreRequest->Offset));
					}
					else if (Column == Private::ColumnRequestSize)
					{
						return MakeColumnText(FText::AsMemory(Info->IoStoreActivity->ActualSize));
					}
					else if (Column == Private::ColumnRequestDuration)
					{
						return MakeColumnTextWithHeatColor(FText::FromString(*UE::Insights::FormatTimeAuto(Info->Duration)), Info->Duration, HeatColorMinDuration, HeatColorMaxDuration);
					}
					else if (Column == Private::ColumnRequestChunkId)
					{
						return MakeColumnText(FText::FromString(FString::Printf(TEXT("0x%X"), IoStoreRequest->ChunkIdHash)));
					}
				}

				// common columns
				if (Column == Private::ColumnRequestStartTime)
				{
					return MakeColumnText(FText::FromString(*UE::Insights::FormatTimeAuto(Info->IoStoreActivity->StartTime)));
				}

				return SNullWidget::NullWidget;
			}

		private:
			TSharedPtr<Private::FActivityInfo> Info;
			const IIoStoreInsightsProvider* IoStoreActivityProvider = nullptr;
		};

	}


	void SIoStoreAnalysisActivityView::Construct(const FArguments& InArgs)
	{
		SortColumn = Private::ColumnRequestStartTime; // we know the events are generated from the timeline, so they'll be sorted by time as default

		ItemsPtr = InArgs._TreeItemsSource;

		Super::Construct(
			Super::FArguments()
			.TreeItemsSource(ItemsPtr)
			.OnGetChildren(this, &SIoStoreAnalysisActivityView::OnGetChildren)
			.OnGenerateRow(this, &SIoStoreAnalysisActivityView::OnGenerateRow)
			.HeaderRow
			(
				SAssignNew(HeaderRow, SHeaderRow)
			)
		);

		auto AddColumn = [this]( FName ColumnId, const FText& Label, float FillWidth)
		{
			HeaderRow->AddColumn( SHeaderRow::FColumn::FArguments()
				.ColumnId(ColumnId)
				.DefaultLabel(Label)
				.FillWidth(FillWidth)
				.SortMode(this, &SIoStoreAnalysisActivityView::GetColumnSortMode, ColumnId)
				.OnSort(this, &SIoStoreAnalysisActivityView::OnColumnSortModeChanged)
			);
		};

		AddColumn(Private::ColumnRequestPackage,   LOCTEXT("ColumnRequestPackage",   "Package"),    0.4f);
		AddColumn(Private::ColumnRequestOffset,    LOCTEXT("ColumnRequestOffset",    "Offset"),     0.1f);
		AddColumn(Private::ColumnRequestSize,      LOCTEXT("ColumnRequestSize",      "Size"),       0.1f);
		AddColumn(Private::ColumnRequestDuration,  LOCTEXT("ColumnRequestDuration",  "Duration"),   0.1f);
		AddColumn(Private::ColumnRequestChunkId,   LOCTEXT("ColumnRequestChunkId",   "ChunkId"),    0.1f);
		AddColumn(Private::ColumnRequestChunkType, LOCTEXT("ColumnRequestChunkType", "Chunk Type"), 0.1f);
		AddColumn(Private::ColumnRequestStartTime, LOCTEXT("ColumnRequestStartTime", "Time"),       0.1f);
	}



	TSharedRef<ITableRow> SIoStoreAnalysisActivityView::OnGenerateRow(TSharedPtr<Private::FActivityInfo> Item, const TSharedRef<STableViewBase>& OwnerTable)
	{
		const IIoStoreInsightsProvider* IoStoreActivityProvider = AnalysisSession ? AnalysisSession->ReadProvider<IIoStoreInsightsProvider>(FIoStoreInsightsProvider::ProviderName) : nullptr;
		return SNew(Private::SActivityInfoRow, OwnerTable, Item, IoStoreActivityProvider);
	}



	void SIoStoreAnalysisActivityView::OnGetChildren(TSharedPtr<Private::FActivityInfo> Item, TArray<TSharedPtr<Private::FActivityInfo>>& OutChildren)
	{
		if (Item->bIsParent)
		{
			const Private::FActivityInfoParent* Parent = (const Private::FActivityInfoParent*)Item.Get();
			OutChildren.Append(Parent->Children);
		}
	}


	EColumnSortMode::Type SIoStoreAnalysisActivityView::GetColumnSortMode(const FName ColumnId) const
	{
		if (ColumnId == SortColumn)
		{
			return SortMode;
		}
	
		return EColumnSortMode::None;
	}

	void SIoStoreAnalysisActivityView::OnColumnSortModeChanged(const EColumnSortPriority::Type SortPriority, const FName & ColumnId, const EColumnSortMode::Type InSortMode)
	{
		// store current sort mode
		SortColumn = ColumnId;
		SortMode = InSortMode;

		ApplySort();
		RebuildList();
	}


	void SIoStoreAnalysisActivityView::ApplySort()
	{
		// sort the parent items
		ApplySort(*ItemsPtr, true);

		// sort their children
		for (TSharedPtr<Private::FActivityInfo> Info : *ItemsPtr)
		{
			check (Info->bIsParent);
			Private::FActivityInfoParent* Parent = (Private::FActivityInfoParent*)Info.Get();
			if (Parent->Children.Num() > 0)
			{
				ApplySort(Parent->Children, false);
			}
		}
	}

	void SIoStoreAnalysisActivityView::ApplySort( TArray<TSharedPtr<Private::FActivityInfo>>& Items, bool bIsParent )
	{
		// helper lambdas to make sorting functions easier to read
		auto ToParentInfo = []( const TSharedPtr<Private::FActivityInfo> Info )
		{
			check(Info->bIsParent);
			return (const Private::FActivityInfoParent*)Info.Get();
		};

		auto ToActivity = []( const TSharedPtr<Private::FActivityInfo> Info )
		{
			return Info->IoStoreActivity;
		};

		auto ToRequest = []( const TSharedPtr<Private::FActivityInfo> Info )
		{
			return Info->IoStoreActivity->IoStoreRequest;
		};

		auto HasChildren = [ToParentInfo]( const TSharedPtr<Private::FActivityInfo> Info )
		{
			return Info->bIsParent ? (ToParentInfo(Info)->Children.Num() > 0) : false;
		};

		bool bSortAscending = (SortMode == EColumnSortMode::Ascending);
		auto CompareForSort = [bSortAscending]( auto A, auto B)
		{
			return bSortAscending ? (A < B) : (A > B);
		};

		// sort by the desired column
		if (SortColumn == Private::ColumnRequestPackage)
		{
			if (bIsParent)
			{
				Items.Sort( [=](auto A, auto B)
				{
					return CompareForSort(ToParentInfo(A)->DisplayName, ToParentInfo(B)->DisplayName);
				});
			}
			else
			{
				Items.Sort( [=](auto A, auto B)
				{
					return CompareForSort(ToActivity(A)->StartTime, ToActivity(B)->StartTime); // sort children by time (default) when sorting parent by package names
				});
			}
		}
		else if (SortColumn == Private::ColumnRequestOffset)
		{
			Items.Sort( [=](auto A, auto B)
			{
				return (HasChildren(A) == HasChildren(B) ? CompareForSort(ToRequest(A)->Offset, ToRequest(B)->Offset) : (HasChildren(A) == bSortAscending) );
			});
		}
		else if (SortColumn == Private::ColumnRequestSize)
		{
			if (bIsParent)
			{
				Items.Sort( [=](auto A, auto B)
				{
					return CompareForSort(ToParentInfo(A)->TotalSize, ToParentInfo(B)->TotalSize);
				});
			}
			else
			{
				Items.Sort( [=](auto A, auto B)
				{
					return CompareForSort(ToActivity(A)->ActualSize, ToActivity(B)->ActualSize);
				});
			}
		}
		else if (SortColumn == Private::ColumnRequestDuration)
		{
			Items.Sort( [=](auto A, auto B)
			{
				return CompareForSort(A->Duration, B->Duration);
			});
		}
		else if (SortColumn == Private::ColumnRequestChunkId)
		{
			Items.Sort( [=](auto A, auto B)
			{
				return (HasChildren(A) == HasChildren(B) ? CompareForSort(ToRequest(A)->ChunkIdHash, ToRequest(B)->ChunkIdHash) : (HasChildren(A) == bSortAscending) );
			});
		}
		else if (SortColumn == Private::ColumnRequestChunkType)
		{
			Items.Sort( [=](auto A, auto B)
			{
				return CompareForSort(ToRequest(A)->ChunkType, ToRequest(B)->ChunkType);
			});
		}
		else if (SortColumn == Private::ColumnRequestStartTime)
		{
			Items.Sort( [=](auto A, auto B)
			{
				return CompareForSort(ToActivity(A)->StartTime, ToActivity(B)->StartTime);
			});
		}
	}



	void SIoStoreAnalysisActivityView::SetAnalysisSession( const TraceServices::IAnalysisSession* InAnalysisSession )
	{
		AnalysisSession = InAnalysisSession;
	}

} //namespace UE::IoStoreInsights

#undef LOCTEXT_NAMESPACE
