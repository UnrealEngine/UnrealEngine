// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Model.h"

#include "Delegates/Delegate.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Insights/IUnrealInsightsModule.h"
#include "InsightsCore/Timing/ViewModels/ITimingViewExtender.h"
#include "InsightsCore/Timing/ViewModels/ITimingViewSession.h"
#include "Math/Color.h"
#include "Math/Interval.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/EnumClassFlags.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "HttpInsightsView"

namespace UE::HttpInsights::View
{

using namespace Insights::Timing;
using namespace TraceServices;

////////////////////////////////////////////////////////////////////////////////////////////////////
class FHttpTimingViewSession
{
public:
							FHttpTimingViewSession() = default;
	bool					IsValid() const { return TimingSession != nullptr && AnalysisSession != nullptr; }
	ITimingViewSession&		GetTimingViewSession() const { return *TimingSession; }
	const IAnalysisSession&	GetAnalysisSession() const { return *AnalysisSession; }

private:
	friend class FHttpTimingViewExtender;

	ITimingViewSession*		TimingSession = nullptr;
	const IAnalysisSession*	AnalysisSession = nullptr;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
class IHttpTimingView
{
public:
	virtual void OnBeginSession(FHttpTimingViewSession& Session) = 0;
	virtual void OnEndSession(FHttpTimingViewSession& Session) = 0;
	virtual void OnTickSession(FHttpTimingViewSession&) = 0;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
class FHttpTimingViewExtender
	: public Insights::Timing::ITimingViewExtender
{
public:
	virtual void	OnBeginSession(ITimingViewSession& TimingViewSession) override;
	virtual void	OnEndSession(ITimingViewSession& TimingViewSession) override;
	UE_DEPRECATED_OVERRIDE(5.7, "Use newer Tick overload taking TimingViewExtenderTickParams. Be advised that one can be called with a null AnalysisSession.")
	virtual void	Tick(ITimingViewSession& TimingViewSession, const IAnalysisSession& AnalysisSession) override;
	void			AddView(IHttpTimingView* View);
	void			RemoveView(IHttpTimingView* View);

private:
	FHttpTimingViewSession		CurrentSession;
	TArray<IHttpTimingView*>	Views;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
void FHttpTimingViewExtender::OnBeginSession(ITimingViewSession& TimingViewSession)
{
	if (TimingViewSession.GetName() != FInsightsManagerTabs::TimingProfilerTabId)
	{
		return;
	}

	check(CurrentSession.TimingSession == nullptr);
	check(CurrentSession.AnalysisSession == nullptr);
	CurrentSession.TimingSession = &TimingViewSession;
}

void FHttpTimingViewExtender::OnEndSession(ITimingViewSession& TimingViewSession)
{
	if (TimingViewSession.GetName() != FInsightsManagerTabs::TimingProfilerTabId)
	{
		return;
	}

	if (CurrentSession.TimingSession != &TimingViewSession) 
	{
		return;
	}

	if (CurrentSession.IsValid())
	{
		for (IHttpTimingView* View : Views)
		{
			View->OnEndSession(CurrentSession);
		}
	}
	
	CurrentSession = FHttpTimingViewSession();
}

void FHttpTimingViewExtender::Tick(ITimingViewSession& TimingViewSession, const IAnalysisSession& AnalysisSession)
{
	if (TimingViewSession.GetName() != FInsightsManagerTabs::TimingProfilerTabId)
	{
		return;
	}

	if (CurrentSession.TimingSession != &TimingViewSession)
	{
		return;
	}

	if (CurrentSession.AnalysisSession == nullptr)
	{
		CurrentSession.AnalysisSession = &AnalysisSession;
		for (IHttpTimingView* View : Views)
		{
			View->OnBeginSession(CurrentSession);
		}
	}

	for (IHttpTimingView* View : Views)
	{
		View->OnTickSession(CurrentSession);
	}
}

void FHttpTimingViewExtender::AddView(IHttpTimingView* View)
{
	Views.Add(View);
	if (CurrentSession.IsValid())
	{
		View->OnBeginSession(CurrentSession);
	}
}

void FHttpTimingViewExtender::RemoveView(IHttpTimingView* View)
{
	Views.Remove(View);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
struct FHttpRequestViewModelData
{
	FHttpRequestViewModelData(const IHttpLogModel& InModel, const FHttpRequest& InRequest)
		: Model(InModel)
		, Request(InRequest)
		, FullUrl(InRequest.Host / InRequest.Url)
	{
		StatusColor = Request.StatusCode > 199 && Request.StatusCode < 300
			? FLinearColor::Green
			: FLinearColor::Red;

		// Just some simple colors for IAS/IAD
		CategoryColor = InRequest.Category == 0
			? FLinearColor(1.0f, 0.0f, 1.0f)
			: InRequest.Category == 1
				? FLinearColor(0.0f, 1.0f, 1.0f)
				: FLinearColor::Gray;
	}

	bool	HasChunkRanges() const { return Request.ChunkRanges != nullptr; }
	bool	MatchesText(const FString& SearchText);
	FText	GetChunkRangeText(const FHttpChunkRange& ChunkRange) const;

	const IHttpLogModel&	Model;
	const FHttpRequest&		Request;
	const FString			FullUrl;
	FLinearColor			StatusColor;
	FLinearColor			CategoryColor;
};
using FHttpRequestViewModel = TSharedPtr<FHttpRequestViewModelData>;

////////////////////////////////////////////////////////////////////////////////////////////////////
bool FHttpRequestViewModelData::MatchesText(const FString& SearchText)
{
	for (FHttpChunkRange* It = Request.ChunkRanges; It != nullptr; It = It->Next)
	{
		if (const TCHAR* PackageName = Model.GetPackageName(It->ChunkId))
		{
			//TODO: Fix
			FString Tmp(PackageName);
			if (Tmp.Contains(SearchText))
			{
				return true;
			}
		}
	}

	return false;
}

FText FHttpRequestViewModelData::GetChunkRangeText(const FHttpChunkRange& ChunkRange) const
{
	if (const TCHAR* PackageName = Model.GetPackageName(ChunkRange.ChunkId))
	{
		return FText::FromString(
			FString::Printf(TEXT("%s [%s] [%u - %u] %s"),
				PackageName,
				*LexToString(ChunkRange.ChunkId.GetChunkType()),
				ChunkRange.Start, ChunkRange.End,
				*FText::AsMemory(ChunkRange.End - ChunkRange.Start).ToString()));
	}
	else
	{
		return FText::FromString(
			FString::Printf(TEXT("%s [%s] [%u - %u] %s"),
				*LexToString(ChunkRange.ChunkId),
				*LexToString(ChunkRange.ChunkId.GetChunkType()),
				ChunkRange.Start, ChunkRange.End,
				*FText::AsMemory(ChunkRange.End - ChunkRange.Start).ToString()));
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
class SHttpRequestTableRow
	: public SMultiColumnTableRow<FHttpRequestViewModel>
{
public:
	using Super = SMultiColumnTableRow<FHttpRequestViewModel>;

	inline static const FName TimeColumn			= FName("Time");
	inline static const FName StatusColumn			= FName("Status");
	inline static const FName DurationColumn		= FName("Duration");
	inline static const FName ContentLengthColumn	= FName("ContentLength");
	inline static const FName UrlColumn				= FName("Url");
	inline static const FName CategoryColumn		= FName("Category");

	SLATE_BEGIN_ARGS(SHttpRequestTableRow) { }
	SLATE_END_ARGS()

	void Construct(
		const FArguments& Args,
		const TSharedRef<STableViewBase>& OwnerTable,
		FHttpRequestViewModel InViewModel)
	{
		ViewModel = InViewModel;
		Super::Construct(Super::FArguments().Padding(1.0f), OwnerTable);
	}

	static TSharedPtr<SHeaderRow>	CreateHeaderRow();
private:
	TSharedRef<SWidget>				GenerateWidgetForColumn(const FName& Column) override;

	FHttpRequestViewModel ViewModel;
};

TSharedPtr<SHeaderRow> SHttpRequestTableRow::CreateHeaderRow()
{
	return SNew(SHeaderRow)
		+SHeaderRow::Column(TimeColumn)
		.DefaultLabel(FText::FromString("Time"))
		.HAlignHeader(EHorizontalAlignment::HAlign_Center)
		.FixedWidth(64)
		+SHeaderRow::Column(StatusColumn)
		.DefaultLabel(LOCTEXT("StatusColumnName", "Status"))
		.HAlignHeader(EHorizontalAlignment::HAlign_Center)
		.FixedWidth(64)
		+SHeaderRow::Column(DurationColumn)
		.DefaultLabel(LOCTEXT("DurationColumnName", "Duration"))
		.HAlignHeader(EHorizontalAlignment::HAlign_Center)
		.FixedWidth(72)
		+SHeaderRow::Column(ContentLengthColumn)
		.DefaultLabel(LOCTEXT("ContentLengthColumnName", "Content-Length"))
		.HAlignHeader(EHorizontalAlignment::HAlign_Left)
		.FixedWidth(128)
		+SHeaderRow::Column(UrlColumn)
		.DefaultLabel(LOCTEXT("UrlColumnName", "Url"))
		.HAlignHeader(EHorizontalAlignment::HAlign_Left)
		+SHeaderRow::Column(CategoryColumn)
		.DefaultLabel(LOCTEXT("CategoryColumnName", "Category"))
		.HAlignHeader(EHorizontalAlignment::HAlign_Center);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
TSharedRef<SWidget> SHttpRequestTableRow::GenerateWidgetForColumn(const FName& Column)
{
	const float PaddingLeft = 12.0f;

	if (Column == TimeColumn)
	{
		return SNew(SBox)
			.HAlign(HAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::AsTimespan(FTimespan::FromSeconds(ViewModel->Request.CompletionTime)))
			];
	}
	else if (Column == StatusColumn)
	{
		return SNew(SBox)
			.HAlign(HAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::AsNumber(ViewModel->Request.StatusCode))
				.ColorAndOpacity(ViewModel->StatusColor)
			];
	}
	else if (Column == DurationColumn)
	{
		return SNew(SBox)
			.HAlign(HAlign_Left)
			.Padding(PaddingLeft, 0, 0, 0)
			[
				SNew(STextBlock)
				.Text(FText::AsNumber(ViewModel->Request.CompletionTime - ViewModel->Request.StartTime))
			];
	}
	else if (Column == ContentLengthColumn)
	{
		return SNew(SBox)
			.HAlign(HAlign_Left)
			.Padding(PaddingLeft, 0, 0, 0)
			[
				SNew(STextBlock)
					.Text(FText::AsMemory(ViewModel->Request.ContentLength))
			];
	}
	else if (Column == UrlColumn)
	{
		if (ViewModel->HasChunkRanges())
		{
			TSharedRef<SVerticalBox> Vertical = SNew(SVerticalBox)
				+SVerticalBox::Slot()
				[
					SNew(STextBlock)
					.Text(FText::FromString(ViewModel->FullUrl))
				];

			for (FHttpChunkRange* It = ViewModel->Request.ChunkRanges; It != nullptr; It = It->Next)
			{
				Vertical->AddSlot()
				[
					SNew(STextBlock)
					.Text(ViewModel->GetChunkRangeText(*It))
				];
			}

			return SNew(SBox).Padding(PaddingLeft, 0, 0, 0)[Vertical];
		}

		return SNew(SBox)
			.Padding(PaddingLeft, 0, 0, 0)
			[
				SNew(STextBlock)
				.Text(FText::FromString(ViewModel->FullUrl))
			];
	}
	else if (Column == CategoryColumn)
	{
		return SNew(SBox)
			.Padding(PaddingLeft, 0, 0, 0)
			[
				SNew(STextBlock)
				.Text(FText::FromString(*ViewModel->Request.CategoryName))
				.ColorAndOpacity(ViewModel->CategoryColor)
			];
	}

	return SNullWidget::NullWidget;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
class SHttpRequestTableView
	: public SListView<FHttpRequestViewModel>
{
public:
	using Super				= SListView<FHttpRequestViewModel>;

							SLATE_BEGIN_ARGS(SHttpRequestTableView) { }
								SLATE_ARGUMENT(TArray<FHttpRequestViewModel>*, ListItemsSource)
							SLATE_END_ARGS()
	
	void					Construct(const FArguments& Args);
	void					Refresh();

private:
	virtual FReply			OnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply			OnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;
	void					HandleUserScrolled(double Offset);
	TSharedRef<ITableRow>	OnGenerateRow(FHttpRequestViewModel ViewModel, const TSharedRef<STableViewBase>& OwnerTable)
							{
								return SNew(SHttpRequestTableRow, OwnerTable, ViewModel);
							}

	bool bAutoScroll = true;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
void SHttpRequestTableView::Construct(const FArguments& InArgs)
{
	Super::Construct
	(
		Super::FArguments()
		.ScrollbarVisibility(EVisibility::Visible)
		.ListItemsSource(InArgs._ListItemsSource)
		.OnGenerateRow(this, &SHttpRequestTableView::OnGenerateRow)
		.HeaderRow(SHttpRequestTableRow::CreateHeaderRow())
		.OnListViewScrolled(this, &SHttpRequestTableView::HandleUserScrolled)
	);
}

void SHttpRequestTableView::Refresh()
{
	Super::RequestListRefresh();
	if (bAutoScroll)
	{
		Super::ScrollToBottom();
	}
}

FReply SHttpRequestTableView::OnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	bAutoScroll = false;
	return Super::OnMouseWheel(InGeometry, InMouseEvent);
}

FReply SHttpRequestTableView::OnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	if (bAutoScroll == false)
	{
		bAutoScroll = InKeyEvent.GetKey() == EKeys::PageDown;
	}
	return Super::OnKeyDown(InGeometry, InKeyEvent);
}

void SHttpRequestTableView::HandleUserScrolled(double Offset)
{
	if (bAutoScroll && IsUserScrolling())
	{
		bAutoScroll = false;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
enum class EHttpCategoryFilter : uint8
{
	None		= 0,
	Streaming	= (1 << 0),
	Install		= (1 << 1),
	All			= Streaming | Install
};
ENUM_CLASS_FLAGS(EHttpCategoryFilter)

////////////////////////////////////////////////////////////////////////////////////////////////////
class SHttpFilterBar
	: public SCompoundWidget
{
public:
	DECLARE_MULTICAST_DELEGATE(FFilterChangedDelegate);

								SLATE_BEGIN_ARGS(SHttpFilterBar) { }
								SLATE_END_ARGS()
	void						Construct(const FArguments& Args);
	void						SetSelectedTimeRange(FDoubleInterval TimeRange);
	bool						ShouldFilter(const FHttpRequestViewModel& Vm) const;
	FFilterChangedDelegate&		OnFilterChanged() { return FilterChanged; }

private:
	void						UpdateCategoryFilter(EHttpCategoryFilter Filter);
	bool						IsCategoryFilterEnabled(EHttpCategoryFilter Filer);
	void						HandleSearchTextChanged(const FText& NewSearchText);
	TSharedRef<SWidget>			MakeCategoryMenu();

	TSharedPtr<SEditableTextBox>	SearchTextBox;
	FFilterChangedDelegate			FilterChanged;
	EHttpCategoryFilter				CurrentCategoryFilter = EHttpCategoryFilter::All;
	FDoubleInterval					CurrentTimeRange;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
void SHttpFilterBar::Construct(const FArguments& Args)
{
	FSlimHorizontalToolBarBuilder ToolbarBuilder(TSharedPtr<const FUICommandList>(), FMultiBoxCustomization::None);
	ToolbarBuilder.BeginSection("Filters");
	{
		ToolbarBuilder.AddComboButton(
			FUIAction(),
			FOnGetContent::CreateSP(this, &SHttpFilterBar::MakeCategoryMenu),
			LOCTEXT("HttpCategoryText", "Category Filter"),
			LOCTEXT("HttpThresholdToolTip", "Filter HTTP request by category."),
			FSlateIcon(),
			false
		);
	}
	ToolbarBuilder.EndSection();

	ChildSlot
	[
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.AutoWidth()
		[
			ToolbarBuilder.MakeWidget()
		]
		+SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			SNew(SBox)
			.VAlign(EVerticalAlignment::VAlign_Center)
			.Padding(FMargin(11.0f, 0.0f))
			[
				SAssignNew(SearchTextBox, SEditableTextBox)
				.HintText(NSLOCTEXT("HttpRequestSearchBox", "Search", "Search..."))
				.SelectAllTextWhenFocused(true)
				.OnTextChanged(this, &SHttpFilterBar::HandleSearchTextChanged)
			]
		]
	];
}

void SHttpFilterBar::SetSelectedTimeRange(FDoubleInterval TimeRange)
{
	CurrentTimeRange = TimeRange;
	FilterChanged.Broadcast();
}

bool SHttpFilterBar::ShouldFilter(const FHttpRequestViewModel& Vm) const
{
	//TODO: Category filtering is currently hardcoded see OnDemandHttpIoDispatcher.h
	if (!EnumHasAnyFlags(CurrentCategoryFilter, EHttpCategoryFilter::Streaming) && Vm->Request.Category == 0)
	{
		return true;
	}

	if (!EnumHasAnyFlags(CurrentCategoryFilter, EHttpCategoryFilter::Install) && Vm->Request.Category == 1)
	{
		return true;
	}

	if (CurrentTimeRange.IsValid())
	{
		if (CurrentTimeRange.Contains(Vm->Request.CompletionTime) == false)
		{
			return true;
		}
	}

	const FText SearchText = SearchTextBox->GetText();
	if (SearchText.IsEmpty() == false)
	{
		const FString Text = SearchText.ToString();
		if (Vm->MatchesText(Text) == false)
		{
			return true;
		}
	}

	return false;
}

TSharedRef<SWidget>	SHttpFilterBar::MakeCategoryMenu()
{
	struct FCategoryFilter
	{
		EHttpCategoryFilter	Value;
		FText				Label;
		FText				ToolTip;
	};

	const FCategoryFilter Filters[]
	{
		{
			EHttpCategoryFilter::Streaming,
			LOCTEXT("HttpCategoryMenuStreaming", "Streaming"),
			LOCTEXT("HttpCategoryStreaming_Tooltip", "Filter HTTP requests by Streaming category.")
		},
		{
			EHttpCategoryFilter::Install,
			LOCTEXT("HttpCategoryMenuInstall", "Install"),
			LOCTEXT("HttpCategoryInstall_Tooltip", "Filter HTTP requests by Install category.")
		}
	};

	FMenuBuilder MenuBuilder(true, nullptr, nullptr, false, &FCoreStyle::Get(), false);
	MenuBuilder.BeginSection("HttpCategory");
	for (int32 Idx = 0, Count = UE_ARRAY_COUNT(Filters); Idx < Count; ++Idx)
	{
		const FCategoryFilter& Filter = Filters[Idx];
		const TSharedRef<SWidget> TextBlock = 
			SNew(STextBlock)
			.Text(Filter.Label);

		MenuBuilder.AddMenuEntry(
			FUIAction(
				FExecuteAction::CreateSP(this, &SHttpFilterBar::UpdateCategoryFilter, Filter.Value),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SHttpFilterBar::IsCategoryFilterEnabled, Filter.Value)),
			TextBlock,
			NAME_None,
			Filter.ToolTip,
			EUserInterfaceActionType::Check
		);
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

void SHttpFilterBar::UpdateCategoryFilter(EHttpCategoryFilter Filter)
{
	if (EnumHasAnyFlags(CurrentCategoryFilter, Filter))
	{
		EnumRemoveFlags(CurrentCategoryFilter, Filter);
	}
	else
	{
		EnumAddFlags(CurrentCategoryFilter, Filter);
	}

	FilterChanged.Broadcast();
}

bool SHttpFilterBar::IsCategoryFilterEnabled(EHttpCategoryFilter Filter)
{
	return EnumHasAnyFlags(CurrentCategoryFilter, Filter);
}

void SHttpFilterBar::HandleSearchTextChanged(const FText& NewSearchText)
{
	FilterChanged.Broadcast();
}

////////////////////////////////////////////////////////////////////////////////////////////////////
struct FHttpCategorySummary
{
	double	GetAvgLatency() const { return Count > 0 ? TotalLatency / Count : 0.0; }
	uint64	GetAvgSize() const { return Count > 0 ? TotalSize / Count : 0; }
	double	GetAvgRanges() const { return Count > 0 ? double(TotalRanges) / Count : 0.0; }

	uint8	Category = 0;
	FString	Name;
	int32	Count = 0;
	double	TotalLatency = 0.0;
	uint64	TotalSize = 0;
	uint64	TotalRanges = 0;
	uint64	TotalOverhead = 0;
};

static int32 CountChunkRanges(const FHttpRequest& Request)
{
	int32 Count = 0;
	for (const FHttpChunkRange* It = Request.ChunkRanges; It != nullptr; It = It->Next)
	{
		++Count;
	}
	return Count;
}

// Overhead is the response size minus the total size of its sub ranges. Requests without ranges have no overhead.
static uint64 GetRequestOverhead(const FHttpRequest& Request)
{
	if (Request.ChunkRanges == nullptr)
	{
		return 0;
	}

	uint64 RangeBytes = 0;
	for (const FHttpChunkRange* It = Request.ChunkRanges; It != nullptr; It = It->Next)
	{
		RangeBytes += It->End - It->Start;
	}

	return Request.ContentLength > RangeBytes ? Request.ContentLength - RangeBytes : 0;
}

// Formats overhead as a size followed by its share of the total size in parentheses, e.g. "1.2 MB (4%)"
static FText FormatOverhead(uint64 Overhead, uint64 TotalSize)
{
	const double Fraction = TotalSize > 0 ? double(Overhead) / double(TotalSize) : 0.0;
	return FText::Format(
		INVTEXT("{0} ({1})"),
		FText::AsMemory(Overhead),
		FText::AsPercent(Fraction));
}
using FHttpCategorySummaryPtr = TSharedPtr<FHttpCategorySummary>;

////////////////////////////////////////////////////////////////////////////////////////////////////
class SHttpCategorySummaryRow
	: public SMultiColumnTableRow<FHttpCategorySummaryPtr>
{
public:
	using Super = SMultiColumnTableRow<FHttpCategorySummaryPtr>;

	inline static const FName CategoryColumn	= FName("Category");
	inline static const FName CountColumn		= FName("Count");
	inline static const FName AvgLatencyColumn	= FName("AvgLatency");
	inline static const FName AvgSizeColumn		= FName("AvgSize");
	inline static const FName AvgRangesColumn	= FName("AvgRanges");
	inline static const FName TotalRangesColumn	= FName("TotalRanges");
	inline static const FName OverheadColumn	= FName("Overhead");
	inline static const FName TotalSizeColumn	= FName("TotalSize");

	SLATE_BEGIN_ARGS(SHttpCategorySummaryRow) { }
	SLATE_END_ARGS()

	void Construct(
		const FArguments& Args,
		const TSharedRef<STableViewBase>& OwnerTable,
		FHttpCategorySummaryPtr InSummary)
	{
		Summary = InSummary;
		Super::Construct(Super::FArguments().Padding(1.0f), OwnerTable);
	}

	static TSharedPtr<SHeaderRow> CreateHeaderRow()
	{
		return SNew(SHeaderRow)
			+SHeaderRow::Column(CategoryColumn)
			.DefaultLabel(LOCTEXT("SummaryCategoryColumn", "Category"))
			.FillWidth(1.0f)
			+SHeaderRow::Column(CountColumn)
			.DefaultLabel(LOCTEXT("SummaryCountColumn", "Requests"))
			.HAlignHeader(EHorizontalAlignment::HAlign_Right)
			.FixedWidth(88)
			+SHeaderRow::Column(AvgLatencyColumn)
			.DefaultLabel(LOCTEXT("SummaryAvgLatencyColumn", "Avg Latency (s)"))
			.HAlignHeader(EHorizontalAlignment::HAlign_Right)
			.FixedWidth(128)
			+SHeaderRow::Column(AvgSizeColumn)
			.DefaultLabel(LOCTEXT("SummaryAvgSizeColumn", "Avg Size"))
			.HAlignHeader(EHorizontalAlignment::HAlign_Right)
			.FixedWidth(128)
			+SHeaderRow::Column(AvgRangesColumn)
			.DefaultLabel(LOCTEXT("SummaryAvgRangesColumn", "Avg Ranges"))
			.HAlignHeader(EHorizontalAlignment::HAlign_Right)
			.FixedWidth(112)
			+SHeaderRow::Column(TotalRangesColumn)
			.DefaultLabel(LOCTEXT("SummaryTotalRangesColumn", "Total Ranges"))
			.HAlignHeader(EHorizontalAlignment::HAlign_Right)
			.FixedWidth(112)
			+SHeaderRow::Column(OverheadColumn)
			.DefaultLabel(LOCTEXT("SummaryOverheadColumn", "Overhead"))
			.HAlignHeader(EHorizontalAlignment::HAlign_Right)
			.FixedWidth(176)
			+SHeaderRow::Column(TotalSizeColumn)
			.DefaultLabel(LOCTEXT("SummaryTotalSizeColumn", "Total Size"))
			.HAlignHeader(EHorizontalAlignment::HAlign_Right)
			.FixedWidth(112);
	}

private:
	TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override
	{
		FText Text;
		EHorizontalAlignment HAlign = HAlign_Right;
		if (Column == CategoryColumn)
		{
			Text = FText::FromString(Summary->Name);
			HAlign = HAlign_Left;
		}
		else if (Column == CountColumn)
		{
			Text = FText::AsNumber(Summary->Count);
		}
		else if (Column == AvgLatencyColumn)
		{
			Text = FText::AsNumber(Summary->GetAvgLatency());
		}
		else if (Column == AvgSizeColumn)
		{
			Text = FText::AsMemory(Summary->GetAvgSize());
		}
		else if (Column == AvgRangesColumn)
		{
			Text = FText::AsNumber(Summary->GetAvgRanges());
		}
		else if (Column == TotalRangesColumn)
		{
			Text = FText::AsNumber(Summary->TotalRanges);
		}
		else if (Column == OverheadColumn)
		{
			Text = FormatOverhead(Summary->TotalOverhead, Summary->TotalSize);
		}
		else if (Column == TotalSizeColumn)
		{
			Text = FText::AsMemory(Summary->TotalSize);
		}
		else
		{
			return SNullWidget::NullWidget;
		}

		return SNew(SBox)
			.HAlign(HAlign)
			.Padding(12.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(Text)
			];
	}

	FHttpCategorySummaryPtr Summary;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
class SHttpInsightsTab
	: public SCompoundWidget
	, public IHttpTimingView
{
public:
	static const FName		TabId;

							SLATE_BEGIN_ARGS(SHttpInsightsTab) { }
								SLATE_ARGUMENT(FHttpTimingViewExtender*, TimingViewExtender)
							SLATE_END_ARGS()
							~SHttpInsightsTab();
	void					Construct(const FArguments& InArgs);

	virtual void			OnBeginSession(FHttpTimingViewSession& Session) override;
	virtual void			OnEndSession(FHttpTimingViewSession& Session) override;
	virtual void			OnTickSession(FHttpTimingViewSession& Session) override { }
	virtual void			Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	void					OnTimeMarkerChanged(ETimeChangedFlags Flags, double TimeMarker);
	void					OnTimeSelectionChanged(ETimeChangedFlags Flags, double StartTime, double EndTime);
	void					UpdateSummary();
	FText					GetAvgLatencyText() const;
	FText					GetAvgSizeText() const;
	FText					GetAvgRangesText() const;
	FText					GetTotalRangesText() const;
	FText					GetOverheadText() const;

	FHttpTimingViewExtender*			TimingViewExtender = nullptr;
	FHttpTimingViewSession*				CurrentSession = nullptr;
	TArray<FHttpRequestViewModel>		HttpRequests;
	TArray<FHttpRequestViewModel>		AllHttpRequests;
	TSharedPtr<SHttpFilterBar>			FilterBar;
	TArray<FHttpCategorySummaryPtr>		CategorySummaries;
	TSharedPtr<SListView<FHttpCategorySummaryPtr>>	CategorySummaryTable;
	TSharedPtr<SHttpRequestTableView>	RequestTable;
	double								AvgLatencySeconds = 0.0;
	uint64								AvgSizeBytes = 0;
	double								AvgRangesPerRequest = 0.0;
	uint64								TotalRangeRequests = 0;
	uint64								TotalOverheadBytes = 0;
	uint64								TotalSizeBytes = 0;
	bool								bFilterChanged = false;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
const FName SHttpInsightsTab::TabId = FName("HttpInsightsTab");

SHttpInsightsTab::~SHttpInsightsTab()
{
	if (CurrentSession != nullptr)
	{
		CurrentSession->GetTimingViewSession()
			.OnTimeMarkerChanged().RemoveAll(this);
		CurrentSession->GetTimingViewSession()
			.OnSelectionChanged().RemoveAll(this);
	}

	if (TimingViewExtender != nullptr)
	{
		TimingViewExtender->RemoveView(this);
	}
}

void SHttpInsightsTab::Construct(const FArguments& InArgs)
{
	TimingViewExtender = InArgs._TimingViewExtender;
	check(TimingViewExtender != nullptr);

	ChildSlot
	[
		SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SAssignNew(FilterBar, SHttpFilterBar)
		]
		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(6.0f, 2.0f)
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f, 0.0f, 24.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(this, &SHttpInsightsTab::GetAvgLatencyText)
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f, 0.0f, 24.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(this, &SHttpInsightsTab::GetAvgSizeText)
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f, 0.0f, 24.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(this, &SHttpInsightsTab::GetAvgRangesText)
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f, 0.0f, 24.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(this, &SHttpInsightsTab::GetTotalRangesText)
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(STextBlock)
				.Text(this, &SHttpInsightsTab::GetOverheadText)
			]
		]
		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(6.0f, 0.0f, 6.0f, 2.0f)
		[
			SNew(SBox)
			.MaxDesiredHeight(160.0f)
			[
				SAssignNew(CategorySummaryTable, SListView<FHttpCategorySummaryPtr>)
				.ListItemsSource(&CategorySummaries)
				.SelectionMode(ESelectionMode::None)
				.HeaderRow(SHttpCategorySummaryRow::CreateHeaderRow())
				.OnGenerateRow_Lambda([](FHttpCategorySummaryPtr Item, const TSharedRef<STableViewBase>& OwnerTable) -> TSharedRef<ITableRow>
				{
					return SNew(SHttpCategorySummaryRow, OwnerTable, Item);
				})
			]
		]
		+SVerticalBox::Slot()
		[
			SAssignNew(RequestTable, SHttpRequestTableView)
			.ListItemsSource(&HttpRequests)
		]
	];

	TimingViewExtender->AddView(this);
	FilterBar->OnFilterChanged().AddLambda([this]
	{
		bFilterChanged = true;
	});
}

void SHttpInsightsTab::OnBeginSession(FHttpTimingViewSession& Session)
{
	check(CurrentSession == nullptr);
	CurrentSession = &Session;
	CurrentSession->GetTimingViewSession()
		.OnTimeMarkerChanged().AddRaw(this, &SHttpInsightsTab::OnTimeMarkerChanged);
	CurrentSession->GetTimingViewSession()
		.OnSelectionChanged().AddRaw(this, &SHttpInsightsTab::OnTimeSelectionChanged);
}

void SHttpInsightsTab::OnEndSession(FHttpTimingViewSession& Session)
{
	if (CurrentSession == &Session)
	{
		CurrentSession->GetTimingViewSession()
			.OnTimeMarkerChanged().RemoveAll(this);
		CurrentSession->GetTimingViewSession()
			.OnSelectionChanged().RemoveAll(this);
		CurrentSession = nullptr;
		HttpRequests.Empty();
		AllHttpRequests.Empty();
	}
}

void SHttpInsightsTab::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	if (CurrentSession == nullptr)
	{
		HttpRequests.Empty();
		UpdateSummary();
		return;
	}

	const IHttpLogModel* HttpLog = CurrentSession->GetAnalysisSession().ReadProvider<IHttpLogModel>(IHttpLogModel::ProviderName);
	if (HttpLog == nullptr)
	{
		HttpRequests.Empty();
		UpdateSummary();
		return;
	}

	const int32 Num		= AllHttpRequests.Num();
	const int32 NewNum	= HttpLog->IterateLog(Num, [this, HttpLog](const FHttpRequest& Request)
	{
		FHttpRequestViewModel Vm = MakeShared<FHttpRequestViewModelData>(*HttpLog, Request);
		AllHttpRequests.Add(Vm);

		if (!bFilterChanged && FilterBar->ShouldFilter(Vm) == false)
		{
			HttpRequests.Add(Vm);
		}
	});

	const bool bRefresh = bFilterChanged || (Num != NewNum);

	if (bFilterChanged)
	{
		bFilterChanged = false;
		HttpRequests.Empty(AllHttpRequests.Num());
		for (const FHttpRequestViewModel& Request : AllHttpRequests)
		{
			if (FilterBar->ShouldFilter(Request) == false)
			{
				HttpRequests.Add(Request);
			}
		}
	}

	if (bRefresh)
	{
		UpdateSummary();
		RequestTable->Refresh();
	}
}

void SHttpInsightsTab::OnTimeMarkerChanged(ETimeChangedFlags Flags, double TimeMarker)
{
	//TODO: Find closest entry to time marker
}

void SHttpInsightsTab::UpdateSummary()
{
	double TotalLatency = 0.0;
	uint64 TotalSize = 0;
	uint64 TotalRanges = 0;
	uint64 TotalOverhead = 0;
	for (const FHttpRequestViewModel& Vm : HttpRequests)
	{
		TotalOverhead += GetRequestOverhead(Vm->Request);
		TotalLatency += Vm->Request.CompletionTime - Vm->Request.StartTime;
		TotalSize += Vm->Request.ContentLength;
		TotalRanges += CountChunkRanges(Vm->Request);
	}

	const int32 Num = HttpRequests.Num();
	AvgLatencySeconds = Num > 0 ? TotalLatency / Num : 0.0;
	AvgSizeBytes = Num > 0 ? TotalSize / Num : 0;
	AvgRangesPerRequest = Num > 0 ? double(TotalRanges) / Num : 0.0;
	TotalRangeRequests = TotalRanges;
	TotalOverheadBytes = TotalOverhead;
	TotalSizeBytes = TotalSize;

	CategorySummaries.Reset();
	for (const FHttpRequestViewModel& Vm : HttpRequests)
	{
		const FHttpRequest& Request = Vm->Request;
		FHttpCategorySummaryPtr* Found = CategorySummaries.FindByPredicate([&Request](const FHttpCategorySummaryPtr& It)
		{
			return It->Category == Request.Category;
		});

		if (Found == nullptr)
		{
			FHttpCategorySummaryPtr NewSummary = MakeShared<FHttpCategorySummary>();
			NewSummary->Category = Request.Category;
			NewSummary->Name = Request.CategoryName != nullptr
				? *Request.CategoryName
				: FString::Printf(TEXT("Category %u"), Request.Category);
			Found = &CategorySummaries.Add_GetRef(NewSummary);
		}

		FHttpCategorySummary& Summary = **Found;
		++Summary.Count;
		Summary.TotalLatency += Request.CompletionTime - Request.StartTime;
		Summary.TotalSize += Request.ContentLength;
		Summary.TotalRanges += CountChunkRanges(Request);
		Summary.TotalOverhead += GetRequestOverhead(Request);
	}

	CategorySummaries.Sort([](const FHttpCategorySummaryPtr& A, const FHttpCategorySummaryPtr& B)
	{
		return A->Category < B->Category;
	});

	if (!CategorySummaries.IsEmpty())
	{
		FHttpCategorySummaryPtr TotalSummary = MakeShared<FHttpCategorySummary>();
		TotalSummary->Name = LOCTEXT("SummaryTotalRow", "Total").ToString();
		for (const FHttpCategorySummaryPtr& Summary : CategorySummaries)
		{
			TotalSummary->Count += Summary->Count;
			TotalSummary->TotalLatency += Summary->TotalLatency;
			TotalSummary->TotalSize += Summary->TotalSize;
			TotalSummary->TotalRanges += Summary->TotalRanges;
			TotalSummary->TotalOverhead += Summary->TotalOverhead;
		}
		CategorySummaries.Add(TotalSummary);
	}

	CategorySummaryTable->RequestListRefresh();
}

FText SHttpInsightsTab::GetAvgLatencyText() const
{
	return FText::Format(LOCTEXT("AvgLatencyFmt", "Avg Latency: {0} s"), FText::AsNumber(AvgLatencySeconds));
}

FText SHttpInsightsTab::GetAvgSizeText() const
{
	return FText::Format(LOCTEXT("AvgSizeFmt", "Avg Size: {0}"), FText::AsMemory(AvgSizeBytes));
}

FText SHttpInsightsTab::GetAvgRangesText() const
{
	return FText::Format(LOCTEXT("AvgRangesFmt", "Avg Ranges: {0}"), FText::AsNumber(AvgRangesPerRequest));
}

FText SHttpInsightsTab::GetTotalRangesText() const
{
	return FText::Format(LOCTEXT("TotalRangesFmt", "Total Ranges: {0}"), FText::AsNumber(TotalRangeRequests));
}

FText SHttpInsightsTab::GetOverheadText() const
{
	return FText::Format(LOCTEXT("OverheadFmt", "Overhead: {0}"), FormatOverhead(TotalOverheadBytes, TotalSizeBytes));
}

void SHttpInsightsTab::OnTimeSelectionChanged(ETimeChangedFlags Flags, double StartTime, double EndTime)
{
	if (Flags == UE::Insights::Timing::ETimeChangedFlags::None)
	{
		const bool bValidRange = (EndTime > StartTime) && !FMath::IsNearlyEqual(StartTime, EndTime);
		FilterBar->SetSelectedTimeRange(bValidRange ? FDoubleInterval(StartTime, EndTime) : FDoubleInterval());
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
void RegisterTimingProfilerExtensions(
	FInsightsMajorTabExtender& InOutExtender,
	Insights::Timing::ITimingViewExtender* TimingViewExtender)
{
	FMinorTabConfig& MinorTabConfig = InOutExtender.AddMinorTabConfig();

	MinorTabConfig.TabId			= SHttpInsightsTab::TabId;
	MinorTabConfig.TabLabel			= LOCTEXT("HttpInsightsTabTitle", "HTTP Insights");
	MinorTabConfig.TabTooltip		= LOCTEXT("HttpInsightsTabTitleTooltip", "View and diagnose HTTP traffic.");
	MinorTabConfig.TabIcon			= FSlateIcon(FAppStyle::Get().GetStyleSetName(), "Icons.Plugin.TreeItem");
	MinorTabConfig.WorkspaceGroup	= InOutExtender.GetWorkspaceGroup();
	MinorTabConfig.OnSpawnTab		= FOnSpawnTab::CreateLambda([TimingViewExtender](const FSpawnTabArgs& Args)
	{
		return SNew(SDockTab)
			.ShouldAutosize(false)
			.TabRole(ETabRole::PanelTab)
			[
				SNew(SHttpInsightsTab)
				.TimingViewExtender(reinterpret_cast<FHttpTimingViewExtender*>(TimingViewExtender))
			];
	});
}

////////////////////////////////////////////////////////////////////////////////////////////////////
TUniquePtr<Insights::Timing::ITimingViewExtender> MakeTimingViewExtender()
{
	return MakeUnique<FHttpTimingViewExtender>();
}

} // namespace UE::HttpInsights::View

#undef LOCTEXT_NAMESPACE
