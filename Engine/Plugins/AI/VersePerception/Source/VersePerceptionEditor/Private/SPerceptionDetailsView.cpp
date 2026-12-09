// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SPerceptionDetailsView.h"

#include "Common/ProviderLock.h"
#include "HAL/PlatformTime.h"
#include "IGameplayProvider.h"
#include "IRewindDebugger.h"
#include "PerceptionDetails.h"
#include "PerceptionTraceNames.h"
#include "PerceptionTraceProvider.h"
#include "Styling/AppStyle.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SPerceptionDetailsView"

namespace UE::VersePerception::Editor
{

namespace PerceptionDetailsViewLocals
{
	/** Padding of a section heading. */
	const FMargin HeadingPadding(4.f, 8.f, 4.f, 2.f);

	/** Padding of a section line. */
	const FMargin LinePadding(12.f, 1.f, 4.f, 1.f);

	/** Minimum seconds between rebuilds while the scrub time keeps moving or new data arrives. */
	constexpr double RefreshIntervalSeconds = 0.25;

	/** Scrub-time change in one tick above which the view rebuilds at once. */
	constexpr double ScrubJumpSeconds = 0.1;

	/** Moves the Rewind Debugger's scrub time to Time. */
	void ScrubTo(double Time)
	{
		if (IRewindDebugger* Debugger = IRewindDebugger::Instance())
		{
			Debugger->SetScrubTime(Time);
		}
	}

	/** A bold section heading. */
	TSharedRef<SWidget> MakeHeading(const FText& Text)
	{
		return SNew(STextBlock)
			.Text(Text)
			.Font(FAppStyle::GetFontStyle("BoldFont"));
	}

	/** A recorded event with its time; double-clicking the row or clicking the time scrubs to it. */
	TSharedRef<SWidget> MakeEventRow(const FDetailsEvent& Event)
	{
		const double Time = Event.Time;
		FNumberFormattingOptions Options;
		Options.SetMinimumFractionalDigits(3).SetMaximumFractionalDigits(3);
		return SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("NoBorder"))
			.Padding(0.f)
			.ToolTipText(LOCTEXT("EventToolTip", "Double-click or click the time to scrub to this event."))
			.OnMouseDoubleClick_Lambda([Time](const FGeometry&, const FPointerEvent&) { ScrubTo(Time); return FReply::Handled(); })
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 8.f, 0.f)
				[
					SNew(SHyperlink)
					.Text(FText::Format(LOCTEXT("EventTime", "{0} s"), FText::AsNumber(Time, &Options)))
					.OnNavigate_Lambda([Time]() { ScrubTo(Time); })
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SNew(STextBlock)
					.Text(Event.Text)
					.AutoWrapText(true)
					.ColorAndOpacity(Event.Color)
				]
			];
	}

	/** A section line, dimmed when it states that the section is empty. */
	TSharedRef<SWidget> MakeLine(const FText& Text, bool bEmptyState = false)
	{
		return SNew(STextBlock)
			.Text(Text)
			.AutoWrapText(true)
			.ColorAndOpacity(bEmptyState ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground());
	}
}

void SPerceptionDetailsView::Construct(const FArguments& InArgs, FDetailsBuilder InBuilder)
{
	Builder = MoveTemp(InBuilder);

	ChildSlot
	[
		SNew(SScrollBox)
		+ SScrollBox::Slot()
		[
			SAssignNew(Content, SVerticalBox)
		]
	];
	Refresh();
}

void SPerceptionDetailsView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	Refresh();
}

void SPerceptionDetailsView::Refresh()
{
	const IRewindDebugger* Debugger = IRewindDebugger::Instance();
	const TraceServices::IAnalysisSession* Session = Debugger != nullptr ? Debugger->GetAnalysisSession() : nullptr;
	const FPerceptionTraceProvider* Provider = Session != nullptr ? Session->ReadProvider<FPerceptionTraceProvider>(FPerceptionTraceProvider::ProviderName) : nullptr;
	if (Provider == nullptr)
	{
		ShowNoSession();
		return;
	}

	FDetailsContent Details;
	{
		TraceServices::FProviderReadScopeLock ReadScope(*Provider);
		const double ScrubTime = Debugger->GetScrubTime();
		const uint32 ChangeSerial = Provider->GetChangeSerial();
		const uint32 ParticipantSerial = Provider->GetParticipantSerial();
		const TOptional<double> PreviousTickScrubTime = TickScrubTime;
		TickScrubTime = ScrubTime;

		const bool bSessionChanged = Session != LastSession;
		const bool bScrubChanged = LastScrubTime != TOptional<double>(ScrubTime);
		if (!bSessionChanged && !bScrubChanged && LastChangeSerial == TOptional<uint32>(ChangeSerial) && LastParticipantSerial == TOptional<uint32>(ParticipantSerial))
		{
			return;
		}

		// A moving scrub time rebuilds at the refresh interval; one that settled or jumped rebuilds at once.
		const double Now = FPlatformTime::Seconds();
		const bool bDue = Now - LastBuildTime >= PerceptionDetailsViewLocals::RefreshIntervalSeconds;
		const bool bSettled = PreviousTickScrubTime == TOptional<double>(ScrubTime);
		const bool bJumped = PreviousTickScrubTime.IsSet() && FMath::Abs(ScrubTime - PreviousTickScrubTime.GetValue()) > PerceptionDetailsViewLocals::ScrubJumpSeconds;
		if (!bSessionChanged && !bDue && !(bScrubChanged && (bSettled || bJumped)))
		{
			return;
		}
		LastBuildTime = Now;
		LastSession = Session;
		LastScrubTime = ScrubTime;
		LastChangeSerial = ChangeSerial;
		LastParticipantSerial = ParticipantSerial;

		const IGameplayProvider* GameplayProvider = FindGameplayProvider(Session);
		TOptional<TraceServices::FProviderReadScopeLock> GameplayReadScope;
		if (GameplayProvider != nullptr)
		{
			GameplayReadScope.Emplace(*GameplayProvider);
		}
		Details = Builder(*Provider, ScrubTime, [GameplayProvider](uint64 ObjectId) { return GetTracedObjectName(GameplayProvider, ObjectId); });
	}
	bShowingNoSession = false;
	Populate(Details);
}

void SPerceptionDetailsView::ShowNoSession()
{
	LastSession = nullptr;
	LastScrubTime.Reset();
	TickScrubTime.Reset();
	LastChangeSerial.Reset();
	LastParticipantSerial.Reset();
	if (bShowingNoSession)
	{
		return;
	}
	bShowingNoSession = true;
	Content->ClearChildren();
	Content->AddSlot().AutoHeight().Padding(PerceptionDetailsViewLocals::LinePadding)
	[
		PerceptionDetailsViewLocals::MakeLine(LOCTEXT("NoSession", "No perception recording in the Rewind Debugger session"), true)
	];
}

void SPerceptionDetailsView::Populate(const FDetailsContent& Details)
{
	using namespace PerceptionDetailsViewLocals;

	Content->ClearChildren();
	auto AddWidget = [this](const TSharedRef<SWidget>& Widget, const FMargin& Padding)
	{
		Content->AddSlot().AutoHeight().Padding(Padding)[Widget];
	};

	AddWidget(MakeHeading(Details.Title), HeadingPadding);
	for (const FText& Line : Details.TitleLines)
	{
		AddWidget(MakeLine(Line), LinePadding);
	}

	for (const FDetailsSection& Section : Details.Sections)
	{
		AddWidget(MakeHeading(Section.Heading), HeadingPadding);
		if (Section.Lines.IsEmpty() && Section.Events.IsEmpty())
		{
			AddWidget(MakeLine(Section.EmptyText, true), LinePadding);
		}
		for (const FText& Line : Section.Lines)
		{
			AddWidget(MakeLine(Line), LinePadding);
		}
		for (const FDetailsEvent& Event : Section.Events)
		{
			AddWidget(MakeEventRow(Event), LinePadding);
		}
	}
}

} // namespace UE::VersePerception::Editor

#undef LOCTEXT_NAMESPACE
