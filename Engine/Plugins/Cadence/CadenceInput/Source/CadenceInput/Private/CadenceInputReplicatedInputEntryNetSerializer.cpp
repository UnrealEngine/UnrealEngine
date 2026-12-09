// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceInputReplicatedInputEntryNetSerializer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CadenceInputReplicatedInputEntryNetSerializer)

#include "CadenceInputReplicatedInputEntry.h"
#include "CadenceInputReplicatedInputEntryEncoding.h"
#include "Iris/ReplicationState/PropertyNetSerializerInfoRegistry.h"
#include "Iris/Serialization/NetBitStreamReader.h"
#include "Iris/Serialization/NetBitStreamUtil.h"
#include "Iris/Serialization/NetBitStreamWriter.h"
#include "Iris/Serialization/NetSerializerDelegates.h"

namespace UE::Net
{

/**
 * Iris NetSerializer for FVerseReplicatedInputEntry. Every field reaches the receiver exactly as FVerseReplicatedInputEntry::NetSerialize delivers it:
 * every field without loss (CadenceInputReplicatedInputEntryEncoding.h), ForwardFlags in two bits.
 */
struct FVerseReplicatedInputEntryNetSerializer
{
	static const uint32 Version = 2;

	struct FQuantizedData
	{
		uint64 SendIndex;
		// Each component's double bits, 0 for a zero of either sign.
		uint64 InputValue[3];
		int32 ServerFrame;
		// ElapsedTime's float bits, 0 for zero.
		uint32 ElapsedTimeBits;
		uint8 TriggerEvent;
		uint8 ForwardFlags;
		uint8 ServerFrameFraction;
		uint8 Padding[5];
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
	static void WriteBits64(FNetBitStreamWriter& Writer, uint64 Value)
	{
		Writer.WriteBits(static_cast<uint32>(Value), 32U);
		Writer.WriteBits(static_cast<uint32>(Value >> 32U), 32U);
	}

	static uint64 ReadBits64(FNetBitStreamReader& Reader)
	{
		uint64 Value = Reader.ReadBits(32U);
		Value |= static_cast<uint64>(Reader.ReadBits(32U)) << 32U;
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
	using namespace UE::CadenceInput::Private;

	const QuantizedType& Value = *reinterpret_cast<const QuantizedType*>(Args.Source);
	FNetBitStreamWriter* Writer = Context.GetBitStreamWriter();

	for (const uint64 ComponentBits : Value.InputValue)
	{
		Writer->WriteBits(ComponentBits != 0U ? 1U : 0U, 1U);
		if (ComponentBits == 0U)
		{
			continue;
		}
		double Component = 0.0;
		FMemory::Memcpy(&Component, &ComponentBits, sizeof(double));
		int32 Steps = 0;
		const bool bOnGrid = GetValueGridSteps(Component, Steps);
		Writer->WriteBits(bOnGrid ? 1U : 0U, 1U);
		if (bOnGrid)
		{
			Writer->WriteBits(static_cast<uint32>(Steps + ValueGridBias), ValueGridBits);
			continue;
		}
		const bool bFloatExact = IsFloatExact(Component);
		Writer->WriteBits(bFloatExact ? 1U : 0U, 1U);
		if (bFloatExact)
		{
			const float AsFloat = static_cast<float>(Component);
			uint32 FloatBits = 0U;
			FMemory::Memcpy(&FloatBits, &AsFloat, sizeof(float));
			Writer->WriteBits(FloatBits, 32U);
		}
		else
		{
			WriteBits64(*Writer, ComponentBits);
		}
	}

	Writer->WriteBits(Value.ElapsedTimeBits != 0U ? 1U : 0U, 1U);
	if (Value.ElapsedTimeBits != 0U)
	{
		float ElapsedTime = 0.0f;
		FMemory::Memcpy(&ElapsedTime, &Value.ElapsedTimeBits, sizeof(float));
		uint32 ElapsedSteps = 0U;
		const bool bElapsedOnGrid = GetElapsedGridSteps(ElapsedTime, ElapsedSteps);
		Writer->WriteBits(bElapsedOnGrid ? 1U : 0U, 1U);
		if (bElapsedOnGrid)
		{
			WritePackedUint32(Writer, ElapsedSteps);
		}
		else
		{
			Writer->WriteBits(Value.ElapsedTimeBits, 32U);
		}
	}

	const uint32 TriggerEventIndex = GetTriggerEventIndex(Value.TriggerEvent);
	Writer->WriteBits(TriggerEventIndex, TriggerEventIndexBits);
	if (TriggerEventIndex == TriggerEventEscapeIndex)
	{
		Writer->WriteBits(Value.TriggerEvent, 8U);
	}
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
	using namespace UE::CadenceInput::Private;

	FNetBitStreamReader* Reader = Context.GetBitStreamReader();

	QuantizedType TempValue = {};
	for (uint64& ComponentBits : TempValue.InputValue)
	{
		if (Reader->ReadBits(1U) == 0U)
		{
			continue;
		}
		if (Reader->ReadBits(1U) != 0U)
		{
			const double Component = GetValueFromGridSteps(static_cast<int32>(Reader->ReadBits(ValueGridBits)) - ValueGridBias);
			FMemory::Memcpy(&ComponentBits, &Component, sizeof(double));
		}
		else if (Reader->ReadBits(1U) != 0U)
		{
			const uint32 FloatBits = Reader->ReadBits(32U);
			float AsFloat = 0.0f;
			FMemory::Memcpy(&AsFloat, &FloatBits, sizeof(float));
			const double Component = AsFloat;
			FMemory::Memcpy(&ComponentBits, &Component, sizeof(double));
		}
		else
		{
			ComponentBits = ReadBits64(*Reader);
		}
	}

	if (Reader->ReadBits(1U) != 0U)
	{
		if (Reader->ReadBits(1U) != 0U)
		{
			const float ElapsedTime = GetElapsedFromGridSteps(ReadPackedUint32(Reader));
			FMemory::Memcpy(&TempValue.ElapsedTimeBits, &ElapsedTime, sizeof(float));
		}
		else
		{
			TempValue.ElapsedTimeBits = Reader->ReadBits(32U);
		}
	}
	const uint32 TriggerEventIndex = Reader->ReadBits(TriggerEventIndexBits);
	TempValue.TriggerEvent = TriggerEventIndex == TriggerEventEscapeIndex ? static_cast<uint8>(Reader->ReadBits(8U)) : GetTriggerEventFromIndex(TriggerEventIndex);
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
	using namespace UE::CadenceInput::Private;

	const SourceType& Source = *reinterpret_cast<const SourceType*>(Args.Source);

	QuantizedType TempValue = {};

	FVector InputValue = Source.InputValue;
	if (InputValue.ContainsNaN())
	{
		logOrEnsureNanError(TEXT("%s"), TEXT("FVerseReplicatedInputEntryNetSerializer: InputValue isn't finite. Clearing for safety."));
		InputValue = FVector::ZeroVector;
	}
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const double Component = InputValue[Axis];
		if (Component != 0.0)
		{
			FMemory::Memcpy(&TempValue.InputValue[Axis], &Component, sizeof(double));
		}
	}

	const float ElapsedTime = SanitizeElapsedTime(Source.ElapsedTime);
	if (ElapsedTime != 0.0f)
	{
		FMemory::Memcpy(&TempValue.ElapsedTimeBits, &ElapsedTime, sizeof(float));
	}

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
	using namespace UE::CadenceInput::Private;

	const QuantizedType& Source = *reinterpret_cast<const QuantizedType*>(Args.Source);
	SourceType& Target = *reinterpret_cast<SourceType*>(Args.Target);

	FVector InputValue;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		FMemory::Memcpy(&InputValue[Axis], &Source.InputValue[Axis], sizeof(double));
	}
	if (InputValue.ContainsNaN())
	{
		logOrEnsureNanError(TEXT("%s"), TEXT("FVerseReplicatedInputEntryNetSerializer: received InputValue isn't finite. Clearing for safety."));
		InputValue = FVector::ZeroVector;
	}
	Target.InputValue = InputValue;

	float ElapsedTime = 0.0f;
	FMemory::Memcpy(&ElapsedTime, &Source.ElapsedTimeBits, sizeof(float));
	Target.ElapsedTime = SanitizeElapsedTime(ElapsedTime);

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
