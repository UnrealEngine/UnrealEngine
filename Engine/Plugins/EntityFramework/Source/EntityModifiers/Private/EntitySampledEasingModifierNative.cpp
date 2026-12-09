// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntitySampledEasingModifierNative.h"
#include "Verse.modifier.gen.h"
#include "EntityVerseEngineSubsystem.h"
#include "SimulationEntity.h"
#include "Iris/ReplicationState/PropertyNetSerializerInfoRegistry.h"
#include "Utils/ContentScopeRepository.h"
#include <cmath>
#include <utility>
#include "EntityEasingModifier.h"
#include "Easing.h"

namespace Easing::Private
{

// Converts float to fixed point 4.12
static uint16_t FloatToFixed_4_12(float InValue)
{
	constexpr float Scale = 4096.0f;			// 2^12
	constexpr float Min = -8.0f;
	constexpr float Max = 32767.0f / Scale;		// 7.999755859375

	// Clamp to representable range
	InValue = FMath::Clamp(InValue, Min, Max);

	// Scale and round
	const int32 Scaled = static_cast<int32>(std::round(InValue * Scale));

	// Store as raw 16-bit two’s complement
	return static_cast<uint16>(static_cast<int16>(Scaled));
}

// Converts fixed point 4.12 to float
static float Fixed_4_12_ToFloat(uint16 InValue)
{
	constexpr float InvScale = 1.0f / 4096.0f;

	// Reinterpret as signed
	const int16 SignedValue = static_cast<int16>(InValue);
	return static_cast<float>(SignedValue) * InvScale;
}

}

FEntitySampledEasingModifierNative FEntitySampledEasingModifierNative::MakeFromFunction(TVerseFunction<double(double)> InFunction)
{
	FName FunctionName = InFunction.GetUFunctionName();
	if (FunctionName == "_L_2fVerse_2eorg_2fVerse_2fEasing_N_RLinear_L_Nfloat_R")
	{
		return MakeLinear();
	}
	else if (FunctionName == "_L_2fVerse_2eorg_2fVerse_2fEasing_N_REase_L_Nfloat_R")
	{
		return MakeEaseCubic();
	}
	else if (FunctionName == "_L_2fVerse_2eorg_2fVerse_2fEasing_N_REaseIn_L_Nfloat_R")
	{
		return MakeEaseInCubic();
	}
	else if (FunctionName == "_L_2fVerse_2eorg_2fVerse_2fEasing_N_REaseOut_L_Nfloat_R")
	{
		return MakeEaseOutCubic();
	}
	else if (FunctionName == "_L_2fVerse_2eorg_2fVerse_2fEasing_N_REaseInOut_L_Nfloat_R")
	{
		return MakeEaseInOutCubic();
	}

	return MakeFromFunctionInternal([&InFunction](float InValue)
	{
		TIfNoRuntimeError<double> Result = InFunction(verse::FExecutionContext::GetActiveContext(), static_cast<double>(InValue));
		if (Result.GetNativeCallResult() == EVerseNativeCallResult::Valid)
		{
			return static_cast<float>(Result.GetValue());
		}
		return 0.0f;
	}, 
	EEntitySampledEasingModifierNativeType::Custom);
}

const FEntitySampledEasingModifierNative& FEntitySampledEasingModifierNative::MakeLinear()
{
	static FEntitySampledEasingModifierNative SampledModifier =
		FEntitySampledEasingModifierNative::MakeFromFunctionInternal(
			[](float InValue)
			{
				return static_cast<float>(FMath::Clamp(static_cast<double>(InValue), 0.0, 1.0));
			},
			EEntitySampledEasingModifierNativeType::Linear);
	return SampledModifier;
}

const FEntitySampledEasingModifierNative& FEntitySampledEasingModifierNative::MakeEaseCubic()
{
	static FEntitySampledEasingModifierNative SampledModifier =
		FEntitySampledEasingModifierNative::MakeFromFunctionInternal(
			[](float InValue)
			{
				return static_cast<float>(verse::Easing::CubicBezierInterpInternal(FMath::Clamp(static_cast<double>(InValue), 0.0, 1.0), 0.25, 0.1, 0.25, 1.0));
			},
			EEntitySampledEasingModifierNativeType::EaseCubic);
	return SampledModifier;
}

const FEntitySampledEasingModifierNative& FEntitySampledEasingModifierNative::MakeEaseInCubic()
{
	static FEntitySampledEasingModifierNative SampledModifier =
		FEntitySampledEasingModifierNative::MakeFromFunctionInternal(
			[](float InValue)
			{
				return static_cast<float>(verse::Easing::CubicBezierInterpInternal(FMath::Clamp(static_cast<double>(InValue), 0.0, 1.0), 0.42, 0.0, 1.0, 1.0));
			},
			EEntitySampledEasingModifierNativeType::EaseInCubic);
	return SampledModifier;
}

const FEntitySampledEasingModifierNative& FEntitySampledEasingModifierNative::MakeEaseOutCubic()
{
	static FEntitySampledEasingModifierNative SampledModifier =
		FEntitySampledEasingModifierNative::MakeFromFunctionInternal(
			[](float InValue)
			{
				return static_cast<float>(verse::Easing::CubicBezierInterpInternal(FMath::Clamp(static_cast<double>(InValue), 0.0, 1.0), 0.0, 0.0, 0.58, 1.0));
			},
			EEntitySampledEasingModifierNativeType::EaseOutCubic);
	return SampledModifier;
}

const FEntitySampledEasingModifierNative& FEntitySampledEasingModifierNative::MakeEaseInOutCubic()
{
	static FEntitySampledEasingModifierNative SampledModifier =
		FEntitySampledEasingModifierNative::MakeFromFunctionInternal(
			[](float InValue)
			{
				return static_cast<float>(verse::Easing::CubicBezierInterpInternal(FMath::Clamp(static_cast<double>(InValue), 0.0, 1.0), 0.42, 0.0, 0.58, 1.0));
			},
			EEntitySampledEasingModifierNativeType::EaseInOutCubic);
	return SampledModifier;
}

FEntitySampledEasingModifierNative FEntitySampledEasingModifierNative::MakeFromFunctionInternal(TFunctionRef<float(float)> InFunction, EEntitySampledEasingModifierNativeType InType)
{
	static_assert(sizeof(FEntitySampledEasingModifierNative) == 64);
	
	FEntitySampledEasingModifierNative SampledEasingModifier;
	SampledEasingModifier.Type = InType;

	constexpr int32 NumSamples = UE_ARRAY_COUNT(Samples);
	constexpr float NumSamplesFloat = static_cast<float>(NumSamples);
	constexpr float Step = 1.0f / (NumSamplesFloat - 1.0f);

	float FloatSamples[NumSamples] = {0};
	float Min = std::numeric_limits<float>::max();
	float Max = std::numeric_limits<float>::lowest();

	// Sample function
	for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
	{
		float Parameter = Step * static_cast<float>(SampleIndex);
		const float Sample = InFunction(Parameter);
		FloatSamples[SampleIndex] = Sample;
		Min = FMath::Min(Min, Sample);
		Max = FMath::Max(Max, Sample);
	}

	// Calc scale + offset
	const float Range = Max - Min;
	SampledEasingModifier.QuantizedRange = Easing::Private::FloatToFixed_4_12(Range);
	const float Scale = Range / 65535.0f;
	const float InvScale = Scale > 0.0f ? 1.0f / Scale : 0.0f;
	const float Offset = Min;
	SampledEasingModifier.QuantizedOffset = Easing::Private::FloatToFixed_4_12(Offset);

	// Build quantized samples
	for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
	{
		SampledEasingModifier.Samples[SampleIndex] = static_cast<uint16>(FMath::Clamp(((FloatSamples[SampleIndex] -  Offset) * InvScale), 0.0f, 65535.0f));
	}

	return SampledEasingModifier;
}

float FEntitySampledEasingModifierNative::Evaluate(float InValue) const
{
	constexpr int32 NumSamples = UE_ARRAY_COUNT(Samples);

	if (Type == EEntitySampledEasingModifierNativeType::None)
	{
		return 0.0f;
	}

	InValue = FMath::Clamp(InValue, 0.0f, 1.0f);

	if (Type == EEntitySampledEasingModifierNativeType::Linear)
	{
		return InValue;
	}

	// Determine what to sample
	const float Scaled = InValue * static_cast<float>(NumSamples - 1);
	const int32 SampleIndex0 = static_cast<int32>(Scaled);
	const int32 SampleIndex1 = FMath::Min(SampleIndex0 + 1, NumSamples - 1);
	const float Alpha = Scaled - static_cast<float>(SampleIndex0);

	// Un-quantize samples
	const float Scale = Easing::Private::Fixed_4_12_ToFloat(QuantizedRange) / 65535.0f;
	const float Offset = Easing::Private::Fixed_4_12_ToFloat(QuantizedOffset);
	const float Sample0 = (static_cast<float>(Samples[SampleIndex0]) * Scale) + Offset;
	const float Sample1 = (static_cast<float>(Samples[SampleIndex1]) * Scale) + Offset;

	// Lerp samples
	return (1.0f - Alpha) * Sample0 + Alpha * Sample1;
}

namespace UE::Net
{

struct FEntitySampledEasingModifierNativeNetSerializer
{
	// Version
	static const uint32 Version = 0;

	struct FQuantizedType
	{
		constexpr static int32 NumSamples = UE_ARRAY_COUNT(FEntitySampledEasingModifierNative::Samples);

		uint8 Type : 3;
		uint16 QuantizedOffset;
		uint16 QuantizedRange;
		alignas(alignof(uint32)) uint16 Samples[NumSamples];
	};

	typedef FEntitySampledEasingModifierNative SourceType;
	typedef FQuantizedType QuantizedType;
	typedef struct FEntitySampledEasingModifierNativeNetSerializerConfig ConfigType;

	static const ConfigType DefaultConfig;

	static void Quantize(FNetSerializationContext& Context, const FNetQuantizeArgs& Args);
	static void Dequantize(FNetSerializationContext& Context, const FNetDequantizeArgs& Args);
	static void Serialize(FNetSerializationContext& Context, const FNetSerializeArgs& Args);
	static void Deserialize(FNetSerializationContext& Context, const FNetDeserializeArgs& Args);
	static bool IsEqual(FNetSerializationContext& Context, const FNetIsEqualArgs& Args);
	
private:
	class FNetSerializerRegistryDelegates final : private UE::Net::FNetSerializerRegistryDelegates
	{
	public:
		virtual ~FNetSerializerRegistryDelegates();

	private:
		virtual void OnPreFreezeNetSerializerRegistry() override;

		inline static const FName EntitySampledEasingModifierNativeName = FName("EntitySampledEasingModifierNative");
		UE_NET_IMPLEMENT_NAMED_STRUCT_NETSERIALIZER_INFO(EntitySampledEasingModifierNativeName, FEntitySampledEasingModifierNativeNetSerializer);
	};

	inline static FEntitySampledEasingModifierNativeNetSerializer::FNetSerializerRegistryDelegates NetSerializerRegistryDelegates;
};

UE_NET_IMPLEMENT_SERIALIZER(FEntitySampledEasingModifierNativeNetSerializer);

const FEntitySampledEasingModifierNativeNetSerializer::ConfigType FEntitySampledEasingModifierNativeNetSerializer::DefaultConfig;

void FEntitySampledEasingModifierNativeNetSerializer::Quantize(FNetSerializationContext& Context, const FNetQuantizeArgs& Args)
{
	const SourceType& SourceValue = *reinterpret_cast<const SourceType*>(Args.Source);
	QuantizedType& TargetValue = *reinterpret_cast<QuantizedType*>(Args.Target);

	TargetValue = {};

	TargetValue.Type = static_cast<uint8>(SourceValue.Type);
	TargetValue.QuantizedOffset = SourceValue.QuantizedOffset;
	TargetValue.QuantizedRange = SourceValue.QuantizedRange;
	FMemory::Memcpy(TargetValue.Samples, SourceValue.Samples);
}

void FEntitySampledEasingModifierNativeNetSerializer::Dequantize(FNetSerializationContext& Context, const FNetDequantizeArgs& Args)
{
	const QuantizedType& SourceValue = *reinterpret_cast<const QuantizedType*>(Args.Source);
	SourceType& TargetValue = *reinterpret_cast<SourceType*>(Args.Target);

	TargetValue.Type = static_cast<EEntitySampledEasingModifierNativeType>(SourceValue.Type);
	TargetValue.QuantizedOffset = SourceValue.QuantizedOffset;
	TargetValue.QuantizedRange = SourceValue.QuantizedRange;
	FMemory::Memcpy(TargetValue.Samples, SourceValue.Samples);
}

void FEntitySampledEasingModifierNativeNetSerializer::Serialize(FNetSerializationContext& Context, const FNetSerializeArgs& Args)
{
	static_assert(FQuantizedType::NumSamples == UE_ARRAY_COUNT(FEntitySampledEasingModifierNative::Samples));
	const QuantizedType& Value = *reinterpret_cast<QuantizedType*>(Args.Source);

	FNetBitStreamWriter* Writer = Context.GetBitStreamWriter();
	Writer->WriteBits(Value.Type, 3);
	if (Value.Type == static_cast<uint8>(EEntitySampledEasingModifierNativeType::Custom))
	{
		Writer->WriteBits(Value.QuantizedOffset, 16);
		Writer->WriteBits(Value.QuantizedRange, 16);
		for (uint32 SampleIndex = 0; SampleIndex < FQuantizedType::NumSamples; ++SampleIndex)
		{
			Writer->WriteBits(Value.Samples[SampleIndex], 16);
		}
	}
}

void FEntitySampledEasingModifierNativeNetSerializer::Deserialize(FNetSerializationContext& Context, const FNetDeserializeArgs& Args)
{
	FNetBitStreamReader* Reader = Context.GetBitStreamReader();
	QuantizedType& Target = *reinterpret_cast<QuantizedType*>(Args.Target);

	Target.Type = Reader->ReadBits(3);
	switch(static_cast<EEntitySampledEasingModifierNativeType>(Target.Type))
	{
	case EEntitySampledEasingModifierNativeType::None:
		{
			Target.QuantizedOffset = 0;
			Target.QuantizedRange = 0;
			std::fill(std::begin(Target.Samples), std::end(Target.Samples), 0);
			break;
		}
	case EEntitySampledEasingModifierNativeType::Custom:
		{
			// Only custom modifiers need to actually deserialize the bits. Other modifiers can be inferred from the predefined type.
			Target.QuantizedOffset = static_cast<uint16>(Reader->ReadBits(16));
			Target.QuantizedRange = static_cast<uint16>(Reader->ReadBits(16));
			for (uint32 SampleIndex = 0; SampleIndex < FQuantizedType::NumSamples; ++SampleIndex)
			{
				Target.Samples[SampleIndex] = static_cast<uint16>(Reader->ReadBits(16));
			}
			break;
		}
	case EEntitySampledEasingModifierNativeType::Linear:
		{
			const FEntitySampledEasingModifierNative& StaticModifier = FEntitySampledEasingModifierNative::MakeLinear();
			Target.QuantizedOffset = StaticModifier.QuantizedOffset;
			Target.QuantizedRange = StaticModifier.QuantizedRange;
			FMemory::Memcpy(Target.Samples, StaticModifier.Samples);
			break;
		}
	case EEntitySampledEasingModifierNativeType::EaseCubic:
		{
			const FEntitySampledEasingModifierNative& StaticModifier = FEntitySampledEasingModifierNative::MakeEaseCubic();
			Target.QuantizedOffset = StaticModifier.QuantizedOffset;
			Target.QuantizedRange = StaticModifier.QuantizedRange;
			FMemory::Memcpy(Target.Samples, StaticModifier.Samples);
			break;
		}
	case EEntitySampledEasingModifierNativeType::EaseInCubic:
		{
			const FEntitySampledEasingModifierNative& StaticModifier = FEntitySampledEasingModifierNative::MakeEaseInCubic();
			Target.QuantizedOffset = StaticModifier.QuantizedOffset;
			Target.QuantizedRange = StaticModifier.QuantizedRange;
			FMemory::Memcpy(Target.Samples, StaticModifier.Samples);
			break;
		}
	case EEntitySampledEasingModifierNativeType::EaseOutCubic:
		{
			const FEntitySampledEasingModifierNative& StaticModifier = FEntitySampledEasingModifierNative::MakeEaseOutCubic();
			Target.QuantizedOffset = StaticModifier.QuantizedOffset;
			Target.QuantizedRange = StaticModifier.QuantizedRange;
			FMemory::Memcpy(Target.Samples, StaticModifier.Samples);
			break;
		}
	case EEntitySampledEasingModifierNativeType::EaseInOutCubic:
		{
			const FEntitySampledEasingModifierNative& StaticModifier = FEntitySampledEasingModifierNative::MakeEaseInOutCubic();
			Target.QuantizedOffset = StaticModifier.QuantizedOffset;
			Target.QuantizedRange = StaticModifier.QuantizedRange;
			FMemory::Memcpy(Target.Samples, StaticModifier.Samples);
			break;
		}
	default: 
		checkNoEntry();
	}

}

bool FEntitySampledEasingModifierNativeNetSerializer::IsEqual(FNetSerializationContext& Context, const FNetIsEqualArgs& Args)
{
	if (Args.bStateIsQuantized)
	{
		const QuantizedType& Value0 = *reinterpret_cast<const QuantizedType*>(Args.Source0);
		const QuantizedType& Value1 = *reinterpret_cast<const QuantizedType*>(Args.Source1);
		
		return	Value0.Type == Value1.Type &&
				Value0.QuantizedOffset == Value1.QuantizedOffset &&
				Value0.QuantizedRange == Value1.QuantizedRange &&
				FMemory::Memcmp(Value0.Samples, Value1.Samples, FQuantizedType::NumSamples * sizeof(Value0.Samples[0])) == 0;
	}
	else
	{
		const SourceType& Value0 = *reinterpret_cast<const SourceType*>(Args.Source0);
		const SourceType& Value1 = *reinterpret_cast<const SourceType*>(Args.Source1);
		
		return	Value0.Type == Value1.Type &&
				Value0.QuantizedOffset == Value1.QuantizedOffset &&
				Value0.QuantizedRange == Value1.QuantizedRange &&
				FMemory::Memcmp(Value0.Samples, Value1.Samples, FQuantizedType::NumSamples * sizeof(Value0.Samples[0])) == 0;
	}
}

// FNetSerializerRegistryDelegates
FEntitySampledEasingModifierNativeNetSerializer::FNetSerializerRegistryDelegates::~FNetSerializerRegistryDelegates()
{
	UE_NET_UNREGISTER_NETSERIALIZER_INFO(EntitySampledEasingModifierNativeName);
}

void FEntitySampledEasingModifierNativeNetSerializer::FNetSerializerRegistryDelegates::OnPreFreezeNetSerializerRegistry()
{
	UE_NET_REGISTER_NETSERIALIZER_INFO(EntitySampledEasingModifierNativeName);
}

}
