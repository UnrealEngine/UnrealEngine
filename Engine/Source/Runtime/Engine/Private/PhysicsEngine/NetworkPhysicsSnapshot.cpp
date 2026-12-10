// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Physics/NetworkPhysicsSnapshot.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NetworkPhysicsSnapshot)

#include "Engine/Engine.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Iris/Serialization/NetErrorContext.h"
#include "Engine/World.h"
#include "Features/IModularFeatures.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Iris/ReplicationState/PropertyNetSerializerInfoRegistry.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/Serialization/NetBitStreamReader.h"
#include "Iris/Serialization/NetBitStreamUtil.h"
#include "Iris/Serialization/NetBitStreamWriter.h"
#include "Iris/Serialization/NetSerializationContext.h"
#include "Iris/Serialization/NetSerializerDelegates.h"
#include "Iris/ReplicationSystem/ReplicationSystemTypes.h"
#include "Misc/App.h"
#include "Misc/Crc.h"
#include "Misc/ScopeLock.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "Net/UnrealNetwork.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "Performance/MaxTickRateHandlerModule.h"
#include "Physics/NetworkPhysicsSnapshotCodec.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "PBDRigidsSolver.h"
#include "Stats/ThreadIdleStats.h"
#include "UObject/CoreNet.h"
#include "UObject/ObjectKey.h"

DEFINE_LOG_CATEGORY_STATIC(LogNetworkPhysicsSnapshot, Log, All);
CSV_DEFINE_CATEGORY(NetworkPhysicsSnapshot, true);

namespace UE::NetworkPhysics::SnapshotCVars
{
	static bool bEnable = false;
	static FAutoConsoleVariableRef CVarEnable(TEXT("np2.Snapshot.Enable"), bEnable,
		TEXT("Server: replicate the state, movement and inputs of every legacy network physics component in one delta compressed snapshot per world."));

	static bool bInputRelay = false;
	static FAutoConsoleVariableRef CVarInputRelay(TEXT("np2.Snapshot.InputRelay"), bInputRelay,
		TEXT("Server, with np2.Snapshot.Enable: right after each receive pass, send the new remote inputs of all objects to each connection in one unreliable RPC, ")
		TEXT("which leaves before the next replication update. The snapshot still sends the inputs, in case the RPC is lost."));

	static bool bInputRelayCompact = true;
	static FAutoConsoleVariableRef CVarInputRelayCompact(TEXT("np2.Snapshot.InputRelayCompact"), bInputRelayCompact,
		TEXT("Server, with np2.Snapshot.InputRelay: relay the inputs of a type that has a layout hash without their layout, and only their non-zero or changed values. ")
		TEXT("Off relays the encoding of the snapshot. Clients read both."));

	static bool bMidFrameReceive = false;
	static FAutoConsoleVariableRef CVarMidFrameReceive(TEXT("np2.Snapshot.MidFrameReceive"), bMidFrameReceive,
		TEXT("Dedicated server, with np2.Snapshot.InputRelay: run one more receive pass and input relay in the middle of each frame's rate limit wait, ")
		TEXT("which halves the wait for received client inputs. Gameplay RPCs that arrive in that pass execute outside the world tick, ")
		TEXT("as they do in the receive pass at the start of the frame."));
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
			TFunction<uint16(const FNetworkPhysicsData& Layout, uint8 QuantizationType)> GetInputLayoutHash;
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

		/** Server: one object of an input relay, with its inputs serialized once for all connections */
		struct FInputRelayRecordBits
		{
			uint32 SlotIndex = 0;
			uint8 SlotGeneration = 0;
			uint16 LayoutHash = 0;
			/** The parent connection of the object's owner, which does not receive the object's inputs */
			uint32 OwnerConnectionId = 0;
			FSnapshotBits InputBits;
		};

		static constexpr uint32 InputRelaySlotIndexBits = FMath::ConstExprCeilLogTwo(static_cast<uint32>(ANetworkPhysicsSnapshotReplicator::MaxSlots));

		/** A relay RPC larger than this is split, so that each RPC fits in one packet with other data */
		static constexpr int64 MaxInputRelayBits = 4096;

		/** The encoding bit, the packed base frame and the counts at the start of a relay RPC, at most */
		static constexpr int64 MaxInputRelayHeaderBits = 1 + 40 + 8 + 8;

		/** The bits that a record can add to a relay: slot, slot generation, layout index, length, and a new layout table entry */
		static int64 GetMaxInputRelayRecordBits(const FInputRelayRecordBits& Record)
		{
			return Record.InputBits.NumBits + InputRelaySlotIndexBits + ANetworkPhysicsSnapshotReplicator::SlotGenerationBits + 8 + 16 + 16;
		}

		static uint32 GetInputRelayLayoutIndexBits(const uint32 NumLayouts)
		{
			return NumLayouts > 1 ? FMath::CeilLogTwo(NumLayouts) : 0U;
		}

		static uint16 ComputeInputRelayLayoutHash(const FSnapshotTypeEntry& Type, const uint8 QuantizationType, const FNetworkPhysicsData& Layout)
		{
			return Type.GetInputLayoutHash ? Type.GetInputLayoutHash(Layout, QuantizationType) : 0;
		}

		/**
		 * Serializes the inputs of one relay record. With a Layout, the compact encoding leaves out the layout, which both ends
		 * take from Layout: the first entry's frame is an offset from BaseFrame, and each later entry deltas against the entry
		 * before it. Without a Layout, the record has the encoding of the snapshot.
		 */
		static bool WriteInputRelayInputs(TUniquePtr<Chaos::FBaseRewindHistory>& Inputs, const FSnapshotTypeEntry& Type, const uint8 QuantizationType
			, const FNetworkPhysicsData* Layout, const int32 BaseFrame, FInputRelayRecordBits& OutRecord)
		{
			FNetBitWriter Writer(0);
			{
				FScopedSnapshotCodec CodecScope(QuantizationType);
				FSnapshotCodecContext& Codec = GetSnapshotCodecContext();
				// A type without a layout hash relays the encoding of the snapshot
				Codec.RelayLayout = Type.GetInputLayoutHash ? Layout : nullptr;
				Codec.RelayBaseFrame = BaseFrame;
				SerializeHistory(Writer, Inputs, *Type.InputHelper, nullptr);
			}
			if (Writer.IsError() || Writer.GetNumBits() == 0)
			{
				return false;
			}
			OutRecord.InputBits.NumBits = Writer.GetNumBits();
			OutRecord.InputBits.Bytes = TArray<uint8>(Writer.GetData(), static_cast<int32>(Writer.GetNumBytes()));
			// The relay copies these bytes into another writer, which ORs its later bits into the last byte
			if (const int64 NumTailBits = OutRecord.InputBits.NumBits & 7)
			{
				OutRecord.InputBits.Bytes.Last() &= static_cast<uint8>((1U << NumTailBits) - 1U);
			}
			return true;
		}

		/**
		 * Writes one relay RPC: the encoding bit, then for the compact encoding the base frame and a table of the record layout
		 * hashes, then the slot, layout and inputs of each record. The reader takes each record's type from the object in the slot.
		 */
		static void WriteInputRelay(FArchive& Ar, bool bCompact, const int32 BaseFrame, TConstArrayView<const FInputRelayRecordBits*> Records)
		{
			Ar.SerializeBits(&bCompact, 1);
			TArray<uint16, TInlineAllocator<4>> Layouts;
			if (bCompact)
			{
				uint32 BaseFrameValue = static_cast<uint32>(FMath::Max(BaseFrame, 0));
				Ar.SerializeIntPacked(BaseFrameValue);
				for (const FInputRelayRecordBits* Record : Records)
				{
					Layouts.AddUnique(Record->LayoutHash);
				}
				uint32 NumLayouts = Layouts.Num();
				Ar.SerializeIntPacked(NumLayouts);
				for (const uint16 LayoutHash : Layouts)
				{
					uint32 Value = LayoutHash;
					Ar.SerializeBits(&Value, 16);
				}
			}
			uint32 NumRecords = Records.Num();
			Ar.SerializeIntPacked(NumRecords);
			const uint32 NumLayoutIndexBits = GetInputRelayLayoutIndexBits(Layouts.Num());
			for (const FInputRelayRecordBits* Record : Records)
			{
				uint32 SlotIndex = Record->SlotIndex;
				Ar.SerializeBits(&SlotIndex, InputRelaySlotIndexBits);
				uint32 SlotGeneration = Record->SlotGeneration;
				Ar.SerializeBits(&SlotGeneration, ANetworkPhysicsSnapshotReplicator::SlotGenerationBits);
				if (NumLayoutIndexBits > 0)
				{
					uint32 LayoutIndex = static_cast<uint32>(Layouts.IndexOfByKey(Record->LayoutHash));
					Ar.SerializeBits(&LayoutIndex, NumLayoutIndexBits);
				}
				// The length lets a reader that cannot decode one record skip it and read the records after it
				uint32 NumBits = static_cast<uint32>(Record->InputBits.NumBits);
				Ar.SerializeIntPacked(NumBits);
				Ar.SerializeBits(const_cast<uint8*>(Record->InputBits.Bytes.GetData()), Record->InputBits.NumBits);
			}
		}

		/**
		 * Reads one relay RPC. GetSlot returns the reader's view of a slot. The read skips a record whose slot it cannot
		 * resolve, whose layout hash differs from the reader's, or that fails to decode. Returns the number of records that
		 * the read dropped.
		 */
		static int32 ReadInputRelay(FArchive& Ar, TFunctionRef<bool(uint32 SlotIndex, FInputRelaySlot& OutSlot)> GetSlot, TArray<FInputRelayRecord>& OutRecords)
		{
			OutRecords.Reset();
			bool bCompact = false;
			Ar.SerializeBits(&bCompact, 1);
			uint32 BaseFrame = 0;
			uint32 NumLayouts = 0;
			if (bCompact)
			{
				Ar.SerializeIntPacked(BaseFrame);
				Ar.SerializeIntPacked(NumLayouts);
			}
			if (NumLayouts > ANetworkPhysicsSnapshotReplicator::MaxSlots || Ar.IsError())
			{
				Ar.SetError();
				return 1;
			}
			TArray<uint16, TInlineAllocator<4>> Layouts;
			Layouts.SetNum(NumLayouts);
			for (uint16& LayoutHash : Layouts)
			{
				uint32 Value = 0;
				Ar.SerializeBits(&Value, 16);
				LayoutHash = static_cast<uint16>(Value);
			}
			uint32 NumRecords = 0;
			Ar.SerializeIntPacked(NumRecords);
			if (NumRecords > ANetworkPhysicsSnapshotReplicator::MaxSlots || (bCompact && NumRecords > 0 && NumLayouts == 0) || Ar.IsError())
			{
				Ar.SetError();
				return 1;
			}
			const uint32 NumLayoutIndexBits = GetInputRelayLayoutIndexBits(NumLayouts);
			int32 NumDropped = 0;
			for (uint32 Index = 0; Index < NumRecords; ++Index)
			{
				uint32 SlotIndex = 0;
				Ar.SerializeBits(&SlotIndex, InputRelaySlotIndexBits);
				uint32 SlotGeneration = 0;
				Ar.SerializeBits(&SlotGeneration, ANetworkPhysicsSnapshotReplicator::SlotGenerationBits);
				uint32 LayoutIndex = 0;
				if (NumLayoutIndexBits > 0)
				{
					Ar.SerializeBits(&LayoutIndex, NumLayoutIndexBits);
				}
				uint32 NumBits = 0;
				Ar.SerializeIntPacked(NumBits);
				if (Ar.IsError() || NumBits > static_cast<uint32>(MaxInputRelayBits))
				{
					Ar.SetError();
					return NumDropped + static_cast<int32>(NumRecords - Index);
				}
				TArray<uint8> RecordBytes;
				RecordBytes.SetNumZeroed(static_cast<int32>(FMath::DivideAndRoundUp<uint32>(NumBits, 8U)));
				Ar.SerializeBits(RecordBytes.GetData(), NumBits);
				if (Ar.IsError())
				{
					return NumDropped + static_cast<int32>(NumRecords - Index);
				}

				FInputRelaySlot Slot;
				const FSnapshotTypeEntry* Type = nullptr;
				if (GetSlot(SlotIndex, Slot) && Slot.SlotGeneration == SlotGeneration)
				{
					Type = FindSnapshotType(Slot.TypeId);
					// Only the compact encoding of a type with a layout hash leaves the layout out of the record
					if (bCompact && Type && Type->GetInputLayoutHash
						&& !(LayoutIndex < NumLayouts && Slot.Layout && Slot.LayoutHash == Layouts[LayoutIndex]))
					{
						Type = nullptr;
					}
				}
				if (!Type || !Type->InputHelper)
				{
					++NumDropped;
					continue;
				}
				FInputRelayRecord Record;
				Record.SlotIndex = SlotIndex;
				Record.SlotGeneration = static_cast<uint8>(SlotGeneration);
				Record.TypeId = Slot.TypeId;
				Record.QuantizationType = Slot.QuantizationType;
				FNetBitReader RecordReader(nullptr, RecordBytes.GetData(), NumBits);
				{
					FScopedSnapshotCodec CodecScope(Slot.QuantizationType);
					FSnapshotCodecContext& Codec = GetSnapshotCodecContext();
					Codec.RelayLayout = (bCompact && Type->GetInputLayoutHash) ? Slot.Layout : nullptr;
					Codec.RelayBaseFrame = static_cast<int32>(BaseFrame);
					SerializeHistory(RecordReader, Record.Inputs, *Type->InputHelper, nullptr);
				}
				if (RecordReader.IsError() || RecordReader.GetBitsLeft() != 0)
				{
					++NumDropped;
					continue;
				}
				OutRecords.Add(MoveTemp(Record));
			}
			return NumDropped;
		}
	}

	void RegisterSnapshotDataType(const FString& StatesTypeName, const FString& InputsTypeName
		, TUniquePtr<FNetworkPhysicsDataHelper>&& StateHelper, TUniquePtr<FNetworkPhysicsDataHelper>&& InputHelper
		, TFunction<uint8(const UActorComponent*)>&& GetQuantizationType, const bool bReplicateMovement
		, TFunction<uint16(const FNetworkPhysicsData& Layout, uint8 QuantizationType)>&& GetInputLayoutHash)
	{
		const uint32 TypeId = GetSnapshotTypeId(StatesTypeName, InputsTypeName);
		ensureMsgf(!Private::GetSnapshotTypeRegistry().Contains(TypeId), TEXT("Snapshot data type %s / %s is registered twice, or its type ID collides with another type"), *StatesTypeName, *InputsTypeName);
		Private::FSnapshotTypeEntry& Entry = Private::GetSnapshotTypeRegistry().FindOrAdd(TypeId);
		Entry.StateHelper = MoveTemp(StateHelper);
		Entry.InputHelper = MoveTemp(InputHelper);
		Entry.GetQuantizationType = MoveTemp(GetQuantizationType);
		Entry.bReplicateMovement = bReplicateMovement;
		Entry.GetInputLayoutHash = MoveTemp(GetInputLayoutHash);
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

	bool IsInputRelayEnabled()
	{
		return SnapshotCVars::bEnable && SnapshotCVars::bInputRelay;
	}

	uint16 GetInputRelayLayoutHash(const uint32 TypeId, const uint8 QuantizationType, const FNetworkPhysicsData& Layout)
	{
		const Private::FSnapshotTypeEntry* Type = Private::FindSnapshotType(TypeId);
		return (Type && Type->InputHelper) ? Private::ComputeInputRelayLayoutHash(*Type, QuantizationType, Layout) : 0;
	}

#if WITH_DEV_AUTOMATION_TESTS
	bool Private::SerializeSnapshotForTest(FArchive& Ar, FSnapshotPayload& Payload, FSnapshotPayload* Base, const uint32 ConnectionId)
	{
		FScopeLock Lock(&SnapshotSerializationLock);
		return SerializeSnapshot(Ar, Payload, Base, ConnectionId);
	}

	int32 Private::SerializeInputRelayForTest(FArchive& Ar, TArray<FInputRelayRecord>& Records, TFunctionRef<bool(uint32 SlotIndex, FInputRelaySlot& OutSlot)> GetSlot
		, const bool bCompact)
	{
		FScopeLock Lock(&SnapshotSerializationLock);
		if (Ar.IsLoading())
		{
			return ReadInputRelay(Ar, GetSlot, Records);
		}
		int32 BaseFrame = MAX_int32;
		for (const FInputRelayRecord& Record : Records)
		{
			if (Record.Inputs && Record.Inputs->HasDataInHistory())
			{
				BaseFrame = FMath::Min(BaseFrame, Record.Inputs->GetEarliestFrame());
			}
		}
		BaseFrame = Records.IsEmpty() ? 0 : FMath::Max(BaseFrame, 0);
		TArray<FInputRelayRecordBits> RecordBits;
		for (FInputRelayRecord& Record : Records)
		{
			const FSnapshotTypeEntry* Type = FindSnapshotType(Record.TypeId);
			FInputRelaySlot Slot;
			FInputRelayRecordBits& Bits = RecordBits.AddDefaulted_GetRef();
			Bits.SlotIndex = Record.SlotIndex;
			Bits.SlotGeneration = Record.SlotGeneration;
			if (!Type || !Type->InputHelper || !Record.Inputs || !GetSlot(Record.SlotIndex, Slot) || (bCompact && !Slot.Layout)
				|| !WriteInputRelayInputs(Record.Inputs, *Type, Record.QuantizationType, bCompact ? Slot.Layout : nullptr, BaseFrame, Bits))
			{
				return -1;
			}
			Bits.LayoutHash = bCompact ? ComputeInputRelayLayoutHash(*Type, Record.QuantizationType, *Slot.Layout) : 0;
		}
		TArray<const FInputRelayRecordBits*> RecordPointers;
		for (const FInputRelayRecordBits& Bits : RecordBits)
		{
			RecordPointers.Add(&Bits);
		}
		WriteInputRelay(Ar, bCompact, BaseFrame, RecordPointers);
		return Ar.IsError() ? -1 : 0;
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
			// The Iris send threads of all connections share this lock
			FCriticalSection& SerializationLock = UE::NetworkPhysics::Private::SnapshotSerializationLock;
			{
				CSV_SCOPED_TIMING_STAT(NetworkPhysicsSnapshot, WriteLockWait);
				SerializationLock.Lock();
			}
			UE::NetworkPhysics::Private::SerializeSnapshot(Archive, *Value.Payload, Prev ? Prev->Payload : nullptr, Context.GetLocalConnectionId());
			SerializationLock.Unlock();
		}
		const uint32 NumBits = static_cast<uint32>(Archive.GetNumBits());
		// One write per connection that the snapshot is sent to, so Write divided by WriteCount is the cost per connection
		CSV_CUSTOM_STAT(NetworkPhysicsSnapshot, WriteCount, 1, ECsvCustomStatOp::Accumulate);
		CSV_CUSTOM_STAT(NetworkPhysicsSnapshot, WriteBits, static_cast<int32>(NumBits), ECsvCustomStatOp::Accumulate);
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
		CSV_CUSTOM_STAT(NetworkPhysicsSnapshot, ReadBits, static_cast<int32>(NumBits), ECsvCustomStatOp::Accumulate);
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

UE_NET_IMPLEMENT_NAMED_STRUCT_LASTRESORT_NETSERIALIZER_AND_REGISTRY_DELEGATES(NetworkPhysicsInputRelay);

bool FNetworkPhysicsInputRelay::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	using namespace UE::NetworkPhysics;
	bOutSuccess = true;
	if (Ar.IsSaving())
	{
		if (Payload && Payload->Bits.NumBits > 0)
		{
			Ar.SerializeBits(Payload->Bits.Bytes.GetData(), Payload->Bits.NumBits);
		}
		else
		{
			// The encoding of the snapshot and no records, for the default parameters
			bool bCompact = false;
			Ar.SerializeBits(&bCompact, 1);
			uint32 Zero = 0;
			Ar.SerializeIntPacked(Zero);
		}
		return true;
	}

	// The decode needs the object in each slot, so the receiver decodes the bits. The last resort serializer reads them
	// from the packet into an FNetBitReader, which this copies whole.
	if (!Ar.IsNetArchive())
	{
		Ar.SetError();
		bOutSuccess = false;
		return true;
	}
	FBitReader& Reader = static_cast<FBitReader&>(Ar);
	const int64 NumBits = Reader.GetBitsLeft();
	TSharedPtr<FInputRelayPayload> ReadPayload = MakeShared<FInputRelayPayload>();
	ReadPayload->Bits.NumBits = NumBits;
	ReadPayload->Bits.Bytes.SetNumZeroed(static_cast<int32>(FMath::DivideAndRoundUp<int64>(NumBits, 8)));
	Reader.SerializeBits(ReadPayload->Bits.Bytes.GetData(), NumBits);
	Payload = MoveTemp(ReadPayload);
	return true;
}

/** Client: the layout that the input relay assumes for one slot, from the newest snapshot input of the slot */
struct FNetworkPhysicsInputRelayLayout
{
	/** The snapshot that the layout was last checked against; the reference keeps its address unique */
	TRefCountPtr<UE::NetworkPhysics::FSnapshotPayload> CheckedPayload;
	TUniquePtr<FNetworkPhysicsPayload> Layout;
	UE::NetworkPhysics::FInputRelaySlot Slot;
};

namespace UE::NetworkPhysics::Private
{
	static TMap<TObjectKey<UWorld>, TWeakObjectPtr<ANetworkPhysicsSnapshotReplicator>> SnapshotReplicators;

	/** Runs one receive pass, the post-dispatch send and the input relay on each server game world, outside the world tick */
	static void RunMidFrameReceivePass()
	{
		if (!GEngine)
		{
			return;
		}
		// As UGameEngine::Tick does for each world, because a received RPC can use GWorld
		UWorld* const OriginalGWorld = GWorld;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			UNetDriver* NetDriver = World ? World->GetNetDriver() : nullptr;
			UReplicationSystem* ReplicationSystem = NetDriver ? NetDriver->GetReplicationSystem() : nullptr;
			// As UGameEngine::Tick does, so a world that the engine does not tick does not receive either
			if (Context.WorldType != EWorldType::Game || !ReplicationSystem || !NetDriver->IsServer() || !World->ShouldTick())
			{
				continue;
			}

			GWorld = World;
			NetDriver->TickDispatchOutsideWorldTick();

			// The world's post-dispatch callbacks do not run in this pass
			if (const TWeakObjectPtr<ANetworkPhysicsSnapshotReplicator>* Replicator = SnapshotReplicators.Find(World); Replicator && Replicator->IsValid())
			{
				(*Replicator)->SendInputRelays();
			}
		}
		GWorld = OriginalGWorld;
	}

	/**
	 * Replaces the dedicated server's frame rate wait while np2.Snapshot.MidFrameReceive is on: sleeps to the middle of the
	 * frame period, runs one more receive pass and input relay, then sleeps out the period.
	 */
	class FMidFrameReceiveHandler final : public IMaxTickRateHandlerModule
	{
	public:
		virtual void Initialize() override {}
		virtual void SetEnabled(bool bInEnabled) override {}
		virtual bool GetEnabled() override { return true; }
		virtual bool GetAvailable() override { return true; }
		virtual void SetFlags(uint32 Flags) override {}
		virtual uint32 GetFlags() override { return 0; }

		virtual bool HandleMaxTickRate(float DesiredMaxTickRate) override
		{
			const double Now = FPlatformTime::Seconds();
			const double Period = (DesiredMaxTickRate > 0.0f) ? 1.0 / DesiredMaxTickRate : 0.0;
			// The engine waits when this returns false, until one period after the frame start that FApp holds as the last time.
			// A fixed frame rate makes FApp's times logical, so the handler cannot measure the frame from them.
			const bool bFixedFrameRate = GEngine && GEngine->bUseFixedFrameRate;
			if (bLastWaitByEngine && !bFixedFrameRate)
			{
				// The engine's wait can end late, and FApp holds the time that it ended as the last time. A time that is more
				// than two periods old leaves the wait to the engine again below.
				LastWaitEnd = FApp::GetLastTime();
				bLastWaitByEngine = false;
			}
			if (!SnapshotCVars::bMidFrameReceive || !IsInputRelayEnabled() || bFixedFrameRate || Period <= 0.0 || LastWaitEnd <= 0.0
				|| Now - LastWaitEnd > 2.0 * Period)
			{
				LastWaitEnd = FMath::Max(Now, FApp::GetLastTime() + Period);
				bLastWaitByEngine = true;
				return false;
			}

			// This runs after the previous frame's remaining engine work, so a long tick can already be past the midpoint.
			// A pass later than the midpoint still shortens the receive wait, as long as it is not at the frame start.
			constexpr double MinTimeBeforeFrameEnd = 0.002;
			const double MidPoint = LastWaitEnd + 0.5 * Period;
			const double FrameEnd = LastWaitEnd + Period;
			double PassTime = 0.0;
			if (FrameEnd - FMath::Max(Now, MidPoint) > MinTimeBeforeFrameEnd)
			{
				if (Now < MidPoint)
				{
					// As the engine's frame rate wait does, so the thread idle stats include the sleep
					UE::Stats::FThreadIdleStats::FScopeIdle IdleScope;
					FPlatformProcess::SleepNoStats(static_cast<float>(MidPoint - Now));
				}
			}
			// A sleep can end late, and a pass at the frame end only delays the next frame
			if (FrameEnd - FPlatformTime::Seconds() > MinTimeBeforeFrameEnd)
			{
				CSV_SCOPED_TIMING_STAT(NetworkPhysicsSnapshot, MidFrameReceive);
				const double PassStart = FPlatformTime::Seconds();
				RunMidFrameReceivePass();
				PassTime = FPlatformTime::Seconds() - PassStart;
			}
			const double AfterPass = FPlatformTime::Seconds();
			if (AfterPass < FrameEnd)
			{
				UE::Stats::FThreadIdleStats::FScopeIdle IdleScope;
				FPlatformProcess::SleepNoStats(static_cast<float>(FrameEnd - AfterPass));
			}
			LastWaitEnd = FPlatformTime::Seconds();
			// The receive pass is work, and the rest of the call is idle time
			LastHandledWaitTime = FMath::Max(LastWaitEnd - Now - PassTime, 0.0);
			return true;
		}

		virtual double GetLastHandledWaitTime() const override
		{
			return LastHandledWaitTime;
		}

	private:
		double LastWaitEnd = 0.0;
		double LastHandledWaitTime = 0.0;
		/** The last call left the wait to the engine */
		bool bLastWaitByEngine = false;
	};

	static FMidFrameReceiveHandler MidFrameReceiveHandler;
	static int32 NumMidFrameReceiveUsers = 0;

	/** The handler is registered while a server replicator exists, so that the CVar takes effect at run time */
	static void AddMidFrameReceiveUser()
	{
		if (NumMidFrameReceiveUsers++ == 0)
		{
			IModularFeatures::Get().RegisterModularFeature(IMaxTickRateHandlerModule::GetModularFeatureName(), &MidFrameReceiveHandler);
		}
	}

	static void RemoveMidFrameReceiveUser()
	{
		if (--NumMidFrameReceiveUsers == 0)
		{
			IModularFeatures::Get().UnregisterModularFeature(IMaxTickRateHandlerModule::GetModularFeatureName(), &MidFrameReceiveHandler);
		}
	}

#if WITH_DEV_AUTOMATION_TESTS
	bool RunMidFrameReceiveHandlerForTest(const float MaxTickRate, double& OutWaitTime)
	{
		const bool bHandled = MidFrameReceiveHandler.HandleMaxTickRate(MaxTickRate);
		OutWaitTime = MidFrameReceiveHandler.GetLastHandledWaitTime();
		return bHandled;
	}
#endif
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
	DOREPLIFETIME_WITH_PARAMS_FAST(ANetworkPhysicsSnapshotReplicator, SlotGenerations, SlotParams);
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

void ANetworkPhysicsSnapshotReplicator::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority() && IsRunningDedicatedServer())
	{
		UE::NetworkPhysics::Private::AddMidFrameReceiveUser();
		bRegisteredMidFrameReceive = true;
	}
}

void ANetworkPhysicsSnapshotReplicator::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	using namespace UE::NetworkPhysics::Private;
	if (const TWeakObjectPtr<ANetworkPhysicsSnapshotReplicator>* Replicator = SnapshotReplicators.Find(GetWorld()); Replicator && Replicator->Get() == this)
	{
		SnapshotReplicators.Remove(GetWorld());
	}
	if (PostTickDispatchHandle.IsValid())
	{
		if (UWorld* World = GetWorld())
		{
			World->OnPostTickDispatch().Remove(PostTickDispatchHandle);
		}
		PostTickDispatchHandle.Reset();
	}
	PendingInputRelays.Reset();
	InputRelayLayouts.Reset();
	if (bRegisteredMidFrameReceive)
	{
		RemoveMidFrameReceiveUser();
		bRegisteredMidFrameReceive = false;
	}
	Super::EndPlay(EndPlayReason);
}

void ANetworkPhysicsSnapshotReplicator::QueueInputRelay(UNetworkPhysicsComponent* Component)
{
	UWorld* World = GetWorld();
	if (!Component || !World)
	{
		return;
	}
	if (!PostTickDispatchHandle.IsValid())
	{
		PostTickDispatchHandle = World->OnPostTickDispatch().AddUObject(this, &ANetworkPhysicsSnapshotReplicator::SendInputRelays);
	}
	PendingInputRelays.AddUnique(Component);
}

void ANetworkPhysicsSnapshotReplicator::SendInputRelays()
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::Private;
	if (PendingInputRelays.IsEmpty())
	{
		return;
	}
	CSV_SCOPED_TIMING_STAT(NetworkPhysicsSnapshot, InputRelay);

	UWorld* World = GetWorld();
	UNetDriver* NetDriver = World ? World->GetNetDriver() : nullptr;
	UReplicationSystem* ReplicationSystem = NetDriver ? NetDriver->GetReplicationSystem() : nullptr;
	const TArray<TWeakObjectPtr<UNetworkPhysicsComponent>> Pending = MoveTemp(PendingInputRelays);
	PendingInputRelays.Reset();
	if (!ReplicationSystem || !IsInputRelayEnabled())
	{
		return;
	}
	const bool bCompact = SnapshotCVars::bInputRelayCompact;

	// Each object's inputs are serialized once, then copied into the relay of each connection. The serialization needs the
	// flush's base frame, so a first pass collects the objects and their layouts.
	struct FPendingRelay
	{
		UNetworkPhysicsComponent* Component = nullptr;
		const FSnapshotTypeEntry* Type = nullptr;
		int32 SlotIndex = INDEX_NONE;
		uint8 QuantizationType = 0;
		uint32 OwnerConnectionId = 0;
		TUniquePtr<FNetworkPhysicsPayload> Layout;
	};
	TArray<FPendingRelay, TInlineAllocator<16>> Relays;
	TArray<FInputRelayRecordBits, TInlineAllocator<16>> Records;
	int32 RelayBaseFrame = 0;
	{
		FScopeLock Lock(&SnapshotSerializationLock);
		int32 BaseFrame = MAX_int32;
		for (const TWeakObjectPtr<UNetworkPhysicsComponent>& WeakComponent : Pending)
		{
			UNetworkPhysicsComponent* Component = WeakComponent.Get();
			if (!Component || !Component->bIsInNetworkPhysicsSnapshot || !Component->RelayInputs || !Component->RelayInputs->HasDataInHistory())
			{
				continue;
			}
			const int32 SlotIndex = Slots.IndexOfByKey(Component);
			const FSnapshotTypeEntry* Type = FindSnapshotType(Component->SnapshotTypeId);
			AActor* ComponentOwner = Component->GetOwner();
			if (SlotIndex == INDEX_NONE || !Type || !Type->InputHelper || !ComponentOwner)
			{
				continue;
			}
			// The newest input gives the layout; the client takes its layout from the newest snapshot input of the slot
			TUniquePtr<FNetworkPhysicsPayload> Layout = ExtractLatest(*Type->InputHelper, Component->RelayInputs.Get());
			if (!Layout)
			{
				continue;
			}
			FPendingRelay& Relay = Relays.AddDefaulted_GetRef();
			Relay.Component = Component;
			Relay.Type = Type;
			Relay.SlotIndex = SlotIndex;
			Relay.QuantizationType = Type->GetQuantizationType ? Type->GetQuantizationType(Component->ActorComponent.Get()) : 0;
			if (const UNetConnection* Connection = ComponentOwner->GetNetConnection())
			{
				Relay.OwnerConnectionId = Connection->GetConnectionHandle().GetParentConnectionId();
			}
			Relay.Layout = MoveTemp(Layout);
			BaseFrame = FMath::Min(BaseFrame, Component->RelayInputs->GetEarliestFrame());
		}
		RelayBaseFrame = FMath::Max(BaseFrame, 0);

		for (FPendingRelay& Relay : Relays)
		{
			UNetworkPhysicsComponent* Component = Relay.Component;
			const FNetworkPhysicsData& Layout = *static_cast<const FNetworkPhysicsData*>(Relay.Layout.Get());
			FInputRelayRecordBits& Record = Records.AddDefaulted_GetRef();
			Record.SlotIndex = static_cast<uint32>(Relay.SlotIndex);
			Record.SlotGeneration = GetSlotGeneration(Record.SlotIndex);
			Record.OwnerConnectionId = Relay.OwnerConnectionId;
			Record.LayoutHash = bCompact ? ComputeInputRelayLayoutHash(*Relay.Type, Relay.QuantizationType, Layout) : 0;
			if (!WriteInputRelayInputs(Component->RelayInputs, *Relay.Type, Relay.QuantizationType, bCompact ? &Layout : nullptr, RelayBaseFrame, Record))
			{
				UE_LOGF(LogNetworkPhysicsSnapshot, Error, "Failed to write the input relay for slot %d", Relay.SlotIndex);
				Records.Pop();
				continue;
			}
			Component->RelayInputsLastSentFrame = FMath::Max(Component->RelayInputsLastSentFrame, Component->RelayInputs->GetLatestFrame());
			if (Record.InputBits.NumBits > MaxInputRelayBits)
			{
				// A reader rejects a record this large, so the snapshot sends these frames
				Records.Pop();
			}
		}
	}
	if (Records.IsEmpty())
	{
		return;
	}

	static const UFunction* RelayFunction = ANetworkPhysicsSnapshotReplicator::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(ANetworkPhysicsSnapshotReplicator, MulticastReceiveInputRelay));
	// SendRPC reads the parameters through the function's property offsets, so the struct is the parameter block only at offset 0
	if (!ensure(RelayFunction && RelayFunction->ChildProperties && CastField<FProperty>(RelayFunction->ChildProperties)->GetOffset_ForUFunction() == 0))
	{
		return;
	}
	// Fortnite resets the send policies when its replication system starts, so the policy is set before each send
	ReplicationSystem->SetRPCSendPolicyFlags(RelayFunction, UE::Net::ENetObjectAttachmentSendPolicyFlags::SendImmediate);

	// Iris drops the oldest queued unreliable RPCs of an object past these counts, so a connection with more chunks flushes
	// first. SendImmediate RPCs use the out-of-band queue, whose capacity is the client to server queue size.
	static const IConsoleVariable* UnreliableRPCQueueSize = IConsoleManager::Get().FindConsoleVariable(TEXT("net.UnreliableRPCQueueSize"));
	static const IConsoleVariable* OutOfBandQueueSize = IConsoleManager::Get().FindConsoleVariable(TEXT("net.ClientToServerUnreliableRPCQueueSize"));
	const int32 MaxQueuedRelays = FMath::Max(FMath::Min(UnreliableRPCQueueSize ? UnreliableRPCQueueSize->GetInt() : 10, OutOfBandQueueSize ? OutOfBandQueueSize->GetInt() : 16), 1);

	int32 NumSent = 0;
	TArray<const FInputRelayRecordBits*, TInlineAllocator<16>> ConnectionRecords;
	for (UNetConnection* Connection : NetDriver->ClientConnections)
	{
		if (!IsValid(Connection))
		{
			continue;
		}
		const uint32 ConnectionId = Connection->GetConnectionHandle().GetParentConnectionId();
		int32 NumQueuedForConnection = 0;
		ConnectionRecords.Reset();
		for (const FInputRelayRecordBits& Record : Records)
		{
			if (Record.OwnerConnectionId == 0 || Record.OwnerConnectionId != ConnectionId)
			{
				ConnectionRecords.Add(&Record);
			}
		}

		for (int32 Start = 0; Start < ConnectionRecords.Num();)
		{
			int64 NumBits = MaxInputRelayHeaderBits + GetMaxInputRelayRecordBits(*ConnectionRecords[Start]);
			int32 End = Start + 1;
			while (End < ConnectionRecords.Num() && NumBits + GetMaxInputRelayRecordBits(*ConnectionRecords[End]) <= MaxInputRelayBits)
			{
				NumBits += GetMaxInputRelayRecordBits(*ConnectionRecords[End]);
				++End;
			}

			FNetBitWriter Writer(0);
			WriteInputRelay(Writer, bCompact, RelayBaseFrame, MakeArrayView(ConnectionRecords.GetData() + Start, End - Start));
			Start = End;

			if (NumQueuedForConnection >= MaxQueuedRelays)
			{
				NetDriver->PostDispatchSendUpdate();
				NumQueuedForConnection = 0;
				NumSent = 0;
			}

			FNetworkPhysicsInputRelay Relay;
			Relay.Payload = MakeShared<FInputRelayPayload>();
			Relay.Payload->Bits.NumBits = Writer.GetNumBits();
			Relay.Payload->Bits.Bytes = TArray<uint8>(Writer.GetData(), static_cast<int32>(Writer.GetNumBytes()));
			if (ReplicationSystem->SendRPC(ConnectionId, this, nullptr, RelayFunction, &Relay))
			{
				++NumSent;
				++NumQueuedForConnection;
				CSV_CUSTOM_STAT(NetworkPhysicsSnapshot, InputRelayCount, 1, ECsvCustomStatOp::Accumulate);
				CSV_CUSTOM_STAT(NetworkPhysicsSnapshot, InputRelayBits, static_cast<int32>(Writer.GetNumBits()), ECsvCustomStatOp::Accumulate);
			}
		}
	}

	// UNetDriver::PostTickDispatch registered first, so its out-of-band send ran before this callback
	if (NumSent > 0)
	{
		NetDriver->PostDispatchSendUpdate();
	}
}

void ANetworkPhysicsSnapshotReplicator::MulticastReceiveInputRelay_Implementation(const FNetworkPhysicsInputRelay& Relay)
{
	CSV_SCOPED_TIMING_STAT(NetworkPhysicsSnapshot, InputRelayApply);
	// The server sends the relay to each connection, without the inputs of the objects that the connection owns
	if (HasAuthority() || !Relay.Payload || Relay.Payload->Bits.NumBits <= 0)
	{
		return;
	}
	TArray<UE::NetworkPhysics::FInputRelayRecord> Records;
	int32 NumDropped = 0;
	{
		FScopeLock Lock(&UE::NetworkPhysics::Private::SnapshotSerializationLock);
		FNetBitReader Reader(nullptr, Relay.Payload->Bits.Bytes.GetData(), Relay.Payload->Bits.NumBits);
		NumDropped = UE::NetworkPhysics::Private::ReadInputRelay(Reader
			, [this](const uint32 SlotIndex, UE::NetworkPhysics::FInputRelaySlot& OutSlot)
			{
				return GetInputRelaySlot(SlotIndex, OutSlot);
			}, Records);
	}
	// A record is dropped while this client has no snapshot input for the slot, or when its layout differs from the
	// server's. The snapshot still delivers those inputs.
	CSV_CUSTOM_STAT(NetworkPhysicsSnapshot, InputRelayDropped, NumDropped, ECsvCustomStatOp::Accumulate);
	for (UE::NetworkPhysics::FInputRelayRecord& Record : Records)
	{
		UNetworkPhysicsComponent* Component = Slots.IsValidIndex(Record.SlotIndex) ? Slots[Record.SlotIndex].Get() : nullptr;
		// The server can give a free slot to a new object before this client receives the new slots
		if (!IsValid(Component) || Component->SnapshotTypeId != Record.TypeId)
		{
			continue;
		}
		Component->ApplySnapshotRecord(nullptr, Record.Inputs.Get());
	}
}

bool ANetworkPhysicsSnapshotReplicator::GetInputRelaySlot(const uint32 SlotIndex, UE::NetworkPhysics::FInputRelaySlot& OutSlot)
{
	using namespace UE::NetworkPhysics;
	UNetworkPhysicsComponent* Component = Slots.IsValidIndex(SlotIndex) ? Slots[SlotIndex].Get() : nullptr;
	const UE::NetworkPhysics::Private::FSnapshotTypeEntry* Type = IsValid(Component) ? UE::NetworkPhysics::Private::FindSnapshotType(Component->SnapshotTypeId) : nullptr;
	if (!Type || !Type->InputHelper)
	{
		return false;
	}

	TSharedPtr<FNetworkPhysicsInputRelayLayout>& Entry = InputRelayLayouts.FindOrAdd(SlotIndex);
	const uint8 SlotGeneration = GetSlotGeneration(SlotIndex);
	if (Entry.IsValid() && Entry->Slot.SlotGeneration != SlotGeneration)
	{
		// The layout of another object in the slot
		Entry.Reset();
	}
	FSnapshotPayload* Current = Snapshot.Payload.GetReference();
	if (!Entry.IsValid() || Entry->CheckedPayload.GetReference() != Current)
	{
		// A newer snapshot with inputs for the slot replaces the layout; one without keeps the layout of the older snapshot
		FSnapshotRecord* Record = UE::NetworkPhysics::Private::FindRecord(Current, SlotIndex);
		if (Record && Record->TypeId == Component->SnapshotTypeId && Record->Inputs.IsValid() && Record->Inputs->HasDataInHistory())
		{
			if (TUniquePtr<FNetworkPhysicsPayload> Layout = UE::NetworkPhysics::Private::ExtractLatest(*Type->InputHelper, Record->Inputs.Get()))
			{
				if (!Entry.IsValid())
				{
					Entry = MakeShared<FNetworkPhysicsInputRelayLayout>();
				}
				Entry->Layout = MoveTemp(Layout);
				Entry->Slot.SlotGeneration = SlotGeneration;
				Entry->Slot.TypeId = Component->SnapshotTypeId;
				Entry->Slot.QuantizationType = Type->GetQuantizationType ? Type->GetQuantizationType(Component->ActorComponent.Get()) : 0;
				Entry->Slot.Layout = static_cast<const FNetworkPhysicsData*>(Entry->Layout.Get());
				Entry->Slot.LayoutHash = UE::NetworkPhysics::Private::ComputeInputRelayLayoutHash(*Type, Entry->Slot.QuantizationType, *Entry->Slot.Layout);
			}
		}
		if (Entry.IsValid())
		{
			Entry->CheckedPayload = Current;
		}
	}
	// A slot without a layout still reads the encoding of the snapshot, which carries the layout
	OutSlot.SlotGeneration = SlotGeneration;
	OutSlot.TypeId = Component->SnapshotTypeId;
	OutSlot.QuantizationType = Type->GetQuantizationType ? Type->GetQuantizationType(Component->ActorComponent.Get()) : 0;
	if (Entry.IsValid() && Entry->Slot.Layout && Entry->Slot.TypeId == Component->SnapshotTypeId)
	{
		OutSlot.Layout = Entry->Slot.Layout;
		OutSlot.LayoutHash = Entry->Slot.LayoutHash;
	}
	return true;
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
		SlotGenerations.SetNumZeroed(Slots.Num());
		SlotGenerations[FreeIndex] = static_cast<uint8>((SlotGenerations[FreeIndex] + 1) & ((1U << SlotGenerationBits) - 1U));
	}
	else if (Slots.Num() < MaxSlots)
	{
		Slots.Add(Component);
		SlotGenerations.SetNumZeroed(Slots.Num());
	}
	else
	{
		return false;
	}
	MARK_PROPERTY_DIRTY_FROM_NAME(ANetworkPhysicsSnapshotReplicator, Slots, this);
	MARK_PROPERTY_DIRTY_FROM_NAME(ANetworkPhysicsSnapshotReplicator, SlotGenerations, this);
	return true;
}

uint8 ANetworkPhysicsSnapshotReplicator::GetSlotGeneration(const uint32 SlotIndex) const
{
	return SlotGenerations.IsValidIndex(SlotIndex) ? SlotGenerations[SlotIndex] : 0;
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
		const UE::NetworkPhysics::Private::FSnapshotTypeEntry* Type = UE::NetworkPhysics::Private::FindSnapshotType(Component->SnapshotTypeId);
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
			Out.Location[0] = UE::NetworkPhysics::Private::Quantize100(Movement.Location.X);
			Out.Location[1] = UE::NetworkPhysics::Private::Quantize100(Movement.Location.Y);
			Out.Location[2] = UE::NetworkPhysics::Private::Quantize100(Movement.Location.Z);
			Out.LinearVelocity[0] = UE::NetworkPhysics::Private::Quantize100(Movement.LinearVelocity.X);
			Out.LinearVelocity[1] = UE::NetworkPhysics::Private::Quantize100(Movement.LinearVelocity.Y);
			Out.LinearVelocity[2] = UE::NetworkPhysics::Private::Quantize100(Movement.LinearVelocity.Z);
			Out.AngularVelocity[0] = UE::NetworkPhysics::Private::Quantize100(Movement.AngularVelocity.X);
			Out.AngularVelocity[1] = UE::NetworkPhysics::Private::Quantize100(Movement.AngularVelocity.Y);
			Out.AngularVelocity[2] = UE::NetworkPhysics::Private::Quantize100(Movement.AngularVelocity.Z);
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
				Out.Acceleration[0] = UE::NetworkPhysics::Private::Quantize100(Movement.Acceleration.X);
				Out.Acceleration[1] = UE::NetworkPhysics::Private::Quantize100(Movement.Acceleration.Y);
				Out.Acceleration[2] = UE::NetworkPhysics::Private::Quantize100(Movement.Acceleration.Z);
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
