// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundDataReference.h"
#include "MetasoundDataTypeGetTraits.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundLog.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTime.h"
#include "MetasoundTrigger.h"

#include <type_traits>

// Per data type machinery behind IDataTypeTestInterface. The registration macro instantiates TDataTypeTestInterface<T> once
// per registered type, so everything here compiles for any type: capability is detected with if constexpr and reported
// through SupportsEquality / SupportsRandom. Compiled out of Test and Shipping builds.
namespace Metasound::Frontend
{
	// True when a type can be compared with operator==.
	template<typename T>
	concept CMetasoundTestEquatable = requires (const T& InA, const T& InB) { InA == InB; };

	// True when a type can be turned into a string with LexToString.
	template<typename T>
	concept CMetasoundTestStringable = requires (const T& InValue) { ::LexToString(InValue); };

	// Whether equality is meaningful for a type. Arrays defer to their element, FAudioBuffer compares sample-wise.
	template<typename T>
	struct TMetasoundTestEquatable { static constexpr bool Value = CMetasoundTestEquatable<T>; };

	template<typename ElementType>
	struct TMetasoundTestEquatable<TArray<ElementType>> { static constexpr bool Value = CMetasoundTestEquatable<ElementType>; };

	template<>
	struct TMetasoundTestEquatable<FAudioBuffer> { static constexpr bool Value = true; };

	template<>
	struct TMetasoundTestEquatable<FTrigger> { static constexpr bool Value = true; };

	// Converts a value to a string for the mismatch log CompareOutputValues() emits via TDataTypeTestInterface::ToString.
	template<typename DataType>
	struct TTestTypeInfo
	{
		static FString ToString(const DataType& InData)
		{
			if constexpr (CMetasoundTestStringable<DataType>)
			{
				return ::LexToString(InData);
			}
			else
			{
				// No LexToString for this type, so the type name is the best we can print.
				return GetMetasoundDataTypeString<DataType>();
			}
		}
	};

	// Nine significant digits round trip a float exactly, so a printed value can be pasted back into a test as the input that
	// failed. LexToString would use "%f" and round an audio sample to six decimals, which an exact comparison would not reproduce.
	template<>
	struct TTestTypeInfo<float>
	{
		static FString ToString(const float& InData)
		{
			return FString::Printf(TEXT("%.9g"), InData);
		}
	};

	template<typename ElementType>
	struct TTestTypeInfo<TArray<ElementType>>
	{
		static FString ToString(TArrayView<const ElementType> InData)
		{
			return FString::Printf(TEXT("[%s]"), *FString::JoinBy(InData, TEXT(","), &TTestTypeInfo<ElementType>::ToString));
		}
	};

	// Reuses the TArray<float> path so ToString prints every sample.
	template<>
	struct TTestTypeInfo<FAudioBuffer>
	{
		static FString ToString(const FAudioBuffer& InData)
		{
			return TTestTypeInfo<TArray<float>>::ToString(InData.GetView());
		}
	};

	template<>
	struct TTestTypeInfo<FTime>
	{
		// Seventeen digits for the same round trip reason as the float case, FTime carrying a double.
		static FString ToString(const FTime& InData)
		{
			return FString::Printf(TEXT("%.17g"), InData.GetSeconds());
		}
	};

	// The triggered frames are the whole value of a trigger, and nothing else identifies one, so they are what gets printed.
	template<>
	struct TTestTypeInfo<FTrigger>
	{
		static FString ToString(const FTrigger& InData)
		{
			return FString::Printf(TEXT("Trigger[%s]"), *FString::JoinBy(InData.GetTriggeredFrames(), TEXT(","), &TTestTypeInfo<int32>::ToString));
		}
	};

	// Exact equality for a type. Tolerant float paths live in TDataTypeTestInterface::AreEqual. Self-guarding so it compiles
	// for any type.
	template<typename DataType>
	struct TTestTypeAnalysis
	{
		static bool IsEqual(const DataType& InLHS, const DataType& InRHS)
		{
			if constexpr (CMetasoundTestEquatable<DataType>)
			{
				return InLHS == InRHS;
			}
			else
			{
				return false;
			}
		}
	};

	template<typename ElementType>
	struct TTestTypeAnalysis<TArray<ElementType>>
	{
		static bool IsEqual(TArrayView<const ElementType> InLHS, TArrayView<const ElementType> InRHS)
		{
			if constexpr (!CMetasoundTestEquatable<ElementType>)
			{
				return false;
			}
			else
			{
				const int32 Num = InLHS.Num();
				if (Num != InRHS.Num())
				{
					return false;
				}

				for (int32 Index = 0; Index < Num; ++Index)
				{
					if (InLHS[Index] != InRHS[Index])
					{
						return false;
					}
				}
				return true;
			}
		}
	};

	template<>
	struct TTestTypeAnalysis<FTrigger>
	{
		static bool IsEqual(const FTrigger& InLHS, const FTrigger& InRHS)
		{
			return InLHS.GetTriggeredFrames() == InRHS.GetTriggeredFrames();
		}
	};

	// A finite, sign-inclusive random float. The magnitude is bounded to sqrt(FLT_MAX) so the product of two fuzzed operands still fits in a float
	// and fuzzed DSP math cannot overflow to +/-inf, mirroring the bounded int32 fuzz below.
	// Using FLT_MIN here as lower bound to avoid divide by zero and be more consistent with the integer logic.
	inline float RandomFiniteFloat()
	{
		const float Magnitude = FMath::RandRange(TNumericLimits<float>::Min(), FMath::Sqrt(TNumericLimits<float>::Max()));
		return FMath::RandBool() ? Magnitude : -Magnitude;
	}

	// Random value for a type. The primary template is unsupported. A specialization opts a type in by setting bSupported and
	// providing Random.
	template<typename DataType>
	struct TTestTypeFuzzValue
	{
		static constexpr bool bSupported = false;
	};

	// An array defers to a single element array of its element's value, and is supported only when its element is.
	template<typename ElementType>
	struct TTestTypeFuzzValue<TArray<ElementType>>
	{
		static constexpr bool bSupported = TTestTypeFuzzValue<ElementType>::bSupported;

		static TArray<ElementType> Random(const FOperatorSettings& InSettings)  { return TArray<ElementType>({ TTestTypeFuzzValue<ElementType>::Random(InSettings) }); }
	};

	template<>
	struct TTestTypeFuzzValue<bool>
	{
		static constexpr bool bSupported = true;

		static bool Random(const FOperatorSettings& /* InSettings */)  { return FMath::RandBool(); }
	};

	template<>
	struct TTestTypeFuzzValue<int32>
	{
		static constexpr bool bSupported = true;

		static int32 Random(const FOperatorSettings& /* InSettings */)
		{
			// Bounded and non-zero so binary math ops on two fuzzed operands cannot overflow int32 (product fits) or divide
			// by zero (RandRange starts at 1). The product bound is checked rather than assumed.
			const int32 MaxMagnitude = FMath::FloorToInt32(FMath::Sqrt(static_cast<float>(TNumericLimits<int32>::Max())));
			check(static_cast<int64>(MaxMagnitude) * MaxMagnitude <= TNumericLimits<int32>::Max());

			const int32 Magnitude = FMath::RandRange(1, MaxMagnitude);
			return FMath::RandBool() ? Magnitude : -Magnitude;
		}
	};

	template<>
	struct TTestTypeFuzzValue<float>
	{
		static constexpr bool bSupported = true;

		static float Random(const FOperatorSettings& /* InSettings */)  { return RandomFiniteFloat(); }
	};

	template<>
	struct TTestTypeFuzzValue<FTime>
	{
		static constexpr bool bSupported = true;

		static FTime Random(const FOperatorSettings& /* InSettings */)  { return FTime{ RandomFiniteFloat() }; }
	};

	template<>
	struct TTestTypeFuzzValue<FTrigger>
	{
		static constexpr bool bSupported = true;

		static FTrigger Random(const FOperatorSettings& InSettings)
		{
			FTrigger Trigger{ InSettings, false };

			// 0 is a legal FTrigger value so we don't exclude it.
			int32 NumTriggers = FMath::RandRange(0, InSettings.GetNumFramesPerBlock());
			while (NumTriggers > 0)
			{
				// Keep triggers in-block [0, NumFrames-1]; later frames fire next block, which we don't run.
				Trigger.TriggerFrame(FMath::RandRange(0, InSettings.GetNumFramesPerBlock() - 1));
				--NumTriggers;
			}
			return Trigger;
		}
	};

	template<>
	struct TTestTypeFuzzValue<FString>
	{
		static constexpr bool bSupported = true;

		// A short fixed length string of random printable characters, enough to vary string inputs during fuzzing.
		static FString Random(const FOperatorSettings& /* InSettings */)
		{
			// Printable ASCII, '!' (33) through '~' (126), so no spaces or control characters.
			constexpr int32 FirstPrintable = 33;
			constexpr int32 LastPrintable = 126;
			constexpr int32 Length = 8;

			FString Result;
			Result.Reserve(Length);
			for (int32 Index = 0; Index < Length; ++Index)
			{
				Result.AppendChar(static_cast<TCHAR>(FMath::RandRange(FirstPrintable, LastPrintable)));
			}

			return Result;
		}
	};

	template<>
	struct TTestTypeFuzzValue<FAudioBuffer>
	{
		static constexpr bool bSupported = true;

		// Normalized, so a fuzzed buffer stays plausible audio for the gain and mix paths that consume it and the tolerant comparison in BuffersEquivalent keeps its meaning.
		static constexpr float PeakAmplitude = 1.f;

		// A full block of white noise. Uncorrelated samples are the strongest probe for a difference between two operators, and
		// sizing from InSettings matches the reference being assigned into, which must not be resized.
		static FAudioBuffer Random(const FOperatorSettings& InSettings)
		{
			FAudioBuffer Buffer{ InSettings.GetNumFramesPerBlock() };

			for (float& Sample : Buffer.GetOrCreateView())
			{
				Sample = FMath::FRandRange(-PeakAmplitude, PeakAmplitude);
			}

			return Buffer;
		}
	};

	// Two floating point values are equivalent when both are NaN (fuzzing can drive both nodes to NaN, which is still a match),
	// within InTolerance when it is positive, or exactly equal otherwise. Takes double so it serves both float samples and
	// double values (Metasound::FTime).
	inline bool FloatingPointEquivalent(double InA, double InB, float InTolerance)
	{
		if (FMath::IsNaN(InA) || FMath::IsNaN(InB))
		{
			return FMath::IsNaN(InA) && FMath::IsNaN(InB);
		}

		// An exact match short circuits here, which also treats two matching infinities as equal. The tolerant path below
		// cannot, since IsNearlyEqual computes inf - inf as NaN and would reject them.
		if (InA == InB)
		{
			return true;
		}
		
		return InTolerance > 0.f ? FMath::IsNearlyEqual(InA, InB, static_cast<double>(InTolerance)) : (InA == InB);
	}

	// Per sample buffer comparison. Kept local so MetasoundFrontend does not depend on AudioTestHelper.
	inline bool BuffersEquivalent(const FAudioBuffer& InA, const FAudioBuffer& InB, float InTolerance)
	{
		const TArrayView<const float> DataA = InA.GetView();
		const TArrayView<const float> DataB = InB.GetView();
		if (DataA.Num() != DataB.Num())
		{
			return false;
		}

		for (int32 Index = 0; Index < DataA.Num(); ++Index)
		{
			if (!FloatingPointEquivalent(DataA[Index], DataB[Index], InTolerance))
			{
				return false;
			}
		}

		return true;
	}

	// Concrete IDataTypeTestInterface for one data type. Each capability is if constexpr guarded so it instantiates for every
	// type, and SupportsEquality / SupportsRandom tell callers what is usable.
	template<typename DataType>
	struct TDataTypeTestInterface : IDataTypeTestInterface
	{
		static constexpr bool bEquatable = TMetasoundTestEquatable<DataType>::Value;
		static constexpr bool bSupportsRandom = TTestTypeFuzzValue<DataType>::bSupported;

		virtual bool SupportsEquality() const override { return bEquatable; }
		virtual bool SupportsRandom() const override { return bSupportsRandom; }

		virtual bool AreEqual(const FAnyDataReference& InLHS, const FAnyDataReference& InRHS, float InTolerance) const override
		{
			const DataType* LHS = GetValueOrLogError(InLHS);
			const DataType* RHS = GetValueOrLogError(InRHS);
			if (!LHS || !RHS)
			{
				return false;
			}

			// The float, FTime and FAudioBuffer paths honor the tolerance and treat two NaNs as equal. Everything else is exact.
			if constexpr (std::is_same_v<DataType, float>)
			{
				return FloatingPointEquivalent(*LHS, *RHS, InTolerance);
			}
			else if constexpr (std::is_same_v<DataType, FTime>)
			{
				return FloatingPointEquivalent(LHS->GetSeconds(), RHS->GetSeconds(), InTolerance);
			}
			else if constexpr (std::is_same_v<DataType, FAudioBuffer>)
			{
				return BuffersEquivalent(*LHS, *RHS, InTolerance);
			}
			else
			{
				return TTestTypeAnalysis<DataType>::IsEqual(*LHS, *RHS);
			}
		}

		virtual FString ToString(const FAnyDataReference& InDataRef) const override
		{
			if (const DataType* Value = InDataRef.GetValue<DataType>())
			{
				return TTestTypeInfo<DataType>::ToString(*Value);
			}
			
			return FString();
		}

		virtual void SetRandom(const FOperatorSettings& InSettings, const FAnyDataReference& InDataRef) const override
		{
			if constexpr (bSupportsRandom)
			{
				*InDataRef.GetDataWriteReference<DataType>() = TTestTypeFuzzValue<DataType>::Random(InSettings);
			}
			else
			{
				// Reaching here means a caller skipped the SupportsRandom() check, since this type has no fuzz support.
				ensureMsgf(false, TEXT("SetRandom called on '%s', which has no random support; check SupportsRandom() first"), *GetMetasoundDataTypeString<DataType>());
			}
		}

	private:
		const DataType* GetValueOrLogError(const FAnyDataReference& InDataRef) const
		{
			const DataType* Value = InDataRef.GetValue<DataType>();
			if (Value == nullptr)
			{
				// Data references should never be null once bound.
				UE_LOGF(LogMetaSound, Error, "MetaSound test support failed to read a value of type %ls", *GetMetasoundDataTypeString<DataType>());
			}
			return Value;
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
