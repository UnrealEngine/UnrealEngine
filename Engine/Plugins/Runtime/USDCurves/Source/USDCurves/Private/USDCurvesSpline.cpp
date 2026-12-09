// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "USDCurvesConversion.h"

#if USE_USD_SDK
#include "Math/UnrealMathUtility.h"
#include "USDCurvesInternal.h"
#include "USDCurvesKeys.h"
#include "USDCurvesTime.h"
#include "USDCurvesTokens.h"

#include "USDIncludesStart.h"
#include "pxr/base/gf/half.h"
#include "pxr/base/ts/knot.h"
#include "pxr/base/ts/knotMap.h"
#include "pxr/base/ts/typeHelpers.h"
#include "pxr/base/ts/types.h"
#include "pxr/usd/sdf/types.h"
#include "USDIncludesEnd.h"

namespace UE::USDCurves
{
	namespace SplinePrivate
	{
		struct FSegmentWidths
		{
			double Start = 0.0;
			double End = 0.0;
		};

		bool IsArriveWeighted(ERichCurveTangentWeightMode Mode)
		{
			return Mode == RCTWM_WeightedArrive || Mode == RCTWM_WeightedBoth;
		}

		bool IsLeaveWeighted(ERichCurveTangentWeightMode Mode)
		{
			return Mode == RCTWM_WeightedLeave || Mode == RCTWM_WeightedBoth;
		}

		/** Cosine of a tangent's angle in (seconds, value) space. */
		double TangentCos(double TangentPerSecond)
		{
			return FMath::Cos(FMath::Atan(TangentPerSecond));
		}

		/** The value rounded to the curve's value type. */
		double ToValueType(double Value, ECurveValueType Type)
		{
			return Type == ECurveValueType::Float ? static_cast<double>(static_cast<float>(Value)) : Value;
		}

		double ToDouble(double Value)
		{
			return Value;
		}

		double ToDouble(float Value)
		{
			return static_cast<double>(Value);
		}

		double ToDouble(pxr::GfHalf Value)
		{
			return static_cast<double>(static_cast<float>(Value));
		}

		/** The tangent UsdToCurve gives a side whose knot stores none: value per second, unrounded. */
		double DerivedTangent(double Slope, double TimeCodesPerSecond)
		{
			return Slope * TimeCodesPerSecond;
		}

		/** The weight UsdToCurve gives a side whose knot stores none. */
		double DerivedWeight(bool bWeighted, double Slope, double Width, double TimeCodesPerSecond, ECurveValueType Type)
		{
			if (!bWeighted)
			{
				return 0.0;
			}
			const double Cos = TangentCos(Slope * TimeCodesPerSecond);
			return Cos > 0.0 ? ToValueType(Width / (TimeCodesPerSecond * Cos), Type) : 0.0;
		}

		/** Handle widths of a cubic segment, in time codes, placed as the caller's curves evaluate them. */
		FSegmentWidths CubicSegmentWidths(const FCurveKey& Start, double StartTimeCode, const FCurveKey& End, double EndTimeCode, double TimeCodesPerSecond, bool bAvoidOverlap)
		{
			const double DeltaTimeCodes = EndTimeCode - StartTimeCode;
			const bool bStartWeighted = IsLeaveWeighted(Start.WeightMode);
			const bool bEndWeighted = IsArriveWeighted(End.WeightMode);
			if (!bStartWeighted && !bEndWeighted)
			{
				return { DeltaTimeCodes / 3.0, DeltaTimeCodes / 3.0 };
			}

			const double DeltaSeconds = DeltaTimeCodes / TimeCodesPerSecond;
			const auto HandleSeconds = [DeltaSeconds](double Tangent, double Weight, bool bWeighted)
			{
				if (!bWeighted)
				{
					const double DeltaValue = Tangent * DeltaSeconds;
					Weight = FMath::Sqrt(DeltaSeconds * DeltaSeconds + DeltaValue * DeltaValue) / 3.0;
				}
				return TangentCos(Tangent) * Weight;
			};
			double StartSeconds = HandleSeconds(Start.LeaveTangent, Start.LeaveWeight, bStartWeighted);
			double EndSeconds = HandleSeconds(End.ArriveTangent, End.ArriveWeight, bEndWeighted);
			const double TotalSeconds = StartSeconds + EndSeconds;
			if (bAvoidOverlap && TotalSeconds > DeltaSeconds && TotalSeconds > 0.0)
			{
				// Shortens both handles in proportion to their lengths until they meet
				const double Overlap = TotalSeconds - DeltaSeconds;
				StartSeconds -= Overlap * (StartSeconds / TotalSeconds);
				EndSeconds -= Overlap * (EndSeconds / TotalSeconds);
			}
			return { FMath::Max(StartSeconds, 0.0) * TimeCodesPerSecond, FMath::Max(EndSeconds, 0.0) * TimeCodesPerSecond };
		}

		pxr::TsExtrapolation ToTsExtrapolation(const TArray<FCurveKey>& Keys, const TArray<double>& TimeCodes, ERichCurveExtrapolation Extrapolation, bool bPre,
			const FShapeRules& Rules, double TimeCodesPerSecond)
		{
			const int32 NumKeys = Keys.Num();
			if (NumKeys < 2)
			{
				return pxr::TsExtrapolation(pxr::TsExtrapHeld);
			}

			switch (Extrapolation)
			{
			case RCCE_Cycle:
			case RCCE_None:
				return pxr::TsExtrapolation(pxr::TsExtrapLoopReset);
			case RCCE_CycleWithOffset:
				return pxr::TsExtrapolation(pxr::TsExtrapLoopRepeat);
			case RCCE_Oscillate:
				return pxr::TsExtrapolation(pxr::TsExtrapLoopOscillate);
			case RCCE_Linear:
			{
				const int32 EdgeIndex = bPre ? 0 : NumKeys - 1;
				const int32 NeighborIndex = bPre ? 1 : NumKeys - 2;
				const double DeltaTimeCodes = TimeCodes[EdgeIndex] - TimeCodes[NeighborIndex];
				const double EdgeSlope = DeltaTimeCodes == 0.0 ? 0.0 : (Keys[EdgeIndex].Value - Keys[NeighborIndex].Value) / DeltaTimeCodes;
				if (!Rules.bLinearExtrapolationFromEdgeKey)
				{
					return pxr::TsExtrapolation(pxr::TsExtrapSloped, EdgeSlope);
				}
				const ERichCurveInterpMode EdgeInterpMode = Keys[EdgeIndex].InterpMode;
				if (EdgeInterpMode == RCIM_Cubic)
				{
					return pxr::TsExtrapolation(pxr::TsExtrapSloped, (bPre ? Keys[EdgeIndex].ArriveTangent : Keys[EdgeIndex].LeaveTangent) / TimeCodesPerSecond);
				}
				if (EdgeInterpMode == RCIM_Linear)
				{
					return pxr::TsExtrapolation(pxr::TsExtrapSloped, EdgeSlope);
				}
				return pxr::TsExtrapolation(pxr::TsExtrapHeld);
			}
			default:
				return pxr::TsExtrapolation(pxr::TsExtrapHeld);
			}
		}

		/** Sloped reads as Linear: the plugin writes Linear as Sloped, and another tool's slope has no Unreal equivalent (design, 5.9). */
		ERichCurveExtrapolation FromTsExtrapolation(const pxr::TsExtrapolation& Extrapolation)
		{
			switch (Extrapolation.mode)
			{
			case pxr::TsExtrapLinear:
			case pxr::TsExtrapSloped:
				return RCCE_Linear;
			case pxr::TsExtrapLoopReset:
				return RCCE_Cycle;
			case pxr::TsExtrapLoopRepeat:
				return RCCE_CycleWithOffset;
			case pxr::TsExtrapLoopOscillate:
				return RCCE_Oscillate;
			default:
				return RCCE_Constant;
			}
		}

		ERichCurveTangentMode MostCommonTangentMode(const TArray<FCurveKey>& Keys)
		{
			int32 Counts[RCTM_SmartAuto + 1] = {};
			for (const FCurveKey& Key : Keys)
			{
				if (Key.TangentMode >= 0 && Key.TangentMode <= RCTM_SmartAuto)
				{
					++Counts[Key.TangentMode];
				}
			}
			int32 BestMode = RCTM_Auto;
			for (int32 Mode = 0; Mode <= RCTM_SmartAuto; ++Mode)
			{
				if (Counts[Mode] > Counts[BestMode])
				{
					BestMode = Mode;
				}
			}
			return static_cast<ERichCurveTangentMode>(BestMode);
		}

		template<typename ValueType>
		pxr::TsSpline MakeSpline(const FCurve& Curve, const FTimeMapping& Mapping, const FShapeRules& Rules, pxr::VtDictionary& OutCustomData, int32& OutNumSkippedKeys)
		{
			const double TimeCodesPerSecond = Mapping.TimeCodesPerSecond;
			const ECurveValueType Type = Curve.ValueType;

			// One key per tick: the last of the keys at each
			TArray<FCurveKey> Keys;
			TArray<double> TimeCodes;
			Keys.Reserve(Curve.Keys.Num());
			TimeCodes.Reserve(Curve.Keys.Num());
			OutNumSkippedKeys = 0;
			for (const FCurveKey& Key : Curve.Keys)
			{
				const double TimeCode = Time::KeyTimeCode(Key.Time, Mapping);
				if (!TimeCodes.IsEmpty() && TimeCodes.Last() == TimeCode)
				{
					Keys.Last() = Key;
					++OutNumSkippedKeys;
					continue;
				}
				Keys.Add(Key);
				TimeCodes.Add(TimeCode);
			}
			const int32 NumKeys = Keys.Num();

			// The keys with the tangents their slopes give back, which the handle widths are computed from
			const auto ToSlope = [TimeCodesPerSecond](double Tangent)
			{
				return static_cast<ValueType>(Tangent / TimeCodesPerSecond);
			};
			TArray<FCurveKey> SlopeKeys = Keys;
			for (FCurveKey& Key : SlopeKeys)
			{
				Key.ArriveTangent = DerivedTangent(ToDouble(ToSlope(Key.ArriveTangent)), TimeCodesPerSecond);
				Key.LeaveTangent = DerivedTangent(ToDouble(ToSlope(Key.LeaveTangent)), TimeCodesPerSecond);
			}

			// Handle widths of every side; curve segments are replaced below by the widths the caller's curves evaluate with
			TArray<double> PreWidths;
			TArray<double> PostWidths;
			PreWidths.SetNumZeroed(NumKeys);
			PostWidths.SetNumZeroed(NumKeys);
			for (int32 Index = 0; Index < NumKeys; ++Index)
			{
				const FCurveKey& Key = SlopeKeys[Index];
				PreWidths[Index] = IsArriveWeighted(Key.WeightMode)
					? TangentCos(Key.ArriveTangent) * Key.ArriveWeight * TimeCodesPerSecond
					: (Index > 0 ? (TimeCodes[Index] - TimeCodes[Index - 1]) / 3.0 : 0.0);
				PostWidths[Index] = IsLeaveWeighted(Key.WeightMode)
					? TangentCos(Key.LeaveTangent) * Key.LeaveWeight * TimeCodesPerSecond
					: (Index + 1 < NumKeys ? (TimeCodes[Index + 1] - TimeCodes[Index]) / 3.0 : 0.0);
			}

			// Segments drawn as curves, and the knots whose next interpolation is Curve
			const auto IsCurveInterp = [&Rules](ERichCurveInterpMode Mode)
			{
				return Mode == RCIM_Cubic || (Mode == RCIM_None && !Rules.bNoneInterpolationIsHeld);
			};
			TArray<bool> CurveSegments;
			TArray<bool> CurveKnots;
			CurveSegments.SetNumZeroed(NumKeys);
			CurveKnots.SetNumZeroed(NumKeys);
			for (int32 Index = 0; Index < NumKeys; ++Index)
			{
				const ERichCurveInterpMode InterpMode = Keys[Index].InterpMode;
				const bool bHasNext = Index + 1 < NumKeys;
				const bool bLinearAsCubic = InterpMode == RCIM_Linear && Rules.bLinearToCubicIsCurve && bHasNext && Keys[Index + 1].InterpMode == RCIM_Cubic;
				CurveKnots[Index] = IsCurveInterp(InterpMode) || bLinearAsCubic;
				if (!bHasNext || !CurveKnots[Index])
				{
					continue;
				}
				CurveSegments[Index] = true;
				const FSegmentWidths Widths = CubicSegmentWidths(SlopeKeys[Index], TimeCodes[Index], SlopeKeys[Index + 1], TimeCodes[Index + 1], TimeCodesPerSecond,
					Rules.bAvoidOverlappingWeightedTangents);
				PostWidths[Index] = Widths.Start;
				PreWidths[Index + 1] = Widths.End;
			}

			// Sides whose width Ts may change when the knots are set: handles that overlap within a segment, and the edge handles outside every segment
			TArray<bool> ArriveMayChange;
			TArray<bool> LeaveMayChange;
			ArriveMayChange.SetNumZeroed(NumKeys);
			LeaveMayChange.SetNumZeroed(NumKeys);
			for (int32 Index = 0; Index + 1 < NumKeys; ++Index)
			{
				if (PostWidths[Index] + PreWidths[Index + 1] > TimeCodes[Index + 1] - TimeCodes[Index])
				{
					LeaveMayChange[Index] = true;
					ArriveMayChange[Index + 1] = true;
				}
			}
			if (NumKeys > 0)
			{
				ArriveMayChange[0] = true;
				LeaveMayChange[NumKeys - 1] = true;
			}

			// Sides .usda doesn't write the tangent of: those next to a segment that isn't a curve
			TArray<bool> ArriveNotInText;
			TArray<bool> LeaveNotInText;
			ArriveNotInText.SetNumZeroed(NumKeys);
			LeaveNotInText.SetNumZeroed(NumKeys);
			for (int32 Index = 0; Index < NumKeys; ++Index)
			{
				if (!CurveKnots[Index])
				{
					LeaveNotInText[Index] = true;
					if (Index + 1 < NumKeys)
					{
						ArriveNotInText[Index + 1] = true;
					}
				}
			}

			const ERichCurveTangentMode DefaultTangentMode = MostCommonTangentMode(Keys);
			pxr::TsKnotMap Knots;
			Knots.reserve(NumKeys);
			for (int32 Index = 0; Index < NumKeys; ++Index)
			{
				const FCurveKey& Key = Keys[Index];
				const ValueType ArriveSlope = ToSlope(Key.ArriveTangent);
				const ValueType LeaveSlope = ToSlope(Key.LeaveTangent);
				const double PreWidth = FMath::Max(PreWidths[Index], 0.0);
				const double PostWidth = FMath::Max(PostWidths[Index], 0.0);

				pxr::TsTypedKnot<ValueType> Knot;
				Knot.SetTime(TimeCodes[Index]);
				Knot.SetValue(static_cast<ValueType>(Key.Value));
				Knot.SetNextInterpolation(CurveKnots[Index] ? pxr::TsInterpCurve : (Key.InterpMode == RCIM_Linear ? pxr::TsInterpLinear : pxr::TsInterpHeld));
				Knot.SetPreTanSlope(ArriveSlope);
				Knot.SetPostTanSlope(LeaveSlope);
				Knot.SetPreTanWidth(PreWidth);
				Knot.SetPostTanWidth(PostWidth);

				if (Key.TangentMode != DefaultTangentMode)
				{
					Internal::SetKnotString(Knot, Keys::TangentMode, Tokens::ToToken(Key.TangentMode));
				}
				if (Key.WeightMode != RCTWM_WeightedNone)
				{
					Internal::SetKnotString(Knot, Keys::WeightMode, Tokens::ToToken(Key.WeightMode));
				}
				if (Key.InterpMode == RCIM_Linear && CurveSegments[Index])
				{
					Internal::SetKnotString(Knot, Keys::InterpMode, Tokens::ToToken(RCIM_Linear));
				}
				else if (Key.InterpMode == RCIM_None)
				{
					Internal::SetKnotString(Knot, Keys::InterpMode, Tokens::ToToken(RCIM_None));
				}

				// Tangents, unrounded, that the slope won't give back at the value type, and nonzero tangents of the sides .usda doesn't write
				const double ArriveTangent = ToValueType(Key.ArriveTangent, Type);
				const double LeaveTangent = ToValueType(Key.LeaveTangent, Type);
				if (ToValueType(DerivedTangent(ToDouble(ArriveSlope), TimeCodesPerSecond), Type) != ArriveTangent || (ArriveNotInText[Index] && ArriveTangent != 0.0))
				{
					Knot.SetCustomDataByKey(Keys::ArriveTangent, pxr::VtValue(Key.ArriveTangent));
				}
				if (ToValueType(DerivedTangent(ToDouble(LeaveSlope), TimeCodesPerSecond), Type) != LeaveTangent || (LeaveNotInText[Index] && LeaveTangent != 0.0))
				{
					Knot.SetCustomDataByKey(Keys::LeaveTangent, pxr::VtValue(Key.LeaveTangent));
				}

				// Weights the widths won't give back at the value type: shortened handles, widths Ts may change or .usda doesn't write, and
				// weights of unweighted sides
				const bool bArriveWeighted = IsArriveWeighted(Key.WeightMode);
				const bool bLeaveWeighted = IsLeaveWeighted(Key.WeightMode);
				const double ArriveWeight = ToValueType(Key.ArriveWeight, Type);
				const double LeaveWeight = ToValueType(Key.LeaveWeight, Type);
				if ((bArriveWeighted && (ArriveMayChange[Index] || ArriveNotInText[Index]))
					|| DerivedWeight(bArriveWeighted, ToDouble(ArriveSlope), PreWidth, TimeCodesPerSecond, Type) != ArriveWeight)
				{
					Knot.SetCustomDataByKey(Keys::ArriveWeight, pxr::VtValue(ArriveWeight));
				}
				if ((bLeaveWeighted && (LeaveMayChange[Index] || LeaveNotInText[Index]))
					|| DerivedWeight(bLeaveWeighted, ToDouble(LeaveSlope), PostWidth, TimeCodesPerSecond, Type) != LeaveWeight)
				{
					Knot.SetCustomDataByKey(Keys::LeaveWeight, pxr::VtValue(LeaveWeight));
				}

				if (!Knots.insert(Knot).second)
				{
					++OutNumSkippedKeys;
				}
			}

			pxr::TsSpline Spline(pxr::Ts_GetType<ValueType>());
			Spline.SetCurveType(pxr::TsCurveTypeBezier);
			if (!Knots.empty())
			{
				Spline.SetKnots(Knots);
			}
			Spline.SetPreExtrapolation(ToTsExtrapolation(Keys, TimeCodes, Curve.PreInfinity, true, Rules, TimeCodesPerSecond));
			Spline.SetPostExtrapolation(ToTsExtrapolation(Keys, TimeCodes, Curve.PostInfinity, false, Rules, TimeCodesPerSecond));

			Internal::WriteCommonKeys(OutCustomData, Curve.Name, Curve.PreInfinity, Curve.PostInfinity, Curve.Timecode, Mapping);
			if (NumKeys > 0)
			{
				Internal::SetString(OutCustomData, Keys::DefaultTangentMode, Tokens::ToToken(DefaultTangentMode));
			}
			TArray<double> Seconds;
			Seconds.Reserve(NumKeys);
			for (const FCurveKey& Key : Keys)
			{
				Seconds.Add(Key.Time);
			}
			Internal::WriteSeconds(OutCustomData, Seconds);
			return Spline;
		}

		/**
		 * Reads the knots of a curve the plugin wrote: knot custom data wins over the spline. A knot another tool added has no knot keys, so it
		 * reads unweighted with the curve's default tangent mode (design, 5.10).
		 */
		template<typename ValueType>
		void ReadOwnKnots(const pxr::TsKnotMap& Knots, const pxr::VtDictionary& CustomData, const FTimeMapping& Mapping, ECurveValueType Type, TArray<FCurveKey>& OutKeys)
		{
			const double TimeCodesPerSecond = Mapping.TimeCodesPerSecond;
			ERichCurveTangentMode DefaultTangentMode = RCTM_User;
			Tokens::FromToken(Internal::GetString(CustomData, Keys::DefaultTangentMode), DefaultTangentMode);
			const TMap<double, double> StoredSeconds = Internal::ReadSeconds(CustomData, Mapping);

			OutKeys.Reset();
			OutKeys.Reserve(static_cast<int32>(Knots.size()));
			for (const pxr::TsKnot& Knot : Knots)
			{
				ValueType Value = ValueType();
				ValueType PreSlope = ValueType();
				ValueType PostSlope = ValueType();
				Knot.GetValue(&Value);
				Knot.GetPreTanSlope(&PreSlope);
				Knot.GetPostTanSlope(&PostSlope);

				FCurveKey& Key = OutKeys.AddDefaulted_GetRef();
				Key.Time = Internal::KeySeconds(Knot.GetTime(), StoredSeconds, Mapping);
				Key.Value = ToValueType(ToDouble(Value), Type);
				switch (Knot.GetNextInterpolation())
				{
				case pxr::TsInterpLinear:
					Key.InterpMode = RCIM_Linear;
					break;
				case pxr::TsInterpCurve:
					Key.InterpMode = RCIM_Cubic;
					break;
				default:
					Key.InterpMode = RCIM_Constant;
					break;
				}

				// The knot's keys, read from a copy of its custom data
				const pxr::VtDictionary KnotData = Knot.GetCustomData();
				Tokens::FromToken(Internal::GetString(KnotData, Keys::InterpMode), Key.InterpMode);
				Key.TangentMode = DefaultTangentMode;
				Tokens::FromToken(Internal::GetString(KnotData, Keys::TangentMode), Key.TangentMode);
				Key.WeightMode = RCTWM_WeightedNone;
				Tokens::FromToken(Internal::GetString(KnotData, Keys::WeightMode), Key.WeightMode);

				const TOptional<double> ArriveTangent = Internal::GetNumber(KnotData, Keys::ArriveTangent);
				const TOptional<double> LeaveTangent = Internal::GetNumber(KnotData, Keys::LeaveTangent);
				const TOptional<double> ArriveWeight = Internal::GetNumber(KnotData, Keys::ArriveWeight);
				const TOptional<double> LeaveWeight = Internal::GetNumber(KnotData, Keys::LeaveWeight);
				Key.ArriveTangent = ArriveTangent.IsSet() ? ArriveTangent.GetValue() : DerivedTangent(ToDouble(PreSlope), TimeCodesPerSecond);
				Key.LeaveTangent = LeaveTangent.IsSet() ? LeaveTangent.GetValue() : DerivedTangent(ToDouble(PostSlope), TimeCodesPerSecond);
				Key.ArriveWeight = ArriveWeight.IsSet() ? ToValueType(ArriveWeight.GetValue(), Type)
					: DerivedWeight(IsArriveWeighted(Key.WeightMode), ToDouble(PreSlope), Knot.GetPreTanWidth(), TimeCodesPerSecond, Type);
				Key.LeaveWeight = LeaveWeight.IsSet() ? ToValueType(LeaveWeight.GetValue(), Type)
					: DerivedWeight(IsLeaveWeighted(Key.WeightMode), ToDouble(PostSlope), Knot.GetPostTanWidth(), TimeCodesPerSecond, Type);
			}
		}

		TOptional<double> GetDefaultValue(const pxr::VtValue& Value)
		{
			if (Value.IsHolding<double>())
			{
				return Value.UncheckedGet<double>();
			}
			if (Value.IsHolding<float>())
			{
				return static_cast<double>(Value.UncheckedGet<float>());
			}
			if (Value.IsHolding<pxr::GfHalf>())
			{
				return ToDouble(Value.UncheckedGet<pxr::GfHalf>());
			}
			return TOptional<double>();
		}

		/** Whether a handle width isn't a third of its segment, so the side it belongs to is weighted. */
		bool IsWeightedWidth(double Width, double SegmentTimeCodes)
		{
			return FMath::Abs(Width - SegmentTimeCodes / 3.0) > 1.e-6 * FMath::Max(1.0, SegmentTimeCodes);
		}

		/** Reads the knots of a spline another tool wrote: sides are weighted when their width isn't a third of a curve segment. */
		template<typename ValueType>
		void ReadForeignKnots(const pxr::TsKnotMap& Knots, bool bHermite, const FTimeMapping& Mapping, ECurveValueType Type, TArray<FCurveKey>& OutKeys)
		{
			const double TimeCodesPerSecond = Mapping.TimeCodesPerSecond;
			TArray<pxr::TsKnot> KnotArray;
			KnotArray.Reserve(static_cast<int32>(Knots.size()));
			for (const pxr::TsKnot& Knot : Knots)
			{
				KnotArray.Add(Knot);
			}
			OutKeys.Reset();
			OutKeys.Reserve(KnotArray.Num());
			for (int32 Index = 0; Index < KnotArray.Num(); ++Index)
			{
				const pxr::TsKnot& Knot = KnotArray[Index];
				ValueType Value = ValueType();
				ValueType PreSlope = ValueType();
				ValueType PostSlope = ValueType();
				Knot.GetValue(&Value);
				Knot.GetPreTanSlope(&PreSlope);
				Knot.GetPostTanSlope(&PostSlope);

				FCurveKey& Key = OutKeys.AddDefaulted_GetRef();
				Key.Time = Time::TimeCodeToSeconds(Knot.GetTime(), Mapping);
				Key.Value = ToValueType(ToDouble(Value), Type);
				switch (Knot.GetNextInterpolation())
				{
				case pxr::TsInterpLinear:
					Key.InterpMode = RCIM_Linear;
					break;
				case pxr::TsInterpCurve:
					Key.InterpMode = RCIM_Cubic;
					break;
				default:
					Key.InterpMode = RCIM_Constant;
					break;
				}
				Key.ArriveTangent = DerivedTangent(ToDouble(PreSlope), TimeCodesPerSecond);
				Key.LeaveTangent = DerivedTangent(ToDouble(PostSlope), TimeCodesPerSecond);
				const double LargerTangent = FMath::Max(FMath::Abs(Key.ArriveTangent), FMath::Abs(Key.LeaveTangent));
				Key.TangentMode = FMath::Abs(Key.ArriveTangent - Key.LeaveTangent) <= 1.e-9 * FMath::Max(1.0, LargerTangent) ? RCTM_User : RCTM_Break;

				// A side of a Bezier spline is weighted when it borders a curve segment and its width isn't a third of that segment
				const bool bArriveWeighted = !bHermite && Index > 0 && KnotArray[Index - 1].GetNextInterpolation() == pxr::TsInterpCurve
					&& IsWeightedWidth(Knot.GetPreTanWidth(), Knot.GetTime() - KnotArray[Index - 1].GetTime());
				const bool bLeaveWeighted = !bHermite && Index + 1 < KnotArray.Num() && Knot.GetNextInterpolation() == pxr::TsInterpCurve
					&& IsWeightedWidth(Knot.GetPostTanWidth(), KnotArray[Index + 1].GetTime() - Knot.GetTime());
				Key.WeightMode = bArriveWeighted ? (bLeaveWeighted ? RCTWM_WeightedBoth : RCTWM_WeightedArrive) : (bLeaveWeighted ? RCTWM_WeightedLeave : RCTWM_WeightedNone);
				Key.ArriveWeight = DerivedWeight(bArriveWeighted, ToDouble(PreSlope), Knot.GetPreTanWidth(), TimeCodesPerSecond, Type);
				Key.LeaveWeight = DerivedWeight(bLeaveWeighted, ToDouble(PostSlope), Knot.GetPostTanWidth(), TimeCodesPerSecond, Type);
			}
		}

		/**
		 * Reads a curve another tool wrote, or wrote over a curve the plugin wrote: what maps onto an Unreal curve exactly, else false with an error
		 * naming the feature. A curve the plugin wrote keeps its name and timecode, and its samples at stored ticks keep their seconds.
		 */
		bool ReadForeignCurve(const FCurveAttributeData& Data, const FTimeMapping& Mapping, FCurve& OutCurve, FString& OutError)
		{
			FCurve Curve;
			Curve.ValueType = Data.ValueType == pxr::SdfValueTypeNames->Double ? ECurveValueType::Double : ECurveValueType::Float;
			if (!Data.Spline.GetKnots().empty())
			{
				const pxr::TsKnotMap Knots = Data.Spline.HasInnerLoops() ? Data.Spline.GetKnotsWithInnerLoopsBaked() : Data.Spline.GetKnots();
				const bool bHermite = Data.Spline.GetCurveType() == pxr::TsCurveTypeHermite;
				if (Data.Spline.IsHolding<double>())
				{
					ReadForeignKnots<double>(Knots, bHermite, Mapping, Curve.ValueType, Curve.Keys);
				}
				else if (Data.Spline.IsHolding<float>())
				{
					ReadForeignKnots<float>(Knots, bHermite, Mapping, Curve.ValueType, Curve.Keys);
				}
				else if (Data.Spline.IsHolding<pxr::GfHalf>())
				{
					ReadForeignKnots<pxr::GfHalf>(Knots, bHermite, Mapping, Curve.ValueType, Curve.Keys);
				}
				Curve.PreInfinity = FromTsExtrapolation(Data.Spline.GetPreExtrapolation());
				Curve.PostInfinity = FromTsExtrapolation(Data.Spline.GetPostExtrapolation());
			}
			else
			{
				// Time samples, as most DCC exports write them; over a curve the plugin wrote, a sample at a stored key's tick takes its seconds
				const TMap<double, double> StoredSeconds = Internal::ReadSeconds(Data.CustomData, Mapping);
				for (const std::pair<const double, pxr::VtValue>& Sample : Data.TimeSamples)
				{
					if (Sample.second.IsHolding<pxr::SdfValueBlock>())
					{
						OutError = FString::Printf(TEXT("The time sample at %g is blocked, which Unreal curves can't hold"), Sample.first);
						return false;
					}
					const TOptional<double> Value = GetDefaultValue(Sample.second);
					if (!Value.IsSet())
					{
						OutError = FString::Printf(TEXT("The time sample at %g isn't a number"), Sample.first);
						return false;
					}
					FCurveKey& Key = Curve.Keys.AddDefaulted_GetRef();
					Key.Time = Internal::KeySeconds(Sample.first, StoredSeconds, Mapping);
					Key.Value = ToValueType(Value.GetValue(), Curve.ValueType);
					Key.InterpMode = Data.bHeldTimeSamples ? RCIM_Constant : RCIM_Linear;
					Key.TangentMode = RCTM_User;
				}
			}
			const TOptional<double> DefaultValue = GetDefaultValue(Data.DefaultValue);
			if (DefaultValue.IsSet())
			{
				Curve.DefaultValue = ToValueType(DefaultValue.GetValue(), Curve.ValueType);
			}
			// The stored extrapolation is the plugin's curve's, not the other tool's
			ERichCurveExtrapolation StoredPreInfinity = RCCE_Constant;
			ERichCurveExtrapolation StoredPostInfinity = RCCE_Constant;
			Internal::ReadCommonKeys(Data.CustomData, Mapping, Curve.Name, StoredPreInfinity, StoredPostInfinity, Curve.Timecode);
			OutCurve = MoveTemp(Curve);
			return true;
		}
	}

	FCurveAttributeData CurveToUsd(const FCurve& Curve, const FTimeMapping& Mapping, const FShapeRules& Rules, int32* OutNumSkippedKeys)
	{
		FCurveAttributeData Data;
		int32 NumSkippedKeys = 0;
		if (Curve.ValueType == ECurveValueType::Double)
		{
			Data.ValueType = pxr::SdfValueTypeNames->Double;
			Data.Spline = SplinePrivate::MakeSpline<double>(Curve, Mapping, Rules, Data.CustomData, NumSkippedKeys);
			if (Curve.DefaultValue.IsSet())
			{
				Data.DefaultValue = pxr::VtValue(Curve.DefaultValue.GetValue());
			}
		}
		else
		{
			Data.ValueType = pxr::SdfValueTypeNames->Float;
			Data.Spline = SplinePrivate::MakeSpline<float>(Curve, Mapping, Rules, Data.CustomData, NumSkippedKeys);
			if (Curve.DefaultValue.IsSet())
			{
				Data.DefaultValue = pxr::VtValue(static_cast<float>(Curve.DefaultValue.GetValue()));
			}
		}
		if (OutNumSkippedKeys)
		{
			*OutNumSkippedKeys = NumSkippedKeys;
		}
		return Data;
	}

	bool UsdToCurve(const FCurveAttributeData& Data, const FTimeMapping& Mapping, FCurve& OutCurve, FString& OutError)
	{
		const TOptional<int32> Version = Internal::GetVersion(Data.CustomData);
		if (Version.IsSet() && Version.GetValue() > Keys::CurrentVersion)
		{
			OutError = FString::Printf(TEXT("curve:version %d is newer than %d, the version this reader knows"), Version.GetValue(), Keys::CurrentVersion);
			return false;
		}
		if (Data.ValueType != pxr::SdfValueTypeNames->Float && Data.ValueType != pxr::SdfValueTypeNames->Double && Data.ValueType != pxr::SdfValueTypeNames->Half)
		{
			OutError = TEXT("The attribute isn't a float, double or half curve");
			return false;
		}
		const FString Unsupported = Internal::FindUnsupportedSplineFeature(Data.Spline, Data.CustomData);
		if (!Unsupported.IsEmpty())
		{
			OutError = FString::Printf(TEXT("The curve has %s, which Unreal curves can't hold"), *Unsupported);
			return false;
		}
		// Time samples another tool wrote over the plugin's spline in its layer read as that tool's; in a stronger layer, ReadCurveAttribute
		// already left curve:version out
		if (!Version.IsSet() || (Data.Spline.GetKnots().empty() && !Data.TimeSamples.empty()))
		{
			return SplinePrivate::ReadForeignCurve(Data, Mapping, OutCurve, OutError);
		}

		FCurve Curve;
		Curve.ValueType = Data.ValueType == pxr::SdfValueTypeNames->Double ? ECurveValueType::Double : ECurveValueType::Float;
		// Inner loops another tool added read as their baked knots
		const pxr::TsKnotMap Knots = Data.Spline.HasInnerLoops() ? Data.Spline.GetKnotsWithInnerLoopsBaked() : Data.Spline.GetKnots();
		if (Data.Spline.IsHolding<double>())
		{
			SplinePrivate::ReadOwnKnots<double>(Knots, Data.CustomData, Mapping, Curve.ValueType, Curve.Keys);
		}
		else if (Data.Spline.IsHolding<float>())
		{
			SplinePrivate::ReadOwnKnots<float>(Knots, Data.CustomData, Mapping, Curve.ValueType, Curve.Keys);
		}
		else if (Data.Spline.IsHolding<pxr::GfHalf>())
		{
			SplinePrivate::ReadOwnKnots<pxr::GfHalf>(Knots, Data.CustomData, Mapping, Curve.ValueType, Curve.Keys);
		}

		Curve.PreInfinity = SplinePrivate::FromTsExtrapolation(Data.Spline.GetPreExtrapolation());
		Curve.PostInfinity = SplinePrivate::FromTsExtrapolation(Data.Spline.GetPostExtrapolation());
		Internal::ReadCommonKeys(Data.CustomData, Mapping, Curve.Name, Curve.PreInfinity, Curve.PostInfinity, Curve.Timecode);
		const TOptional<double> DefaultValue = SplinePrivate::GetDefaultValue(Data.DefaultValue);
		if (DefaultValue.IsSet())
		{
			Curve.DefaultValue = SplinePrivate::ToValueType(DefaultValue.GetValue(), Curve.ValueType);
		}
		OutCurve = MoveTemp(Curve);
		return true;
	}
}
#endif // USE_USD_SDK
