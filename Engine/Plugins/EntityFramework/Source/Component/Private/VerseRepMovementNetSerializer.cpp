// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseRepMovementNetSerializer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseRepMovementNetSerializer)

#include "Iris/ReplicationState/PropertyNetSerializerInfoRegistry.h"
#include "Iris/Serialization/BitPacking.h"
#include "Iris/Serialization/NetBitStreamReader.h"
#include "Iris/Serialization/NetBitStreamUtil.h"
#include "Iris/Serialization/NetBitStreamWriter.h"
#include "Iris/Serialization/NetSerializerDelegates.h"
#include "Iris/Serialization/PackedVectorNetSerializers.h"
#include "Iris/Serialization/RotatorNetSerializers.h"
#include "Net/Core/Trace/NetTrace.h"
#include "PhysicsReplicationEntityComponent.h"
#include "SpatialMath/Vector3.h"

namespace UE::Net
{

struct FVerseRepMovementNetSerializer
{
	static const uint32 Version = 0;
	static constexpr bool bUseDefaultDelta = false;

	// Simplified quantized data - only the 8 fields that FillRepMovement actually sets.
	// Quantization is hardcoded to RoundTwoDecimals for vectors, ShortComponents for rotation.
	struct FQuantizedData
	{
		uint64 AngularVelocity[4];
		uint64 LinearVelocity[4];
		uint64 Location[4];
		uint16 Rotation[4];
		int32 ServerFrame;

		uint16 Flags : 2;       // Flag_SimulatedPhysicSleep, Flag_RepPhysics
		uint16 TeleportSeq : 3;

		// If anything above this is changed we must update the padding.
		uint16 Padding : 11;
		uint16 PaddingExtra[3];
	};

	typedef verse::VerseRepMovement SourceType;
	typedef FQuantizedData QuantizedType;
	typedef FVerseRepMovementNetSerializerConfig ConfigType;

	inline static const ConfigType DefaultConfig;

	static void Serialize(FNetSerializationContext&, const FNetSerializeArgs&);
	static void Deserialize(FNetSerializationContext&, const FNetDeserializeArgs&);

	static void SerializeDelta(FNetSerializationContext&, const FNetSerializeDeltaArgs&);
	static void DeserializeDelta(FNetSerializationContext&, const FNetDeserializeDeltaArgs&);

	static void Quantize(FNetSerializationContext&, const FNetQuantizeArgs&);
	static void Dequantize(FNetSerializationContext&, const FNetDequantizeArgs&);

	static bool IsEqual(FNetSerializationContext&, const FNetIsEqualArgs&);
	static bool Validate(FNetSerializationContext&, const FNetValidateArgs&);

private:
	enum EFlags : uint32
	{
		Flag_SimulatedPhysicSleep = 1<<0,
		Flag_RepPhysics = 1<<1,
	};

	// Hardcoded to RoundTwoDecimals (index 2) and ShortComponents (index 1)
	inline static const FVectorNetQuantize100NetSerializerConfig Quantize100SerializerConfig;
	inline static const FRotatorAsShortNetSerializerConfig RotatorAsShortSerializerConfig;

	inline static const FNetSerializer* VectorSerializer = nullptr;
	inline static const FNetSerializerConfig* VectorSerializerConfig = &Quantize100SerializerConfig;
	inline static const FNetSerializer* RotatorSerializer = nullptr;
	inline static const FNetSerializerConfig* RotatorSerializerConfig = &RotatorAsShortSerializerConfig;

	static constexpr SIZE_T DeltaBitCountTableEntryCount = 3;
	static constexpr uint8 DeltaBitCountTable[] = {0, 4, 14};

	class FNetSerializerRegistryDelegates final : private UE::Net::FNetSerializerRegistryDelegates
	{
	public:
		virtual ~FNetSerializerRegistryDelegates();
	private:
		virtual void OnPreFreezeNetSerializerRegistry() override;
		void InitNetSerializer();

		inline static const FName VerseRepMovementNetSerializerName = FName("VerseRepMovement");
		UE_NET_IMPLEMENT_NAMED_STRUCT_NETSERIALIZER_INFO(VerseRepMovementNetSerializerName, FVerseRepMovementNetSerializer);
	};

	inline static FVerseRepMovementNetSerializer::FNetSerializerRegistryDelegates NetSerializerRegistryDelegates;
};

UE_NET_IMPLEMENT_SERIALIZER(FVerseRepMovementNetSerializer);

// ---- Serialize (full state, no delta) ----
void FVerseRepMovementNetSerializer::Serialize(FNetSerializationContext& Context, const FNetSerializeArgs& Args)
{
	const QuantizedType& Value = *reinterpret_cast<const QuantizedType*>(Args.Source);
	FNetBitStreamWriter* Writer = Context.GetBitStreamWriter();

	// Flags (2 bits)
	Writer->WriteBits(Value.Flags, 2U);

	// Teleport sequence
	if (Value.Flags & Flag_RepPhysics)
	{
		UE_NET_TRACE_SCOPE(TeleportSeq, *Writer, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		Writer->WriteBits(Value.TeleportSeq, 3U);
	}

	// AngularVelocity (only if replicating physics)
	if (Value.Flags & Flag_RepPhysics)
	{
		UE_NET_TRACE_SCOPE(AngularVelocity, *Writer, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetSerializeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&Value.AngularVelocity[0]);
		VectorSerializer->Serialize(Context, MemberArgs);
	}

	// LinearVelocity
	{
		UE_NET_TRACE_SCOPE(LinearVelocity, *Writer, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetSerializeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&Value.LinearVelocity[0]);
		VectorSerializer->Serialize(Context, MemberArgs);
	}

	// Location
	{
		UE_NET_TRACE_SCOPE(Location, *Writer, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetSerializeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&Value.Location[0]);
		VectorSerializer->Serialize(Context, MemberArgs);
	}

	// Rotation
	{
		UE_NET_TRACE_SCOPE(Rotation, *Writer, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetSerializeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(RotatorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&Value.Rotation[0]);
		RotatorSerializer->Serialize(Context, MemberArgs);
	}

	// ServerFrame (packed int32, always present)
	WritePackedInt32(Writer, Value.ServerFrame);
}

// ---- Deserialize (full state, no delta) ----
void FVerseRepMovementNetSerializer::Deserialize(FNetSerializationContext& Context, const FNetDeserializeArgs& Args)
{
	QuantizedType TempValue = {};
	FNetBitStreamReader* Reader = Context.GetBitStreamReader();

	TempValue.Flags = Reader->ReadBits(2U);

	// Teleport sequence
	if (TempValue.Flags & Flag_RepPhysics)
	{
		UE_NET_TRACE_SCOPE(TeleportSeq, *Reader, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		TempValue.TeleportSeq = Reader->ReadBits(3U);
	}

	// AngularVelocity
	if (TempValue.Flags & Flag_RepPhysics)
	{
		UE_NET_TRACE_SCOPE(AngularVelocity, *Reader, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetDeserializeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Target = NetSerializerValuePointer(&TempValue.AngularVelocity[0]);
		VectorSerializer->Deserialize(Context, MemberArgs);
	}

	// LinearVelocity
	{
		UE_NET_TRACE_SCOPE(LinearVelocity, *Reader, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetDeserializeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Target = NetSerializerValuePointer(&TempValue.LinearVelocity[0]);
		VectorSerializer->Deserialize(Context, MemberArgs);
	}

	// Location
	{
		UE_NET_TRACE_SCOPE(Location, *Reader, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetDeserializeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Target = NetSerializerValuePointer(&TempValue.Location[0]);
		VectorSerializer->Deserialize(Context, MemberArgs);
	}

	// Rotation
	{
		UE_NET_TRACE_SCOPE(Rotation, *Reader, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetDeserializeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(RotatorSerializerConfig);
		MemberArgs.Target = NetSerializerValuePointer(&TempValue.Rotation[0]);
		RotatorSerializer->Deserialize(Context, MemberArgs);
	}

	// ServerFrame
	TempValue.ServerFrame = ReadPackedInt32(Reader);

	QuantizedType& Target = *reinterpret_cast<QuantizedType*>(Args.Target);
	Target = TempValue;
}

// ---- SerializeDelta ----
void FVerseRepMovementNetSerializer::SerializeDelta(FNetSerializationContext& Context, const FNetSerializeDeltaArgs& Args)
{
	const QuantizedType& Value = *reinterpret_cast<const QuantizedType*>(Args.Source);
	const QuantizedType& PrevValue = *reinterpret_cast<const QuantizedType*>(Args.Prev);
	FNetBitStreamWriter* Writer = Context.GetBitStreamWriter();

	// Flags (2 bits)
	Writer->WriteBits(Value.Flags, 2U);

	// Teleport sequence
	if (Value.Flags & Flag_RepPhysics)
	{
		UE_NET_TRACE_SCOPE(TeleportSeq, *Writer, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		Writer->WriteBits(Value.TeleportSeq, 3U);
	}

	// AngularVelocity
	if (Value.Flags & Flag_RepPhysics)
	{
		UE_NET_TRACE_SCOPE(AngularVelocity, *Writer, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetSerializeDeltaArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&Value.AngularVelocity[0]);
		MemberArgs.Prev = NetSerializerValuePointer(&PrevValue.AngularVelocity[0]);

		if (PrevValue.Flags & Flag_RepPhysics)
		{
			VectorSerializer->SerializeDelta(Context, MemberArgs);
		}
		else
		{
			VectorSerializer->Serialize(Context, MemberArgs);
		}
	}

	// LinearVelocity
	{
		UE_NET_TRACE_SCOPE(LinearVelocity, *Writer, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetSerializeDeltaArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&Value.LinearVelocity[0]);
		MemberArgs.Prev = NetSerializerValuePointer(&PrevValue.LinearVelocity[0]);
		VectorSerializer->SerializeDelta(Context, MemberArgs);
	}

	// Location
	{
		UE_NET_TRACE_SCOPE(Location, *Writer, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetSerializeDeltaArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&Value.Location[0]);
		MemberArgs.Prev = NetSerializerValuePointer(&PrevValue.Location[0]);
		VectorSerializer->SerializeDelta(Context, MemberArgs);
	}

	// Rotation
	{
		UE_NET_TRACE_SCOPE(Rotation, *Writer, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetSerializeDeltaArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(RotatorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&Value.Rotation[0]);
		MemberArgs.Prev = NetSerializerValuePointer(&PrevValue.Rotation[0]);
		RotatorSerializer->SerializeDelta(Context, MemberArgs);
	}

	// ServerFrame delta
	{
		const bool bServerFrameChanged = (Value.ServerFrame != PrevValue.ServerFrame);
		if (Writer->WriteBool(bServerFrameChanged))
		{
			SerializeIntDelta(*Writer, Value.ServerFrame, PrevValue.ServerFrame, DeltaBitCountTable, DeltaBitCountTableEntryCount, 32U);
		}
	}
}

// ---- DeserializeDelta ----
void FVerseRepMovementNetSerializer::DeserializeDelta(FNetSerializationContext& Context, const FNetDeserializeDeltaArgs& Args)
{
	const QuantizedType& PrevValue = *reinterpret_cast<const QuantizedType*>(Args.Prev);
	FNetBitStreamReader* Reader = Context.GetBitStreamReader();

	QuantizedType TempValue = {};
	TempValue.Flags = Reader->ReadBits(2U);

	// Teleport sequence
	if (TempValue.Flags & Flag_RepPhysics)
	{
		UE_NET_TRACE_SCOPE(TeleportSeq, *Reader, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		TempValue.TeleportSeq = Reader->ReadBits(3U);
	}

	// AngularVelocity
	if (TempValue.Flags & Flag_RepPhysics)
	{
		UE_NET_TRACE_SCOPE(AngularVelocity, *Reader, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetDeserializeDeltaArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Target = NetSerializerValuePointer(&TempValue.AngularVelocity[0]);
		MemberArgs.Prev = NetSerializerValuePointer(&PrevValue.AngularVelocity[0]);

		if (PrevValue.Flags & Flag_RepPhysics)
		{
			VectorSerializer->DeserializeDelta(Context, MemberArgs);
		}
		else
		{
			VectorSerializer->Deserialize(Context, MemberArgs);
		}
	}

	// LinearVelocity
	{
		UE_NET_TRACE_SCOPE(LinearVelocity, *Reader, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetDeserializeDeltaArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Target = NetSerializerValuePointer(&TempValue.LinearVelocity[0]);
		MemberArgs.Prev = NetSerializerValuePointer(&PrevValue.LinearVelocity[0]);
		VectorSerializer->DeserializeDelta(Context, MemberArgs);
	}

	// Location
	{
		UE_NET_TRACE_SCOPE(Location, *Reader, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetDeserializeDeltaArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Target = NetSerializerValuePointer(&TempValue.Location[0]);
		MemberArgs.Prev = NetSerializerValuePointer(&PrevValue.Location[0]);
		VectorSerializer->DeserializeDelta(Context, MemberArgs);
	}

	// Rotation
	{
		UE_NET_TRACE_SCOPE(Rotation, *Reader, Context.GetTraceCollector(), ENetTraceVerbosity::Verbose);
		FNetDeserializeDeltaArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(RotatorSerializerConfig);
		MemberArgs.Target = NetSerializerValuePointer(&TempValue.Rotation[0]);
		MemberArgs.Prev = NetSerializerValuePointer(&PrevValue.Rotation[0]);
		RotatorSerializer->DeserializeDelta(Context, MemberArgs);
	}

	// ServerFrame delta
	if (Reader->ReadBool())
	{
		DeserializeIntDelta(*Reader, TempValue.ServerFrame, PrevValue.ServerFrame, DeltaBitCountTable, DeltaBitCountTableEntryCount, 32U);
	}
	else
	{
		TempValue.ServerFrame = PrevValue.ServerFrame;
	}

	QuantizedType& Target = *reinterpret_cast<QuantizedType*>(Args.Target);
	Target = TempValue;
}

// ---- Quantize ----
// Converts verse::VerseRepMovement (FVVector3/FVRotation with doubles) → FQuantizedData (packed vectors/compressed rotator)
void FVerseRepMovementNetSerializer::Quantize(FNetSerializationContext& Context, const FNetQuantizeArgs& Args)
{
	const SourceType& Source = *reinterpret_cast<const SourceType*>(Args.Source);

	QuantizedType TempValue = {};
	TempValue.Flags = (Source.bSimulatedPhysicSleep ? Flag_SimulatedPhysicSleep : 0U)
	                | (Source.bRepPhysics ? Flag_RepPhysics : 0U);
	TempValue.ServerFrame = static_cast<int32>(Source.ServerFrame);
	TempValue.TeleportSeq = static_cast<uint16>(Source.TeleportSeq & 0x07); // 3bit-mask

	// Convert FVVector3 (Verse coordinate space, doubles) → FVector (UE coordinate space) for quantization
	// AngularVelocity
	if (TempValue.Flags & Flag_RepPhysics)
	{
		FVector AngVelUE = VerseSpatialMath::ToAxisFVector(Source.AngularVelocity);
		FNetQuantizeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&AngVelUE);
		MemberArgs.Target = NetSerializerValuePointer(&TempValue.AngularVelocity[0]);
		VectorSerializer->Quantize(Context, MemberArgs);
	}

	// LinearVelocity
	{
		FVector LinVelUE = VerseSpatialMath::ToFVector(Source.LinearVelocity);
		FNetQuantizeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&LinVelUE);
		MemberArgs.Target = NetSerializerValuePointer(&TempValue.LinearVelocity[0]);
		VectorSerializer->Quantize(Context, MemberArgs);
	}

	// Location
	{
		FVector LocationUE = VerseSpatialMath::ToFVector(Source.Location);
		FNetQuantizeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&LocationUE);
		MemberArgs.Target = NetSerializerValuePointer(&TempValue.Location[0]);
		VectorSerializer->Quantize(Context, MemberArgs);
	}

	// Rotation: FVRotation (FQuat) → FRotator → compress
	{
		FRotator RotatorUE = Source.Rotation.Quaternion.Rotator();
		FNetQuantizeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(RotatorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&RotatorUE);
		MemberArgs.Target = NetSerializerValuePointer(&TempValue.Rotation[0]);
		RotatorSerializer->Quantize(Context, MemberArgs);
	}

	QuantizedType& Target = *reinterpret_cast<QuantizedType*>(Args.Target);
	Target = TempValue;
}

// ---- Dequantize ----
// Converts FQuantizedData → verse::VerseRepMovement
void FVerseRepMovementNetSerializer::Dequantize(FNetSerializationContext& Context, const FNetDequantizeArgs& Args)
{
	const QuantizedType& Source = *reinterpret_cast<const QuantizedType*>(Args.Source);
	SourceType& Target = *reinterpret_cast<SourceType*>(Args.Target);

	Target.bSimulatedPhysicSleep = (Source.Flags & Flag_SimulatedPhysicSleep) != 0;
	Target.bRepPhysics = (Source.Flags & Flag_RepPhysics) != 0;
	Target.ServerFrame = Source.ServerFrame;
	Target.TeleportSeq = static_cast<int64>(Source.TeleportSeq);

	// Restore hardcoded defaults for fields not on the wire
	Target.bRepAcceleration = false;
	Target.Acceleration = FVVector3{0, 0, 0};
	Target.ServerPhysicsHandle = 0;
	Target.LocationQuantizationLevel = Evector_quantization::RoundTwoDecimals;
	Target.VelocityQuantizationLevel = Evector_quantization::RoundTwoDecimals;
	Target.RotationQuantizationLevel = Erotator_quantization::ShortComponents;

	// AngularVelocity
	if (Source.Flags & Flag_RepPhysics)
	{
		FVector AngVelUE;
		FNetDequantizeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&Source.AngularVelocity[0]);
		MemberArgs.Target = NetSerializerValuePointer(&AngVelUE);
		VectorSerializer->Dequantize(Context, MemberArgs);
		Target.AngularVelocity = VerseSpatialMath::FromAxisFVector(AngVelUE);
	}
	else
	{
		Target.AngularVelocity = FVVector3{ 0, 0, 0 };
	}

	// LinearVelocity
	{
		FVector LinVelUE;
		FNetDequantizeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&Source.LinearVelocity[0]);
		MemberArgs.Target = NetSerializerValuePointer(&LinVelUE);
		VectorSerializer->Dequantize(Context, MemberArgs);
		Target.LinearVelocity = VerseSpatialMath::FromFVector(LinVelUE);
	}

	// Location
	{
		FVector LocationUE;
		FNetDequantizeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(VectorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&Source.Location[0]);
		MemberArgs.Target = NetSerializerValuePointer(&LocationUE);
		VectorSerializer->Dequantize(Context, MemberArgs);
		Target.Location = VerseSpatialMath::FromFVector(LocationUE);
	}

	// Rotation
	{
		FRotator RotatorUE;
		FNetDequantizeArgs MemberArgs = Args;
		MemberArgs.NetSerializerConfig = NetSerializerConfigParam(RotatorSerializerConfig);
		MemberArgs.Source = NetSerializerValuePointer(&Source.Rotation[0]);
		MemberArgs.Target = NetSerializerValuePointer(&RotatorUE);
		RotatorSerializer->Dequantize(Context, MemberArgs);
		Target.Rotation = FVRotation{RotatorUE.Quaternion()};
	}
}

// ---- IsEqual ----
bool FVerseRepMovementNetSerializer::IsEqual(FNetSerializationContext& Context, const FNetIsEqualArgs& Args)
{
	if (Args.bStateIsQuantized)
	{
		const QuantizedType& Value0 = *reinterpret_cast<const QuantizedType*>(Args.Source0);
		const QuantizedType& Value1 = *reinterpret_cast<const QuantizedType*>(Args.Source1);
		return FPlatformMemory::Memcmp(&Value0, &Value1, sizeof(QuantizedType)) == 0;
	}
	else
	{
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
}

// ---- Validate ----
bool FVerseRepMovementNetSerializer::Validate(FNetSerializationContext& Context, const FNetValidateArgs& Args)
{
	const SourceType& Value = *reinterpret_cast<const SourceType*>(Args.Source);

	auto ContainsNaN = [](const FVVector3& V) { return FMath::IsNaN(V.Forward) || FMath::IsNaN(V.Left) || FMath::IsNaN(V.Up); };

	if (ContainsNaN(Value.Location) || ContainsNaN(Value.LinearVelocity))
	{
		return false;
	}

	if (Value.bRepPhysics && ContainsNaN(Value.AngularVelocity))
	{
		return false;
	}

	if (Value.Rotation.Quaternion.ContainsNaN())
	{
		return false;
	}

	return true;
}

// ---- Registration ----
FVerseRepMovementNetSerializer::FNetSerializerRegistryDelegates::~FNetSerializerRegistryDelegates()
{
	UE_NET_UNREGISTER_NETSERIALIZER_INFO(VerseRepMovementNetSerializerName);
}

void FVerseRepMovementNetSerializer::FNetSerializerRegistryDelegates::OnPreFreezeNetSerializerRegistry()
{
	InitNetSerializer();
	UE_NET_REGISTER_NETSERIALIZER_INFO(VerseRepMovementNetSerializerName);
}

void FVerseRepMovementNetSerializer::FNetSerializerRegistryDelegates::InitNetSerializer()
{
	FVerseRepMovementNetSerializer::VectorSerializer = &UE_NET_GET_SERIALIZER(FVectorNetQuantize100NetSerializer);
	FVerseRepMovementNetSerializer::RotatorSerializer = &UE_NET_GET_SERIALIZER(FRotatorAsShortNetSerializer);
}

} // namespace UE::Net
