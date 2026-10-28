// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicPlayActionEventViewCustomization.h"

#include "AssetRegistry/AssetData.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "DSP/Dsp.h"
#include "Internationalization/Culture.h"
#include "Internationalization/FastDecimalFormat.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundSource.h"
#include "Sound/SoundWave.h"
#include "SSubsonicPlayActionCard.h"
#include "SSubsonicPlayActionSourceButton.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateColor.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicPlayActionEventViewCustomization"


namespace UE::Subsonic::Editor::PlayActionCardModel
{
	namespace PlayActionCardModelPrivate
	{
		struct FKnobField
		{
			float FGeneratorSourceBaseParameters::* Member = nullptr;
			FName PropertyPath;
		};

		FName MakeKnobPropertyPath(FName FieldName)
		{
			const FName Segments[] = { GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Parameters), FieldName };
			return Core::BindingUtils::MakePathName(Segments);
		}

		const FKnobField& GetKnobField(EKnob Knob)
		{
			static const FKnobField Fields[] =
			{
				{ &FGeneratorSourceBaseParameters::Volume, MakeKnobPropertyPath(GET_MEMBER_NAME_CHECKED(FGeneratorSourceBaseParameters, Volume)) },
				{ &FGeneratorSourceBaseParameters::PitchShift, MakeKnobPropertyPath(GET_MEMBER_NAME_CHECKED(FGeneratorSourceBaseParameters, PitchShift)) },
				{ &FGeneratorSourceBaseParameters::LowpassCutoff, MakeKnobPropertyPath(GET_MEMBER_NAME_CHECKED(FGeneratorSourceBaseParameters, LowpassCutoff)) },
				{ &FGeneratorSourceBaseParameters::HighpassCutoff, MakeKnobPropertyPath(GET_MEMBER_NAME_CHECKED(FGeneratorSourceBaseParameters, HighpassCutoff)) },
				{ &FGeneratorSourceBaseParameters::AttackTime, MakeKnobPropertyPath(GET_MEMBER_NAME_CHECKED(FGeneratorSourceBaseParameters, AttackTime)) },
				{ &FGeneratorSourceBaseParameters::DecayTime, MakeKnobPropertyPath(GET_MEMBER_NAME_CHECKED(FGeneratorSourceBaseParameters, DecayTime)) },
				{ &FGeneratorSourceBaseParameters::ReleaseTime, MakeKnobPropertyPath(GET_MEMBER_NAME_CHECKED(FGeneratorSourceBaseParameters, ReleaseTime)) },
				{ &FGeneratorSourceBaseParameters::StartTime, MakeKnobPropertyPath(GET_MEMBER_NAME_CHECKED(FGeneratorSourceBaseParameters, StartTime)) },
				{ &FGeneratorSourceBaseParameters::StopTime, MakeKnobPropertyPath(GET_MEMBER_NAME_CHECKED(FGeneratorSourceBaseParameters, StopTime)) }
			};
			static_assert(UE_ARRAY_COUNT(Fields) == static_cast<int32>(EKnob::Stop) + 1, "Fields are indexed by EKnob");

			return Fields[static_cast<int32>(Knob)];
		}

		// The time knobs' range while there is no wave to measure.
		constexpr float DefaultTimeLimitSeconds = 10.0f;

		// Mirrors the fields' ClampMin metadata.
		float ClampToField(EKnob Knob, float Value)
		{
			return Knob == EKnob::Volume || Knob == EKnob::Pitch ? Value : FMath::Max(0.0f, Value);
		}

		bool IsTimeKnob(EKnob Knob)
		{
			return Knob == EKnob::Attack || Knob == EKnob::Decay || Knob == EKnob::Release || Knob == EKnob::Start || Knob == EKnob::Stop;
		}

		// Readout precision by range: two digits over a short range, one over a wider one, none over a range of
		// a thousand units or more.
		int32 GetFractionalDigits(const FKnobSpec& Spec)
		{
			const float Range = Spec.MaxValue - Spec.MinValue;
			if (Range >= 1000.0f)
			{
				return 0;
			}

			return Range > 20.0f ? 1 : 2;
		}

		// Reads Input as one number written with Rules, refusing any text after it. Grouping is off because a knob never
		// shows it, and it would turn a point into a thousands separator in some cultures.
		bool TryParseWholeNumber(const FString& Input, const FDecimalNumberFormattingRules& Rules, float& OutValue)
		{
			int32 ParsedLength = 0;
			return FastDecimalFormat::StringToNumber(*Input, Input.Len(), Rules, FNumberParsingOptions().SetUseGrouping(false), OutValue, &ParsedLength)
				&& ParsedLength == Input.Len();
		}
	} // namespace PlayActionCardModelPrivate

	float ArcPositionToKnobValue(const FKnobSpec& Spec, float ArcPosition)
	{
		const float Position = FMath::Clamp(ArcPosition, 0.0f, 1.0f);
		if ((Spec.BypassEnd == EKnobBypassEnd::Min && Position <= 0.0f) || (Spec.BypassEnd == EKnobBypassEnd::Max && Position >= 1.0f))
		{
			return 0.0f;
		}

		if (Spec.Scale == EKnobScale::Decibels)
		{
			const float Linear = FMath::Lerp(::Audio::ConvertToLinear(Spec.MinValue), ::Audio::ConvertToLinear(Spec.MaxValue), Position);
			return FMath::Clamp(::Audio::ConvertToDecibels(Linear), Spec.MinValue, Spec.MaxValue);
		}

		if (Spec.Scale == EKnobScale::Frequency)
		{
			return Spec.MinValue * FMath::Pow(Spec.MaxValue / Spec.MinValue, Position);
		}

		return FMath::Lerp(Spec.MinValue, Spec.MaxValue, Position);
	}

	bool CanAcceptWave(const FSubsonicEventAction_GeneratorSourcePlay& Action, bool bIsReadOnly)
	{
		return !bIsReadOnly && !IsSoundBound(Action);
	}

	float ClampKnobValue(const FKnobSpec& Spec, float Value)
	{
		using namespace PlayActionCardModelPrivate;

		const float FieldValue = ClampToField(Spec.Knob, Value);
		return IsTimeKnob(Spec.Knob) ? FMath::Min(FieldValue, Spec.MaxValue) : FieldValue;
	}

	float ClampKnobToWindow(const FKnobSpec& Spec, const FGeneratorSourceBaseParameters& Parameters, float Value)
	{
		if (Spec.Knob == EKnob::Start)
		{
			const float EndSeconds = Parameters.StopTime > 0.0f ? Parameters.StopTime : Spec.MaxValue;
			return FMath::Clamp(Value, 0.0f, FMath::Max(0.0f, EndSeconds - WaveformLaneMinWindowSeconds));
		}

		if (Spec.Knob == EKnob::Stop && Value > 0.0f)
		{
			// With no room for the minimum window between Start and the top of the arc, Stop plays to the end rather than
			// landing at or before Start.
			const float MinStopSeconds = Parameters.StartTime + WaveformLaneMinWindowSeconds;
			return MinStopSeconds > Spec.MaxValue ? 0.0f : FMath::Clamp(Value, MinStopSeconds, Spec.MaxValue);
		}

		return Value;
	}

	TArray<FAssetData> FindWavesToAdd(const FSubsonicEventAction_GeneratorSourcePlay& Action, TConstArrayView<FAssetData> Assets)
	{
		TSet<FSoftObjectPath> HeldPaths;
		for (const TObjectPtr<USoundWave>& Wave : Action.Context.Sounds)
		{
			if (ResolveSoundKind(Wave) == ESoundKind::Wave)
			{
				HeldPaths.Add(FSoftObjectPath(Wave.Get()));
			}
		}

		TArray<FAssetData> WavesToAdd;
		for (const FAssetData& Asset : Assets)
		{
			bool bIsAlreadyHeld = false;
			if (IsWaveAsset(Asset))
			{
				HeldPaths.Add(Asset.GetSoftObjectPath(), &bIsAlreadyHeld);
				if (!bIsAlreadyHeld)
				{
					WavesToAdd.Add(Asset);
				}
			}
		}

		return WavesToAdd;
	}

	FText FormatKnobValue(const FKnobSpec& Spec, float Value)
	{
		if (IsKnobBypassed(Spec, Value))
		{
			return Spec.BypassText;
		}

		const int32 FractionalDigits = PlayActionCardModelPrivate::GetFractionalDigits(Spec);
		const FNumberFormattingOptions Format = FNumberFormattingOptions()
			.SetUseGrouping(false)
			.SetMinimumFractionalDigits(FractionalDigits)
			.SetMaximumFractionalDigits(FractionalDigits);

		// Adding zero turns a negative zero, which would print with its sign, into a positive one.
		return FText::Format(LOCTEXT("KnobValue", "{0} {1}"), FText::AsNumber(Value + 0.0f, &Format), Spec.Units);
	}

	TArray<const USoundWave*> GetCardWaves(const FSubsonicEventAction_GeneratorSourcePlay& Action)
	{
		TArray<const USoundWave*> Waves;
		if (Action.Context.IsSoundMode<FGeneratorSourceSoundMode_Selector>())
		{
			for (const TObjectPtr<USoundWave>& Wave : Action.Context.Sounds)
			{
				if (ResolveSoundKind(Wave) == ESoundKind::Wave)
				{
					Waves.Add(Wave);
				}
			}
		}
		else if (const USoundWave* Sound = Action.Context.GetSound(); ResolveSoundKind(Sound) == ESoundKind::Wave)
		{
			Waves.Add(Sound);
		}

		return Waves;
	}

	float GetKnobDefaultValue(EKnob Knob)
	{
		return ReadKnobValue(FGeneratorSourceBaseParameters(), Knob);
	}

	EKnob GetKnobForLaneHandle(EWaveformLaneHandle Handle)
	{
		constexpr EKnob Knobs[] = { EKnob::Attack, EKnob::Decay, EKnob::Volume, EKnob::Start, EKnob::Stop };
		static_assert(UE_ARRAY_COUNT(Knobs) == static_cast<int32>(EWaveformLaneHandle::WindowEnd) + 1, "Knobs are indexed by EWaveformLaneHandle");

		return Knobs[static_cast<int32>(Handle)];
	}

	FName GetKnobPropertyPath(EKnob Knob)
	{
		return PlayActionCardModelPrivate::GetKnobField(Knob).PropertyPath;
	}

	FKnobSpec GetKnobSpec(EKnob Knob, float TimeLimitSeconds)
	{
		FKnobSpec Spec;
		Spec.Knob = Knob;

		switch (Knob)
		{
			case EKnob::Volume:
				Spec.Caption = LOCTEXT("VolumeKnobCaption", "Volume");
				Spec.Tooltip = LOCTEXT("VolumeKnobTooltip", "Level of the sound.");
				Spec.Units = LOCTEXT("DecibelUnits", "dB");
				Spec.Scale = EKnobScale::Decibels;
				Spec.MinValue = -60.0f;
				Spec.MaxValue = 6.0f;
				break;

			case EKnob::Pitch:
				Spec.Caption = LOCTEXT("PitchKnobCaption", "Pitch");
				Spec.Tooltip = LOCTEXT("PitchKnobTooltip", "Pitch shift in semitones. Playback speeds up or slows down with it, and so do the window and the fades.");
				Spec.Units = LOCTEXT("SemitoneUnits", "st");
				Spec.MinValue = -24.0f;
				Spec.MaxValue = 24.0f;
				break;

			case EKnob::LowPass:
				Spec.Caption = LOCTEXT("LowPassKnobCaption", "Low Pass");
				Spec.Tooltip = LOCTEXT("LowPassKnobTooltip", "Low-pass filter cutoff. The top of the arc bypasses the filter.");
				Spec.Units = LOCTEXT("HertzUnits", "Hz");
				Spec.Scale = EKnobScale::Frequency;
				Spec.MinValue = 200.0f;
				Spec.MaxValue = 20000.0f;
				Spec.BypassEnd = EKnobBypassEnd::Max;
				Spec.BypassText = LOCTEXT("FilterBypassed", "off");
				break;

			case EKnob::HighPass:
				Spec.Caption = LOCTEXT("HighPassKnobCaption", "High Pass");
				Spec.Tooltip = LOCTEXT("HighPassKnobTooltip", "High-pass filter cutoff. The bottom of the arc bypasses the filter.");
				Spec.Units = LOCTEXT("HertzUnits", "Hz");
				Spec.Scale = EKnobScale::Frequency;
				Spec.MinValue = 20.0f;
				Spec.MaxValue = 8000.0f;
				Spec.BypassEnd = EKnobBypassEnd::Min;
				Spec.BypassText = LOCTEXT("FilterBypassed", "off");
				break;

			case EKnob::Attack:
				Spec.Caption = LOCTEXT("AttackKnobCaption", "Attack");
				Spec.Tooltip = LOCTEXT("AttackKnobTooltip", "Fade in from Start. A change is heard the next time the event plays.");
				Spec.Units = LOCTEXT("SecondUnits", "s");
				Spec.MaxValue = TimeLimitSeconds;
				break;

			case EKnob::Decay:
				Spec.Caption = LOCTEXT("DecayKnobCaption", "Decay");
				Spec.Tooltip = LOCTEXT("DecayKnobTooltip", "Fade out up to Stop, or the end of the wave, whether or not the sound is stopped.");
				Spec.Units = LOCTEXT("SecondUnits", "s");
				Spec.MaxValue = TimeLimitSeconds;
				break;

			case EKnob::Release:
				Spec.Caption = LOCTEXT("ReleaseKnobCaption", "Release");
				Spec.Tooltip = LOCTEXT("ReleaseKnobTooltip", "Fade taken when the sound is stopped, unless the Stop Source action sets its own. A change applies to the next stop.");
				Spec.Units = LOCTEXT("SecondUnits", "s");
				Spec.MaxValue = TimeLimitSeconds;
				break;

			case EKnob::Start:
				Spec.Caption = LOCTEXT("StartKnobCaption", "Start");
				Spec.Tooltip = LOCTEXT("StartKnobTooltip", "Where in the wave playback begins. A change is heard the next time the event plays.");
				Spec.Units = LOCTEXT("SecondUnits", "s");
				Spec.MaxValue = TimeLimitSeconds;
				break;

			case EKnob::Stop:
				Spec.Caption = LOCTEXT("StopKnobCaption", "Stop");
				Spec.Tooltip = LOCTEXT("StopKnobTooltip", "Where in the wave playback ends. The top of the arc plays to the end.");
				Spec.Units = LOCTEXT("SecondUnits", "s");
				// Above zero, which is the top of the arc's "end", so the bottom stops just after the wave's start.
				Spec.MinValue = WaveformLaneMinWindowSeconds;
				Spec.MaxValue = TimeLimitSeconds;
				Spec.BypassEnd = EKnobBypassEnd::Max;
				Spec.BypassText = LOCTEXT("StopAtEnd", "end");
				break;
		}

		return Spec;
	}

	float GetKnobTimeLimit(const FSubsonicEventAction_GeneratorSourcePlay& Action)
	{
		float LongestSeconds = 0.0f;
		for (const USoundWave* Wave : GetCardWaves(Action))
		{
			LongestSeconds = FMath::Max(LongestSeconds, Wave->Duration);
		}

		return LongestSeconds > 0.0f ? LongestSeconds : PlayActionCardModelPrivate::DefaultTimeLimitSeconds;
	}

	TArray<const UScriptStruct*> GetSelectorRuleTypes()
	{
		static const FName AbstractName = "Abstract";
		static const FName HiddenName = "Hidden";

		const UScriptStruct* SelectorStruct = FGeneratorSourceSoundMode_Selector::StaticStruct();
		TArray<const UScriptStruct*> RuleTypes;
		for (TObjectIterator<UScriptStruct> StructIt; StructIt; ++StructIt)
		{
			const UScriptStruct* CandidateStruct = *StructIt;
			if (CandidateStruct->IsChildOf(SelectorStruct) && !CandidateStruct->HasMetaData(AbstractName) && !CandidateStruct->HasMetaData(HiddenName))
			{
				RuleTypes.Add(CandidateStruct);
			}
		}

		RuleTypes.Sort([](const UScriptStruct& A, const UScriptStruct& B)
		{
			return A.GetDisplayNameText().CompareTo(B.GetDisplayNameText()) < 0;
		});
		return RuleTypes;
	}

	FName GetSoundPropertyPath()
	{
		static const FName Path = FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(0);
		return Path;
	}

	bool HasCard(const FSubsonicEventAction_GeneratorSourcePlay& Action)
	{
		return Action.Context.IsSoundMode<FGeneratorSourceSoundMode_Selector>() || ResolveSoundKind(Action.Context.GetSound()) != ESoundKind::Other;
	}

	bool IsKnobBound(const FSubsonicEventAction_GeneratorSourcePlay& Action, EKnob Knob)
	{
		return !Action.GetBoundParameterForProperty(GetKnobPropertyPath(Knob)).IsNone();
	}

	bool IsKnobBypassed(const FKnobSpec& Spec, float Value)
	{
		return Spec.BypassEnd != EKnobBypassEnd::None && Value <= 0.0f;
	}

	bool IsKnobEdited(const FGeneratorSourceBaseParameters& Parameters, EKnob Knob)
	{
		return !FMath::IsNearlyEqual(ReadKnobValue(Parameters, Knob), GetKnobDefaultValue(Knob));
	}

	bool IsPlayableSoundAsset(const FAssetData& Asset)
	{
		if (IsWaveAsset(Asset))
		{
			return true;
		}

		// From the class path alone, as IsWaveAsset reads it: FAssetData::IsInstanceOf also needs the asset's path.
		const UClass* AssetClass = Asset.AssetClassPath.IsValid() ? FindObject<UClass>(Asset.AssetClassPath) : nullptr;
		return AssetClass && AssetClass->IsChildOf<UMetaSoundSource>();
	}

	bool IsWaveAsset(const FAssetData& Asset)
	{
		return Asset.AssetClassPath == USoundWave::StaticClass()->GetClassPathName();
	}

	bool IsSoundBound(const FSubsonicEventAction_GeneratorSourcePlay& Action)
	{
		return !Action.GetBoundParameterForProperty(GetSoundPropertyPath()).IsNone();
	}

	float KnobValueToArcPosition(const FKnobSpec& Spec, float Value)
	{
		if (IsKnobBypassed(Spec, Value))
		{
			return Spec.BypassEnd == EKnobBypassEnd::Min ? 0.0f : 1.0f;
		}

		const float ClampedValue = FMath::Clamp(Value, Spec.MinValue, Spec.MaxValue);
		float Position = 0.0f;
		if (Spec.Scale == EKnobScale::Decibels)
		{
			Position = FMath::GetRangePct(::Audio::ConvertToLinear(Spec.MinValue), ::Audio::ConvertToLinear(Spec.MaxValue), ::Audio::ConvertToLinear(ClampedValue));
		}
		else if (Spec.Scale == EKnobScale::Frequency)
		{
			Position = FMath::Loge(ClampedValue / Spec.MinValue) / FMath::Loge(Spec.MaxValue / Spec.MinValue);
		}
		else
		{
			Position = FMath::GetRangePct(Spec.MinValue, Spec.MaxValue, ClampedValue);
		}

		return FMath::Clamp(Position, 0.0f, 1.0f);
	}

	float LaneHandleValueToKnobValue(EWaveformLaneHandle Handle, float Value)
	{
		if (Handle == EWaveformLaneHandle::Level)
		{
			const FKnobSpec Volume = GetKnobSpec(EKnob::Volume, 0.0f);
			return FMath::Clamp(::Audio::ConvertToDecibels(Value), Volume.MinValue, Volume.MaxValue);
		}

		return Handle == EWaveformLaneHandle::WindowEnd ? FMath::Max(0.0f, Value) : Value;
	}

	FWaveformLaneEnvelope MakeLaneEnvelope(const FGeneratorSourceBaseParameters& Parameters)
	{
		FWaveformLaneEnvelope Envelope;
		Envelope.EndSeconds = Parameters.StopTime > 0.0f ? Parameters.StopTime : -1.0f;
		Envelope.FadeInSeconds = FMath::Max(0.0f, Parameters.AttackTime);
		Envelope.FadeOutSeconds = FMath::Max(0.0f, Parameters.DecayTime);
		Envelope.LevelLinear = ::Audio::ConvertToLinear(Parameters.Volume);
		Envelope.StartSeconds = FMath::Max(0.0f, Parameters.StartTime);
		return Envelope;
	}

	TOptional<float> ParseKnobValue(const FKnobSpec& Spec, const FText& Text)
	{
		FString Input = Text.ToString().TrimStartAndEnd();
		if (Spec.BypassEnd != EKnobBypassEnd::None && Input.Equals(Spec.BypassText.ToString(), ESearchCase::IgnoreCase))
		{
			return 0.0f;
		}

		const FString Units = Spec.Units.ToString();
		if (!Units.IsEmpty() && Input.EndsWith(Units, ESearchCase::IgnoreCase))
		{
			Input.LeftChopInline(Units.Len());
			Input.TrimEndInline();
		}

		// The current culture's format, as FormatKnobValue writes it, then the invariant one, so a point typed in a comma
		// culture still reads as a decimal point.
		const FDecimalNumberFormattingRules& CultureRules = FInternationalization::Get().GetCurrentCulture()->GetDecimalNumberFormattingRules();
		float Value = 0.0f;
		if (Input.IsEmpty()
			|| !(PlayActionCardModelPrivate::TryParseWholeNumber(Input, CultureRules, Value)
				|| PlayActionCardModelPrivate::TryParseWholeNumber(Input, FastDecimalFormat::GetCultureAgnosticFormattingRules(), Value)))
		{
			return { };
		}

		return Value;
	}

	float ReadKnobValue(const FGeneratorSourceBaseParameters& Parameters, EKnob Knob)
	{
		return Parameters.*PlayActionCardModelPrivate::GetKnobField(Knob).Member;
	}

	ESoundDrop ResolveSoundDrop(const FSubsonicEventAction_GeneratorSourcePlay& Action, TConstArrayView<FAssetData> Assets, bool bIsReadOnly)
	{
		if (bIsReadOnly)
		{
			return ESoundDrop::None;
		}

		if (Action.Context.IsSoundMode<FGeneratorSourceSoundMode_Sound>())
		{
			// Several waves would make a selector whose first entry keeps the binding, where the card no longer shows it.
			if (IsSoundBound(Action))
			{
				return ESoundDrop::None;
			}

			if (Assets.Num() == 1)
			{
				return IsPlayableSoundAsset(Assets[0]) ? ESoundDrop::SetSound : ESoundDrop::None;
			}
		}

		return FindWavesToAdd(Action, Assets).IsEmpty() ? ESoundDrop::None : ESoundDrop::AddWaves;
	}

	ESoundKind ResolveSoundKind(const USoundWave* Sound)
	{
		if (!Sound)
		{
			return ESoundKind::None;
		}

		return Sound->GetClass() == USoundWave::StaticClass() ? ESoundKind::Wave : ESoundKind::Other;
	}

	void WriteKnobValue(FGeneratorSourceBaseParameters& Parameters, EKnob Knob, float Value)
	{
		Parameters.*PlayActionCardModelPrivate::GetKnobField(Knob).Member = PlayActionCardModelPrivate::ClampToField(Knob, Value);
	}
} // namespace UE::Subsonic::Editor::PlayActionCardModel

namespace UE::Subsonic::Editor
{
	namespace PlayActionEventViewCustomizationPrivate
	{
		// The binding driving the sound, which only Sound mode plays.
		FName GetBoundSoundParameter(const FActionEventViewContext& Context)
		{
			const FSubsonicEventAction_GeneratorSourcePlay* Action = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			return Action && Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Sound>() ? Action->GetBoundParameterForProperty(PlayActionCardModel::GetSoundPropertyPath()) : NAME_None;
		}
	} // namespace PlayActionEventViewCustomizationPrivate

	TSharedRef<ISubsonicActionEventViewCustomization> FPlayActionEventViewCustomization::MakeInstance()
	{
		return MakeShared<FPlayActionEventViewCustomization>();
	}

	FReply FPlayActionEventViewCustomization::AcceptRowDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context)
	{
		return SSubsonicPlayActionCard::DropSounds(DragDropEvent, Context) ? FReply::Handled() : FReply::Unhandled();
	}

	TSharedRef<SWidget> FPlayActionEventViewCustomization::BuildBody(const FActionEventViewContext& Context)
	{
		return SNew(SSubsonicPlayActionCard)
			.Context(Context);
	}

	TSharedRef<SWidget> FPlayActionEventViewCustomization::BuildCollapsedSummary(const FActionEventViewContext& Context)
	{
		return SNew(SSubsonicPlayActionCardSummary)
			.Context(Context);
	}

	TSharedRef<SWidget> FPlayActionEventViewCustomization::BuildRowExtension(const FActionEventViewContext& Context)
	{
		using namespace PlayActionEventViewCustomizationPrivate;

		// Continues the header's sentence, "Play Source <name>", in the style of its words.
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 5.0f, 0.0f)
			[
				SNew(STextBlock)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(LOCTEXT("SoundLeadIn", "with"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SSubsonicPlayActionSourceButton)
				.Context(Context)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(6.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Visibility_Lambda([Context]()
				{
					return GetBoundSoundParameter(Context).IsNone() ? EVisibility::Collapsed : EVisibility::Visible;
				})
				.Text_Lambda([Context]()
				{
					return FText::Format(LOCTEXT("SoundDrivenByParameter", "driven by {0}"), FText::FromName(GetBoundSoundParameter(Context)));
				})
			];
	}

	TOptional<EItemDropZone> FPlayActionEventViewCustomization::CanAcceptRowDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context) const
	{
		if (!SSubsonicPlayActionCard::CanAcceptSoundDrop(DragDropEvent, Context))
		{
			return { };
		}

		return EItemDropZone::OntoItem;
	}

	bool FPlayActionEventViewCustomization::HasBody(const FActionEventViewContext& Context) const
	{
		const FSubsonicEventAction_GeneratorSourcePlay* Action = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
		return Action && PlayActionCardModel::HasCard(*Action);
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
