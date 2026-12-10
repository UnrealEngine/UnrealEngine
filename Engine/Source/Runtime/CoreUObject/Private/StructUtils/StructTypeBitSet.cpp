// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StructUtils/StructTypeBitSet.h"
#include "StructUtils/SharedStruct.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeLock.h"
#include "Misc/TransactionallySafeCriticalSection.h"
#include "Serialization/Archive.h"
#include "UObject/UObjectArray.h"
#include "AutoRTFM.h"

#include <atomic>


DEFINE_LOG_CATEGORY_STATIC(LogStructUtils, Warning, All);

namespace UE::StructUtils
{
	bool IsNeutralizedStructSentinel(TNotNull<const UStruct*> InStructType)
	{
		if (InStructType == FNeutralizedStructSentinel::StaticStruct())
		{
			// neutralized stragglers flowing through bitset queries get silently neutral answers; log so they
			// remain observable without ensure noise
			UE_LOGF(LogStructUtils, Verbose, "A neutralized shared-struct block's sentinel type flowed through a bitset query");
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

	namespace Private
	{
#if DO_CHECK
		/**
		 * Depth of delegate broadcasts on this thread; non-zero means a listener is running. A single accessor, since
		 * the macro instantiates a distinct variable per use site. Only the address is taken in the open; the
		 * increments below are closed-code stores, so a transaction aborting mid-broadcast rolls the depth back along
		 * with everything else the broadcast did.
		 */
		int32& ListenerDepth()
		{
			static thread_local int32 Depth;
			return Depth;
		}

		struct FListenerScope
		{
			FListenerScope() { ++ListenerDepth(); }
			~FListenerScope() { --ListenerDepth(); }
		};

		void CheckNotInListener(const TCHAR* Operation)
		{
			checkf(ListenerDepth() == 0, TEXT("%s from a FStructTracker delegate listener: listeners may look types up only, see FStructTracker's class doc."), Operation);
		}
#else
		struct FListenerScope
		{
			FListenerScope() {}
		};
		FORCEINLINE void CheckNotInListener(const TCHAR*) {}
#endif // DO_CHECK

		/** Live trackers, so a destroyed type can be quarantined in every tracker holding it. */
		struct FTrackerRegistry
		{
			// reached from NotifyUObjectDeleted, which StaticAllocateObject's in-place replacement runs inside a
			// transaction
			FTransactionallySafeCriticalSection Lock;
			TArray<FStructTracker*> Trackers;

			static FTrackerRegistry& Get()
			{
				static FTrackerRegistry Instance;
				return Instance;
			}
		};

		/**
		 * True from the moment the death watch's listener is live. Stored after AddUObjectDeleteListener, so a
		 * quarantine that reads it as armed is guaranteed the destruction of the quarantined type will be seen.
		 */
		static std::atomic<bool> GTypeDeathWatchArmed { false };

		bool IsTypeDeathWatchArmed()
		{
			return GTypeDeathWatchArmed.load(std::memory_order_relaxed);
		}

		/**
		 * Process-wide delete listener quarantining destroyed UStructs in every live tracker. Opt-in via
		 * FStructTracker::EnableTypeDeathWatch or the StructUtils.TypeDeathWatch console variable; armed once,
		 * stays armed for the process.
		 */
		struct FStructTypeDeathWatch final : public FUObjectArray::FUObjectDeleteListener
		{
			FStructTypeDeathWatch()
			{
				GUObjectArray.AddUObjectDeleteListener(this);
				GTypeDeathWatchArmed.store(true, std::memory_order_relaxed);
			}

			virtual ~FStructTypeDeathWatch() override
			{
				GUObjectArray.RemoveUObjectDeleteListener(this);
			}

			static void EnsureRegistered()
			{
				static FStructTypeDeathWatch Instance;
			}

			virtual void NotifyUObjectDeleted(const UObjectBase* Object, int32 /*Index*/) override
			{
				// the exit purge frees every non-UField object, packages included, before it purges the UFields, so a
				// dying struct's outer is already gone here; nothing gets recycled at exit either
				if (GExitPurge)
				{
					return;
				}
				// every FinishDestroy notification of a purge precedes every destructor of that purge, so the class
				// object is intact here even when it dies in the same purge
				if (!Object->GetClass()->HasAnyCastFlag(CASTCLASS_UStruct))
				{
					return;
				}
				const UStruct* Struct = static_cast<const UStruct*>(Object);
				// the registry lock is the outer lock: each tracker takes its WriteLock beneath it, and delegate listeners,
				// which run under both, may not construct or destroy trackers (CheckNotInListener enforces it in checked
				// builds), so the array is stable for the walk
				FTrackerRegistry& Registry = FTrackerRegistry::Get();
				UE::TScopeLock Lock(Registry.Lock);
				for (FStructTracker* Tracker : Registry.Trackers)
				{
					Tracker->OnStructTypeDestroyed(Struct);
				}
			}

			virtual void OnUObjectArrayShutdown() override
			{
				GUObjectArray.RemoveUObjectDeleteListener(this);
			}
		};

		static FAutoConsoleVariable CVarTypeDeathWatch(
			TEXT("StructUtils.TypeDeathWatch"),
			false,
			TEXT("Arms the struct-type death watch: the destruction of any registered UStruct then quarantines its ")
			TEXT("index in every FStructTracker, at the cost of one delete-listener call per UObject destruction. ")
			TEXT("One-way: setting it back to false does not disarm."),
			FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
			{
				if (Variable->GetBool())
				{
					FStructTypeDeathWatch::EnsureRegistered();
				}
			}));

		UPTRINT ToAddress(const UStruct* InStructType)
		{
			return reinterpret_cast<UPTRINT>(InStructType);
		}

		void RegisterTracker(FStructTracker& Tracker)
		{
			CheckNotInListener(TEXT("Constructing a tracker"));
			FTrackerRegistry& Registry = FTrackerRegistry::Get();
			UE::TScopeLock Lock(Registry.Lock);
			Registry.Trackers.Add(&Tracker);
		}

		void UnregisterTracker(FStructTracker& Tracker)
		{
			CheckNotInListener(TEXT("Destroying a tracker"));
			FTrackerRegistry& Registry = FTrackerRegistry::Get();
			UE::TScopeLock Lock(Registry.Lock);
			Registry.Trackers.RemoveSingleSwap(&Tracker, EAllowShrinking::No);
		}
	} // namespace Private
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
	UE::StructUtils::Private::RegisterTracker(*this);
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
	UE::StructUtils::Private::RegisterTracker(*this);
}

FStructTracker::~FStructTracker()
{
	UE::StructUtils::Private::UnregisterTracker(*this);
	FBitSetSerializationDictionary::UnregisterTracker(*this);
}

FORCEINLINE const UStruct* FStructTracker::GetBaseType() const
{
	return BaseType ? BaseType : (BaseStructGetter ? (BaseType = BaseStructGetter()) : nullptr);
}

void FStructTracker::EnableTypeDeathWatch()
{
	UE::StructUtils::Private::FStructTypeDeathWatch::EnsureRegistered();
}

void FStructTracker::SetRevivalValidation(TFunction<bool(const UStruct&, int32)>&& InValidation)
{
	UE::TScopeLock Lock(WriteLock);
	RevivalValidation = MoveTemp(InValidation);
}

int32 FStructTracker::FindOrAddStructTypeIndex(TNotNull<const UStruct*> InStructType)
{
	const UPTRINT Key = UE::StructUtils::Private::ToAddress(InStructType);
	const int32 FoundIndex = FindIndexForAddress(Key);
	if (LIKELY(FoundIndex != INDEX_NONE) && ValidateHit(FoundIndex, InStructType))
	{
		return FoundIndex;
	}

	return RegisterImplementation(InStructType);
}

int32 FStructTracker::RegisterImplementation(TNotNull<const UStruct*> InStructType)
{
	UE::StructUtils::Private::CheckNotInListener(TEXT("Registering a type"));

	UE::TScopeLock Lock(WriteLock);

	// the path still resolves past FinishDestroy, so the revival below would rebind the quarantined index to an
	// address about to be recycled
	if (!ensureMsgf(!InStructType->HasAnyFlags(RF_FinishDestroyed)
		, TEXT("Refusing to register %s: it is past FinishDestroy and its address is about to be recycled.")
		, *InStructType->GetName()))
	{
		return INDEX_NONE;
	}

	if (!ensureMsgf(TypeVerification(InStructType)
		, TEXT("Unable to register %s since it fails the validation test.")
		, *InStructType->GetName()))
	{
		return INDEX_NONE;
	}

	// re-probed under the lock: the caller's lock-free miss can be stale by now
	const UPTRINT Key = UE::StructUtils::Private::ToAddress(InStructType);
	const FSetElementId ExistingId = StructTypeToIndexSet.FindId(Key);
	if (ExistingId.IsValidId() && IndexOwnerAddresses[ExistingId.AsInteger()] == Key)
	{
		if (ValidateHit(ExistingId.AsInteger(), InStructType))
		{
			return ExistingId.AsInteger();
		}
		// The entry still owns this address but its type is gone: it was quarantined with the watch unarmed, so
		// destruction cleared nothing. Release the ownership, or the entry would shadow the address's alias - and the
		// destroyed-type path, which resolves by ownership alone - for good. A same-path reincarnation is unaffected:
		// revival rebinds the ownership it needs.
		IndexOwnerAddresses[ExistingId.AsInteger()] = 0;
	}
	const int32 AliasedIndex = FindAliasedIndex(Key);
	if (AliasedIndex != INDEX_NONE && ValidateHit(AliasedIndex, InStructType))
	{
		return AliasedIndex;
	}

	// a quarantined type getting re-registered under a new object (e.g. after its owning module got reloaded)
	// revives its original index
	if (QuarantinedTypes.Num() > 0)
	{
		const int32 RevivedIndex = TryReviveStructType(InStructType, Key);
		if (RevivedIndex != INDEX_NONE)
		{
			return RevivedIndex;
		}
	}

	// A new type. Its address may be a stale entry's (the dead type's memory got recycled), and entries cannot be
	// removed since element ids double as type indices, so the new element gets stored under a salted key (odd, hence
	// never an address) and the address is routed to the new index via the alias map.
	static_assert(alignof(UStruct) > 1, "salted keys rely on object addresses being even");
	UPTRINT SetKey = Key;
	const bool bKeyOccupied = ExistingId.IsValidId();
	if (UNLIKELY(bKeyOccupied))
	{
		SetKey = Key | 1;
		while (StructTypeToIndexSet.FindId(SetKey).IsValidId())
		{
			SetKey += 2;
		}
	}

	const FSetElementId ElementId = StructTypeToIndexSet.Add(SetKey);
	check(ElementId.IsValidId());

	const int32 NewIndex = ElementId.AsInteger();
	check(StructTypesList.Num() == NewIndex && IndexOwnerAddresses.Num() == NewIndex);
	StructTypesList.Add(InStructType);
	IndexOwnerAddresses.Add(Key);
	// grown here so that quarantining, the writer that can run off the game thread, only ever sets a bit in an
	// existing word while availability readers proceed unlocked
	UnavailableTypesMask.PadToNum(NewIndex + 1, false);

	if (UNLIKELY(bKeyOccupied))
	{
		StructTypeAliases.Add(Key, NewIndex);
	}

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
			// A mapped incumbent that still resolves is a live type nobody dead-marked, and the path is about to fork
			// a second index. One whose weak pointer no longer resolves died without the watch armed to prune this
			// entry, so re-registering its path is the legitimate revival case, not a fork.
			ensureMsgf(!StructTypesList[*ExistingIndex].Get()
				, TEXT("Registering %s while a live type registered under the same struct path occupies index %d. ")
					TEXT("Dead-mark the type being replaced first, otherwise the path forks a second index.")
				, *NewTypePath.ToString(), *ExistingIndex);
		}
		DebugPathToIndexMap.Add(NewTypePath, NewIndex);
	}
#endif // WITH_STRUCTUTILS_DEBUG

	{
		UE::StructUtils::Private::FListenerScope ListenerScope;
		OnTypeRegistered.Broadcast(InStructType, NewIndex);
	}

	return NewIndex;
}


int32 FStructTracker::FindStructTypeIndex(TNotNull<const UStruct*> InStructType) const
{
	const int32 FoundIndex = FindIndexForAddress(UE::StructUtils::Private::ToAddress(InStructType));
	return (FoundIndex != INDEX_NONE && ValidateHit(FoundIndex, InStructType)) ? FoundIndex : INDEX_NONE;
}

int32 FStructTracker::FindIndexForAddress(const UPTRINT Key) const
{
	const FSetElementId ElementId = StructTypeToIndexSet.FindId(Key);
	if (LIKELY(ElementId.IsValidId()))
	{
		// The entry is only current while its index is still owned by this address: destruction of the owner clears
		// the ownership (the destruction watch) and revival at another address transfers it, so a stale entry at a
		// recycled or retired address fails this compare.
		if (LIKELY(IndexOwnerAddresses[ElementId.AsInteger()] == Key))
		{
			return ElementId.AsInteger();
		}
	}
	// A primary miss (or a stale hit) can still denote a known type routed via the alias map: a type revived from
	// quarantine at a new address, or a type registered under a salted key because its address was a stale entry's.
	return FindAliasedIndex(Key);
}

int32 FStructTracker::FindAliasedIndex(const UPTRINT Key) const
{
	if (const int32* AliasedIndex = StructTypeAliases.Find(Key))
	{
		// an alias is subject to the same ownership rule as a primary entry
		if (IndexOwnerAddresses[*AliasedIndex] == Key)
		{
			return *AliasedIndex;
		}
	}
	return INDEX_NONE;
}

int32 FStructTracker::MarkStructTypeDead(TNotNull<const UStruct*> InStructType)
{
	UE::StructUtils::Private::CheckNotInListener(TEXT("Dead-marking a type"));

	UE::TScopeLock Lock(WriteLock);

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

	QuarantineStructType(InStructType, StructTypeIndex);
	return StructTypeIndex;
}

FStructTracker::FDeadMarkSweepCounts FStructTracker::MarkStructTypesDeadIf(TFunctionRef<bool(const UStruct&)> InPredicate)
{
	UE::StructUtils::Private::CheckNotInListener(TEXT("Sweep-dead-marking types"));

	UE::TScopeLock Lock(WriteLock);

	FDeadMarkSweepCounts Counts;
	const int32 NumTypes = StructTypesList.Num();
	for (int32 TypeIndex = 0; TypeIndex < NumTypes; ++TypeIndex)
	{
		if (!IsStructTypeAvailable(TypeIndex))
		{
			continue;
		}
		// even-if-unreachable, so a garbage-marked type still headed for FinishDestroy gets a proper, revivable
		// quarantine rather than falling into the retirement branch
		if (const UStruct* Type = StructTypesList[TypeIndex].GetEvenIfUnreachable())
		{
			if (InPredicate(*Type))
			{
				QuarantineStructType(Type, TypeIndex);
				++Counts.NumQuarantined;
			}
		}
		else
		{
			// the type died with nothing announcing it, so there is no struct path to quarantine under: the index is
			// retired for good, and releasing the ownership stops the recycled address resolving to it
			UnavailableTypesMask.AddAtIndex(TypeIndex);
			bHasUnavailableTypes = true;
			IndexOwnerAddresses[TypeIndex] = 0;
#if WITH_STRUCTUTILS_DEBUG
			for (TMap<FTopLevelAssetPath, int32>::TIterator It = DebugPathToIndexMap.CreateIterator(); It; ++It)
			{
				if (It->Value == TypeIndex)
				{
					It.RemoveCurrent();
					break;
				}
			}
#endif // WITH_STRUCTUTILS_DEBUG
			++Counts.NumLostEntriesRetired;
		}
	}
	if (Counts.NumLostEntriesRetired > 0)
	{
		BumpAvailabilityVersion();
	}
	return Counts;
}

void FStructTracker::ForEachRegisteredStructType(TFunctionRef<void(int32, const UStruct&)> InVisitor) const
{
	UE::StructUtils::Private::CheckNotInListener(TEXT("Enumerating types"));

	UE::TScopeLock Lock(WriteLock);

	const int32 NumTypes = StructTypesList.Num();
	for (int32 TypeIndex = 0; TypeIndex < NumTypes; ++TypeIndex)
	{
		// even-if-unreachable, matching MarkStructTypesDeadIf: a garbage-marked type is still a registered entry a
		// caller keying cleanup on this walk must see
		if (const UStruct* Type = StructTypesList[TypeIndex].GetEvenIfUnreachable())
		{
			InVisitor(TypeIndex, *Type);
		}
	}
}

void FStructTracker::OnStructTypeDestroyed(TNotNull<const UStruct*> InStructType)
{
	UE::TScopeLock Lock(WriteLock);

	// the object is past FinishDestroy, so its weak pointer no longer resolves; the address it owned is the identity,
	// which is why this must be the ownership-only lookup: the validating one would reject the very hit it came for
	const int32 StructTypeIndex = FindIndexForAddress(UE::StructUtils::Private::ToAddress(InStructType));
	if (StructTypeIndex == INDEX_NONE)
	{
		return;
	}

	if (IsStructTypeAvailable(StructTypeIndex))
	{
		QuarantineStructType(InStructType, StructTypeIndex);
	}
	// the address is free to be recycled from here on; nothing may resolve through it again until a revival rebinds
	// the index to a new owner
	IndexOwnerAddresses[StructTypeIndex] = 0;
}

void FStructTracker::QuarantineStructType(TNotNull<const UStruct*> InStructType, const int32 StructTypeIndex)
{
	const FTopLevelAssetPath StructPath(InStructType);
	if (ensureMsgf(StructPath.IsValid(), TEXT("%s is not a top-level object, so its index cannot be quarantined for revival and stays unavailable for good.")
		, *InStructType->GetPathName()))
	{
		QuarantinedTypes.Add(StructPath, StructTypeIndex);
	}

	// the index's alias, if any, stays: it keeps a dead-marked salted type resolvable while alive, and the ownership
	// compare on alias hits makes it inert once the owner dies
	UnavailableTypesMask.AddAtIndex(StructTypeIndex);
	bHasUnavailableTypes = true;
	BumpAvailabilityVersion();

	if (!UE::StructUtils::Private::IsTypeDeathWatchArmed())
	{
		// nothing will clear this index's owner address at destruction, see bValidateHits
		bValidateHits = true;
	}

#if WITH_STRUCTUTILS_DEBUG
	// by index, not by path: a type renamed while alive is quarantined under its current path and would otherwise
	// leave its registration-time path stranded in the map
	for (TMap<FTopLevelAssetPath, int32>::TIterator It = DebugPathToIndexMap.CreateIterator(); It; ++It)
	{
		if (It->Value == StructTypeIndex)
		{
			It.RemoveCurrent();
		}
	}
#endif // WITH_STRUCTUTILS_DEBUG

	UE::StructUtils::Private::FListenerScope ListenerScope;
	OnTypeDeadMarked.Broadcast(InStructType, StructTypeIndex);
}

int32 FStructTracker::TryReviveStructType(TNotNull<const UStruct*> InStructType, const UPTRINT InKey)
{
	const FTopLevelAssetPath StructPath(InStructType);
	if (!StructPath.IsValid())
	{
		return INDEX_NONE;
	}

	const int32* FoundIndex = QuarantinedTypes.Find(StructPath);
	if (FoundIndex == nullptr)
	{
		return INDEX_NONE;
	}
	const int32 QuarantinedIndex = *FoundIndex;

	if (RevivalValidation && !RevivalValidation(*InStructType, QuarantinedIndex))
	{
		// The reincarnation is not the type this index held, by the owner's own measure: the index is retired for
		// good - dropping the quarantine entry keeps a later same-path reincarnation from reviving it either - and
		// the caller proceeds to a fresh registration.
		QuarantinedTypes.Remove(StructPath);
		return INDEX_NONE;
	}
	QuarantinedTypes.Remove(StructPath);

	check(StructTypesList.IsValidIndex(QuarantinedIndex));

	// drop the alias still pointing at this index, if any, keeping the invariant of at most one alias per index
	// before adding the new one below
	for (TMap<UPTRINT, int32>::TIterator It = StructTypeAliases.CreateIterator(); It; ++It)
	{
		if (It->Value == QuarantinedIndex)
		{
			It.RemoveCurrent();
			break;
		}
	}
	// The dead type's primary entry stays (element ids double as type indices, so entries are never removed) but
	// ownership of the index moves to the new address, so the retired address stops resolving. A reincarnation at a
	// new address gets routed to the index via the alias map; one at the recycled address already hits the entry.
	const FSetElementId PrimaryId = StructTypeToIndexSet.FindId(InKey);
	if (!PrimaryId.IsValidId() || PrimaryId.AsInteger() != QuarantinedIndex)
	{
		StructTypeAliases.Add(InKey, QuarantinedIndex);
	}
	IndexOwnerAddresses[QuarantinedIndex] = InKey;

	StructTypesList[QuarantinedIndex] = InStructType;
	UnavailableTypesMask.RemoveAtIndex(QuarantinedIndex);
	bHasUnavailableTypes = (UnavailableTypesMask.IsEmpty() == false);
	BumpAvailabilityVersion();

#if WITH_STRUCTUTILS_DEBUG
	if (DebugStructTypeNamesList.IsValidIndex(QuarantinedIndex))
	{
		DebugStructTypeNamesList[QuarantinedIndex] = InStructType->GetFName();
	}
	DebugPathToIndexMap.Add(StructPath, QuarantinedIndex);
#endif // WITH_STRUCTUTILS_DEBUG

	// listeners maintaining index-keyed side state learn the index is live again, now bound to a new type instance
	{
		UE::StructUtils::Private::FListenerScope ListenerScope;
		OnTypeRegistered.Broadcast(InStructType, QuarantinedIndex);
	}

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
				// self-heals once the type is back. A published mapping is never invalidated by a later quarantine:
				// indices are never rebound to a different path, so it stays correct and merely sets a bit at a
				// quarantined index where a fresh resolve would drop it.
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
							UE_LOGF(LogStructUtils, Warning, "Serialized type %ls no longer resolves to a live struct. Bitsets stored with it will load degraded, with its bits dropped."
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
							UE_LOGF(LogStructUtils, Warning, "Dropping serialized bitset bit %d - its type no longer resolves to a live struct.", It.GetIndex());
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
void FStructTracker::DebugSetAvailabilityVersion(const uint32 InVersion)
{
	UE::StructUtils::Private::CheckNotInListener(TEXT("Setting the availability version"));

	UE::TScopeLock Lock(WriteLock);
	AvailabilityVersion = InVersion;
}

void FStructTracker::DebugResetStructTypeMappingInfo()
{
	UE::StructUtils::Private::CheckNotInListener(TEXT("Resetting the type mapping"));

	UE::TScopeLock Lock(WriteLock);

	StructTypeToIndexSet.Reset();
	StructTypesList.Reset();
	IndexOwnerAddresses.Reset();
	DebugStructTypeNamesList.Reset();
	DebugPathToIndexMap.Reset();
	UnavailableTypesMask.Reset();
	bHasUnavailableTypes = false;
	bValidateHits = false;
	QuarantinedTypes.Reset();
	StructTypeAliases.Reset();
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
