// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Utf8String.h"
#include "Containers/BitArray.h"
#include "Net/Core/NetBitArray.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "VersePredictsTypes.h"

namespace VersePredictsNet
{
	namespace Config
	{
		inline constexpr int32 ReplicationChunkSizeBytes = 16384;

		inline constexpr int32 PacketCompressionThresholdBytes = 128;

		inline constexpr int32 MaxClients = 128;
	}

	template <typename KeyType, typename ValueType>
	using TWeakObjMap = TMap<TWeakObjectPtr<KeyType>,
							 ValueType,
							 FDefaultSetAllocator,
							 TWeakObjectPtrMapKeyFuncs<TWeakObjectPtr<KeyType>, ValueType>>;

	template <typename KeyType>
	using TWeakObjSet = TSet<TWeakObjectPtr<KeyType>,
							 TWeakObjectPtrSetKeyFuncs<TWeakObjectPtr<KeyType>, /* allow duplicate keys = */ false>,
							 FDefaultSetAllocator>;

	struct FChunk
	{
		TArray<uint8> Data;
		int32 Pos{0};
	};

	struct FValueRef
	{
		FProperty* Prop{nullptr};
		void* Data{nullptr};
		bool IsValid() const { return Prop && Data; }
		friend bool operator==(const FValueRef&, const FValueRef&) = default;
	};
	inline uint32 GetTypeHash(const FValueRef& Value)
	{
		const auto& [A, B] = Value;
		return HashCombine(::GetTypeHash(A), ::GetTypeHash(B));
	}

	struct FChunkHeader
	{
		uint8 bIsLastChunk{false};
		int32 ChunkOffset{0};
		int16 ChunkSize{0};
	};

	struct FClientErrorReport
	{
		Verse::ERuntimeDiagnostic Diagnostic{};
		FUtf8String Message;
		FUtf8String Callstack;
	};

	inline void EnsureNumBits(UE::Net::FNetBitArray& Bits, uint32 RequiredSlot)
	{
		if (RequiredSlot >= Bits.GetNumBits())
		{
			Bits.SetNumBits(RequiredSlot + 1);
		}
	}

	struct FNodeSet
	{
		bool Contains(FVersePredictsNode N) const { return Bits[IndexOf(N)]; }
		void Set(FVersePredictsNode N, bool V) { Bits[IndexOf(N)] = V; }
		void Add(FVersePredictsNode N) { Bits[IndexOf(N)] = true; }
		bool Remove(FVersePredictsNode N)
		{
		  bool bWasSet = Bits[IndexOf(N)];
		  Bits[IndexOf(N)] = false;
		  return bWasSet;
		}

		void Add(const FNodeSet& Other)
		{
			Bits.CombineWithBitwiseOR(Other.Bits, EBitwiseOperatorFlags::MinSize);
		}

		void Remove(const FNodeSet& Other)
		{
			Bits.CombineWithBinaryOp(Other.Bits, EBitwiseOperatorFlags::MinSize,
				[](uint32 A, uint32 B) { return A & ~B; });
		}

		void Intersect(const FNodeSet& Other)
		{
			Bits.CombineWithBitwiseAND(Other.Bits, EBitwiseOperatorFlags::MaxSize);
		}

		FNodeSet& SetAll(bool B)
		{
			Bits = BitArray{B, Config::MaxClients};
			return *this;
		}

		bool IsEmpty() const { return !Bits.Contains(true); }

		FVersePredictsNode First() const
		{
			int32 I = Bits.Find(true);
			return I != INDEX_NONE ? FVersePredictsNode{I} : FVersePredictsNode{};
		}

		template <typename F>
		void ForEach(F&& Func) const
		{
			for (TConstSetBitIterator<Alloc> It(Bits); It; ++It)
			{
				Func(FVersePredictsNode{static_cast<int32>(It.GetIndex())});
			}
		}

	private:
		static constexpr int32 NumWords = Config::MaxClients / 32;
		using Alloc = TFixedAllocator<NumWords>;
		using BitArray = TBitArray<Alloc>;
		BitArray Bits{false, Config::MaxClients};

		static int32 IndexOf(FVersePredictsNode N)
		{
			check(N.IsValid() && N.Value < Config::MaxClients);
			return N.Value;
		}
	};

	template <typename ValueType>
	class TCellTable
	{
		static constexpr int32 NumKinds = FVersePredictsID::NumKinds;

		struct FKindData
		{
			TArray<ValueType> Values;
			TArray<uint64> Generations;
			UE::Net::FNetBitArray LiveBits;

			void EnsureSlot(uint32 Slot)
			{
				uint32 Required = Slot + 1;
				if (Required > LiveBits.GetNumBits())
				{
					Values.SetNum(static_cast<int32>(Required));
					Generations.SetNum(static_cast<int32>(Required));
					LiveBits.SetNumBits(Required);
				}
			}

			uint32 AllocateSlot()
			{
				// Skip slot 0 — reserved as invalid
				uint32 FreeIdx = LiveBits.FindFirstZero(1);
				if (FreeIdx == UE::Net::FNetBitArrayBase::InvalidIndex)
				{
					FreeIdx = FMath::Max(LiveBits.GetNumBits(), 1u);
					EnsureSlot(FreeIdx);
				}
				checkf(uint64{FreeIdx} <= FVersePredictsID::SeqMask,
					TEXT("Predicts slot %u exceeds %llu-bit Seq field"), FreeIdx, FVersePredictsID::SeqBits);
				LiveBits.SetBit(FreeIdx);

				++Generations[FreeIdx];
				return FreeIdx;
			}

			void ReleaseSlot(uint32 Slot)
			{
				check(Slot > 0 && Slot < LiveBits.GetNumBits() && LiveBits.GetBit(Slot));
				LiveBits.ClearBit(Slot);

				Values[Slot] = ValueType{};
			}

			// Returns LiveBits.GetNumBits() (end sentinel) if no live slot >= StartSlot.
			uint32 FindNextLive(uint32 StartSlot) const
			{
				uint32 Start = FMath::Max(StartSlot, 1u);
				uint32 NumBits = LiveBits.GetNumBits();
				if (Start >= NumBits)
				{
					return NumBits;
				}
				uint32 Found = LiveBits.FindFirstOne(Start);
				return (Found != UE::Net::FNetBitArrayBase::InvalidIndex) ? Found : NumBits;
			}
		};

		FKindData PerKind[NumKinds];

		static int32 KindIndex(EPredictsKind Kind)
		{
			return static_cast<int32>(Kind);
		}

		FKindData& DataForKind(EPredictsKind Kind)
		{
			return PerKind[KindIndex(Kind)];
		}

		const FKindData& DataForKind(EPredictsKind Kind) const
		{
			return PerKind[KindIndex(Kind)];
		}

		bool IsLiveAndValid(EPredictsKind Kind, uint32 Slot, uint64 Gen) const
		{
			const FKindData& Data = DataForKind(Kind);
			return Slot > 0
				&& Slot < Data.LiveBits.GetNumBits()
				&& Data.LiveBits.GetBit(Slot)
				&& Data.Generations[Slot] == Gen;
		}

	public:
		uint32 NumBitsOfKind(EPredictsKind Kind) const
		{
			return DataForKind(Kind).LiveBits.GetNumBits();
		}

		FVersePredictsID AllocateID(EPredictsKind Kind)
		{
			FKindData& Data = DataForKind(Kind);
			uint32 Slot = Data.AllocateSlot();
			uint64 Gen = Data.Generations[Slot];
			FVersePredictsID Result{Kind, Slot, Gen};
			check(Result.IsValid());
			return Result;
		}

		template <typename RefType>
		ValueType& Add(FVersePredictsID ID, RefType&& Value)
		{
			EPredictsKind Kind = ID.Kind();
			uint32 Slot = ID.Seq();
			FKindData& Data = DataForKind(Kind);
			Data.EnsureSlot(Slot);
			Data.LiveBits.SetBit(Slot);
			Data.Generations[Slot] = ID.Gen();
			Data.Values[Slot] = ::Forward<RefType>(Value);
			return Data.Values[Slot];
		}

		FVersePredictsID IDAt(EPredictsKind Kind, uint32 Slot) const
		{
			const FKindData& Data = DataForKind(Kind);
			check(Slot < static_cast<uint32>(Data.Generations.Num()));
			return FVersePredictsID{Kind, Slot, Data.Generations[Slot]};
		}

		ValueType* Find(FVersePredictsID ID)
		{
			if (!IsLiveAndValid(ID.Kind(), ID.Seq(), ID.Gen()))
			{
				return nullptr;
			}
			return &DataForKind(ID.Kind()).Values[ID.Seq()];
		}

		bool Contains(FVersePredictsID ID)
		{
			return IsLiveAndValid(ID.Kind(), ID.Seq(), ID.Gen());
		}

		ValueType& FindChecked(FVersePredictsID ID)
		{
			ValueType* Result = Find(ID);
			check(Result);
			return *Result;
		}

		void Remove(FVersePredictsID ID)
		{
			if (IsLiveAndValid(ID.Kind(), ID.Seq(), ID.Gen()))
			{
				DataForKind(ID.Kind()).ReleaseSlot(ID.Seq());
			}
		}

		struct FKindEntry
		{
			FVersePredictsID Key;
			ValueType& Value;
		};

		struct FKindView
		{
			FKindData& Data;
			EPredictsKind Kind;

			struct FViewIterator
			{
				FKindData* Data;
				EPredictsKind Kind;
				uint32 Index;

				FViewIterator(FKindData& InData, EPredictsKind InKind, uint32 Start)
					: Data{&InData}, Kind{InKind}, Index{Start}
				{
				}

				bool operator!=(const FViewIterator& Other) const
				{
					return Index != Other.Index;
				}

				FViewIterator& operator++()
				{
					Index = Data->FindNextLive(Index + 1);
					return *this;
				}

				FKindEntry operator*() const
				{
					FVersePredictsID CellID{Kind, Index, Data->Generations[Index]};
					return FKindEntry{CellID, Data->Values[Index]};
				}
			};

			FViewIterator begin()
			{
				return FViewIterator{Data, Kind, Data.FindNextLive(1)};
			}

			FViewIterator end()
			{
				return FViewIterator{Data, Kind, Data.LiveBits.GetNumBits()};
			}
		};

		FKindView OfKind(EPredictsKind Kind)
		{
			return FKindView{DataForKind(Kind), Kind};
		}

	};

	inline FAnsiString& StringCellValue(TCellTable<FPredictsCell>& Cells, FVersePredictsID StringID)
	{
		FPredictsCell* StringCell = Cells.Find(StringID);
		check(StringCell && StringCell->String);
		return *StringCell->String;
	}

	struct FDirtyCells
	{
		static constexpr int32 NumKinds = FVersePredictsID::NumKinds;

		UE::Net::FNetBitArray DirtyBits[Config::MaxClients][NumKinds];
		TMap<FVersePredictsID, TMap<FAnsiString, FNodeSet>> DirtyFields;

		void MarkDirty(FVersePredictsID CellID, FVersePredictsNode Node)
		{
			uint32 Slot = CellID.Seq();
			UE::Net::FNetBitArray& Bits = DirtyBits[Node.Value][int32(CellID.Kind())];
			EnsureNumBits(Bits, Slot);
			Bits.SetBit(Slot);
		}

		void MarkFieldDirty(FVersePredictsID CellID, const FAnsiString& FieldName, FVersePredictsNode Node)
		{
			check(!FieldName.IsEmpty());
			MarkDirty(CellID, Node);
			DirtyFields.FindOrAdd(CellID).FindOrAdd(FieldName).Add(Node);
		}

		void ClearNodes(const FNodeSet& Nodes)
		{
			Nodes.ForEach([&](FVersePredictsNode Node)
			{
				for (int32 KindIdx = 0; KindIdx < NumKinds; ++KindIdx)
				{
					DirtyBits[Node.Value][KindIdx].ClearAllBits();
				}
			});

			for (auto FieldIt = DirtyFields.CreateIterator(); FieldIt; ++FieldIt)
			{
				auto& [CellID, Vars] = *FieldIt;
				for (auto VarIt = Vars.CreateIterator(); VarIt; ++VarIt)
				{
					auto& [VarName, FieldNodes] = *VarIt;
					FieldNodes.Remove(Nodes);
					if (FieldNodes.IsEmpty())
					{
						VarIt.RemoveCurrent();
					}
				}
				if (Vars.IsEmpty())
				{
					FieldIt.RemoveCurrent();
				}
			}
		}

		/**
		 * Forgets FieldName of CellID for every node.
		 * A node's cell bit goes with its last field,
		 * since the pass sends a dirty object with the fields marked for that node.
		 */
		void ClearFieldDirty(FVersePredictsID CellID, const FAnsiString& FieldName)
		{
			TMap<FAnsiString, FNodeSet>* Fields = DirtyFields.Find(CellID);
			FNodeSet Uncovered;
			if (Fields == nullptr || !Fields->RemoveAndCopyValue(FieldName, Uncovered))
			{
				return;
			}
			for (const auto& [OtherField, Nodes] : *Fields)
			{
				Uncovered.Remove(Nodes);
			}
			if (Fields->IsEmpty())
			{
				DirtyFields.Remove(CellID);
			}
			Uncovered.ForEach([this, CellID](FVersePredictsNode Node)
			{
				UE::Net::FNetBitArray& Bits = DirtyBits[Node.Value][int32(CellID.Kind())];
				if (CellID.Seq() < Bits.GetNumBits())
				{
					Bits.ClearBit(CellID.Seq());
				}
			});
		}

		void ClearForAllClients(FVersePredictsID CellID)
		{
			uint32 Slot = CellID.Seq();
			int32 KindIdx = int32(CellID.Kind());
			for (int32 NodeIdx = 0; NodeIdx < Config::MaxClients; ++NodeIdx)
			{
				UE::Net::FNetBitArray& Bits = DirtyBits[NodeIdx][KindIdx];
				if (Slot < Bits.GetNumBits())
				{
					Bits.ClearBit(Slot);
				}
			}
			DirtyFields.Remove(CellID);
		}

		void Empty()
		{
			for (int32 NodeIdx = 0; NodeIdx < Config::MaxClients; ++NodeIdx)
			{
				for (int32 KindIdx = 0; KindIdx < NumKinds; ++KindIdx)
				{
					DirtyBits[NodeIdx][KindIdx] = UE::Net::FNetBitArray();
				}
			}
			DirtyFields.Empty();
		}

		bool IsEmpty() const
		{
			if (!DirtyFields.IsEmpty())
			{
				return false;
			}
			for (int32 NodeIdx = 0; NodeIdx < Config::MaxClients; ++NodeIdx)
			{
				for (int32 KindIdx = 0; KindIdx < NumKinds; ++KindIdx)
				{
					if (DirtyBits[NodeIdx][KindIdx].IsAnyBitSet())
					{
						return false;
					}
				}
			}
			return true;
		}
	};

	struct FPendingClientUpdate
	{
		TMap<FVersePredictsID, TMap<FAnsiString, FValueRef>> AllPredictsVars;
		TArray<TPair<FVersePredictsID, FPredictsCell::FFunc>> PendingFuncCells;
		TSet<FVersePredictsID> DeadCells;
		TArray<TFunction<void()>> ClientPostReplicationThunks;
	};

	struct FNetRelevancyState
	{
		UE::Net::FNetBitArray ObjectRelevancy[Config::MaxClients];
		UE::Net::FNetBitArray InitializedRelevancy[Config::MaxClients];
		TMap<FVersePredictsID, FNodeSet> Changes;
		// Referenced UObject -> referencing UObject -> the referencing UObject's fields that hold the reference.
		// Keyed by UObject because the object cell ID of either one changes when its Iris handle does.
		TWeakObjMap<UObject, TWeakObjMap<UObject, TSet<FAnsiString>>> Dependents;

		bool IsInitialized(int32 ClientIndex, uint32 Slot) const
		{
			return Slot < InitializedRelevancy[ClientIndex].GetNumBits()
				&& InitializedRelevancy[ClientIndex].GetBit(Slot);
		}

		bool IsRelevant(int32 ClientIndex, uint32 Slot) const
		{
			return Slot < ObjectRelevancy[ClientIndex].GetNumBits()
				&& ObjectRelevancy[ClientIndex].GetBit(Slot);
		}

		void SetRelevant(int32 ClientIndex, uint32 Slot, bool bRelevant)
		{
			EnsureNumBits(ObjectRelevancy[ClientIndex], Slot);
			ObjectRelevancy[ClientIndex].SetBitValue(Slot, bRelevant);
		}

		void MarkInitialized(int32 ClientIndex, uint32 Slot)
		{
			EnsureNumBits(InitializedRelevancy[ClientIndex], Slot);
			InitializedRelevancy[ClientIndex].SetBit(Slot);
		}

		void MarkInitializedForClients(uint32 Slot, const FNodeSet& Clients)
		{
			Clients.ForEach([&](FVersePredictsNode ClientNode)
			{
				MarkInitialized(ClientNode.Value, Slot);
			});
		}

		void SetRelevantForClients(uint32 Slot, const FNodeSet& Clients)
		{
			Clients.ForEach([&](FVersePredictsNode ClientNode)
			{
				SetRelevant(ClientNode.Value, Slot, true);
			});
		}

		void ClearSlot(uint32 Slot)
		{
			for (int32 ClientIdx = 0; ClientIdx < Config::MaxClients; ++ClientIdx)
			{
				if (Slot < InitializedRelevancy[ClientIdx].GetNumBits())
				{
					InitializedRelevancy[ClientIdx].ClearBit(Slot);
				}
				if (Slot < ObjectRelevancy[ClientIdx].GetNumBits())
				{
					ObjectRelevancy[ClientIdx].ClearBit(Slot);
				}
			}
		}

		void ClearClient(FVersePredictsNode ClientNode)
		{
			ObjectRelevancy[ClientNode.Value].ClearAllBits();
			InitializedRelevancy[ClientNode.Value].ClearAllBits();
		}

		FNodeSet GetRelevantClients(uint32 Slot, const FNodeSet& Candidates) const
		{
			FNodeSet Result;
			Candidates.ForEach([&](FVersePredictsNode ClientNode)
			{
				if (IsRelevant(ClientNode.Value, Slot))
				{
					Result.Add(ClientNode);
				}
			});
			return Result;
		}

		void RemoveDependentsOfCollectedObjects()
		{
			using FReferencers = TWeakObjMap<UObject, TSet<FAnsiString>>;
			using FReferenced = TWeakObjMap<UObject, FReferencers>;

			for (FReferenced::TIterator ReferencedIt{Dependents.CreateIterator()}; ReferencedIt; ++ReferencedIt)
			{
				if (!ReferencedIt.Key().IsValid())
				{
					ReferencedIt.RemoveCurrent();
					continue;
				}

				for (FReferencers::TIterator ReferencerIt{ReferencedIt.Value().CreateIterator()}; ReferencerIt; ++ReferencerIt)
				{
					if (!ReferencerIt.Key().IsValid())
					{
						ReferencerIt.RemoveCurrent();
					}
				}
				if (ReferencedIt.Value().IsEmpty())
				{
					ReferencedIt.RemoveCurrent();
				}
			}
		}
	};

	struct FReplicationContext
	{
		// core
		FArchive* Ar = {};
		FNodeSet Clients;
		FVersePredictsNode CallerNode;
		FVersePredictsNode ClientNode;

		// shared data
		FDirtyCells* DirtyCells = {};
		TSet<FVersePredictsID>* DeadCells = {};
		TCellTable<FPredictsCell>* Cells = {};

		// shared callbacks
		TFunction<void(FVersePredictsID, const FAnsiString&, FValueRef&)> GetObjectField;
		TFunction<FProperty*(UClass*, const FAnsiString&)> GetFieldProperty;
		TFunction<UObject*(FVersePredictsID)> FindObjectWithID;

		// server-only data
		FNetRelevancyState* NetRelevancyState = {};
		const UE::Net::FNetBitArray* Sendable[Config::MaxClients][FVersePredictsID::NumKinds] = {};

		// server-only callbacks
		TFunction<FVersePredictsID(UObject*)> ServerFindObjectID;
#if WITH_VERSE_VM
		TFunction<FVersePredictsID(Verse::VObject*)> ServerFindVObjectStubID;
#endif
		TFunction<FPredictsCell::FObjectHeader&(FVersePredictsID, UObject*)> ServerGetObjectNetID;

		// server-only scratch
		TSet<UObject*> ServerCurrentFieldDependencies;
		bool bServerSerializedAnything = {};

		// client-only data
		TArray<TFunction<void()>>* ClientPostReplicationThunks = {};
		TMap<FVersePredictsID, bool>* ClientObjectRelevancy = {};
		TArray<TPair<FVersePredictsID, FPredictsCell::FFunc>>* ClientPendingFuncCells = {};
		TMap<FVersePredictsID, TArray<FVersePredictsID>>* ClientFuncIDsByContext = {};

		// client-only callbacks
		TFunction<UClass*(const FString&)> ClientTryLoadClass;
		TFunction<void()> ClientReleaseClassPins;
		TFunction<UObject*(FVersePredictsID)> ClientTryLoadObject;
		TFunction<void(FVersePredictsID, UObject*)> ClientDeferSetManagedObjectID;
		TFunction<void(FVersePredictsID)> ClientUnlinkCell;
		TFunction<bool(FVersePredictsID)> ClientIsValidObject;
		TFunction<void(const TArray<TPair<FVersePredictsID, FPredictsCell::FFunc>>&)> ClientOnFuncCellsApplied;
	};
}
