// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadenceInputReplicatedInputEntryNetSerializer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CadenceInputReplicatedInputEntryNetSerializer)

#include "CadenceInputReplicatedInputEntry.h"
#include "Iris/ReplicationState/PropertyNetSerializerInfoRegistry.h"
#include "Iris/Serialization/NetBitStreamReader.h"
#include "Iris/Serialization/NetBitStreamUtil.h"
#include "Iris/Serialization/NetBitStreamWriter.h"
#include "Iris/Serialization/NetSerializerDelegates.h"

namespace UE::Net
{

/**
 * Iris NetSerializer for FVerseReplicatedInputEntry. Every field reaches the receiver exactly as FVerseReplicatedInputEntry::NetSerialize delivers it:
 * InputValue quantized as UE::Net::WriteQuantizedVector does at scale 100, ElapsedTime in whole milliseconds, ForwardFlags in two bits.
 */
struct FVerseReplicatedInputEntryNetSerializer
{
	static const uint32 Version = 0;

	struct FQuantizedData
	{
		uint64 SendIndex;
		// Rounded components when InputValueHeader has a component bit count, the components' double bits when it is 0.
		uint64 InputValue[3];
		int32 ServerFrame;
		uint32 ElapsedMilliseconds;
		// [bit 6: scaled, or 64-bit components when the bit count is 0][bits 0-5: component bit count]
		uint8 InputValueHeader;
		uint8 TriggerEvent;
		uint8 ForwardFlags;
		uint8 ServerFrameFraction;
		uint8 Padding[4];
	};

	typedef FVerseReplicatedInputEntry SourceType;
	typedef FQuantizedData QuantizedType;
	typedef FVerseReplicatedInputEntryNetSerializerConfig ConfigType;

	inline static const ConfigType DefaultConfig;

	static void Serialize(FNetSerializationContext&, const FNetSerializeArgs&);
	static void Deserialize(FNetSerializationContext&, const FNetDeserializeArgs&);

	static void Quantize(FNetSerializationContext&, const FNetQuantizeArgs&);
	static void Dequantize(FNetSerializationContext&, const FNetDequantizeArgs&);

	static bool IsEqual(FNetSerializationContext&, const FNetIsEqualArgs&);

private:
	static constexpr int32 InputValueScale = 100;
	static constexpr uint32 InputValueHeaderBitCount = 7U;
	static constexpr uint8 InputValueComponentBitCountMask = 63U;
	static constexpr uint8 InputValueExtraInfoFlag = 1U << 6U;
	// Beyond 2^52 scaling cannot improve a double's precision, and scaled values from 2^62 are sent at full precision.
	static constexpr double MaxValueToScale = double(int64(1) << 52);
	static constexpr double MaxScaledValue = double(int64(1) << 62);

	static uint32 GetBitsNeeded(int64 Value)
	{
		const uint64 MassagedValue = uint64(Value ^ (Value >> 63U));
		return 65U - static_cast<uint32>(FPlatformMath::CountLeadingZeros64(MassagedValue));
	}

	// Rounds half away from zero.
	static int64 RoundToInt(double Value)
	{
		return int64(Value + FPlatformMath::Sign(Value)*0.5);
	}

	static void WriteBits64(FNetBitStreamWriter& Writer, uint64 Value, uint32 BitCount)
	{
		const uint32 LowBitCount = FMath::Min(BitCount, 32U);
		Writer.WriteBits(static_cast<uint32>(Value), LowBitCount);
		if (BitCount > 32U)
		{
			Writer.WriteBits(static_cast<uint32>(Value >> 32U), BitCount - 32U);
		}
	}

	static uint64 ReadBits64(FNetBitStreamReader& Reader, uint32 BitCount)
	{
		const uint32 LowBitCount = FMath::Min(BitCount, 32U);
		uint64 Value = Reader.ReadBits(LowBitCount);
		if (BitCount > 32U)
		{
			Value |= static_cast<uint64>(Reader.ReadBits(BitCount - 32U)) << 32U;
		}
		return Value;
	}

	class FNetSerializerRegistryDelegates final : private UE::Net::FNetSerializerRegistryDelegates
	{
	public:
		virtual ~FNetSerializerRegistryDelegates();

	private:
		virtual void OnPreFreezeNetSerializerRegistry() override;

		inline static const FName NAME_VerseReplicatedInputEntry = FName("VerseReplicatedInputEntry");
		UE_NET_IMPLEMENT_NAMED_STRUCT_NETSERIALIZER_INFO(NAME_VerseReplicatedInputEntry, FVerseReplicatedInputEntryNetSerializer);
	};

	inline static FVerseReplicatedInputEntryNetSerializer::FNetSerializerRegistryDelegates NetSerializerRegistryDelegates;
};

UE_NET_IMPLEMENT_SERIALIZER(FVerseReplicatedInputEntryNetSerializer);

void FVerseReplicatedInputEntryNetSerializer::Serialize(FNetSerializationContext& Context, const FNetSerializeArgs& Args)
{
	const QuantizedType& Value = *reinterpret_cast<const QuantizedType*>(Args.Source);
	FNetBitStreamWriter* Writer = Context.GetBitStreamWriter();

	Writer->WriteBits(Value.InputValueHeader, InputValueHeaderBitCount);
	const uint32 ComponentBitCount = Value.InputValueHeader & InputValueComponentBitCountMask;
	for (const uint64 Component : Value.InputValue)
	{
		WriteBits64(*Writer, Component, ComponentBitCount > 0U ? ComponentBitCount : 64U);
	}

	WritePackedUint32(Writer, Value.ElapsedMilliseconds);
	Writer->WriteBits(Value.TriggerEvent, 8U);
	WritePackedInt32(Writer, Value.ServerFrame);
	if (Value.ServerFrame != INDEX_NONE)
	{
		Writer->WriteBits(Value.ServerFrameFraction, 8U);
	}
	WritePackedUint64(Writer, Value.SendIndex);
	Writer->WriteBits(Value.ForwardFlags, FVerseReplicatedInputEntry::ForwardFlagsBitCount);
}

void FVerseReplicatedInputEntryNetSerializer::Deserialize(FNetSerializationContext& Context, const FNetDeserializeArgs& Args)
{
	FNetBitStreamReader* Reader = Context.GetBitStreamReader();

	QuantizedType TempValue = {};
	TempValue.InputValueHeader = static_cast<uint8>(Reader->ReadBits(InputValueHeaderBitCount));
	const uint32 ComponentBitCount = TempValue.InputValueHeader & InputValueComponentBitCountMask;
	for (uint64& Component : TempValue.InputValue)
	{
		if (ComponentBitCount > 0U)
		{
			const uint64 SignBit = 1ULL << (ComponentBitCount - 1U);
			Component = (ReadBits64(*Reader, ComponentBitCount) ^ SignBit) - SignBit;
		}
		else
		{
			Component = ReadBits64(*Reader, 64U);
		}
	}

	TempValue.ElapsedMilliseconds = ReadPackedUint32(Reader);
	TempValue.TriggerEvent = static_cast<uint8>(Reader->ReadBits(8U));
	TempValue.ServerFrame = ReadPackedInt32(Reader);
	if (TempValue.ServerFrame != INDEX_NONE)
	{
		TempValue.ServerFrameFraction = static_cast<uint8>(Reader->ReadBits(8U));
	}
	TempValue.SendIndex = ReadPackedUint64(Reader);
	TempValue.ForwardFlags = static_cast<uint8>(Reader->ReadBits(FVerseReplicatedInputEntry::ForwardFlagsBitCount));

	QuantizedType& Target = *reinterpret_cast<QuantizedType*>(Args.Target);
	Target = TempValue;
}

void FVerseReplicatedInputEntryNetSerializer::Quantize(FNetSerializationContext& Context, const FNetQuantizeArgs& Args)
{
	const SourceType& Source = *reinterpret_cast<const SourceType*>(Args.Source);

	QuantizedType TempValue = {};

	FVector InputValue = Source.InputValue;
	if (InputValue.ContainsNaN())
	{
		logOrEnsureNanError(TEXT("%s"), TEXT("FVerseReplicatedInputEntryNetSerializer: InputValue isn't finite. Clearing for safety."));
		InputValue = FVector::ZeroVector;
	}

	const double Factor = double(InputValueScale);
	// Assigned per component: the three-component constructor's NaN diagnostic would flag finite values that overflow when scaled.
	FVector ScaledValue;
	ScaledValue.X = InputValue.X*Factor;
	ScaledValue.Y = InputValue.Y*Factor;
	ScaledValue.Z = InputValue.Z*Factor;
	if (ScaledValue.GetAbsMax() < MaxScaledValue)
	{
		const bool bUseScaledValue = InputValue.GetAbsMin() < MaxValueToScale;
		const FVector& ValueToRound = bUseScaledValue ? ScaledValue : InputValue;
		uint32 ComponentBitCount = 0U;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const int64 Component = RoundToInt(ValueToRound[Axis]);
			TempValue.InputValue[Axis] = static_cast<uint64>(Component);
			ComponentBitCount = FMath::Max(ComponentBitCount, GetBitsNeeded(Component));
		}
		TempValue.InputValueHeader = static_cast<uint8>((bUseScaledValue ? InputValueExtraInfoFlag : 0U) | ComponentBitCount);
	}
	else
	{
		TempValue.InputValueHeader = InputValueExtraInfoFlag;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			FMemory::Memcpy(&TempValue.InputValue[Axis], &InputValue[Axis], sizeof(double));
		}
	}

	TempValue.ElapsedMilliseconds = static_cast<uint32>(FMath::Clamp<int64>(FMath::RoundToInt64(Source.ElapsedTime * 1000.0), 0, MAX_uint32));
	TempValue.TriggerEvent = static_cast<uint8>(Source.TriggerEvent);
	TempValue.ServerFrame = Source.ServerFrame;
	TempValue.ServerFrameFraction = Source.ServerFrame != INDEX_NONE ? Source.ServerFrameFraction : 0;
	TempValue.SendIndex = Source.SendIndex;
	TempValue.ForwardFlags = Source.ForwardFlags & FVerseReplicatedInputEntry::ForwardFlagsMask;

	QuantizedType& Target = *reinterpret_cast<QuantizedType*>(Args.Target);
	Target = TempValue;
}

void FVerseReplicatedInputEntryNetSerializer::Dequantize(FNetSerializationContext& Context, const FNetDequantizeArgs& Args)
{
	const QuantizedType& Source = *reinterpret_cast<const QuantizedType*>(Args.Source);
	SourceType& Target = *reinterpret_cast<SourceType*>(Args.Target);

	if ((Source.InputValueHeader & InputValueComponentBitCountMask) > 0U)
	{
		const FVector Rounded(double(static_cast<int64>(Source.InputValue[0])), double(static_cast<int64>(Source.InputValue[1])), double(static_cast<int64>(Source.InputValue[2])));
		Target.InputValue = (Source.InputValueHeader & InputValueExtraInfoFlag) ? Rounded / double(InputValueScale) : Rounded;
	}
	else
	{
		FVector FullPrecision;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			FMemory::Memcpy(&FullPrecision[Axis], &Source.InputValue[Axis], sizeof(double));
		}
		if (FullPrecision.ContainsNaN())
		{
			logOrEnsureNanError(TEXT("%s"), TEXT("FVerseReplicatedInputEntryNetSerializer: received InputValue isn't finite. Clearing for safety."));
			FullPrecision = FVector::ZeroVector;
		}
		Target.InputValue = FullPrecision;
	}

	Target.ElapsedTime = static_cast<float>(Source.ElapsedMilliseconds) * 0.001f;
	Target.TriggerEvent = static_cast<ETriggerEvent>(Source.TriggerEvent);
	Target.ServerFrame = Source.ServerFrame;
	Target.ServerFrameFraction = Source.ServerFrameFraction;
	Target.SendIndex = Source.SendIndex;
	Target.ForwardFlags = Source.ForwardFlags;
}

bool FVerseReplicatedInputEntryNetSerializer::IsEqual(FNetSerializationContext& Context, const FNetIsEqualArgs& Args)
{
	if (Args.bStateIsQuantized)
	{
		const QuantizedType& Value0 = *reinterpret_cast<const QuantizedType*>(Args.Source0);
		const QuantizedType& Value1 = *reinterpret_cast<const QuantizedType*>(Args.Source1);
		return FPlatformMemory::Memcmp(&Value0, &Value1, sizeof(QuantizedType)) == 0;
	}

	QuantizedType QValue0 = {};
	QuantizedType QValue1 = {};

	FNetQuantizeArgs QuantizeArgs = {};
	QuantizeArgs.NetSerializerConfig = Args.NetSerializerConfig;

	QuantizeArgs.Source = NetSerializerValuePointer(Args.Source0);
	QuantizeArgs.Target = NetSerializerValuePointer(&QValue0);
	Quantize(Context, QuantizeArgs);

	QuantizeArgs.Source = NetSerializerValuePointer(Args.Source1);
	QuantizeArgs.Target = NetSerializerValuePointer(&QValue1);
	Quantize(Context, QuantizeArgs);

	return FPlatformMemory::Memcmp(&QValue0, &QValue1, sizeof(QuantizedType)) == 0;
}

FVerseReplicatedInputEntryNetSerializer::FNetSerializerRegistryDelegates::~FNetSerializerRegistryDelegates()
{
	UE_NET_UNREGISTER_NETSERIALIZER_INFO(NAME_VerseReplicatedInputEntry);
}

void FVerseReplicatedInputEntryNetSerializer::FNetSerializerRegistryDelegates::OnPreFreezeNetSerializerRegistry()
{
	UE_NET_REGISTER_NETSERIALIZER_INFO(NAME_VerseReplicatedInputEntry);
}

}
