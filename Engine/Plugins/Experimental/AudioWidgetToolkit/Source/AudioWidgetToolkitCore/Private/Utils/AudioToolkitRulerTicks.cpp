// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Utils/AudioToolkitRulerTicks.h"

#include "Algo/AnyOf.h"
#include "Algo/Sort.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"
#include "Utils/AudioToolkitValueFormatUtils.h"

namespace UE::Audio::WidgetToolkit
{
	namespace AudioToolkitRulerTicksPrivate
	{
		// Breathing room between adjacent labels, in slate units.
		constexpr float LabelPadding = 2.0f;

		// A candidate hash value; lower ranks are rounder and claim space first during thinning.
		struct FCandidate
		{
			double Value = 0.0;
			int32 Rank = 0;
		};

		// Candidate values plus the fixed label decimals their step needs (unused by Frequency labels).
		struct FCandidateSet
		{
			TArray<FCandidate> Candidates;
			int32 LabelDecimals = 0;
		};

		struct FPlacedTick
		{
			FAudioToolkitRulerTick Tick;
			int32 Rank = 0;
		};

		// Inclusive grid index range; empty when LastIndex < FirstIndex.
		struct FGridIndexBounds
		{
			double FirstIndex = 0.0;
			double LastIndex = 0.0;
		};

		// Smallest 1/2/5 x 10^n at or above InMinStep; InMinStep must be positive and finite.
		double CeilToDecadeMultiple(double InMinStep)
		{
			const double Magnitude = FMath::Pow(10.0, FMath::FloorToDouble(FMath::Loge(InMinStep) / FMath::Loge(10.0)));

			for (const double Multiplier : { 1.0, 2.0, 5.0 })
			{
				if (Magnitude * Multiplier >= InMinStep * (1.0 - UE_DOUBLE_KINDA_SMALL_NUMBER))
				{
					return Magnitude * Multiplier;
				}
			}

			return Magnitude * 10.0;
		}

		// Largest 1/2/5 x 10^n at or below InMaxStep; InMaxStep must be positive and finite.
		double FloorToDecadeMultiple(double InMaxStep)
		{
			const double Magnitude = FMath::Pow(10.0, FMath::FloorToDouble(FMath::Loge(InMaxStep) / FMath::Loge(10.0)));

			for (const double Multiplier : { 5.0, 2.0 })
			{
				if (Magnitude * Multiplier <= InMaxStep * (1.0 + UE_DOUBLE_KINDA_SMALL_NUMBER))
				{
					return Magnitude * Multiplier;
				}
			}

			return Magnitude;
		}

		// Zero and the range ends first, then every 10th, 5th, and 2nd grid value, then the rest.
		int32 ComputeGridRank(double InValue, int64 InGridIndex, double InMin, double InMax)
		{
			if (InValue == 0.0 || InValue == InMin || InValue == InMax)
			{
				return 0;
			}
			else if (InGridIndex % 10 == 0)
			{
				return 1;
			}
			else if (InGridIndex % 5 == 0)
			{
				return 2;
			}
			else if (InGridIndex % 2 == 0)
			{
				return 3;
			}

			return 4;
		}

		// Grid indices N with InAnchor + N * InStep inside [InMin, InMax].
		FGridIndexBounds ComputeGridIndexBounds(double InMin, double InMax, double InAnchor, double InStep)
		{
			const double FirstQuotient = (InMin - InAnchor) / InStep;
			const double LastQuotient = (InMax - InAnchor) / InStep;

			// Capped at a small fraction of an index, so a range far from the anchor never admits off-grid values.
			constexpr double MaxSlack = 0.01;

			// Relative slack scaled to the index magnitude, so grid values at the range ends survive float-derived steps (0.3f * 5).
			const double Slack = FMath::Min(UE_DOUBLE_KINDA_SMALL_NUMBER * FMath::Max(1.0, FMath::Max(FMath::Abs(FirstQuotient), FMath::Abs(LastQuotient))), MaxSlack);

			return FGridIndexBounds{
				.FirstIndex = FMath::CeilToDouble(FirstQuotient - Slack),
				.LastIndex  = FMath::FloorToDouble(LastQuotient + Slack) };
		}

		// Values InAnchor + N * step inside [InMin, InMax]; the step grows to a multiple of InStep when it would exceed MaxCandidates.
		FCandidateSet MakeGridCandidates(double InMin, double InMax, double InAnchor, double InStep, EAudioToolkitValueMapping InMapping, bool bInLabelFormatter)
		{
			// Upper bound on candidate values; a finer step is coarsened to a multiple of itself until it fits.
			constexpr int32 MaxCandidates = 512;

			// Finest step whose labels stay distinct: at most 3 decimals, which the default text counts in kHz once Frequency
			// labels reach 1000; a label formatter is handed decimals of the value itself.
			const bool bDefaultKiloHertz = !bInLabelFormatter && InMapping == EAudioToolkitValueMapping::Frequency && InMax >= 1000.0;
			const double MinLabelStep = bDefaultKiloHertz ? 1.0 : 0.001;

			// Coarsened by a whole factor, like the candidate cap below, so every value stays on the caller's grid.
			double Step = InStep;

			if (Step < MinLabelStep)
			{
				Step *= FMath::CeilToDouble(MinLabelStep / Step - UE_DOUBLE_KINDA_SMALL_NUMBER);
			}

			FGridIndexBounds Bounds = ComputeGridIndexBounds(InMin, InMax, InAnchor, Step);

			const double NumCandidates = Bounds.LastIndex - Bounds.FirstIndex + 1.0;

			if (NumCandidates > MaxCandidates)
			{
				// Coarsen by a whole factor so every value stays on the caller's grid.
				Step *= FMath::CeilToDouble((NumCandidates - 1.0) / (MaxCandidates - 1));
				Bounds = ComputeGridIndexBounds(InMin, InMax, InAnchor, Step);
			}

			FCandidateSet Result;
			Result.LabelDecimals = FMath::Max(ValueFormatUtils::CountDecimals(static_cast<float>(Step)), ValueFormatUtils::CountDecimals(static_cast<float>(InAnchor)));

			for (double Index = Bounds.FirstIndex; Index <= Bounds.LastIndex; Index += 1.0)
			{
				// Clamping snaps grid values within the slack onto the range ends exactly, so they rank as ends.
				const double RawValue = FMath::Clamp(InAnchor + Index * Step, InMin, InMax);

				// Snap float residue at zero so 0 ranks as zero and never prints as "-0".
				const double Value = FMath::Abs(RawValue) <= Step * UE_DOUBLE_KINDA_SMALL_NUMBER ? 0.0 : RawValue;

				Result.Candidates.Add(FCandidate{ .Value = Value, .Rank = ComputeGridRank(Value, static_cast<int64>(Index), InMin, InMax) });
			}

			return Result;
		}

		// 1, 2, 5 x 10^n inside [InMin, InMax]; decades rank first, then 5s, then 2s. InMin > 0: the mapper keeps
		// Frequency ranges at 0.01 or above.
		FCandidateSet MakeFrequencyDecadeCandidates(double InMin, double InMax)
		{
			const int32 FirstDecade = FMath::FloorToInt32(FMath::Loge(InMin) / FMath::Loge(10.0));
			const int32 LastDecade = FMath::CeilToInt32(FMath::Loge(InMax) / FMath::Loge(10.0));

			FCandidateSet Result;

			for (int32 Decade = FirstDecade; Decade <= LastDecade; ++Decade)
			{
				const double DecadeScale = FMath::Pow(10.0, static_cast<double>(Decade));

				for (const double Multiplier : { 1.0, 2.0, 5.0 })
				{
					const double Value = Multiplier * DecadeScale;
					const bool bInRange = Value >= InMin * (1.0 - UE_DOUBLE_KINDA_SMALL_NUMBER) && Value <= InMax * (1.0 + UE_DOUBLE_KINDA_SMALL_NUMBER);

					if (bInRange)
					{
						const int32 Rank = Multiplier == 1.0 ? 1 : (Multiplier == 5.0 ? 2 : 3);

						Result.Candidates.Add(FCandidate{ .Value = FMath::Clamp(Value, InMin, InMax), .Rank = Rank });
					}
				}
			}

			return Result;
		}

		// Both range ends, as rank-0 candidates; only the bottom one when their labels would read the same, as in a range
		// narrower than the labels' decimals.
		FCandidateSet MakeRangeEndCandidates(double InMin, double InMax, EAudioToolkitValueMapping InMapping, const FAudioToolkitRulerTickParams& InParams)
		{
			FCandidateSet Result;
			Result.LabelDecimals = FMath::Max(ValueFormatUtils::CountDecimals(static_cast<float>(InMin)), ValueFormatUtils::CountDecimals(static_cast<float>(InMax)));
			Result.Candidates.Add(FCandidate{ .Value = InMin, .Rank = 0 });

			const auto FormatEnd = [&Result, InMapping, &InParams](double InValue)
			{
				return FormatRulerLabel(static_cast<float>(InValue), Result.LabelDecimals, InMapping, InParams.UnitsSuffix, InParams.LabelFormatter);
			};

			if (InParams.bShowLabels && FormatEnd(InMin) == FormatEnd(InMax))
			{
				return Result;
			}

			Result.Candidates.Add(FCandidate{ .Value = InMax, .Rank = 0 });

			return Result;
		}

		// The nearest grid value when discrete, so a range end handed to a label formatter is one the mapper can reach.
		double SnapToReachableValue(const FAudioToolkitValueMapper& InMapper, double InValue)
		{
			if (!InMapper.IsDiscrete())
			{
				return InValue;
			}

			return InMapper.GetValueForStepIndex(InMapper.GetStepIndex(static_cast<float>(InValue)));
		}

		TArray<FPlacedTick> PlaceCandidates(const FAudioToolkitValueMapper& InMapper, const FCandidateSet& InCandidateSet, const FAudioToolkitRulerTickParams& InParams, float InTravelLength, TFunctionRef<float(const FString&)> InMeasureLabelExtent)
		{
			TArray<FPlacedTick> Placed;
			Placed.Reserve(InCandidateSet.Candidates.Num());

			// Values snapped onto a discrete mapper's grid can need more decimals than the candidates' step, as 0.25 on a grid
			// from 0.05 by 0.1 does for a step of 0.2.
			const int32 LabelDecimals = FMath::Max(InCandidateSet.LabelDecimals, GetRulerGridLabelDecimals(InMapper));

			for (const FCandidate& Candidate : InCandidateSet.Candidates)
			{
				// A fixed step is anchored at 0, not at a discrete mapper's grid, so its values are snapped to ones the mapper can
				// reach. The label is made from the value the tick keeps, so a formatter can look it up against the mapper.
				const float Value = static_cast<float>(SnapToReachableValue(InMapper, Candidate.Value));
				const float NormalizedPosition = InMapper.ToNormalizedContinuous(Value);
				const float HashTravelPosition = InParams.TravelStartInset + NormalizedPosition * InTravelLength;

				FString Label = FormatRulerLabel(Value, LabelDecimals, InMapper.GetMapping(), InParams.UnitsSuffix, InParams.LabelFormatter);

				// Centered on the hash; end labels can overhang the widget by half a label, room the owner reserves
				// (see SAudioToolkitRulerWidget::GetLabelOverhang).
				const float LabelExtent = InParams.bShowLabels ? InMeasureLabelExtent(Label) : 0.0f;
				const float LabelStart = HashTravelPosition - 0.5f * LabelExtent;

				Placed.Add(FPlacedTick{
					.Tick = FAudioToolkitRulerTick{
						.Value              = Value,
						.NormalizedPosition = NormalizedPosition,
						.HashTravelPosition = HashTravelPosition,
						.Label              = MoveTemp(Label),
						.LabelTravelStart   = LabelStart,
						.LabelTravelExtent  = LabelExtent },
					.Rank = Candidate.Rank });
			}

			return Placed;
		}

		bool AreHashesTooClose(const FAudioToolkitRulerTick& InTickA, const FAudioToolkitRulerTick& InTickB, float InMinSpacing)
		{
			return FMath::Abs(InTickA.HashTravelPosition - InTickB.HashTravelPosition) < InMinSpacing;
		}

		bool DoLabelsOverlap(const FAudioToolkitRulerTick& InTickA, const FAudioToolkitRulerTick& InTickB)
		{
			const float EndA = InTickA.LabelTravelStart + InTickA.LabelTravelExtent;
			const float EndB = InTickB.LabelTravelStart + InTickB.LabelTravelExtent;

			return InTickA.LabelTravelStart < EndB + LabelPadding && InTickB.LabelTravelStart < EndA + LabelPadding;
		}

		bool DoTicksConflict(const FAudioToolkitRulerTick& InTickA, const FAudioToolkitRulerTick& InTickB, const FAudioToolkitRulerTickParams& InParams, float InMinSpacing)
		{
			return AreHashesTooClose(InTickA, InTickB, InMinSpacing) || (InParams.bShowLabels && DoLabelsOverlap(InTickA, InTickB));
		}

		void SortByTravelPosition(TArray<FAudioToolkitRulerTick>& InOutTicks)
		{
			Algo::Sort(InOutTicks, [](const FAudioToolkitRulerTick& InA, const FAudioToolkitRulerTick& InB) { return InA.HashTravelPosition < InB.HashTravelPosition; });
		}

		// Greedy, roundest first, so 0 and decades claim their space before finer values; returns the survivors in travel order.
		TArray<FAudioToolkitRulerTick> SelectSpacedTicks(TArray<FPlacedTick>&& InPlaced, const FAudioToolkitRulerTickParams& InParams, float InMinSpacing)
		{
			Algo::Sort(InPlaced, [](const FPlacedTick& InA, const FPlacedTick& InB)
			{
				return InA.Rank != InB.Rank ? InA.Rank < InB.Rank : InA.Tick.HashTravelPosition < InB.Tick.HashTravelPosition;
			});

			TArray<FAudioToolkitRulerTick> Kept;

			for (FPlacedTick& Candidate : InPlaced)
			{
				const bool bConflicts = Algo::AnyOf(Kept, [&Candidate, &InParams, InMinSpacing](const FAudioToolkitRulerTick& InKept)
				{
					return DoTicksConflict(Candidate.Tick, InKept, InParams, InMinSpacing);
				});

				if (!bConflicts)
				{
					Kept.Add(MoveTemp(Candidate.Tick));
				}
			}

			SortByTravelPosition(Kept);

			return Kept;
		}

		// Every placed tick in travel order when no two neighbors conflict; unset when any do.
		TOptional<TArray<FAudioToolkitRulerTick>> TakeTicksIfAllFit(TArray<FPlacedTick>&& InPlaced, const FAudioToolkitRulerTickParams& InParams, float InMinSpacing)
		{
			TArray<FAudioToolkitRulerTick> Ticks;
			Ticks.Reserve(InPlaced.Num());

			for (FPlacedTick& Placed : InPlaced)
			{
				Ticks.Add(MoveTemp(Placed.Tick));
			}

			SortByTravelPosition(Ticks);

			for (int32 Index = 1; Index < Ticks.Num(); ++Index)
			{
				if (DoTicksConflict(Ticks[Index - 1], Ticks[Index], InParams, InMinSpacing))
				{
					return TOptional<TArray<FAudioToolkitRulerTick>>();
				}
			}

			return TOptional<TArray<FAudioToolkitRulerTick>>(MoveTemp(Ticks));
		}

		// Auto spacing on a value grid (anchored at 0, or at the grid for a discrete mapper): the finest round step whose hashes
		// and labels all fit, so the scale stays even. A mapping that compresses part of the range (dB curve, curve exponents,
		// custom curves) only fits evenly with a handful of hashes, so it keeps the base step thinned roundest-first instead.
		TArray<FAudioToolkitRulerTick> BuildAutoGridTicks(const FAudioToolkitValueMapper& InMapper, const FAudioToolkitRulerTickParams& InParams, double InRangeMin, double InRangeMax, float InMinSpacing, float InTravelLength, TFunctionRef<float(const FString&)> InMeasureLabelExtent)
		{
			// Coarser steps tried before settling for thinning: 2, 5, and 10 times the base.
			constexpr int32 MaxStepEscalations = 3;

			// Finer steps tried when the base step fits evenly: a half, a fifth and a tenth of it.
			constexpr int32 MaxStepRefinements = 3;

			// An even scale must keep at least this share of the hashes thinning keeps, or it is too sparse to prefer.
			constexpr float MinEvenShare = 0.75f;

			// Room one hash needs: the minimum spacing, or an end label plus padding when labels take travel-axis room.
			const EAudioToolkitValueMapping Mapping = InMapper.GetMapping();
			const int32 EndLabelDecimals = GetRulerGridLabelDecimals(InMapper);
			const FString MinLabel = FormatRulerLabel(SnapToReachableValue(InMapper, InRangeMin), EndLabelDecimals, Mapping, InParams.UnitsSuffix, InParams.LabelFormatter);
			const FString MaxLabel = FormatRulerLabel(SnapToReachableValue(InMapper, InRangeMax), EndLabelDecimals, Mapping, InParams.UnitsSuffix, InParams.LabelFormatter);
			const float EndLabelRoom = InParams.bShowLabels
				? FMath::Max(InMeasureLabelExtent(MinLabel), InMeasureLabelExtent(MaxLabel)) + LabelPadding
				: 0.0f;
			const double MinSpacingStep = (InRangeMax - InRangeMin) * InMinSpacing / InTravelLength;
			const double MinStep = (InRangeMax - InRangeMin) * FMath::Max(InMinSpacing, EndLabelRoom) / InTravelLength;

			// Whole multiples of the grid step, anchored where the grid is, so only reachable values get a hash.
			const bool bDiscrete = InMapper.IsDiscrete();
			const double GridStep = bDiscrete ? InMapper.GetStepSize() : 1.0;
			const double Anchor = bDiscrete ? InMapper.GetEffectiveRange().Start : 0.0;
			const bool bLabelFormatter = static_cast<bool>(InParams.LabelFormatter);
			const auto ToMultiple = [bDiscrete, GridStep](double InStep) { return CeilToDecadeMultiple(bDiscrete ? FMath::Max(InStep / GridStep, 1.0) : InStep); };
			const double BaseMultiple = ToMultiple(MinStep);

			const FCandidateSet BaseCandidates = MakeGridCandidates(InRangeMin, InRangeMax, Anchor, BaseMultiple * GridStep, Mapping, bLabelFormatter);

			// Labels wide against the travel can round the step past every grid value in a continuous range; the range ends,
			// always reachable there, stand in. A discrete grid always holds its anchor.
			if (BaseCandidates.Candidates.IsEmpty())
			{
				return SelectSpacedTicks(PlaceCandidates(InMapper, MakeRangeEndCandidates(InRangeMin, InRangeMax, Mapping, InParams), InParams, InTravelLength, InMeasureLabelExtent), InParams, InMinSpacing);
			}
			TArray<FAudioToolkitRulerTick> ThinnedTicks = SelectSpacedTicks(PlaceCandidates(InMapper, BaseCandidates, InParams, InTravelLength, InMeasureLabelExtent), InParams, InMinSpacing);

			// Nothing was thinned: the base step is already even. It was sized for the wider end label, so finer steps are tried
			// while every label still fits, for labels between the ends that are narrower.
			if (ThinnedTicks.Num() == BaseCandidates.Candidates.Num())
			{
				const double FinestMultiple = ToMultiple(MinSpacingStep);
				double FinerMultiple = BaseMultiple;

				for (int32 Refinement = 0; Refinement < MaxStepRefinements; ++Refinement)
				{
					FinerMultiple = FloorToDecadeMultiple(FinerMultiple / 1.5);

					if (FinerMultiple < FinestMultiple * (1.0 - UE_DOUBLE_KINDA_SMALL_NUMBER))
					{
						break;
					}

					TOptional<TArray<FAudioToolkitRulerTick>> FinerTicks = TakeTicksIfAllFit(PlaceCandidates(InMapper, MakeGridCandidates(InRangeMin, InRangeMax, Anchor, FinerMultiple * GridStep, Mapping, bLabelFormatter), InParams, InTravelLength, InMeasureLabelExtent), InParams, InMinSpacing);

					if (!FinerTicks.IsSet())
					{
						break;
					}

					// A finer step that is not a divisor of the coarser one can miss the values it kept (step 2 in 4.5..5.5
					// after 5), so it only replaces them with more hashes.
					if (FinerTicks.GetValue().Num() > ThinnedTicks.Num())
					{
						ThinnedTicks = MoveTemp(FinerTicks.GetValue());
					}
				}

				return ThinnedTicks;
			}

			double Multiple = BaseMultiple;

			for (int32 Escalation = 0; Escalation < MaxStepEscalations; ++Escalation)
			{
				// The next round multiple: 1 -> 2 -> 5 -> 10.
				Multiple = CeilToDecadeMultiple(Multiple * 1.5);

				TOptional<TArray<FAudioToolkitRulerTick>> EvenTicks = TakeTicksIfAllFit(PlaceCandidates(InMapper, MakeGridCandidates(InRangeMin, InRangeMax, Anchor, Multiple * GridStep, Mapping, bLabelFormatter), InParams, InTravelLength, InMeasureLabelExtent), InParams, InMinSpacing);

				if (EvenTicks.IsSet() && EvenTicks.GetValue().Num() >= MinEvenShare * ThinnedTicks.Num())
				{
					return MoveTemp(EvenTicks.GetValue());
				}
			}

			return ThinnedTicks;
		}

		// Fixed decimals for a value, formatted for the current culture.
		FString FormatFixed(double InValue, int32 InDecimals)
		{
			const int32 Decimals = FMath::Clamp(InDecimals, 0, 3);

			// Values that round to zero print unsigned, so a tiny negative never reads "-0".
			const double ZeroThreshold = 0.5 * FMath::Pow(10.0, -static_cast<double>(Decimals));
			const double Value = FMath::Abs(InValue) < ZeroThreshold ? 0.0 : InValue;

			FNumberFormattingOptions Options;
			Options.SetUseGrouping(false);
			Options.SetMinimumFractionalDigits(Decimals);
			Options.SetMaximumFractionalDigits(Decimals);

			return FText::AsNumber(Value, &Options).ToString();
		}

		// Frequency labels from 1000 show thousands ("2.5k"), so their decimals are counted on the value as shown.
		double GetFrequencyDisplayValue(double InValue)
		{
			return FMath::Abs(InValue) >= 1000.0 ? InValue / 1000.0 : InValue;
		}
	}

	TArray<FAudioToolkitRulerTick> BuildRulerTicks(const FAudioToolkitValueMapper& InMapper, const FAudioToolkitRulerTickParams& InParams, TFunctionRef<float(const FString&)> InMeasureLabelExtent)
	{
		using namespace AudioToolkitRulerTicksPrivate;

		const float TravelLength = InParams.WidgetLength - InParams.TravelStartInset - InParams.TravelEndInset;
		const FAudioToolkitValueRange Range = InMapper.GetEffectiveRange();
		const double RangeMin = FMath::Min(Range.Start, Range.End);
		const double RangeMax = FMath::Max(Range.Start, Range.End);

		if (TravelLength <= 0.0f || RangeMax <= RangeMin)
		{
			return {};
		}

		const float MinSpacing = FMath::Max(InParams.MinSpacing, 1.0f);
		const bool bUsesDecades = InMapper.GetMapping() == EAudioToolkitValueMapping::Frequency && !InMapper.IsDiscrete();

		if (InParams.Step > 0.0f)
		{
			// A fixed step is anchored at 0 so 0 lands on a hash whenever it is in range.
			const FCandidateSet GridCandidates = MakeGridCandidates(RangeMin, RangeMax, 0.0, InParams.Step, InMapper.GetMapping(), static_cast<bool>(InParams.LabelFormatter));

			// A step that misses every value in the range keeps the range ends, as auto spacing does, so the ruler is never blank.
			const FCandidateSet CandidateSet = GridCandidates.Candidates.IsEmpty()
				? MakeRangeEndCandidates(SnapToReachableValue(InMapper, RangeMin), SnapToReachableValue(InMapper, RangeMax), InMapper.GetMapping(), InParams)
				: GridCandidates;

			return SelectSpacedTicks(PlaceCandidates(InMapper, CandidateSet, InParams, TravelLength, InMeasureLabelExtent), InParams, MinSpacing);
		}
		else if (bUsesDecades)
		{
			const FCandidateSet CandidateSet = MakeFrequencyDecadeCandidates(RangeMin, RangeMax);

			// A narrow range (e.g. 300..450 Hz) holds fewer than two 1-2-5 values; it falls through to the auto grid.
			if (CandidateSet.Candidates.Num() >= 2)
			{
				return SelectSpacedTicks(PlaceCandidates(InMapper, CandidateSet, InParams, TravelLength, InMeasureLabelExtent), InParams, MinSpacing);
			}
		}

		return BuildAutoGridTicks(InMapper, InParams, RangeMin, RangeMax, MinSpacing, TravelLength, InMeasureLabelExtent);
	}

	FString FormatRulerLabel(double InValue, int32 InDecimals, EAudioToolkitValueMapping InMapping, const FString& InUnitsSuffix)
	{
		return FormatRulerLabel(InValue, InDecimals, InMapping, InUnitsSuffix, FAudioToolkitRulerLabelFormatter());
	}

	FString FormatRulerLabel(double InValue, int32 InDecimals, EAudioToolkitValueMapping InMapping, const FString& InUnitsSuffix, const FAudioToolkitRulerLabelFormatter& InLabelFormatter)
	{
		using namespace AudioToolkitRulerTicksPrivate;

		FString Label;

		if (InLabelFormatter)
		{
			// Frequency hashes mix magnitudes, so each value sizes its own decimals, counted on the value the formatter gets.
			const int32 Decimals = InMapping == EAudioToolkitValueMapping::Frequency ? ValueFormatUtils::CountDecimals(static_cast<float>(InValue)) : FMath::Clamp(InDecimals, 0, 3);
			Label = InLabelFormatter(InValue, Decimals);
		}
		else if (InMapping == EAudioToolkitValueMapping::Frequency)
		{
			// Decade steps mix magnitudes (0.2, 50, 2k), so each value sizes its own decimals.
			const double DisplayValue = GetFrequencyDisplayValue(InValue);

			Label = FormatFixed(DisplayValue, ValueFormatUtils::CountDecimals(static_cast<float>(DisplayValue)));

			if (DisplayValue != InValue)
			{
				Label += TEXT("k");
			}
		}
		else
		{
			Label = FormatFixed(InValue, InDecimals);
		}

		if (!InUnitsSuffix.IsEmpty())
		{
			Label += TEXT(" ");
			Label += InUnitsSuffix;
		}

		return Label;
	}

	int32 GetRulerGridLabelDecimals(const FAudioToolkitValueMapper& InMapper)
	{
		if (!InMapper.IsDiscrete())
		{
			return 0;
		}

		const int32 Decimals = FMath::Max(ValueFormatUtils::CountDecimals(InMapper.GetStepSize()), ValueFormatUtils::CountDecimals(static_cast<float>(InMapper.GetEffectiveRange().Start)));

		return FMath::Clamp(Decimals, 0, 3);
	}
}
