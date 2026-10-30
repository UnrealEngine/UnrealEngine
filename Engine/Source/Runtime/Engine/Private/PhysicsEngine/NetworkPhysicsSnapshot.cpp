// Copyright Epic Games, Inc. All Rights Reserved.

#include "Physics/NetworkPhysicsSnapshot.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NetworkPhysicsSnapshot)

#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Iris/Serialization/NetErrorContext.h"
#include "Engine/World.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "Iris/ReplicationState/PropertyNetSerializerInfoRegistry.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/Serialization/NetBitStreamReader.h"
#include "Iris/Serialization/NetBitStreamUtil.h"
#include "Iris/Serialization/NetBitStreamWriter.h"
#include "Iris/Serialization/NetSerializationContext.h"
#include "Iris/Serialization/NetSerializerDelegates.h"
#include "Misc/Crc.h"
#include "Misc/ScopeLock.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "Net/UnrealNetwork.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "Physics/NetworkPhysicsSnapshotCodec.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "PBDRigidsSolver.h"
#include "UObject/CoreNet.h"
#include "UObject/ObjectKey.h"

DEFINE_LOG_CATEGORY_STATIC(LogNetworkPhysicsSnapshot, Log, All);
CSV_DEFINE_CATEGORY(NetworkPhysicsSnapshot, true);

namespace UE::NetworkPhysics::SnapshotCVars
{
	static bool bEnable = false;
	static FAutoConsoleVariableRef CVarEnable(TEXT("np2.Snapshot.Enable"), bEnable,
		TEXT("Server: replicate the state, movement and inputs of every legacy network physics component in one delta compressed snapshot per world."));
}

namespace UE::NetworkPhysics
{
	namespace Private
	{
		struct FSnapshotTypeEntry
		{
			TUniquePtr<FNetworkPhysicsDataHelper> StateHelper;
			TUniquePtr<FNetworkPhysicsDataHelper> InputHelper;
			TFunction<uint8(const UActorComponent*)> GetQuantizationType;
			bool bReplicateMovement = false;
		};

		// Written at module startup, read during serialization
		static TMap<uint32, FSnapshotTypeEntry>& GetSnapshotTypeRegistry()
		{
			static TMap<uint32, FSnapshotTypeEntry> Registry;
			return Registry;
		}

		static const FSnapshotTypeEntry* FindSnapshotType(const uint32 TypeId)
		{
			return GetSnapshotTypeRegistry().Find(TypeId);
		}

		// Shared records are serialized from the Iris send threads and from the game thread
		static FCriticalSection SnapshotSerializationLock;

		static int64 Quantize100(const double Value)
		{
			// 10^12 is 10^10 uu. The bound keeps the location prediction and every residual far below 2^63.
			constexpr double MaxQuantized = 1.0e12;
			const double Scaled = Value * 100.0;
			return FMath::IsFinite(Scaled) ? static_cast<int64>(FMath::RoundToDouble(FMath::Clamp(Scaled, -MaxQuantized, MaxQuantized))) : 0;
		}

		/** A residual: one bit when zero, else a sign, a 6-bit length and the magnitude */
		static void SerializeResidual(FArchive& Ar, int64& Value, const int64 Predicted)
		{
			uint64 Magnitude = 0;
			bool bIsNegative = false;
			if (Ar.IsSaving())
			{
				// Unsigned arithmetic, so that the wrap is defined
				const int64 Residual = static_cast<int64>(static_cast<uint64>(Value) - static_cast<uint64>(Predicted));
				bIsNegative = Residual < 0;
				Magnitude = bIsNegative ? static_cast<uint64>(-Residual) : static_cast<uint64>(Residual);
			}
			bool bIsZero = Magnitude == 0;
			Ar.SerializeBits(&bIsZero, 1);
			if (!bIsZero)
			{
				Ar.SerializeBits(&bIsNegative, 1);
				uint32 NumBits = Ar.IsSaving() ? static_cast<uint32>(FMath::FloorLog2_64(Magnitude) + 1) : 0;
				Ar.SerializeBits(&NumBits, 6);
				if (NumBits == 0)
				{
					// A nonzero magnitude has at least 1 bit, so 0 is a corrupt stream
					Ar.SetError();
					return;
				}
				// The top bit is always set, so it is not sent
				uint64 LowBits = Magnitude & ((uint64(1) << (NumBits - 1)) - 1);
				for (uint32 Offset = 0; Offset < NumBits - 1; Offset += 32)
				{
					uint32 Chunk = static_cast<uint32>(LowBits >> Offset);
					Ar.SerializeBits(&Chunk, FMath::Min<uint32>(32, NumBits - 1 - Offset));
					if (Ar.IsLoading())
					{
						LowBits |= static_cast<uint64>(Chunk) << Offset;
					}
				}
				Magnitude = LowBits | (uint64(1) << (NumBits - 1));
			}
			if (Ar.IsLoading())
			{
				const uint64 Residual = bIsZero ? 0 : (bIsNegative ? (~Magnitude + 1) : Magnitude);
				Value = static_cast<int64>(static_cast<uint64>(Predicted) + Residual);
			}
		}

		/** The location is predicted from the base location and velocity, the other fields from the base values */
		static void SerializeMovement(FArchive& Ar, FSnapshotMovement& Movement, const FSnapshotMovement* Base, const uint32 PhysicsStepsPerSecond)
		{
			Ar.SerializeBits(&Movement.bRepPhysics, 1);
			Ar.SerializeBits(&Movement.bSimulatedPhysicSleep, 1);
			Ar.SerializeBits(&Movement.bRepAcceleration, 1);
			uint32 TeleportSeq = Movement.TeleportSeq & 7;
			Ar.SerializeBits(&TeleportSeq, 3);
			Movement.TeleportSeq = static_cast<uint8>(TeleportSeq & 7);
			SerializeResidual(Ar, Movement.ServerFrame, Base ? Base->ServerFrame : 0);
			SerializeResidual(Ar, Movement.ServerPhysicsHandle, Base ? Base->ServerPhysicsHandle : INDEX_NONE);
			// Clamped on both ends, so the prediction stays the same and the multiply below cannot overflow
			constexpr int64 MaxFrameDelta = 1 << 16;
			const int64 FrameDelta = Base ? FMath::Clamp<int64>(Movement.ServerFrame - Base->ServerFrame, -MaxFrameDelta, MaxFrameDelta) : 0;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				// Without a physics step rate the location is predicted as the base location
				const int64 Travel = (Base && PhysicsStepsPerSecond > 0) ? (Base->LinearVelocity[Axis] * FrameDelta) / static_cast<int64>(PhysicsStepsPerSecond) : 0;
				const int64 PredictedLocation = Base ? Base->Location[Axis] + Travel : 0;
				SerializeResidual(Ar, Movement.Location[Axis], PredictedLocation);
			}
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				SerializeResidual(Ar, Movement.LinearVelocity[Axis], Base ? Base->LinearVelocity[Axis] : 0);
			}
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				SerializeResidual(Ar, Movement.AngularVelocity[Axis], Base ? Base->AngularVelocity[Axis] : 0);
			}
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				// Rotation axes wrap at 16 bits, so the residual is taken in that ring
				int64 Wrapped = Movement.Rotation[Axis];
				const int64 BaseRotation = Base ? Base->Rotation[Axis] : 0;
				if (Ar.IsSaving())
				{
					Wrapped = BaseRotation + static_cast<int16>(static_cast<uint16>(Movement.Rotation[Axis] - BaseRotation));
				}
				SerializeResidual(Ar, Wrapped, BaseRotation);
				if (Ar.IsLoading())
				{
					Movement.Rotation[Axis] = static_cast<uint16>(Wrapped);
				}
			}
			if (Movement.bRepAcceleration)
			{
				const bool bBaseHasAcceleration = Base && Base->bRepAcceleration;
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					SerializeResidual(Ar, Movement.Acceleration[Axis], bBaseHasAcceleration ? Base->Acceleration[Axis] : 0);
				}
			}
		}

		/** Extracts the latest entry of a history, for use as a delta source */
		static TUniquePtr<FNetworkPhysicsPayload> ExtractLatest(const FNetworkPhysicsDataHelper& Helper, Chaos::FBaseRewindHistory* History)
		{
			if (!History || !History->HasDataInHistory())
			{
				return nullptr;
			}
			TUniquePtr<FNetworkPhysicsPayload> Data = Helper.CreateUniqueData();
			if (!History->ExtractData(History->GetLatestFrame(), /*bResetSolver*/ false, static_cast<FNetworkPhysicsData*>(Data.Get()), /*bExactFrame*/ true))
			{
				return nullptr;
			}
			return Data;
		}

		/** Writes or reads one history. Its first entry deltas against DeltaSource, or the default data when null. */
		static void SerializeHistory(FArchive& Ar, TUniquePtr<Chaos::FBaseRewindHistory>& History, const FNetworkPhysicsDataHelper& Helper, FNetworkPhysicsPayload* DeltaSource)
		{
			TUniquePtr<Chaos::FBaseRewindHistory> Working = Ar.IsSaving() ? History->Clone() : Helper.CreateUniqueRewindHistory(1);
			FNetworkPhysicsData* DeltaSourceData = static_cast<FNetworkPhysicsData*>(DeltaSource);
			Working->NetSerialize(Ar, nullptr, [DeltaSourceData](void* Data, const int32 DataIndex)
				{
					if (DataIndex == 0)
					{
						// Always the delta path, so that no package map is needed: a null source means the default data
						FNetworkPhysicsData* NetData = static_cast<FNetworkPhysicsData*>(Data);
						NetData->DeltaSourceData = DeltaSourceData;
						NetData->bIsUsingDeltaSerialization = true;
					}
				});
			if (Ar.IsLoading())
			{
				// NetSerialize fills the entries in array order, but ExtractData finds an entry at frame modulo size
				TUniquePtr<Chaos::FBaseRewindHistory> Ring = Helper.CreateUniqueRewindHistory(Working->GetHistorySize());
				Working->CopyAllData(*Ring, /*bIncludeUnimportant*/ true, /*bIncludeImportant*/ true);
				History = MoveTemp(Ring);
			}
		}

		/**
		 * Writes or reads one record. Base is the record of the same slot in the baseline, or null for a full write.
		 * On load, Record.SlotIndex is already set.
		 */
		static bool SerializeRecord(FArchive& Ar, FSnapshotRecord& Record, FSnapshotRecord* Base, const bool bWriteInputs, const bool bBaseHasInputs, const uint32 PhysicsStepsPerSecond)
		{
			bool bSameType = Ar.IsSaving() && Base && Base->TypeId == Record.TypeId && Base->QuantizationType == Record.QuantizationType;
			Ar.SerializeBits(&bSameType, 1);
			if (bSameType && !Base)
			{
				// The reader's baseline has no record for this slot, for example after a failed read
				Ar.SetError();
				return false;
			}
			if (bSameType)
			{
				Record.TypeId = Base->TypeId;
				Record.QuantizationType = Base->QuantizationType;
			}
			else
			{
				Ar << Record.TypeId;
				Ar << Record.QuantizationType;
				Base = nullptr;
			}
			const FSnapshotTypeEntry* Type = FindSnapshotType(Record.TypeId);
			if (!Type)
			{
				UE_LOGF(LogNetworkPhysicsSnapshot, Warning, "Snapshot record for slot %u has the unregistered type %08x", Record.SlotIndex, Record.TypeId);
				Ar.SetError();
				return false;
			}

			// The histories that the writer serializes share their objects with the records, so the caches stay valid
			FScopedSnapshotCodec CodecScope(Record.QuantizationType, Ar.IsSaving() ? &Record.BitCache : nullptr, (Ar.IsSaving() && Base) ? &Base->BitCache : nullptr);

			bool bHasState = Ar.IsSaving() && Record.State.IsValid() && Record.State->HasDataInHistory();
			Ar.SerializeBits(&bHasState, 1);
			if (bHasState && !Type->StateHelper)
			{
				Ar.SetError();
				return false;
			}
			if (bHasState)
			{
				TUniquePtr<FNetworkPhysicsPayload> StateBase = Base ? ExtractLatest(*Type->StateHelper, Base->State.Get()) : nullptr;
				SerializeHistory(Ar, Record.State, *Type->StateHelper, StateBase.Get());
			}

			bool bHasMovement = Record.bHasMovement;
			Ar.SerializeBits(&bHasMovement, 1);
			Record.bHasMovement = bHasMovement;
			if (bHasMovement)
			{
				SerializeMovement(Ar, Record.Movement, (Base && Base->bHasMovement) ? &Base->Movement : nullptr, PhysicsStepsPerSecond);
			}

			bool bHasInputs = Ar.IsSaving() && bWriteInputs && Record.Inputs.IsValid() && Record.Inputs->HasDataInHistory();
			Ar.SerializeBits(&bHasInputs, 1);
			if (bHasInputs && !Type->InputHelper)
			{
				Ar.SetError();
				return false;
			}
			if (bHasInputs)
			{
				TUniquePtr<FNetworkPhysicsPayload> InputBase = (Base && bBaseHasInputs) ? ExtractLatest(*Type->InputHelper, Base->Inputs.Get()) : nullptr;
				SerializeHistory(Ar, Record.Inputs, *Type->InputHelper, InputBase.Get());
			}
			else if (Ar.IsLoading())
			{
				Record.Inputs.Reset();
			}
			return !Ar.IsError();
		}

		static FSnapshotRecord* FindRecord(FSnapshotPayload* Payload, const uint32 SlotIndex)
		{
			if (!Payload)
			{
				return nullptr;
			}
			return Payload->Records.FindByPredicate([SlotIndex](const FSnapshotRecord& Record) { return Record.SlotIndex == SlotIndex; });
		}

		/**
		 * Writes a snapshot for one connection, or reads one. Base is the acknowledged baseline, or null for a full write.
		 * The connection does not receive the inputs of the object it owns.
		 */
		static bool SerializeSnapshot(FArchive& Ar, FSnapshotPayload& Payload, FSnapshotPayload* Base, const uint32 ConnectionId)
		{
			bool bSameSlots = Ar.IsSaving() && Base && Base->Records.Num() == Payload.Records.Num();
			if (bSameSlots)
			{
				for (int32 Index = 0; Index < Payload.Records.Num(); ++Index)
				{
					bSameSlots &= Base->Records[Index].SlotIndex == Payload.Records[Index].SlotIndex;
				}
			}
			Ar.SerializeBits(&bSameSlots, 1);
			if (bSameSlots && !Base)
			{
				// A failed read leaves a baseline without a payload
				Ar.SetError();
				return false;
			}
			// The server's physics step rate, so that both ends predict the location with the same integers
			bool bSameStepRate = Ar.IsSaving() && Base && Base->PhysicsStepsPerSecond == Payload.PhysicsStepsPerSecond;
			Ar.SerializeBits(&bSameStepRate, 1);
			if (bSameStepRate && !Base)
			{
				Ar.SetError();
				return false;
			}
			if (bSameStepRate)
			{
				Payload.PhysicsStepsPerSecond = Base->PhysicsStepsPerSecond;
			}
			else
			{
				Ar.SerializeIntPacked(Payload.PhysicsStepsPerSecond);
			}
			uint32 NumRecords = Payload.Records.Num();
			if (bSameSlots)
			{
				NumRecords = Base->Records.Num();
			}
			else
			{
				Ar.SerializeIntPacked(NumRecords);
				if (NumRecords > ANetworkPhysicsSnapshotReplicator::MaxSlots)
				{
					Ar.SetError();
					return false;
				}
			}
			if (Ar.IsLoading())
			{
				Payload.Records.SetNum(NumRecords);
			}
			for (uint32 Index = 0; Index < NumRecords; ++Index)
			{
				FSnapshotRecord& Record = Payload.Records[Index];
				if (bSameSlots)
				{
					Record.SlotIndex = Base->Records[Index].SlotIndex;
				}
				else
				{
					Ar.SerializeIntPacked(Record.SlotIndex);
				}
				const bool bWriteInputs = Record.OwnerConnectionId == 0 || Record.OwnerConnectionId != ConnectionId;
				FSnapshotRecord* BaseRecord = FindRecord(Base, Record.SlotIndex);
				// After an owner change the server's base record has inputs that this connection never received.
				// On the client OwnerConnectionId is 0, and the base record has no inputs in that case.
				const bool bBaseHasInputs = BaseRecord && (BaseRecord->OwnerConnectionId == 0 || BaseRecord->OwnerConnectionId != ConnectionId);
				if (!SerializeRecord(Ar, Record, BaseRecord, bWriteInputs, bBaseHasInputs, Payload.PhysicsStepsPerSecond))
				{
					return false;
				}
			}
			return !Ar.IsError();
		}
	}

	void RegisterSnapshotDataType(const FString& StatesTypeName, const FString& InputsTypeName
		, TUniquePtr<FNetworkPhysicsDataHelper>&& StateHelper, TUniquePtr<FNetworkPhysicsDataHelper>&& InputHelper
		, TFunction<uint8(const UActorComponent*)>&& GetQuantizationType, const bool bReplicateMovement)
	{
		const uint32 TypeId = GetSnapshotTypeId(StatesTypeName, InputsTypeName);
		ensureMsgf(!Private::GetSnapshotTypeRegistry().Contains(TypeId), TEXT("Snapshot data type %s / %s is registered twice, or its type ID collides with another type"), *StatesTypeName, *InputsTypeName);
		Private::FSnapshotTypeEntry& Entry = Private::GetSnapshotTypeRegistry().FindOrAdd(TypeId);
		Entry.StateHelper = MoveTemp(StateHelper);
		Entry.InputHelper = MoveTemp(InputHelper);
		Entry.GetQuantizationType = MoveTemp(GetQuantizationType);
		Entry.bReplicateMovement = bReplicateMovement;
	}

	void UnregisterSnapshotDataType(const FString& StatesTypeName, const FString& InputsTypeName)
	{
		Private::GetSnapshotTypeRegistry().Remove(GetSnapshotTypeId(StatesTypeName, InputsTypeName));
	}

	uint32 GetSnapshotTypeId(const FString& StatesTypeName, const FString& InputsTypeName)
	{
		return FCrc::StrCrc32(*InputsTypeName, FCrc::StrCrc32(*StatesTypeName));
	}

	bool IsSnapshotDataTypeRegistered(const uint32 TypeId)
	{
		return Private::FindSnapshotType(TypeId) != nullptr;
	}

	bool IsSnapshotReplicatingMovement(const uint32 TypeId)
	{
		const Private::FSnapshotTypeEntry* Type = Private::FindSnapshotType(TypeId);
		return Type && Type->bReplicateMovement;
	}

	bool IsSnapshotEnabled()
	{
		return SnapshotCVars::bEnable;
	}

#if WITH_DEV_AUTOMATION_TESTS
	bool Private::SerializeSnapshotForTest(FArchive& Ar, FSnapshotPayload& Payload, FSnapshotPayload* Base, const uint32 ConnectionId)
	{
		FScopeLock Lock(&SnapshotSerializationLock);
		return SerializeSnapshot(Ar, Payload, Base, ConnectionId);
	}
#endif
}

namespace UE::Net
{
	struct FNetworkPhysicsSnapshotQuantized
	{
		UE::NetworkPhysics::FSnapshotPayload* Payload;
	};
}

template<> struct TIsPODType<UE::Net::FNetworkPhysicsSnapshotQuantized> { enum { Value = true }; };

namespace UE::Net
{
	/**
	 * The quantized state holds a reference to an immutable payload, so baselines share records instead of copying them.
	 * Serialize and SerializeDelta write per connection, because a connection does not receive the inputs of the object it owns.
	 */
	struct FNetworkPhysicsSnapshotNetSerializer
	{
		static constexpr uint32 Version = 0;
		static constexpr bool bHasDynamicState = true;
		static constexpr bool bHasConnectionSpecificSerialization = true;
		static constexpr bool bUseSerializerIsEqual = true;

		typedef FNetworkPhysicsSnapshot SourceType;
		typedef FNetworkPhysicsSnapshotQuantized QuantizedType;
		typedef FNetworkPhysicsSnapshotNetSerializerConfig ConfigType;

		inline static const ConfigType DefaultConfig;

		static void Serialize(FNetSerializationContext& Context, const FNetSerializeArgs& Args);
		static void Deserialize(FNetSerializationContext& Context, const FNetDeserializeArgs& Args);
		static void SerializeDelta(FNetSerializationContext& Context, const FNetSerializeDeltaArgs& Args);
		static void DeserializeDelta(FNetSerializationContext& Context, const FNetDeserializeDeltaArgs& Args);
		static void Quantize(FNetSerializationContext& Context, const FNetQuantizeArgs& Args);
		static void Dequantize(FNetSerializationContext& Context, const FNetDequantizeArgs& Args);
		static bool IsEqual(FNetSerializationContext& Context, const FNetIsEqualArgs& Args);
		static bool Validate(FNetSerializationContext& Context, const FNetValidateArgs& Args);
		static void CloneDynamicState(FNetSerializationContext& Context, const FNetCloneDynamicStateArgs& Args);
		static void FreeDynamicState(FNetSerializationContext& Context, const FNetFreeDynamicStateArgs& Args);

	private:
		static void Write(FNetSerializationContext& Context, const QuantizedType& Value, const QuantizedType* Prev);
		static void Read(FNetSerializationContext& Context, QuantizedType& Target, const QuantizedType* Prev);
		static void Assign(QuantizedType& Target, UE::NetworkPhysics::FSnapshotPayload* Payload);

		// The archive output is copied as one bit stream, after its length. The limit is half of the default Iris limit
		// for a split object, which is 4096 parts of 128 bytes.
		static constexpr uint32 MaxSnapshotBits = 256 * 1024 * 8;

		class FNetSerializerRegistryDelegates final : private UE::Net::FNetSerializerRegistryDelegates
		{
		public:
			virtual ~FNetSerializerRegistryDelegates();

		private:
			virtual void OnPreFreezeNetSerializerRegistry() override;

			inline static const FName PropertyNetSerializerRegistry_NAME_NetworkPhysicsSnapshot = FName("NetworkPhysicsSnapshot");
			UE_NET_IMPLEMENT_NAMED_STRUCT_NETSERIALIZER_INFO(PropertyNetSerializerRegistry_NAME_NetworkPhysicsSnapshot, FNetworkPhysicsSnapshotNetSerializer);
		};

		inline static FNetworkPhysicsSnapshotNetSerializer::FNetSerializerRegistryDelegates NetSerializerRegistryDelegates;
	};

	UE_NET_IMPLEMENT_SERIALIZER(FNetworkPhysicsSnapshotNetSerializer);

	void FNetworkPhysicsSnapshotNetSerializer::Assign(QuantizedType& Target, UE::NetworkPhysics::FSnapshotPayload* Payload)
	{
		if (Payload)
		{
			Payload->AddRef();
		}
		if (Target.Payload)
		{
			Target.Payload->Release();
		}
		Target.Payload = Payload;
	}

	void FNetworkPhysicsSnapshotNetSerializer::Write(FNetSerializationContext& Context, const QuantizedType& Value, const QuantizedType* Prev)
	{
		CSV_SCOPED_TIMING_STAT(NetworkPhysicsSnapshot, Write);
		using namespace UE::NetworkPhysics;
		FNetBitStreamWriter* Writer = Context.GetBitStreamWriter();
		if (Context.IsInitializingDefaultState() || !Value.Payload)
		{
			// The default state has no payload, and it must hash the same for every connection
			WritePackedUint32(Writer, 0U);
			return;
		}

		// Game serializers may cast the archive to FNetBitWriter
		FNetBitWriter Archive(0);
		{
			FScopeLock Lock(&UE::NetworkPhysics::Private::SnapshotSerializationLock);
			UE::NetworkPhysics::Private::SerializeSnapshot(Archive, *Value.Payload, Prev ? Prev->Payload : nullptr, Context.GetLocalConnectionId());
		}
		const uint32 NumBits = static_cast<uint32>(Archive.GetNumBits());
		if (Archive.IsError() || NumBits > MaxSnapshotBits)
		{
			UE_LOGF(LogNetworkPhysicsSnapshot, Error, "Failed to write a network physics snapshot of %u bits with %d records", NumBits, Value.Payload->Records.Num());
			Context.SetError(GNetError_ArraySizeTooLarge);
			return;
		}
		// A full write with no records still has its slot bit, so 0 marks the empty payload
		WritePackedUint32(Writer, NumBits);
		// WriteBitStream reads whole words, and the archive buffer is sized in bytes
		TArray<uint32> Words;
		Words.SetNumZeroed(FMath::DivideAndRoundUp<uint32>(NumBits, 32U));
		FMemory::Memcpy(Words.GetData(), Archive.GetData(), Archive.GetNumBytes());
		Writer->WriteBitStream(Words.GetData(), 0U, NumBits);
	}

	void FNetworkPhysicsSnapshotNetSerializer::Read(FNetSerializationContext& Context, QuantizedType& Target, const QuantizedType* Prev)
	{
		CSV_SCOPED_TIMING_STAT(NetworkPhysicsSnapshot, Read);
		using namespace UE::NetworkPhysics;
		FNetBitStreamReader* Reader = Context.GetBitStreamReader();
		const uint32 NumBits = ReadPackedUint32(Reader);
		if (NumBits == 0U)
		{
			Assign(Target, nullptr);
			return;
		}
		if (NumBits > MaxSnapshotBits)
		{
			Context.SetError(GNetError_ArraySizeTooLarge);
			return;
		}
		TArray<uint32> Buffer;
		Buffer.SetNumZeroed(FMath::DivideAndRoundUp<uint32>(NumBits, 32U));
		Reader->ReadBitStream(Buffer.GetData(), NumBits);
		if (Reader->IsOverflown())
		{
			return;
		}

		TRefCountPtr<FSnapshotPayload> Payload = new FSnapshotPayload();
		FNetBitReader Archive(nullptr, reinterpret_cast<const uint8*>(Buffer.GetData()), NumBits);
		bool bSuccess = false;
		{
			FScopeLock Lock(&UE::NetworkPhysics::Private::SnapshotSerializationLock);
			bSuccess = UE::NetworkPhysics::Private::SerializeSnapshot(Archive, *Payload, Prev ? Prev->Payload : nullptr, Context.GetLocalConnectionId());
		}
		if (!bSuccess || Archive.IsError())
		{
			// A dropped snapshot would leave this connection without the baseline that the next deltas need
			UE_LOGF(LogNetworkPhysicsSnapshot, Error, "Failed to read a network physics snapshot of %u bits", NumBits);
			Context.SetError(GNetError_InvalidValue);
			return;
		}
		Assign(Target, Payload.GetReference());
	}

	void FNetworkPhysicsSnapshotNetSerializer::Serialize(FNetSerializationContext& Context, const FNetSerializeArgs& Args)
	{
		Write(Context, *reinterpret_cast<const QuantizedType*>(Args.Source), nullptr);
	}

	void FNetworkPhysicsSnapshotNetSerializer::Deserialize(FNetSerializationContext& Context, const FNetDeserializeArgs& Args)
	{
		Read(Context, *reinterpret_cast<QuantizedType*>(Args.Target), nullptr);
	}

	void FNetworkPhysicsSnapshotNetSerializer::SerializeDelta(FNetSerializationContext& Context, const FNetSerializeDeltaArgs& Args)
	{
		Write(Context, *reinterpret_cast<const QuantizedType*>(Args.Source), reinterpret_cast<const QuantizedType*>(Args.Prev));
	}

	void FNetworkPhysicsSnapshotNetSerializer::DeserializeDelta(FNetSerializationContext& Context, const FNetDeserializeDeltaArgs& Args)
	{
		Read(Context, *reinterpret_cast<QuantizedType*>(Args.Target), reinterpret_cast<const QuantizedType*>(Args.Prev));
	}

	void FNetworkPhysicsSnapshotNetSerializer::Quantize(FNetSerializationContext& Context, const FNetQuantizeArgs& Args)
	{
		const SourceType& Source = *reinterpret_cast<const SourceType*>(Args.Source);
		Assign(*reinterpret_cast<QuantizedType*>(Args.Target), Source.Payload.GetReference());
	}

	void FNetworkPhysicsSnapshotNetSerializer::Dequantize(FNetSerializationContext& Context, const FNetDequantizeArgs& Args)
	{
		const QuantizedType& Source = *reinterpret_cast<const QuantizedType*>(Args.Source);
		SourceType& Target = *reinterpret_cast<SourceType*>(Args.Target);
		Target.Payload = Source.Payload;
	}

	bool FNetworkPhysicsSnapshotNetSerializer::IsEqual(FNetSerializationContext& Context, const FNetIsEqualArgs& Args)
	{
		if (Args.bStateIsQuantized)
		{
			return reinterpret_cast<const QuantizedType*>(Args.Source0)->Payload == reinterpret_cast<const QuantizedType*>(Args.Source1)->Payload;
		}
		// Every build makes a new payload, so pointer equality is the change test
		return reinterpret_cast<const SourceType*>(Args.Source0)->Payload == reinterpret_cast<const SourceType*>(Args.Source1)->Payload;
	}

	bool FNetworkPhysicsSnapshotNetSerializer::Validate(FNetSerializationContext& Context, const FNetValidateArgs& Args)
	{
		return true;
	}

	void FNetworkPhysicsSnapshotNetSerializer::CloneDynamicState(FNetSerializationContext& Context, const FNetCloneDynamicStateArgs& Args)
	{
		// The target holds a bitwise copy of the source, so it takes a new reference instead of releasing one
		QuantizedType& Target = *reinterpret_cast<QuantizedType*>(Args.Target);
		const QuantizedType& Source = *reinterpret_cast<const QuantizedType*>(Args.Source);
		Target.Payload = Source.Payload;
		if (Target.Payload)
		{
			Target.Payload->AddRef();
		}
	}

	void FNetworkPhysicsSnapshotNetSerializer::FreeDynamicState(FNetSerializationContext& Context, const FNetFreeDynamicStateArgs& Args)
	{
		QuantizedType& Value = *reinterpret_cast<QuantizedType*>(Args.Source);
		if (Value.Payload)
		{
			Value.Payload->Release();
			Value.Payload = nullptr;
		}
	}

	FNetworkPhysicsSnapshotNetSerializer::FNetSerializerRegistryDelegates::~FNetSerializerRegistryDelegates()
	{
		UE_NET_UNREGISTER_NETSERIALIZER_INFO(PropertyNetSerializerRegistry_NAME_NetworkPhysicsSnapshot);
	}

	void FNetworkPhysicsSnapshotNetSerializer::FNetSerializerRegistryDelegates::OnPreFreezeNetSerializerRegistry()
	{
		UE_NET_REGISTER_NETSERIALIZER_INFO(PropertyNetSerializerRegistry_NAME_NetworkPhysicsSnapshot);
	}
}

namespace UE::NetworkPhysics::Private
{
	static TMap<TObjectKey<UWorld>, TWeakObjectPtr<ANetworkPhysicsSnapshotReplicator>> SnapshotReplicators;
}

ANetworkPhysicsSnapshotReplicator::ANetworkPhysicsSnapshotReplicator(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bReplicates = true;
	bAlwaysRelevant = true;
	SetReplicatingMovement(false);
	SetNetUpdateFrequency(1000.0f);
	SetCallPreReplication(true);
}

void ANetworkPhysicsSnapshotReplicator::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams Params;
	Params.bIsPushBased = true;
	Params.RepNotifyCondition = REPNOTIFY_Always;
	DOREPLIFETIME_WITH_PARAMS_FAST(ANetworkPhysicsSnapshotReplicator, Snapshot, Params);

	FDoRepLifetimeParams SlotParams;
	SlotParams.bIsPushBased = true;
	DOREPLIFETIME_WITH_PARAMS_FAST(ANetworkPhysicsSnapshotReplicator, Slots, SlotParams);
}

ANetworkPhysicsSnapshotReplicator* ANetworkPhysicsSnapshotReplicator::FindOrSpawn(UWorld* World)
{
	using namespace UE::NetworkPhysics::Private;
	// Only the Iris serializer carries the snapshot, so other replication systems keep the per component properties
	const UNetDriver* NetDriver = World ? World->GetNetDriver() : nullptr;
	if (!NetDriver || World->GetNetMode() == NM_Client || !NetDriver->IsUsingIrisReplication())
	{
		return nullptr;
	}
	TWeakObjectPtr<ANetworkPhysicsSnapshotReplicator>& Replicator = SnapshotReplicators.FindOrAdd(World);
	if (!Replicator.IsValid())
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transient;
		Replicator = World->SpawnActor<ANetworkPhysicsSnapshotReplicator>(SpawnParams);
	}
	return Replicator.Get();
}

void ANetworkPhysicsSnapshotReplicator::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	using namespace UE::NetworkPhysics::Private;
	if (const TWeakObjectPtr<ANetworkPhysicsSnapshotReplicator>* Replicator = SnapshotReplicators.Find(GetWorld()); Replicator && Replicator->Get() == this)
	{
		SnapshotReplicators.Remove(GetWorld());
	}
	Super::EndPlay(EndPlayReason);
}

bool ANetworkPhysicsSnapshotReplicator::AddComponent(UNetworkPhysicsComponent* Component)
{
	if (!Component)
	{
		return false;
	}
	if (Slots.Contains(Component))
	{
		return true;
	}
	// A freed slot is reused, so the slot indices of the other objects stay the same
	const int32 FreeIndex = Slots.IndexOfByPredicate([](const TObjectPtr<UNetworkPhysicsComponent>& Slot) { return !IsValid(Slot); });
	if (FreeIndex != INDEX_NONE)
	{
		Slots[FreeIndex] = Component;
	}
	else if (Slots.Num() < MaxSlots)
	{
		Slots.Add(Component);
	}
	else
	{
		return false;
	}
	MARK_PROPERTY_DIRTY_FROM_NAME(ANetworkPhysicsSnapshotReplicator, Slots, this);
	return true;
}

void ANetworkPhysicsSnapshotReplicator::OnReplicationStartedForIris(const FOnReplicationStartedParams& Params)
{
	Super::OnReplicationStartedForIris(Params);
	// Iris allocates the delta compression data only when an object with delta compression enters scope
	if (HasAuthority())
	{
		UReplicationSystem* ReplicationSystem = UE::Net::FReplicationSystemUtil::GetReplicationSystem(this);
		UEngineReplicationBridge* Bridge = UE::Net::FReplicationSystemUtil::GetActorReplicationBridge(this);
		const UE::Net::FNetRefHandle Handle = Bridge ? Bridge->GetReplicatedRefHandle(this) : UE::Net::FNetRefHandle();
		if (ReplicationSystem && Handle.IsValid())
		{
			ReplicationSystem->SetDeltaCompressionStatus(Handle, UE::Net::ENetObjectDeltaCompressionStatus::Allow);
		}
	}
}

void ANetworkPhysicsSnapshotReplicator::PreReplication(IRepChangedPropertyTracker& ChangedPropertyTracker)
{
	Super::PreReplication(ChangedPropertyTracker);
	if (HasAuthority())
	{
		BuildSnapshot();
	}
}

void ANetworkPhysicsSnapshotReplicator::BuildSnapshot()
{
	CSV_SCOPED_TIMING_STAT(NetworkPhysicsSnapshot, Build);
	using namespace UE::NetworkPhysics;
	TRefCountPtr<FSnapshotPayload> Payload = new FSnapshotPayload();
	if (const FPhysScene* PhysScene = GetWorld() ? GetWorld()->GetPhysicsScene() : nullptr)
	{
		const Chaos::FPhysicsSolver* Solver = PhysScene->GetSolver();
		const Chaos::FReal StepSeconds = (Solver && Solver->IsUsingAsyncResults()) ? Solver->GetAsyncDeltaTime() : 0.0;
		Payload->PhysicsStepsPerSecond = StepSeconds > 0.0 ? static_cast<uint32>(FMath::RoundToInt(1.0 / StepSeconds)) : 0;
	}
	for (int32 SlotIndex = 0; SlotIndex < Slots.Num(); ++SlotIndex)
	{
		UNetworkPhysicsComponent* Component = Slots[SlotIndex];
		if (!IsValid(Component) || !Component->bIsInNetworkPhysicsSnapshot)
		{
			continue;
		}
		const Private::FSnapshotTypeEntry* Type = Private::FindSnapshotType(Component->SnapshotTypeId);
		AActor* ComponentOwner = Component->GetOwner();
		if (!Type || !ComponentOwner)
		{
			continue;
		}
		// A component that CreateInputHistory set up has no states
		const bool bHasStates = Type->StateHelper && Component->ReplicatedStates.History;
		const bool bHasInputs = Type->InputHelper && Component->ReplicatedRemoteInputs.History;
		if (!bHasStates && !bHasInputs)
		{
			continue;
		}

		FSnapshotRecord& Record = Payload->Records.AddDefaulted_GetRef();
		Record.SlotIndex = static_cast<uint32>(SlotIndex);
		Record.TypeId = Component->SnapshotTypeId;
		Record.QuantizationType = Type->GetQuantizationType ? Type->GetQuantizationType(Component->ActorComponent.Get()) : 0;
		if (const UNetConnection* Connection = ComponentOwner->GetNetConnection())
		{
			Record.OwnerConnectionId = Connection->GetConnectionHandle().GetParentConnectionId();
		}
		if (bHasStates)
		{
			Record.State = Component->ReplicatedStates.History->Clone();
		}
		if (bHasInputs && Component->ReplicatedRemoteInputs.History->HasDataInHistory())
		{
			Record.Inputs = Component->ReplicatedRemoteInputs.History->Clone();
			// The legacy property records this in its NetSerialize, which does not run while the snapshot sends the inputs
			Component->RemoteInputsLastSerializedFrame = FMath::Max(Component->RemoteInputsLastSerializedFrame, Record.Inputs->GetLatestFrame());
		}

		// The owner's PreReplication may not have refreshed ReplicatedMovement yet this frame
		if (Type->bReplicateMovement && ComponentOwner->IsReplicatingMovement())
		{
			ComponentOwner->GatherCurrentMovement();
			const FRepMovement& Movement = ComponentOwner->GetReplicatedMovement();
			FSnapshotMovement& Out = Record.Movement;
			Record.bHasMovement = true;
			Out.Location[0] = Private::Quantize100(Movement.Location.X);
			Out.Location[1] = Private::Quantize100(Movement.Location.Y);
			Out.Location[2] = Private::Quantize100(Movement.Location.Z);
			Out.LinearVelocity[0] = Private::Quantize100(Movement.LinearVelocity.X);
			Out.LinearVelocity[1] = Private::Quantize100(Movement.LinearVelocity.Y);
			Out.LinearVelocity[2] = Private::Quantize100(Movement.LinearVelocity.Z);
			Out.AngularVelocity[0] = Private::Quantize100(Movement.AngularVelocity.X);
			Out.AngularVelocity[1] = Private::Quantize100(Movement.AngularVelocity.Y);
			Out.AngularVelocity[2] = Private::Quantize100(Movement.AngularVelocity.Z);
			Out.Rotation[0] = FRotator::CompressAxisToShort(Movement.Rotation.Pitch);
			Out.Rotation[1] = FRotator::CompressAxisToShort(Movement.Rotation.Yaw);
			Out.Rotation[2] = FRotator::CompressAxisToShort(Movement.Rotation.Roll);
			Out.ServerFrame = Movement.ServerFrame;
			Out.ServerPhysicsHandle = Movement.ServerPhysicsHandle;
			Out.bRepPhysics = Movement.bRepPhysics;
			Out.bSimulatedPhysicSleep = Movement.bSimulatedPhysicSleep;
			Out.TeleportSeq = Movement.TeleportSeq & 7;
			Out.bRepAcceleration = Movement.bRepAcceleration;
			if (Out.bRepAcceleration)
			{
				Out.Acceleration[0] = Private::Quantize100(Movement.Acceleration.X);
				Out.Acceleration[1] = Private::Quantize100(Movement.Acceleration.Y);
				Out.Acceleration[2] = Private::Quantize100(Movement.Acceleration.Z);
			}
		}
	}

	// An empty snapshot changes nothing on the client, so it is sent once
	const FSnapshotPayload* Current = Snapshot.Payload.GetReference();
	if (Payload->Records.IsEmpty() && Current && Current->Records.IsEmpty() && Current->PhysicsStepsPerSecond == Payload->PhysicsStepsPerSecond)
	{
		return;
	}
	Snapshot.Payload = Payload;
	MARK_PROPERTY_DIRTY_FROM_NAME(ANetworkPhysicsSnapshotReplicator, Snapshot, this);
}

void ANetworkPhysicsSnapshotReplicator::OnRep_Snapshot()
{
	CSV_SCOPED_TIMING_STAT(NetworkPhysicsSnapshot, Apply);
	using namespace UE::NetworkPhysics;
	FSnapshotPayload* Payload = Snapshot.Payload.GetReference();
	if (!Payload)
	{
		return;
	}

	for (FSnapshotRecord& Record : Payload->Records)
	{
		UNetworkPhysicsComponent* Component = Slots.IsValidIndex(Record.SlotIndex) ? Slots[Record.SlotIndex].Get() : nullptr;
		if (!IsValid(Component))
		{
			continue;
		}
		AActor* ComponentOwner = Component->GetOwner();

		if (Record.bHasMovement && ComponentOwner && ComponentOwner->IsReplicatingMovement())
		{
			// The quantization levels and the other fields stay as they are on the client
			FRepMovement Movement = ComponentOwner->GetReplicatedMovement();
			const FSnapshotMovement& In = Record.Movement;
			Movement.Location = FVector(In.Location[0], In.Location[1], In.Location[2]) / 100.0;
			Movement.LinearVelocity = FVector(In.LinearVelocity[0], In.LinearVelocity[1], In.LinearVelocity[2]) / 100.0;
			Movement.AngularVelocity = FVector(In.AngularVelocity[0], In.AngularVelocity[1], In.AngularVelocity[2]) / 100.0;
			Movement.Rotation = FRotator(FRotator::DecompressAxisFromShort(static_cast<uint16>(In.Rotation[0]))
				, FRotator::DecompressAxisFromShort(static_cast<uint16>(In.Rotation[1]))
				, FRotator::DecompressAxisFromShort(static_cast<uint16>(In.Rotation[2])));
			Movement.ServerFrame = static_cast<int32>(In.ServerFrame);
			Movement.ServerPhysicsHandle = static_cast<int32>(In.ServerPhysicsHandle);
			Movement.bRepPhysics = In.bRepPhysics;
			Movement.bSimulatedPhysicSleep = In.bSimulatedPhysicSleep;
			Movement.TeleportSeq = In.TeleportSeq;
			Movement.bRepAcceleration = In.bRepAcceleration;
			if (In.bRepAcceleration)
			{
				Movement.Acceleration = FVector(In.Acceleration[0], In.Acceleration[1], In.Acceleration[2]) / 100.0;
			}
			ComponentOwner->SetReplicatedMovement(Movement);
			ComponentOwner->OnRep_ReplicatedMovement();
		}

		Component->ApplySnapshotRecord(Record.State.Get(), Record.Inputs.Get());
	}
}
