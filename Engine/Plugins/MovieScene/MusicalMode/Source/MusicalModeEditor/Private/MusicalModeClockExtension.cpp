// Copyright Epic Games, Inc. All Rights Reserved.

#include "MusicalModeClockExtension.h"
#include "Fonts/FontMeasure.h"
#include "FrameBasedMusicMap.h"
#include "FrameNumberDisplayFormat.h"
#include "Framework/Application/SlateApplication.h"
#include "ISequencerNumericTypeInterface.h"
#include "Misc/AsciiSet.h"
#include "MovieScene.h"
#include "MovieSceneMusicalClock.h"
#include "MovieSceneSequence.h"
#include "MVVM/ViewModels/SequenceModel.h"
#include "PropertyHandle.h"
#include "SequencerSettings.h"
#include "Styling/CoreStyle.h"

DEFINE_EXPRESSION_OPERATOR_NODE(, FBarBeatSeparator, 0xb2044e17, 0x81c9429c, 0xac0d7398, 0x9d5cb582);
const TCHAR* const ExpressionParser::FBarBeatSeparator::Moniker = TEXT(":");

namespace UE::Sequencer
{

struct FBarBeatStringParser
{
	FBarBeatStringParser()
	{
		using namespace ExpressionParser;

		TokenDefinitions.IgnoreWhitespace();
		TokenDefinitions.DefineToken(&ConsumeSymbol<FBarBeatSeparator>);
		TokenDefinitions.DefineToken(&ConsumeSymbol<FPlus>);
		TokenDefinitions.DefineToken(&ConsumeSymbol<FMinus>);
		TokenDefinitions.DefineToken(&ConsumeLocalizedNumber);

		Grammar.DefineBinaryOperator<FPlus>(5);
		Grammar.DefineBinaryOperator<FStar>(4);

		// @todo: Not sure what is correct here if the user types something like 1:1 + 2
		JumpTable.MapBinary<FPlus>([](double A, double B) { return A + B; });
		JumpTable.MapBinary<FStar>([](double A, double B) { return A * B; });
	}

	TValueOrError<FFrameTime, FExpressionError> EvaluateBarBeat(const TCHAR* InExpression, const UFrameBasedMusicMap* MusicMap, FrameBasedMusicMap::EBarBeatFormat BarBeatFormat) const
	{
		if (!MusicMap || MusicMap->IsEmpty())
		{
			return MakeError(NSLOCTEXT("MusicMode", "BarBeatError_NoTempoMap", "No supplied TempoMap"));
		}

		FString InAsString(InExpression);

		// find bar.beat boundary and replace with space...
		int32 PeriodCount = 0;
		for (TCHAR& Character : InAsString)
		{
			if (Character == '.')
			{
				PeriodCount++;
				if (PeriodCount == 1)
				{
					Character = ' ';
				}
			}
		}

		FText Error = NSLOCTEXT("MusicMode", "BarBeatError_BadFormat", "Format not recognized as a Bar.Beat");
		if (PeriodCount > 2)
		{
			return MakeError(Error);
		}

		TValueOrError<TArray<FExpressionToken>, FExpressionError> LexResult = ExpressionParser::Lex(*InAsString, TokenDefinitions);
		if (!LexResult.IsValid())
		{
			return MakeError(LexResult.StealError());
		}
		TArray<FExpressionToken> Tokens = LexResult.StealValue();
		if (Tokens.Num() == 0 || Tokens.Num() > 2)
		{
			return MakeError(Error);
		}

		const double* BarToken = Tokens[0].Node.Cast<double>();
		if (!BarToken)
		{
			return MakeError(Error);
		}

		const double* BeatToken = nullptr;
		if (Tokens.Num() == 2)
		{
			BeatToken = Tokens[1].Node.Cast<double>();
			if (!BeatToken)
			{
				return MakeError(Error);
			}
			else if (*BeatToken < 1.0f && BarBeatFormat == FrameBasedMusicMap::EBarBeatFormat::Position)
			{
				return MakeError(NSLOCTEXT("MusicMode", "BarBeatError_InvalidBeatValue", "Beats are one based, so the specified beat must be >= 1.0"));
			}
		}

		int32 Bar = static_cast<int32>(*BarToken);
		float BeatInBar = static_cast<float>(BeatToken ? *BeatToken : 1.0);
		
		// in user land bars and beats are 1 based, so make them 0 based.
		int32 BarCorrection = BarBeatFormat == FrameBasedMusicMap::EBarBeatFormat::Position ? 1 : 0;
		float BeatCorrection = BarBeatFormat == FrameBasedMusicMap::EBarBeatFormat::Position ? 1.0f : 0.0f;
		return MakeValue(MusicMap->GetFrameTime(Bar - BarCorrection, BeatInBar - BeatCorrection));
	}

	FTokenDefinitions TokenDefinitions;
	FExpressionGrammar Grammar;

	FOperatorJumpTable JumpTable;
};


struct FBarsBeatsNumericTypeInterface : public INumericTypeInterface<double>
{
	TWeakPtr<ISequencer> WeakSequencer;
	ENumericIntent Intent;

	FBarsBeatsNumericTypeInterface(TWeakPtr<ISequencer> InWeakSequencer, ENumericIntent InIntent)
		: WeakSequencer(InWeakSequencer)
		, Intent(InIntent)
	{}

	/** Gets the minimum and maximum fractional digits. */
	virtual int32 GetMinFractionalDigits() const override
	{
		return 0;
	}
	virtual int32 GetMaxFractionalDigits() const override
	{
		return 0;
	}
	virtual void SetMinFractionalDigits(const TAttribute<TOptional<int32>>& NewValue) override
	{
	}
	virtual void SetMaxFractionalDigits(const TAttribute<TOptional<int32>>& NewValue) override
	{
	}
	virtual bool IsCharacterValid(TCHAR InChar) const override
	{
		auto IsValidLocalizedCharacter = [InChar]() -> bool
		{
			const FDecimalNumberFormattingRules& NumberFormattingRules = ExpressionParser::GetLocalizedNumberFormattingRules();
			return InChar == NumberFormattingRules.GroupingSeparatorCharacter
				|| InChar == NumberFormattingRules.DecimalSeparatorCharacter
				|| Algo::Find(NumberFormattingRules.DigitCharacters, InChar) != 0;
		};

		static const FAsciiSet ValidChars = TEXT("1234567890:");
		return InChar != 0 && (ValidChars.Contains(InChar) || IsValidLocalizedCharacter());
	}

	virtual FString ToString(const double& Value) const override
	{
		TSharedPtr<ISequencer>   Sequencer    = WeakSequencer.Pin();
		UMovieScene*             MovieScene   = Sequencer ? Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene() : nullptr;
		UMovieSceneMusicalClock* MusicalClock = MovieScene ? MovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;
		if (!MusicalClock || !MusicalClock->MusicMap)
		{
			return FString(TEXT("No music map to determine time"));
		}

		FrameBasedMusicMap::EBarBeatFormat Format = (Intent == ENumericIntent::Position)
			? FrameBasedMusicMap::EBarBeatFormat::Position
			: FrameBasedMusicMap::EBarBeatFormat::Duration;
		return MusicalClock->MusicMap->MakeBarBeatStringForFrame(Value, Format);
	}

	virtual TOptional<double> FromString(const FString& InString, const double& InExistingValue) override
	{
		TSharedPtr<ISequencer>   Sequencer    = WeakSequencer.Pin();
		UMovieScene*             MovieScene   = Sequencer ? Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene() : nullptr;
		UMovieSceneMusicalClock* MusicalClock = MovieScene ? MovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;
		if (!MusicalClock || !MusicalClock->MusicMap)
		{
			return TOptional<double>();
		}
		static FBarBeatStringParser StringParser;
		
		FrameBasedMusicMap::EBarBeatFormat Format = (Intent == ENumericIntent::Position)
			? FrameBasedMusicMap::EBarBeatFormat::Position
			: FrameBasedMusicMap::EBarBeatFormat::Duration;

		TValueOrError<FFrameTime, FExpressionError> Result = StringParser.EvaluateBarBeat(*InString, MusicalClock->MusicMap, Format);
		if (Result.IsValid())
		{
			return Result.GetValue().GetFrame().Value;
		}
		return TOptional<double>();
	}
};


struct FBarsBeatsSequencerNumericTypeInterface : FSequencerNumericTypeInterface
{
	FBarsBeatsSequencerNumericTypeInterface(TWeakPtr<ISequencer> WeakSequencer, ENumericIntent Intent)
		: FSequencerNumericTypeInterface(MakeShared<FBarsBeatsNumericTypeInterface>(WeakSequencer, Intent), Intent)
	{}

	int32 GetRelevancyScore(const ISequencer& Sequencer, TSharedPtr<IPropertyHandle> Property) const override
	{
		// We can only use this if there is a musical clock active
		UMovieScene*             MovieScene   = Sequencer.GetFocusedMovieSceneSequence()->GetMovieScene();
		UMovieSceneMusicalClock* MusicalClock = MovieScene ? MovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;

		if (!MusicalClock || !MusicalClock->MusicMap || MusicalClock->MusicMap->IsEmpty())
		{
			return MIN_int32;
		}

		if (Property)
		{
			const FString& MetaUIDisplayAsString = Property->GetMetaData(TEXT("UIFrameDisplayAs"));

			// Don't use this for non-musical properties
			if (MetaUIDisplayAsString.Equals(TEXT("NonMusical"), ESearchCase::IgnoreCase))
			{
				return MIN_int32;
			}
		}

		const int32 Default = FSequencerNumericTypeInterface::GetRelevancyScore(Sequencer, Property);
		if (Default != MIN_int32)
		{
			// Override the default
			return Default + 1000;
		}
		return MIN_int32;
	}
};

void FMusicalModeClockFactoryExtension::OnCreated(TSharedRef<FViewModel> InWeakOwner)
{
	WeakSequence = InWeakOwner->CastThisShared<FSequenceModel>();
}

void FMusicalModeClockFactoryExtension::OnPostInitialize()
{
	TViewModelPtr<FSequenceModel> Sequence = WeakSequence.Pin();
	if (Sequence)
	{
		Sequence->GetMovieScene()->EventHandlers.Link(this);
		ToggleClockExtension();
	}
}

void FMusicalModeClockFactoryExtension::OnClockChanged(EUpdateClockSource NewClock, UMovieSceneClock* NewCustomClock)
{
	ToggleClockExtension();
}

void FMusicalModeClockFactoryExtension::ToggleClockExtension()
{
	TViewModelPtr<FSequenceModel> Sequence = WeakSequence.Pin();
	if (Sequence)
	{
		UMovieScene*             MovieScene   = Sequence->GetMovieScene();
		UMovieSceneMusicalClock* MusicalClock = MovieScene ? MovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;

		if (MusicalClock)
		{
			Sequence->AddDynamicExtension(FMusicalModeClockExtension::ID);
			return;
		}
		// NOTE: This seems weird to do this here. We are assuming that is tht display format is custom
		// it must be OUR custom display format... But...
		// What if the sequence as a custom clock that is NOT a musical clock?
		// won't we be resetting the display format for them when we don't need to?
		if (Sequence->GetSequencer()->GetSequencerSettings()->GetTimeDisplayFormat() == EFrameNumberDisplayFormats::Custom)
		{
			Sequence->GetSequencer()->GetSequencerSettings()->SetTimeDisplayFormat(EFrameNumberDisplayFormats::Seconds);
		}
		Sequence->RemoveDynamicExtension(FMusicalModeClockExtension::ID);
	}
}

FMusicalModeClockExtension::~FMusicalModeClockExtension()
{
	if (TViewModelPtr<FSequenceModel> Sequence = WeakSequence.Pin())
	{
		Sequence->GetSequencer()->RemoveNumericTypeInterface(PositionNumericTimeInterface.ToSharedRef());
		Sequence->GetSequencer()->RemoveNumericTypeInterface(DurationNumericTimeInterface.ToSharedRef());
	}
}

void FMusicalModeClockExtension::OnCreated(TSharedRef<FViewModel> InWeakOwner)
{
	WeakSequence = InWeakOwner->CastThisShared<FSequenceModel>();
	if (TViewModelPtr<FSequenceModel> Sequence = WeakSequence.Pin())
	{
		PositionNumericTimeInterface = MakeShared<FBarsBeatsSequencerNumericTypeInterface>(Sequence->GetSequencer(), ENumericIntent::Position);
		DurationNumericTimeInterface = MakeShared<FBarsBeatsSequencerNumericTypeInterface>(Sequence->GetSequencer(), ENumericIntent::Duration);

		Sequence->GetSequencer()->AddNumericTypeInterface(PositionNumericTimeInterface.ToSharedRef());
		Sequence->GetSequencer()->AddNumericTypeInterface(DurationNumericTimeInterface.ToSharedRef());
	}
}

double FMusicalModeClockExtension::GetDesiredTimeSliderHeight(TSharedPtr<ISequencer> Sequencer) const
{
	UMovieScene*             MovieScene   = Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene();
	UMovieSceneMusicalClock* MusicalClock = MovieScene ? MovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;

	if (MusicalClock && MusicalClock->MusicMap && !MusicalClock->MusicMap->IsEmpty() && MusicalClock->bDisplayFramesAsBarsBeats && Sequencer->GetSequencerSettings()->GetTimeDisplayFormat() == EFrameNumberDisplayFormats::Custom)
	{
		return 55.0;
	}

	return 22.0;
}

bool FMusicalModeClockExtension::DrawTicks(TSharedPtr<ISequencer> Sequencer, FSlateWindowElementList& OutDrawElements, const TRange<double>& ViewRange, const FSequencerTimeSliderController::FScrubRangeToScreen& RangeToScreen, FSequencerTimeSliderController::FDrawTickArgs& InArgs) const
{
	UMovieScene*             MovieScene   = Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene();
	UMovieSceneMusicalClock* MusicalClock = MovieScene ? MovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;

	if (!MusicalClock || !MusicalClock->MusicMap || MusicalClock->MusicMap->IsEmpty() || !MusicalClock->bDisplayFramesAsBarsBeats || Sequencer->GetSequencerSettings()->GetTimeDisplayFormat() != EFrameNumberDisplayFormats::Custom)
	{
		return false;
	}

	FFrameRate     TickResolution = Sequencer->GetFocusedTickResolution();
	FFrameRate     DisplayRate    = Sequencer->GetFocusedDisplayRate();
	FPaintGeometry PaintGeometry = InArgs.AllottedGeometry.ToPaintGeometry();
	FSlateFontInfo TickFrameFont = FCoreStyle::GetDefaultFontStyle("Regular", 8);

	double PixelsPerSecond = InArgs.AllottedGeometry.Size.X / (ViewRange.GetUpperBoundValue() - ViewRange.GetLowerBoundValue());
	double MinSecondGap = 20.0f / PixelsPerSecond;

	FFrameTime StartFrameTime = TickResolution.AsFrameTime(ViewRange.GetLowerBoundValue());
	FFrameTime EndFrameTime = TickResolution.AsFrameTime(ViewRange.GetUpperBoundValue());
	FFrameTime MinSpacing = TickResolution.AsFrameTime(MinSecondGap);

	TArray<FSubdivisionPoint> Points = MusicalClock->MusicMap->GatherSubdivisonsForTimespan(StartFrameTime, EndFrameTime, MinSpacing, FrameBasedMusicMap::EWholeQuantizationTicks::QuarterNote);

	TArray<FVector2D> LinePoints;
	LinePoints.SetNumUninitialized(2);

	TSharedRef<FSlateFontMeasure> FontMeasureService = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();

	const bool bAntiAliasLines = false;
	float LastLabelRightEdge = -10000;
	for (const FSubdivisionPoint& Point : Points)
	{
		float LinePx = RangeToScreen.InputToLocalX(TickResolution.AsSeconds(Point.FrameTime));

		if (Point.MusicalTime.TickInBar == 0)
		{
			if (LinePx > (LastLabelRightEdge + 26))
			{
				LinePoints[0] = FVector2D(LinePx, InArgs.TickOffset - 25);
				LinePoints[1] = FVector2D(LinePx, InArgs.TickOffset + InArgs.MajorTickHeight);

				// Space the text between the tick mark but slightly above
				FVector2D TextOffset(LinePx + 5.f, InArgs.bMirrorLabels ? 1.f : FMath::Abs(InArgs.AllottedGeometry.Size.Y - (30/*InArgs.MajorTickHeight*/ + 9.f)));
				FSlateDrawElement::MakeText(
					OutDrawElements,
					InArgs.StartLayer + 1,
					InArgs.AllottedGeometry.ToPaintGeometry(InArgs.AllottedGeometry.Size, FSlateLayoutTransform(TextOffset)),
					Point.PrettyString,
					TickFrameFont,
					InArgs.DrawEffects,
					InArgs.TickColor * 0.65f
				);

				FVector2D LabelSize = FontMeasureService->Measure(Point.PrettyString, TickFrameFont);
				LastLabelRightEdge = LinePx + 5.f + LabelSize.Y;
			}
			else
			{
				LinePoints[0] = FVector2D(LinePx, InArgs.TickOffset);
				LinePoints[1] = FVector2D(LinePx, InArgs.TickOffset + InArgs.MajorTickHeight);
			}

			FSlateDrawElement::MakeLines(
				OutDrawElements,
				InArgs.StartLayer,
				PaintGeometry,
				LinePoints,
				InArgs.DrawEffects,
				InArgs.TickColor,
				bAntiAliasLines
			);
		}
		else
		{ 
			const float MinorTickHeight = 2.0f; // : 2.0f;

			LinePoints[0] = FVector2D(LinePx, InArgs.bMirrorLabels ? 0.0f : FMath::Abs(InArgs.AllottedGeometry.Size.Y - MinorTickHeight));
			LinePoints[1] = FVector2D(LinePx, LinePoints[0].Y + MinorTickHeight);

			FSlateDrawElement::MakeLines(
				OutDrawElements,
				InArgs.StartLayer,
				PaintGeometry,
				LinePoints,
				InArgs.DrawEffects,
				InArgs.TickColor,
				bAntiAliasLines
			);
		}
	}

	return true;
}

bool FMusicalModeClockExtension::ShouldShowPlayRateCombo(TSharedPtr<const ISequencer> Sequencer) const
{
	UMovieScene*             MovieScene   = Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene();
	UMovieSceneMusicalClock* MusicalClock = MovieScene ? MovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;
	return MusicalClock == nullptr;
}
} // namespace UE::Sequencer