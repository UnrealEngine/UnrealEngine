// Copyright Epic Games, Inc. All Rights Reserved.

#include "StructUtils/StructTypeBitSet.h"
#include "StructUtils/SharedStruct.h"
#include "Misc/ScopeLock.h"
#include "Serialization/Archive.h"


DEFINE_LOG_CATEGORY_STATIC(LogStructUtils, Warning, All);

namespace UE::StructUtils
{
	bool IsNeutralizedStructSentinel(TNotNull<const UStruct*> InStructType)
	{
		if (InStructType == FNeutralizedStructSentinel::StaticStruct())
		{
			// neutralized stragglers flowing through bitset queries get silently neutral answers; log so they
			// remain observable without ensure noise
			UE_LOG(LogStructUtils, Verbose, TEXT("A neutralized shared-struct block's sentinel type flowed through a bitset query"));
			return true;
		}
		return false;
	}

	bool ValidateBitSetAllocationSize(const TCHAR* KnobName, const int32 Value)
	{
		struct FKnobValue
		{
			FString Name;
			int32 Value;
		};
		// function-local statics so the registry is safely usable from static initializers of other translation
		// units. The name is stored as a copy so entries survive their registering module getting unloaded, and
		// the lock retires any reliance on module loads being serialized.
		static FCriticalSection RegistryLock;
		static TArray<FKnobValue, TInlineAllocator<4>> SeenValues;

		FScopeLock Lock(&RegistryLock);

		for (const FKnobValue& Seen : SeenValues)
		{
			// note that FString::operator== compares case-insensitively, hence the explicit case-sensitive form
			if (Seen.Name.Equals(KnobName, ESearchCase::CaseSensitive))
			{
				if (Seen.Value != Value)
				{
					// runs during static initialization of the divergent module, potentially before logging is
					// up, hence the low-level fatal rather than checkf
					LowLevelFatalError(TEXT("Conflicting values of %s across modules: %d vs %d. The value affects bitset layouts ")
						TEXT("shared across module boundaries and must be identical in every module: set it via GlobalDefinitions ")
						TEXT("in the target's Target.cs, never per-module.")
						, KnobName, Seen.Value, Value);
				}
				return true;
			}
		}

		SeenValues.Add({ KnobName, Value });
		return true;
	}
}

namespace FBitSetSerializationDictionary
{
	TMap<uint32 /*CurrentStoredTypesHash*/, const FStructTracker* /*Tracker*/> TrackerMap;
	TMap<uint32 /*NotUpToDateStoredTypesHash*/, TArray<int32> /*Mapping*/> BitMappings;

	void RegisterHash(const uint32 SerializationHash, const FStructTracker& Tracker)
	{
		if (const FStructTracker** StoredTracer = TrackerMap.Find(SerializationHash))
		{
			CA_SUPPRESS(6269); // warning C6269: Possibly incorrect order of operations.
			// disabling the warning since it's wrong. 
			// adding:
			//		const FStructTracker* StoredTracerPtr = *StoredTracer;
			// and then using StoredTracerPtr clears out the warning.
			ensureMsgf(((*StoredTracer) == nullptr) || ((*StoredTracer) == &Tracker)
				, TEXT("Hash conflict when registering a FStructTracker instance"));
		}
		TrackerMap.Add(SerializationHash, &Tracker);
	}

	const FStructTracker** GetTracker(const uint32 SerializationHash)
	{
		return TrackerMap.Find(SerializationHash);
	}

	TArray<int32>& GetOrCreateBitMapping(const uint32 SerializationHash)
	{
		return BitMappings.FindOrAdd(SerializationHash);
	}

	void UnregisterTracker(const FStructTracker& Tracker)
	{
		for (auto It = TrackerMap.CreateIterator(); It; ++It)
		{
			if (It->Value == &Tracker)
			{
				// note that we're not bailing out once the entry is removes, since
				// Trackers are being registered for all the hashes calculated as 
				// the new types to track get added
				It.RemoveCurrent();
			}
		}
	}
}


//-----------------------------------------------------------------------------
// FStructTracker
//-----------------------------------------------------------------------------
FStructTracker::FStructTracker(const FBaseStructGetter& InBaseStructGetter)
	: BaseStructGetter(InBaseStructGetter)
	, TypeVerification([this](const UStruct* InStruct)
		{
			return InStruct != nullptr && InStruct->IsChildOf(GetBaseType());
		})
{
}

FStructTracker::FStructTracker(const UStruct* InBaseType, const FTypeValidation& InTypeVerification)
	: TypeVerification(InTypeVerification 
		? InTypeVerification
		: [this](const UStruct* Struct)
			{
				return Struct && this->GetBaseType() && Struct->IsChildOf(this->BaseType);
			})
	, BaseType(InBaseType)
{
}

FStructTracker::~FStructTracker()
{
	FBitSetSerializationDictionary::UnregisterTracker(*this);
}

FORCEINLINE const UStruct* FStructTracker::GetBaseType() const
{
	return BaseType ? BaseType : (BaseStructGetter ? (BaseType = BaseStructGetter()) : nullptr);
}

int32 FStructTracker::FindOrAddStructTypeIndex(TNotNull<const UStruct*> InStructType)
{
	// Get existing index...
	const uint32 Hash = PointerHash(InStructType);
	const FSetElementId ElementId = StructTypeToIndexSet.FindIdByHash(Hash, Hash);

	if (LIKELY(ElementId.IsValidId()))
	{
		const int32 FoundIndex = ElementId.AsInteger();
		// Once any type has ever been dead-marked, a hash hit can denote a stale entry: the hash maps a pointer,
		// and a dead type's address can get recycled for an unrelated type. The stored weak pointer carries the
		// serial number detecting that, so validate against it and treat a mismatch as a miss.
		if (LIKELY(!bEverHadTypeDeadMarked) || StructTypesList[FoundIndex].GetEvenIfUnreachable() == InStructType)
		{
			return FoundIndex;
		}
	}

	// A primary-lookup miss can still denote a known type routed via the alias map (a type revived from quarantine
	// under a new pointer, or a type registered under a salted key due to a recycled-address hash collision).
	// Consulting the aliases here keeps such types' steady-state lookups at a single extra map probe, rather than
	// paying RegisterImplementation's type verification on every call.
	if (StructTypeHashAliases.Num() > 0)
	{
		for (TMultiMap<uint32, int32>::TConstKeyIterator It(StructTypeHashAliases, Hash); It; ++It)
		{
			// aliases map a pointer hash; the stored weak pointers are the identity check
			if (StructTypesList[It.Value()].GetEvenIfUnreachable() == InStructType)
			{
				return It.Value();
			}
		}
	}

	return RegisterImplementation(InStructType, /*bCheckExisting=*/false);
}

int32 FStructTracker::RegisterImplementation(TNotNull<const UStruct*> InStructType, const bool bCheckExisting)
{
	if (!ensureMsgf(TypeVerification(InStructType)
		, TEXT("Unable to register %s singe it fails the validation test.")
		, *InStructType->GetName()))
	{
		return INDEX_NONE;
	}

	const uint32 Hash = PointerHash(InStructType);
	if (bCheckExisting)
	{
		const FSetElementId ElementId = StructTypeToIndexSet.FindIdByHash(Hash, Hash);
		if (ElementId.IsValidId())
		{
			const int32 FoundIndex = ElementId.AsInteger();
			// see FindOrAddStructTypeIndex for why hash hits require validation once any type has ever been dead-marked
			if (LIKELY(!bEverHadTypeDeadMarked) || StructTypesList[FoundIndex].GetEvenIfUnreachable() == InStructType)
			{
				return FoundIndex;
			}
		}
	}

	// A primary-lookup miss can still denote a known type: either a type already routed via the alias map (revived
	// under a new pointer, or registered under a salted key due to a recycled-address hash collision), or a
	// quarantined type getting re-registered under a new pointer (e.g. after its owning module got reloaded),
	// which revives its original index.
	if (StructTypeHashAliases.Num() > 0)
	{
		for (TMultiMap<uint32, int32>::TConstKeyIterator It(StructTypeHashAliases, Hash); It; ++It)
		{
			// aliases map a pointer hash; the stored weak pointers are the identity check
			if (StructTypesList[It.Value()].GetEvenIfUnreachable() == InStructType)
			{
				return It.Value();
			}
		}
	}
	if (QuarantinedTypes.Num() > 0)
	{
		const int32 RevivedIndex = TryReviveStructType(InStructType, Hash);
		if (RevivedIndex != INDEX_NONE)
		{
			return RevivedIndex;
		}
	}

	// .. or create a new one. A freed struct's recycled address can make InStructType's pointer hash collide with
	// a stale entry already in StructTypeToIndexSet, and stale entries cannot be removed since element ids double
	// as type indices. In that case the new element gets stored under a salted key instead (keeping the new element
	// id at the end of the set, so the index checks below hold), and the type's real pointer hash is routed to the
	// new index via the alias map, consulted whenever the primary lookup misses or fails its identity validation.
	uint32 SetKey = Hash;
	const bool bHashOccupied = StructTypeToIndexSet.FindIdByHash(Hash, Hash).IsValidId();
	if (UNLIKELY(bHashOccupied))
	{
		uint32 Salt = 0;
		do
		{
			SetKey = HashCombine(SetKey, ++Salt);
		} while (StructTypeToIndexSet.FindIdByHash(SetKey, SetKey).IsValidId());
	}

	const FSetElementId ElementId = StructTypeToIndexSet.AddByHash(SetKey, SetKey);
	check(ElementId.IsValidId());

	const int32 NewIndex = ElementId.AsInteger();
	check(StructTypesList.Num() == NewIndex);
	StructTypesList.Add(InStructType);

	if (UNLIKELY(bHashOccupied))
	{
		StructTypeHashAliases.Add(Hash, NewIndex);
	}

	OnTypeRegistered.Broadcast(InStructType, NewIndex);

	if (bIsSerializable)
	{
		// first-time SerializationHash initialization
		if (SerializationHash == 0)
		{
			ensure(StructTypesList.Num() == 1);
			const UStruct* LocalBaseType = GetBaseType();
			CA_ASSUME(LocalBaseType);
			SerializationHash = GetTypeHash(LocalBaseType->GetFullName());
		}
		SerializationHash = HashCombine(SerializationHash, GetTypeHash(InStructType->GetFullName()));

		// it's worth pointing out that we're registering a given tracker for all the hashes created along the way.
		// This will help with loading bitsets from serialized data.
		FBitSetSerializationDictionary::RegisterHash(SerializationHash, *this);
	}

#if WITH_STRUCTUTILS_DEBUG
	DebugStructTypeNamesList.Add(InStructType->GetFName());
	ensure(StructTypeToIndexSet.Num() == DebugStructTypeNamesList.Num());

	const FTopLevelAssetPath NewTypePath(InStructType);
	if (NewTypePath.IsValid())
	{
		if (const int32* ExistingIndex = DebugPathToIndexMap.Find(NewTypePath))
		{
			// A replacement type is expected to be preceded by MarkStructTypeDead on the type it replaces, which
			// quarantines the path and makes the new registration revive the original index. Getting here with an
			// existing entry under the same path means that step was skipped and the path silently forks a second
			// index. The incumbent is resolved even if already flagged unreachable - the typical unload-miss window
			// has the outgoing struct garbage-flagged by the time its replacement registers. The diagnostic is
			// best-effort though: once the old object has actually been purged its identity is gone and there is
			// nothing left to compare against.
			const UStruct* ExistingType = StructTypesList[*ExistingIndex].GetEvenIfUnreachable();
			ensureMsgf(ExistingType == nullptr || ExistingType == InStructType
				, TEXT("Registering %s while a type registered under the same struct path already occupies index %d. ")
					TEXT("Dead-mark the type being replaced first, otherwise the path forks a second index.")
				, *NewTypePath.ToString(), *ExistingIndex);
		}
		DebugPathToIndexMap.Add(NewTypePath, NewIndex);
	}
#endif // WITH_STRUCTUTILS_DEBUG

	return NewIndex;
}


int32 FStructTracker::FindStructTypeIndex(TNotNull<const UStruct*> InStructType) const
{
	const uint32 Hash = PointerHash(InStructType);
	const FSetElementId ElementId = StructTypeToIndexSet.FindIdByHash(Hash, Hash);

	if (LIKELY(ElementId.IsValidId()))
	{
		const int32 FoundIndex = ElementId.AsInteger();
		// see FindOrAddStructTypeIndex for why hash hits require validation once any type has ever been dead-marked
		if (LIKELY(!bEverHadTypeDeadMarked) || StructTypesList[FoundIndex].GetEvenIfUnreachable() == InStructType)
		{
			return FoundIndex;
		}
	}

	if (StructTypeHashAliases.Num() > 0)
	{
		for (TMultiMap<uint32, int32>::TConstKeyIterator It(StructTypeHashAliases, Hash); It; ++It)
		{
			// aliases map a pointer hash; the stored weak pointers are the identity check
			if (StructTypesList[It.Value()].GetEvenIfUnreachable() == InStructType)
			{
				return It.Value();
			}
		}
	}

	return INDEX_NONE;
}

int32 FStructTracker::MarkStructTypeDead(TNotNull<const UStruct*> InStructType)
{
	const int32 StructTypeIndex = FindStructTypeIndex(InStructType);
	if (StructTypeIndex == INDEX_NONE)
	{
		// the type has never been registered with this tracker, there's nothing to invalidate
		return INDEX_NONE;
	}

	if (!IsStructTypeAvailable(StructTypeIndex))
	{
		// already marked dead, nothing changed
		return StructTypeIndex;
	}

	const FTopLevelAssetPath StructPath(InStructType);
	if (ensureMsgf(StructPath.IsValid(), TEXT("Unable to quarantine %s since it's not a top-level object. Its index will remain unavailable, with no revival option.")
		, *InStructType->GetPathName()))
	{
		QuarantinedTypes.Add(StructPath, StructTypeIndex);
	}

	// Drop the alias routing to this index, if any (a previous revival or a salted registration leaves at most one,
	// which is what lets the loop stop at the first hit). An alias serves no purpose once the index is quarantined,
	// and a stale one could hand the dead index to an unrelated type that lands on the recycled address.
	for (TMultiMap<uint32, int32>::TIterator It = StructTypeHashAliases.CreateIterator(); It; ++It)
	{
		if (It->Value == StructTypeIndex)
		{
			It.RemoveCurrent();
			break;
		}
	}

	UnavailableTypesMask.AddAtIndex(StructTypeIndex);
	bHasUnavailableTypes = true;
	bEverHadTypeDeadMarked = true;
	BumpAvailabilityVersion();

	OnTypeDeadMarked.Broadcast(InStructType, StructTypeIndex);

	return StructTypeIndex;
}

int32 FStructTracker::TryReviveStructType(TNotNull<const UStruct*> InStructType, const uint32 InPointerHash)
{
	const FTopLevelAssetPath StructPath(InStructType);
	if (!StructPath.IsValid())
	{
		return INDEX_NONE;
	}

	int32 QuarantinedIndex = INDEX_NONE;
	if (!QuarantinedTypes.RemoveAndCopyValue(StructPath, QuarantinedIndex))
	{
		return INDEX_NONE;
	}

	check(StructTypesList.IsValidIndex(QuarantinedIndex));

	// Drop the alias still pointing at this index, if any (defensive - dead-marking already pruned it), keeping the
	// invariant of at most one alias per index before adding the new one below; that same invariant lets the loop
	// stop at the first hit.
	for (TMultiMap<uint32, int32>::TIterator It = StructTypeHashAliases.CreateIterator(); It; ++It)
	{
		if (It->Value == QuarantinedIndex)
		{
			It.RemoveCurrent();
			break;
		}
	}
	// The stale pointer-hash entry of the dead-marked type remains in StructTypeToIndexSet (element ids double
	// as type indices, so entries are never removed). The new pointer gets routed to the original index via
	// the alias map, consulted on the primary-lookup miss path.
	StructTypeHashAliases.Add(InPointerHash, QuarantinedIndex);

	StructTypesList[QuarantinedIndex] = InStructType;
	UnavailableTypesMask.RemoveAtIndex(QuarantinedIndex);
	bHasUnavailableTypes = (UnavailableTypesMask.IsEmpty() == false);
	BumpAvailabilityVersion();

#if WITH_STRUCTUTILS_DEBUG
	if (DebugStructTypeNamesList.IsValidIndex(QuarantinedIndex))
	{
		DebugStructTypeNamesList[QuarantinedIndex] = InStructType->GetFName();
	}
#endif // WITH_STRUCTUTILS_DEBUG

	// broadcast so that listeners maintaining index-keyed side state learn the index is live again, now bound
	// to a new type instance
	OnTypeRegistered.Broadcast(InStructType, QuarantinedIndex);

	return QuarantinedIndex;
}

void FStructTracker::Serialize(FArchive& Ar, FStructTypeBitSet::FBitSetContainer& StructTypesBitArray)
{	
	enum class EVersion : uint8
	{
		Initial,
		Last,
		Current = Last - 1
	};

	if (!bIsSerializable && Ar.IsSaving())
	{
		// nothing to do if trying to save. If loading it means it's some old data and we at least need to consume it.
		return;
	}

	uint8 Version = static_cast<uint8>(EVersion::Current);
	Ar << Version;

	if (Ar.IsSaving())
	{
		Ar << SerializationHash;
		
		const int64 SizeOffset = Ar.Tell(); 
		int32 SerialSize = 0;
		Ar << SerialSize;

		// Serialized memory
		const int64 InitialDataOffset = Ar.Tell();

		// store information on the base type, so that we can verify we're trying to load the right data later on
		FTopLevelAssetPath BaseStructPath(GetBaseType());
		Ar << BaseStructPath;

		int32 StructTypesListNum = StructTypesList.Num();
		Ar << StructTypesListNum;
	
		for (const TWeakObjectPtr<const UStruct>& StructType : StructTypesList)
		{
			FTopLevelAssetPath StructPath(StructType.Get());
			Ar << StructPath;
		}

		const int64 FinalDataOffset = Ar.Tell();

		// Size of the serialized memory
		Ar.Seek(SizeOffset);	
		SerialSize = static_cast<int32>(FinalDataOffset - InitialDataOffset);
		Ar << SerialSize;
		// switch back to the end position
		Ar.Seek(FinalDataOffset);

		// serializing the actual bits
		Ar << StructTypesBitArray;
	}
	else if (Ar.IsLoading())
	{
		uint32 LoadedSerializationHash = 0;
		Ar << LoadedSerializationHash;
		
		int32 SerialSize = 0;
		Ar << SerialSize;

		const FStructTracker** KnownTracker = FBitSetSerializationDictionary::GetTracker(LoadedSerializationHash);

		if (KnownTracker && *KnownTracker == this)
		{
			// can skip the whole Tracker saved data
			Ar.Seek(Ar.Tell() + SerialSize);
			Ar << StructTypesBitArray;
		}
		else
		{
			FTopLevelAssetPath BaseStructPath;
			Ar << BaseStructPath;
			// first, verify that the base type of the tracker matches - otherwise we can be accidentally storing 
			// the wrong types creating the Mapping (via FindOrAddStructTypeIndex below)
			UStruct* SerializedBaseStructType = FindObject<UStruct>(BaseStructPath);

			if (SerializedBaseStructType == GetBaseType())
			{
				// create a translator. Mappings containing unresolved types get used for this load but are never
				// published to the cache: type availability can change over the process lifetime (a quarantined
				// type revives when its module reloads), and a cached INDEX_NONE would keep dropping that type's
				// bit forever. An empty cache entry means "not built", so the next load retries the resolve and
				// self-heals once the type is back.
				TArray<int32>& CachedBitMapping = FBitSetSerializationDictionary::GetOrCreateBitMapping(LoadedSerializationHash);
				TArray<int32> LocalBitMapping;
				const TArray<int32>* BitMapping = &CachedBitMapping;
				if (CachedBitMapping.Num() == 0)
				{
					int32 StructTypesListNum = 0;
					Ar << StructTypesListNum;

					LocalBitMapping.AddUninitialized(StructTypesListNum);
					bool bAllTypesResolved = true;

					for (int32 Index = 0; Index < StructTypesListNum; ++Index)
					{
						FTopLevelAssetPath TypePath;
						Ar << TypePath;

						if (UStruct* StructType = FindObject<UStruct>(TypePath))
						{
							checkSlow(StructType->IsChildOf(GetBaseType()));
							LocalBitMapping[Index] = FindOrAddStructTypeIndex(StructType);
						}
						else
						{
							UE_LOG(LogStructUtils, Warning, TEXT("Serialized type %s no longer resolves to a live struct. Bitsets stored with it will load degraded, with its bits dropped.")
								, TypePath.IsValid() ? *TypePath.ToString() : TEXT("<empty>"));
							LocalBitMapping[Index] = INDEX_NONE;
							bAllTypesResolved = false;
						}
					}

					if (bAllTypesResolved)
					{
						CachedBitMapping = MoveTemp(LocalBitMapping);
					}
					else
					{
						BitMapping = &LocalBitMapping;
					}
				}
				else
				{
					Ar.Seek(Ar.Tell() + SerialSize);
				}

				// it's where we read in data saved with a different order
				TBitArray<> TempStructTypesBitArray;
				Ar << TempStructTypesBitArray;

				StructTypesBitArray.Init(false, StructTypeToIndexSet.Num());
				for (TBitArray<>::FConstIterator It(TempStructTypesBitArray); It; ++It)
				{
					if (It.GetValue())
					{
						const int32 TranslatedIndex = (*BitMapping)[It.GetIndex()];
						if (TranslatedIndex == INDEX_NONE)
						{
							// the bit's type didn't resolve while the mapping was being built (logged with its
							// struct path at that point); load the bitset degraded rather than asserting
							UE_LOG(LogStructUtils, Warning, TEXT("Dropping serialized bitset bit %d - its type no longer resolves to a live struct."), It.GetIndex());
							continue;
						}
						StructTypesBitArray.AddAtIndex(TranslatedIndex);
					}
				}
			}
			else
			{
				UE_LOGF(LogStructUtils, Error, "Trying to load mismatching BitSet data. Current base class: %ls, read base class: %ls"
					, *GetNameSafe(GetBaseType()), *BaseStructPath.ToString());
			}
		}
	}
}

#if WITH_STRUCTUTILS_DEBUG
void FStructTracker::DebugResetStructTypeMappingInfo()
{
	StructTypeToIndexSet.Reset();
	StructTypesList.Reset();
	DebugStructTypeNamesList.Reset();
	DebugPathToIndexMap.Reset();
	UnavailableTypesMask.Reset();
	bHasUnavailableTypes = false;
	bEverHadTypeDeadMarked = false;
	QuarantinedTypes.Reset();
	StructTypeHashAliases.Reset();
	// The serialization identity derives from the sequence of registered types, so a cleanly reset tracker winds
	// the hash back to its initial state AND drops its registrations from the bitset serialization dictionary.
	// Keeping either around would let archives saved before the reset take the same-tracker fast path on load and
	// silently attribute their bits to the rebuilt, unrelated index mapping.
	SerializationHash = 0;
	FBitSetSerializationDictionary::UnregisterTracker(*this);
	// Deliberately a bump rather than a rewind: bitset instances stamped before the reset have to read as stale
	// (and get re-reconciled) rather than passing for fresh.
	BumpAvailabilityVersion();
}

const UStruct* FStructTracker::DebugFindTypeByPartialName(const FString& PartialName) const
{
	for (int32 TypeIndex = 0; TypeIndex < DebugStructTypeNamesList.Num(); ++TypeIndex)
	{
		if (DebugStructTypeNamesList[TypeIndex].ToString().Contains(PartialName))
		{
			return StructTypesList[TypeIndex].Get();
		}
	}
	return nullptr;
}
#endif // WITH_STRUCTUTILS_DEBUG
