// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactConsentWindow.h"
#include "ArtifactInstallFlow.h"
#include "ArtifactInstaller.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Text/ILayoutBlock.h"
#include "Framework/Text/RichTextMarkupProcessing.h"
#include "Framework/Text/SlateTextLayout.h"
#include "HAL/PlatformProcess.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Internationalization/TextChar.h"
#include "Misc/Char.h"
#include "Misc/Paths.h"
#include "Styling/AppStyle.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SWindow.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ArtifactConsentWindow"

namespace
{
class FAgreementMarkupParser final : public IRichTextMarkupParser
{
public:
	virtual void Process(TArray<FTextLineParseResults>& Results, const FString& Input, FString& Output) override
	{
#if UE_ENABLE_ICU
		FDefaultRichTextMarkupParser::GetStaticInstance()->Process(Results, Input, Output);
		for (FTextLineParseResults& Line : Results)
		{
			for (FTextRunParseResults& Run : Line.Runs)
			{
				if (Run.Name.IsEmpty()) { continue; }
				const bool bHasContent = Run.ContentRange.BeginIndex >= 0 && Run.ContentRange.EndIndex >= Run.ContentRange.BeginIndex;
				bool bAllowed = bHasContent && Run.MetaData.IsEmpty()
					&& (Run.Name.Equals(TEXT("EULA.Header"), ESearchCase::CaseSensitive)
						|| Run.Name.Equals(TEXT("EULA.Highlight"), ESearchCase::CaseSensitive)
						|| Run.Name.Equals(TEXT("EULA.HighlightItalic"), ESearchCase::CaseSensitive));
				if (bHasContent && Run.Name.Equals(TEXT("a"), ESearchCase::CaseSensitive))
				{
					bool bUrlId = false;
					bool bValidMetadata = true;
					for (const TPair<FString, FTextRange>& Entry : Run.MetaData)
					{
						if (Entry.Value.BeginIndex < 0 || Entry.Value.EndIndex < Entry.Value.BeginIndex || Entry.Value.EndIndex > Output.Len())
						{
							bValidMetadata = false;
							break;
						}
						if (Entry.Key.Equals(TEXT("id"), ESearchCase::CaseSensitive))
						{
							bUrlId = Output.Mid(Entry.Value.BeginIndex, Entry.Value.EndIndex - Entry.Value.BeginIndex).Equals(TEXT("url"), ESearchCase::CaseSensitive);
						}
						else if (Entry.Key.Equals(TEXT("style"), ESearchCase::CaseSensitive))
						{
							bValidMetadata &= Output.Mid(Entry.Value.BeginIndex, Entry.Value.EndIndex - Entry.Value.BeginIndex).Equals(TEXT("EULA.Hyperlink"), ESearchCase::CaseSensitive);
						}
						else if (!Entry.Key.Equals(TEXT("href"), ESearchCase::CaseSensitive))
						{
							bValidMetadata = false;
						}
					}
					bAllowed = bUrlId && bValidMetadata;
				}
				if (!bAllowed)
				{
					// The marshaller displays the processed original range for unnamed runs.
					Run.Name.Reset();
					Run.MetaData.Reset();
				}
			}
		}
#else
		Output = Input;
		TArray<FTextRange> LineRanges;
		FTextRange::CalculateLineRangesFromString(Input, LineRanges);
		for (const FTextRange& LineRange : LineRanges)
		{
			FTextLineParseResults Line(LineRange);
			Line.Runs.Add(FTextRunParseResults(FString(), LineRange));
			Results.Add(MoveTemp(Line));
		}
#endif
	}
};

bool HasValidAgreementAuthority(const FString& Url, int32 Start, int32 End)
{
	int32 HostEnd = Start;
	while (HostEnd < End && Url[HostEnd] != TEXT(':')) { ++HostEnd; }
	if (HostEnd == Start || HostEnd - Start > 253) { return false; }

	int32 LabelStart = Start;
	for (int32 Index = Start; Index <= HostEnd; ++Index)
	{
		if (Index == HostEnd || Url[Index] == TEXT('.'))
		{
			const int32 LabelLength = Index - LabelStart;
			if (LabelLength == 0 || LabelLength > 63 || Url[LabelStart] == TEXT('-') || Url[Index - 1] == TEXT('-')) { return false; }
			LabelStart = Index + 1;
		}
		else
		{
			const TCHAR Character = Url[Index];
			if (!((Character >= TEXT('a') && Character <= TEXT('z')) || (Character >= TEXT('A') && Character <= TEXT('Z'))
				|| (Character >= TEXT('0') && Character <= TEXT('9')) || Character == TEXT('-'))) { return false; }
		}
	}

	if (HostEnd < End)
	{
		if (HostEnd + 1 == End) { return false; }
		int32 Port = 0;
		for (int32 Index = HostEnd + 1; Index < End; ++Index)
		{
			if (Url[Index] < TEXT('0') || Url[Index] > TEXT('9')) { return false; }
			Port = Port * 10 + (Url[Index] - TEXT('0'));
			if (Port > 65535) { return false; }
		}
		if (Port == 0) { return false; }
	}
	return true;
}

void OpenAgreementLink(const FSlateHyperlinkRun::FMetadata& Metadata)
{
	const FString* Url = Metadata.Find(TEXT("href"));
	if (!Url) { return; }

	int32 AuthorityStart = 0;
	if (Url->StartsWith(TEXT("https://"), ESearchCase::IgnoreCase)) { AuthorityStart = 8; }
	else if (Url->StartsWith(TEXT("http://"), ESearchCase::IgnoreCase)) { AuthorityStart = 7; }
	else { return; }

	int32 AuthorityEnd = AuthorityStart;
	while (AuthorityEnd < Url->Len() && (*Url)[AuthorityEnd] != TEXT('/') && (*Url)[AuthorityEnd] != TEXT('?') && (*Url)[AuthorityEnd] != TEXT('#'))
	{
		++AuthorityEnd;
	}
	if (!HasValidAgreementAuthority(*Url, AuthorityStart, AuthorityEnd)) { return; }
	for (int32 Index = 0; Index < Url->Len(); ++Index)
	{
		const TCHAR Character = (*Url)[Index];
		if (Character <= 0x20 || Character == 0x7f || FChar::IsWhitespace(Character) || FChar::IsControl(Character)
			|| Character == TEXT('"') || Character == TEXT('\\')
			|| (Index >= AuthorityStart && Index < AuthorityEnd && Character == TEXT('@'))) { return; }
	}

	// Normalize the scheme so platform URL routing takes the HTTP(S) browser path.
	FString SafeUrl = AuthorityStart == 8 ? TEXT("https://") : TEXT("http://");
	SafeUrl += Url->Mid(AuthorityStart);
	FPlatformProcess::LaunchURL(*SafeUrl, nullptr, nullptr);
}

bool IsAccepted(const FArtifactInstallStatus& Status, const FArtifactAgreement& Agreement)
{
	return Status.AcceptedAgreements.ContainsByPredicate([&Agreement](const FArtifactAgreement& Accepted)
	{
		return Accepted.Id.Equals(Agreement.Id, ESearchCase::CaseSensitive) && Accepted.Version == Agreement.Version;
	});
}

FText AvailableSpaceText(const FText& Available)
{
	return FText::Format(LOCTEXT("AvailableSpace", "Available disk space: {0}"), Available);
}

bool IsConsentState(EArtifactInstallState InState)
{
	return InState == EArtifactInstallState::AwaitingDownloadConfirmation
		|| InState == EArtifactInstallState::AwaitingAgreements;
}

bool GetVisibleBlockBounds(const FTextLayout::FLineModel& Model, const TSharedRef<ILayoutBlock>& Block,
	float Scale, TOptional<FVector2D>& Bounds)
{
	Bounds.Reset();
	const FString& Source = *Model.Text;
	const FTextRange Range = Block->GetTextRange();
	if (Range.BeginIndex < 0 || Range.EndIndex < Range.BeginIndex || Range.EndIndex > Source.Len()) { return false; }
	int32 Begin = Range.BeginIndex;
	int32 End = Range.EndIndex;
	while (Begin < End && FTextChar::IsWhitespace(Source[Begin])) { ++Begin; }
	while (End > Begin && FTextChar::IsWhitespace(Source[End - 1])) { --End; }
	if (Begin == End) { return true; }
	const TSharedRef<IRun> Run = Block->GetRun();
	// Slate run positions are pre-scaled and offsets are relative to the block range.
	const float Start = Run->GetLocationAt(Block, Begin - Range.BeginIndex, Scale).X;
	const float Finish = Run->GetLocationAt(Block, End - Range.BeginIndex, Scale).X;
	if (!FMath::IsFinite(Start) || !FMath::IsFinite(Finish)) { return false; }
	Bounds = FVector2D(FMath::Min(Start, Finish), FMath::Max(Start, Finish));
	return true;
}

class FAgreementTextLayout : public FSlateTextLayout
{
public:
	static TSharedRef<FAgreementTextLayout> Create(SWidget* Owner, const FTextBlockStyle& Style)
	{
		TSharedRef<FAgreementTextLayout> Layout = MakeShareable(new FAgreementTextLayout(Owner, Style));
		Layout->AggregateChildren();
		return Layout;
	}

	float GetHorizontalDisplayOffset(const FLineView& Line) const { return GetLineViewHorizontalDisplayOffset(Line); }

	virtual void UpdateLayout() override
	{
		// Restore only X: Slate may have independently shifted a line vertically.
		for (const FShiftedBlock& Shifted : ShiftedBlocks)
		{
			if (TSharedPtr<ILayoutBlock> Block = Shifted.Block.Pin())
			{
				FVector2f Position = Block->GetLocation();
				Position.X = Shifted.OriginalPosition.X;
				Block->SetLocation(Position);
			}
		}
		ShiftedBlocks.Reset();
		FSlateTextLayout::UpdateLayout();
	}

protected:
	virtual void EndLayout() override
	{
		// Native draw width includes soft-wrap whitespace; use visible line spans for justification.
		TArray<TOptional<FVector2D>> LineBounds;
		LineBounds.Reserve(LineViews.Num());
		float VisibleWidth = 0.f;
		bool bValid = FMath::IsFinite(Scale) && Scale > 0.f && !AreAnyFontFacesLoading() && (!LineViews.IsEmpty() || IsEmpty());
		for (const FLineView& Line : LineViews)
		{
			if (!bValid || !LineModels.IsValidIndex(Line.ModelIndex)) { bValid = false; break; }
			TOptional<FVector2D> LineSpan;
			for (const TSharedRef<ILayoutBlock>& Block : Line.Blocks)
			{
				TOptional<FVector2D> BlockSpan;
				if (!GetVisibleBlockBounds(LineModels[Line.ModelIndex], Block, Scale, BlockSpan)) { bValid = false; break; }
				if (BlockSpan.IsSet())
				{
					if (!LineSpan.IsSet()) { LineSpan = BlockSpan.GetValue(); }
					else
					{
						LineSpan->X = FMath::Min(LineSpan->X, BlockSpan->X);
						LineSpan->Y = FMath::Max(LineSpan->Y, BlockSpan->Y);
					}
				}
			}
			if (!bValid) { break; }
			if (LineSpan.IsSet()) { VisibleWidth = FMath::Max(VisibleWidth, static_cast<float>(LineSpan->Y - LineSpan->X)); }
			LineBounds.Add(LineSpan);
		}
		if (bValid)
		{
			TextLayoutSize.DrawWidth = VisibleWidth + Margin.GetTotalSpaceAlong<Orient_Horizontal>() * Scale;
			// Test native line offsets with horizontal scroll removed before moving any blocks.
			bool bFitsWithoutScroll = ViewSize.X > 0.f && TextLayoutSize.DrawWidth <= ViewSize.X * Scale;
			const double LeftBound = Margin.Left * Scale;
			const double RightBound = (ViewSize.X - Margin.Right) * Scale;
			TArray<float> LineShifts;
			LineShifts.Init(0.f, LineViews.Num());
			for (int32 Index = 0; bFitsWithoutScroll && Index < LineViews.Num(); ++Index)
			{
				if (LineBounds[Index].IsSet())
				{
					const float Offset = GetLineViewHorizontalDisplayOffset(LineViews[Index]) + ScrollOffset.X;
					const double MinShift = LeftBound - (LineBounds[Index]->X + Offset);
					const double MaxShift = RightBound - (LineBounds[Index]->Y + Offset);
					bFitsWithoutScroll = FMath::IsFinite(MinShift) && FMath::IsFinite(MaxShift) && MinShift <= MaxShift;
					if (bFitsWithoutScroll) { LineShifts[Index] = static_cast<float>(FMath::Clamp(0.0, MinShift, MaxShift)); }
				}
			}
			if (bFitsWithoutScroll)
			{
				for (int32 Index = 0; Index < LineViews.Num(); ++Index)
				{
					if (LineShifts[Index] == 0.f) { continue; }
					for (const TSharedRef<ILayoutBlock>& Block : LineViews[Index].Blocks)
					{
						const FVector2f Position = Block->GetLocation();
						ShiftedBlocks.Add({Block, Position});
						Block->SetLocation(Position + FVector2f(LineShifts[Index], 0.f));
					}
				}
				SetScaledScrollOffset(FVector2f(0.f, ScrollOffset.Y));
			}
		}
		FSlateTextLayout::EndLayout();
	}

	// This terms widget does not bind a font-finish delegate.
	virtual void HandleAllFontFacesFinishLoading() override {}

private:
	struct FShiftedBlock
	{
		TWeakPtr<ILayoutBlock> Block;
		FVector2f OriginalPosition;
	};
	TArray<FShiftedBlock> ShiftedBlocks;

	FAgreementTextLayout(SWidget* Owner, const FTextBlockStyle& Style) : FSlateTextLayout(Owner, Style, false) {}
};

// Measure the text after paint, when auto-wrapping has updated its layout.
class SAgreementText : public SRichTextBlock
{
public:
	void SetLayout(const TSharedRef<FAgreementTextLayout>& InLayout) { Layout = InLayout; }

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override
	{
		const int32 Result = SRichTextBlock::OnPaint(Args, Geometry, CullingRect, Elements, Layer, Style, bEnabled);
		PaintedGeometry = Geometry;
		bPainted = Layout.IsValid() && !Layout->AreAnyFontFacesLoading() && Layout->GetScale() > 0.f
			&& FMath::IsNearlyEqual(Layout->GetScale(), Geometry.GetAccumulatedLayoutTransform().GetScale(), 0.001f);
		if (bPainted) { PaintedDesiredSize = Layout->GetSize(); }
		return Result;
	}

	bool VisibleTextFits(const FGeometry& View) const
	{
		if (!Layout || !bPainted) { return false; }
		if (Layout->GetLineViews().IsEmpty() && !Layout->IsEmpty()) { return false; }
		const float Scale = Layout->GetScale();
		const TArray<FTextLayout::FLineModel>& Models = Layout->GetLineModels();
		for (const FTextLayout::FLineView& Line : Layout->GetLineViews())
		{
			if (!Models.IsValidIndex(Line.ModelIndex)) { return false; }
			const float LineOffset = Layout->GetHorizontalDisplayOffset(Line);
			for (const TSharedRef<ILayoutBlock>& Block : Line.Blocks)
			{
				TOptional<FVector2D> BlockSpan;
				if (!GetVisibleBlockBounds(Models[Line.ModelIndex], Block, Scale, BlockSpan)) { return false; }
				if (!BlockSpan.IsSet()) { continue; }
				const float LocalLeft = (LineOffset + BlockSpan->X) / Scale;
				const float LocalRight = (LineOffset + BlockSpan->Y) / Scale;
				if (!FMath::IsFinite(LocalLeft) || !FMath::IsFinite(LocalRight)
					|| LocalLeft < -0.01f || LocalRight > PaintedGeometry.GetLocalSize().X + 0.01f) { return false; }
				const float Left = View.AbsoluteToLocal(PaintedGeometry.LocalToAbsolute(FVector2f(LocalLeft, 0.f))).X;
				const float Right = View.AbsoluteToLocal(PaintedGeometry.LocalToAbsolute(FVector2f(LocalRight, 0.f))).X;
				if (Left < -0.01f || Right > View.GetLocalSize().X + 0.01f) { return false; }
			}
		}
		return true;
	}

	mutable FGeometry PaintedGeometry;
	mutable FVector2f PaintedDesiredSize = FVector2f::ZeroVector;
	mutable bool bPainted = false;

private:
	TSharedPtr<FAgreementTextLayout> Layout;
};

class SAgreementScrollBox : public SScrollBox
{
public:
	void Construct(const SScrollBox::FArguments& Args)
	{
		SScrollBox::Construct(Args);
		SetIsFocusable(true);
	}

	void SetBody(const TSharedRef<SAgreementText>& InBody) { Body = InBody; }
	void SetOnReachedEnd(TFunction<void()> InCallback) { OnReachedEnd = MoveTemp(InCallback); }
	void StopMeasuring() { bMeasuring = false; Invalidate(EInvalidateWidgetReason::Volatility); }
	bool HasMeasuredOverflow() const { return bMeasured && bOverflow; }

	virtual bool ComputeVolatility() const override { return bMeasuring || SScrollBox::ComputeVolatility(); }

	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override
	{
		if (!Event.IsControlDown() && !Event.IsAltDown() && !Event.IsShiftDown() && !Event.IsCommandDown())
		{
			const FKey Key = Event.GetKey();
			if (Key == EKeys::Home) { ScrollToStart(); return FReply::Handled(); }
			if (Key == EKeys::End) { ScrollToEnd(); return FReply::Handled(); }
			if (Key == EKeys::PageUp || Key == EKeys::PageDown)
			{
				SetScrollOffset(FMath::Clamp(GetScrollOffset() + (Key == EKeys::PageDown ? 1.f : -1.f) * Geometry.GetLocalSize().Y,
					0.f, GetScrollOffsetOfEnd()));
				return FReply::Handled();
			}
		}
		return SScrollBox::OnKeyDown(Geometry, Event);
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& InWidgetStyle, bool bEnabled) const override
	{
		if (bMeasuring && Body) { Body->bPainted = false; }
		const int32 Result = SScrollBox::OnPaint(Args, Geometry, CullingRect, Elements, Layer, InWidgetStyle, bEnabled);
		if (!bMeasuring || !Body) { return Result; }

		bMeasured = false;
		if (!Body->bPainted || !ScrollPanel) { return Result; }
		const FGeometry View = FindChildGeometry(Geometry, ScrollPanel.ToSharedRef());
		const FGeometry& Text = Body->PaintedGeometry;
		const FVector2f ViewSize = View.GetLocalSize();
		const FVector2f TextSize = Text.GetLocalSize();
		const FVector2f WrappedTextSize = Body->PaintedDesiredSize;
		const FVector2f TextOrigin = View.AbsoluteToLocal(Text.LocalToAbsolute(FVector2f::ZeroVector));
		const float TextRight = View.AbsoluteToLocal(Text.LocalToAbsolute(FVector2f(TextSize.X, 0.f))).X;
		// Auto-wrap can grow during paint; never use an allocation that predates that growth.
		const bool bValid = ViewSize.X > 0 && ViewSize.Y > 0 && TextSize.X > 0 && TextSize.Y > 0
			&& WrappedTextSize.Y <= TextSize.Y + 0.01f
			&& TextOrigin.X >= -0.01f && TextRight <= ViewSize.X + 0.01f;
		if (bValid)
		{
			// Painted geometry reflects the physical scroll position, not the requested offset.
			const float Top = TextOrigin.Y;
			const float Bottom = View.AbsoluteToLocal(Text.LocalToAbsolute(FVector2f(0.f, TextSize.Y))).Y;
			bOverflow = Bottom - Top > ViewSize.Y + 0.01f;
			bMeasured = true;
			if (Bottom <= ViewSize.Y + 0.01f && OnReachedEnd && Body->VisibleTextFits(View)) { OnReachedEnd(); }
		}
		return Result;
	}

private:
	TSharedPtr<SAgreementText> Body;
	TFunction<void()> OnReachedEnd;
	bool bMeasuring = true;
	mutable bool bMeasured = false;
	mutable bool bOverflow = false;
};

class SArtifactConsentWizard : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SArtifactConsentWizard) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&, TSharedRef<FArtifactInstallRequest> InRequest, FText InDownloadReasonText)
	{
		Request = InRequest;
		DownloadReasonText = MoveTemp(InDownloadReasonText);
		ChildSlot
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SBorder).Padding(16)
				.IsEnabled_Lambda([this]() { return !bShowTermsChanged; })
				[
					SAssignNew(Page, SBox)
				]
			]
			+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
			[
				SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(16)
				.Visibility_Lambda([this]() { return bShowTermsChanged ? EVisibility::Visible : EVisibility::Collapsed; })
				[
					SNew(SBox).WidthOverride(340)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 12)
						[
							SNew(STextBlock).AutoWrapText(true)
							.Text(LOCTEXT("TermsChanged", "The agreement terms have changed. Review and accept the updated terms to continue."))
						]
						+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)
						[
							SNew(SButton).Text(LOCTEXT("OK", "OK"))
							.OnClicked_Lambda([this]() { bShowTermsChanged = false; return FReply::Handled(); })
						]
					]
				]
			]
		];
	}

	void SetWindow(TSharedRef<SWindow> InWindow) { Window = InWindow; }
	void MarkWindowClosed() { bDismissed = true; }

	void Dismiss(bool bInDestroyWindow, bool bInCancelRequest)
	{
		if (bDismissed) { return; }
		bDismissed = true;
		TSharedRef<SWidget> KeepAlive = AsShared();
		if (bInDestroyWindow)
		{
			if (TSharedPtr<SWindow> Pinned = Window.Pin())
			{
				Window.Reset();
				Pinned->SetOnWindowClosed(FOnWindowClosed());
				Pinned->RequestDestroyWindow();
			}
		}
		if (bInCancelRequest && IsConsentState(Request->GetStatus().State))
		{
			Request->Cancel();
		}
	}

	virtual void Tick(const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime) override
	{
		SCompoundWidget::Tick(AllottedGeometry, CurrentTime, DeltaTime);
		if (bDismissed || IsEngineExitRequested()) { return; }
		const FArtifactInstallStatus& Status = Request->GetStatus();
		if (!IsConsentState(Status.State))
		{
			ScheduleClose();
			return;
		}
		const bool bStateChanged = !LastState.IsSet() || LastState.GetValue() != Status.State;
		const bool bAgreementPage = Status.State == EArtifactInstallState::AwaitingAgreements;
		if (bStateChanged || (bAgreementPage && Status.AgreementRevision != PresentedAgreementRevision))
		{
			bShowTermsChanged = bAgreementPage && Status.bTermsChanged;
			TermsScrollBox.Reset();
			AgreementDetailBody.Reset();
			PresentedAgreements.Reset();
			if (bAgreementPage) { PresentedAgreements = Status.Agreements; }
			AgreementReviewed.Init(false, PresentedAgreements.Num());
			PresentedAgreementRevision = Status.AgreementRevision;
			SelectedAgreement = PresentedAgreements.Num() == 1 ? 0 : INDEX_NONE;
			RebuildPage(Status);
		}
		LastState = Status.State;
	}

private:
	void ScheduleClose()
	{
		if (bCloseScheduled) { return; }
		// Destroying a window during its Slate tick can invalidate the window list.
		bCloseScheduled = true;
		TWeakPtr<SArtifactConsentWizard> WeakWizard = StaticCastSharedRef<SArtifactConsentWizard>(AsShared());
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakWizard](float)
		{
			if (TSharedPtr<SArtifactConsentWizard> Wizard = WeakWizard.Pin())
			{
				if (!Wizard->bDismissed && !IsEngineExitRequested() && FSlateApplication::IsInitialized())
				{
					Wizard->Dismiss(/*bInDestroyWindow=*/true, /*bInCancelRequest=*/false);
				}
			}
			return false;
		}));
	}

	FReply CancelClicked() { Dismiss(/*bInDestroyWindow=*/true, /*bInCancelRequest=*/true); return FReply::Handled(); }

	TSharedRef<SWidget> CancelButton()
	{
		return SNew(SButton).Text(LOCTEXT("Cancel", "Cancel")).OnClicked(this, &SArtifactConsentWizard::CancelClicked);
	}

	bool CanAcceptSelectedAgreement() const
	{
		const FArtifactInstallStatus& Status = Request->GetStatus();
		return Status.State == EArtifactInstallState::AwaitingAgreements && Status.AgreementRevision == PresentedAgreementRevision
			&& !bShowTermsChanged && PresentedAgreements.IsValidIndex(SelectedAgreement)
			&& AgreementReviewed.IsValidIndex(SelectedAgreement) && AgreementReviewed[SelectedAgreement]
			&& !IsAccepted(Status, PresentedAgreements[SelectedAgreement]);
	}

	void RebuildPage(const FArtifactInstallStatus& Status)
	{
		TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);
		switch (Status.State)
		{
		case EArtifactInstallState::AwaitingDownloadConfirmation:
			Content->AddSlot().FillHeight(1)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 12)
				[
					SNew(STextBlock).AutoWrapText(true).Text(DownloadReasonText)
				]
				+ SVerticalBox::Slot().FillHeight(1).Padding(0, 0, 0, 8)
				[
					BuildPendingFiles(Status)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
				[
					SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
					{
						const FArtifactInstallStatus& Current = Request->GetStatus();
						int64 PendingBytes = 0;
						for (const FArtifactInstallFileStatus& File : Current.FilesToDownload)
						{
							if (!File.bComplete) { PendingBytes += File.TotalBytes; }
						}
						return FText::Format(LOCTEXT("Size", "Required download: {0}"), UE::ArtifactInstaller::FormatByteSize(PendingBytes));
					})
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
				[
					SNew(STextBlock).AutoWrapText(true)
					.Visibility_Lambda([this]() { const auto& Current = Request->GetStatus(); return Current.bSizeKnown && !Current.DestinationDiskSpace.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
					.Text_Lambda([this]()
					{
						const auto& DiskSpace = Request->GetStatus().DestinationDiskSpace;
						if (DiskSpace.IsEmpty()) { return FText::GetEmpty(); }
						if (DiskSpace.Num() == 1)
						{
							return AvailableSpaceText(UE::ArtifactInstaller::FormatByteSize(DiskSpace[0].AvailableBytes));
						}
						TArray<FText> Lines;
						for (const FArtifactInstallDiskSpaceStatus& Volume : DiskSpace)
						{
							Lines.Add(FText::Format(LOCTEXT("AvailableSpaceForDrive", "Available disk space (drive for {0}): {1}"),
								FText::FromString(FPaths::GetPath(Volume.DestinationPath)), UE::ArtifactInstaller::FormatByteSize(Volume.AvailableBytes)));
						}
						return FText::Join(FText::FromString(TEXT("\n")), Lines);
					})
				]
			];
			break;
		case EArtifactInstallState::AwaitingAgreements:
			BuildAgreements(Content);
			break;
		default:
			break;
		}
		Content->AddSlot().AutoHeight().Padding(0, 8, 0, 0)
		[
			SNew(SSeparator)
		];
		TSharedRef<SHorizontalBox> Buttons = SNew(SHorizontalBox);
		if (Status.State == EArtifactInstallState::AwaitingDownloadConfirmation)
		{
			const FText ConfirmLabel = Status.Agreements.IsEmpty()
				? LOCTEXT("DownloadConfirmation", "Download")
				: LOCTEXT("ContinueDownloadConfirmation", "Continue");
			Buttons->AddSlot().AutoWidth().Padding(FAppStyle::Get().GetMargin("StandardDialog.SlotPadding"))
			[
				SNew(SButton).ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("PrimaryButton"))
				.Text(ConfirmLabel)
				.IsEnabled_Lambda([this]()
				{
					const FArtifactInstallStatus& Current = Request->GetStatus();
					return Current.State == EArtifactInstallState::AwaitingDownloadConfirmation && Current.bSizeKnown;
				})
				.OnClicked_Lambda([this]() { Request->ConfirmDownloadSize(); return FReply::Handled(); })
			];
		}
		else if (Status.State == EArtifactInstallState::AwaitingAgreements)
		{
			const bool bMultiple = PresentedAgreements.Num() > 1;
			if (bMultiple)
			{
				Buttons->AddSlot().AutoWidth().Padding(FAppStyle::Get().GetMargin("StandardDialog.SlotPadding"))
				[
					SNew(SButton).Text(LOCTEXT("Back", "Back"))
					.Visibility_Lambda([this]() { return SelectedAgreement != INDEX_NONE ? EVisibility::Visible : EVisibility::Collapsed; })
					.OnClicked_Lambda([this]() { ShowAgreement(INDEX_NONE); return FReply::Handled(); })
				];
			}
			Buttons->AddSlot().AutoWidth().Padding(FAppStyle::Get().GetMargin("StandardDialog.SlotPadding"))
			[
				SNew(SButton).ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("PrimaryButton"))
				.Text(LOCTEXT("Accept", "Accept"))
				.Visibility_Lambda([this]() { return SelectedAgreement != INDEX_NONE ? EVisibility::Visible : EVisibility::Collapsed; })
				.IsEnabled_Lambda([this]() { return CanAcceptSelectedAgreement(); })
				.OnClicked_Lambda([this, bMultiple]()
				{
					if (CanAcceptSelectedAgreement())
					{
						const FArtifactAgreement& Agreement = PresentedAgreements[SelectedAgreement];
						if (bMultiple) { ShowAgreement(INDEX_NONE); }
						Request->AcceptAgreement(Agreement.Id, Agreement.Version, PresentedAgreementRevision);
					}
					return FReply::Handled();
				})
			];
		}
		Buttons->AddSlot().AutoWidth().Padding(FAppStyle::Get().GetMargin("StandardDialog.SlotPadding"))[CancelButton()];
		Content->AddSlot().AutoHeight().HAlign(HAlign_Right).Padding(0, 8, 0, 0)[Buttons];
		Page->SetContent(Content);
	}

	TSharedRef<SWidget> BuildPendingFiles(const FArtifactInstallStatus& Status)
	{
		TSharedRef<SScrollBox> Files = SNew(SScrollBox)
			.Visibility_Lambda([this]() { return Request->GetStatus().bSizeKnown ? EVisibility::Visible : EVisibility::Collapsed; });
		for (int32 Index = 0; Index < Status.FilesToDownload.Num(); ++Index)
		{
			Files->AddSlot().Padding(8, 0, 8, 8)
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([this, Index]()
				{
					const auto& Current = Request->GetStatus().FilesToDownload;
					return Current.IsValidIndex(Index) && !Current[Index].bComplete ? EVisibility::Visible : EVisibility::Collapsed;
				})
				+ SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 8, 0)
				[
					SNew(STextBlock).AutoWrapText(true).Text_Lambda([this, Index]()
					{
						const auto& Current = Request->GetStatus().FilesToDownload;
						return Current.IsValidIndex(Index) ? FText::FromString(FPaths::GetCleanFilename(Current[Index].DestinationPath)) : FText::GetEmpty();
					})
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(STextBlock).Text_Lambda([this, Index]()
					{
						const auto& Current = Request->GetStatus().FilesToDownload;
						return Current.IsValidIndex(Index) ? UE::ArtifactInstaller::FormatByteSize(Current[Index].TotalBytes) : FText::GetEmpty();
					})
				]
			];
		}
		return Files;
	}

	void BuildAgreements(const TSharedRef<SVerticalBox>& Content)
	{
		const bool bMultiple = PresentedAgreements.Num() > 1;
		if (bMultiple)
		{
			Content->AddSlot().AutoHeight().Padding(0, 0, 0, 8)
			[
				SNew(STextBlock).AutoWrapText(true)
				.Visibility_Lambda([this]() { return SelectedAgreement == INDEX_NONE ? EVisibility::Visible : EVisibility::Collapsed; })
				.Text(LOCTEXT("ReviewAgreements", "Review and accept all agreements to start the download"))
			];
		}
		Content->AddSlot().AutoHeight().Padding(0, 0, 0, 8)
		[
			SNew(STextBlock)
			.Visibility_Lambda([this, bMultiple]() { return bMultiple && SelectedAgreement == INDEX_NONE ? EVisibility::Visible : EVisibility::Collapsed; })
			.Text_Lambda([this]()
			{
				const FArtifactInstallStatus& Current = Request->GetStatus();
				int32 Accepted = 0;
				for (const FArtifactAgreement& Agreement : PresentedAgreements) { Accepted += IsAccepted(Current, Agreement) ? 1 : 0; }
				return FText::Format(LOCTEXT("AgreementCount", "Agreements accepted: {0} / {1}"), FText::AsNumber(Accepted), FText::AsNumber(PresentedAgreements.Num()));
			})
		];
		if (bMultiple)
		{
			TSharedRef<SScrollBox> List = SNew(SScrollBox)
				.Visibility_Lambda([this]() { return SelectedAgreement == INDEX_NONE ? EVisibility::Visible : EVisibility::Collapsed; });
			for (int32 Index = 0; Index < PresentedAgreements.Num(); ++Index)
			{
				List->AddSlot().Padding(0, 0, 0, 4)
				[
					SNew(SButton).OnClicked_Lambda([this, Index]()
					{
						ShowAgreement(Index);
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Text_Lambda([this, Index]()
						{
							const FArtifactInstallStatus& Current = Request->GetStatus();
							if (!PresentedAgreements.IsValidIndex(Index)) { return FText::GetEmpty(); }
							const FArtifactAgreement& Agreement = PresentedAgreements[Index];
							return FText::Format(LOCTEXT("AgreementRow", "{0} (version {1}) - {2}"), FText::FromString(Agreement.Id), FText::AsNumber(Agreement.Version),
								IsAccepted(Current, Agreement) ? LOCTEXT("Accepted", "Accepted") : LOCTEXT("Pending", "Pending"));
						})
					]
				];
			}
			Content->AddSlot().FillHeight(1)[List];
		}
		TSharedRef<SVerticalBox> Detail = SNew(SVerticalBox)
			.Visibility_Lambda([this]() { return SelectedAgreement != INDEX_NONE ? EVisibility::Visible : EVisibility::Collapsed; });
		Detail->AddSlot().AutoHeight().Padding(0, 0, 0, 8)
		[
			SNew(STextBlock).Text_Lambda([this]()
			{
				if (!PresentedAgreements.IsValidIndex(SelectedAgreement)) { return FText::GetEmpty(); }
				const FArtifactAgreement& Agreement = PresentedAgreements[SelectedAgreement];
				return FText::Format(LOCTEXT("AgreementTitle", "{0} (version {1})"), FText::FromString(Agreement.Id), FText::AsNumber(Agreement.Version));
			})
		];
		Detail->AddSlot().AutoHeight().Padding(0, 0, 0, 8)
		[
			SNew(STextBlock).Text(LOCTEXT("EndUserLicenseAgreement", "END USER LICENSE AGREEMENT"))
		];
		Detail->AddSlot().FillHeight(1)
		[
			SAssignNew(AgreementDetailBody, SBox)
		];
		Detail->AddSlot().AutoHeight().Padding(0, 4, 0, 0)
		[
			SNew(STextBlock).WrapTextAt_Lambda([this]()
			{
				const float Width = AgreementDetailBody ? AgreementDetailBody->GetTickSpaceGeometry().GetLocalSize().X : 0.f;
				return Width > 0.f ? Width : 400.f;
			})
			.Visibility_Lambda([this]()
			{
				return TermsScrollBox && TermsScrollBox->HasMeasuredOverflow() && AgreementReviewed.IsValidIndex(SelectedAgreement)
					&& !AgreementReviewed[SelectedAgreement] ? EVisibility::Visible : EVisibility::Hidden;
			})
			.Text(LOCTEXT("ScrollToEndHint", "Scroll to the end to enable Accept."))
		];
		Content->AddSlot().FillHeight(1)[Detail];
		if (PresentedAgreements.IsValidIndex(SelectedAgreement)) { ShowAgreement(SelectedAgreement); }
	}

	void ShowAgreement(int32 Index)
	{
		SelectedAgreement = Index;
		TermsScrollBox.Reset();
		if (!AgreementDetailBody) { return; }
		if (!PresentedAgreements.IsValidIndex(Index))
		{
			AgreementDetailBody->SetContent(SNullWidget::NullWidget);
			return;
		}

		TSharedPtr<SAgreementText> Body;
		SAssignNew(TermsScrollBox, SAgreementScrollBox)
		+ SScrollBox::Slot()
		[
			SNew(SBox).MinDesiredHeight(1.f)
			[
				SAssignNew(Body, SAgreementText).AutoWrapText(true).WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping).DecoratorStyleSet(&FAppStyle::Get())
				.CreateSlateTextLayout(FCreateSlateTextLayout::CreateLambda([](SWidget* Owner, const FTextBlockStyle& Style) -> TSharedRef<FSlateTextLayout>
				{
					TSharedRef<FAgreementTextLayout> Layout = FAgreementTextLayout::Create(Owner, Style);
					static_cast<SAgreementText*>(Owner)->SetLayout(Layout);
					return Layout;
				}))
				.Parser(MakeShared<FAgreementMarkupParser>()).Text(FText::FromString(PresentedAgreements[Index].Text))
				+ SRichTextBlock::HyperlinkDecorator(TEXT("url"), FSlateHyperlinkRun::FOnClick::CreateStatic(&OpenAgreementLink))
			]
		];
		TermsScrollBox->SetBody(Body.ToSharedRef());
		TermsScrollBox->SetOnReachedEnd([this, Index, Revision = PresentedAgreementRevision]()
		{
			const FArtifactInstallStatus& Status = Request->GetStatus();
			if (!bShowTermsChanged && Status.State == EArtifactInstallState::AwaitingAgreements
				&& Status.AgreementRevision == Revision && PresentedAgreementRevision == Revision
				&& SelectedAgreement == Index && AgreementReviewed.IsValidIndex(Index))
			{
				AgreementReviewed[Index] = true;
				TermsScrollBox->StopMeasuring();
			}
		});
		if (AgreementReviewed[Index]) { TermsScrollBox->StopMeasuring(); }
		AgreementDetailBody->SetContent(TermsScrollBox.ToSharedRef());
	}

	TSharedPtr<FArtifactInstallRequest> Request;
	TWeakPtr<SWindow> Window;
	FText DownloadReasonText;
	TSharedPtr<SBox> Page;
	TSharedPtr<SBox> AgreementDetailBody;
	TSharedPtr<SAgreementScrollBox> TermsScrollBox;
	TOptional<EArtifactInstallState> LastState;
	TArray<FArtifactAgreement> PresentedAgreements;
	TArray<bool> AgreementReviewed;
	uint32 PresentedAgreementRevision = 0;
	int32 SelectedAgreement = INDEX_NONE;
	bool bDismissed = false;
	bool bCloseScheduled = false;
	bool bShowTermsChanged = false;
};
}

namespace UE::ArtifactInstaller::UI::Private
{
TSharedPtr<SWindow> FArtifactConsentWindow::Show(TSharedRef<FArtifactInstallRequest> InRequest, const FArtifactInstallFlowOptions& InOptions)
{
	check(IsInGameThread());
	if (IsEngineExitRequested() || !FSlateApplication::IsInitialized() || !IsConsentState(InRequest->GetStatus().State))
	{
		return nullptr;
	}
	const FText Title = InOptions.WindowTitle.IsEmpty() ? LOCTEXT("Title", "Additional Content Required") : InOptions.WindowTitle;
	const FText DownloadReasonText = InOptions.DownloadReasonText.IsEmpty()
		? LOCTEXT("Description", "Additional content needs to be downloaded before you can continue.")
		: InOptions.DownloadReasonText;
	TSharedRef<SArtifactConsentWizard> Wizard = SNew(SArtifactConsentWizard, InRequest, DownloadReasonText);
	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(Title)
		.ClientSize(FVector2f(560.f, 420.f))
		.SupportsMaximize(false).SupportsMinimize(false)
		[Wizard];
	Wizard->SetWindow(Window);
	TWeakPtr<SArtifactConsentWizard> WeakWizard = Wizard;
	Window->GetOnWindowClosedEvent().AddLambda([WeakWizard](const TSharedRef<SWindow>&)
	{
		if (TSharedPtr<SArtifactConsentWizard> Pinned = WeakWizard.Pin())
		{
			Pinned->MarkWindowClosed();
		}
	});
	FSlateApplication::Get().AddWindow(Window);
	return Window;
}

void FArtifactConsentWindow::Close(TSharedPtr<SWindow>& InOutWindow)
{
	check(IsInGameThread());
	if (InOutWindow)
	{
		InOutWindow->SetOnWindowClosed(FOnWindowClosed());
		InOutWindow->RequestDestroyWindow();
		InOutWindow.Reset();
	}
}
}

#undef LOCTEXT_NAMESPACE
