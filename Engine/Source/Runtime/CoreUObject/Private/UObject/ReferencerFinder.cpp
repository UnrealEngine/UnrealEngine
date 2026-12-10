// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/ReferencerFinder.h"

#include "Async/ParallelFor.h"
#include "Containers/Map.h"
#include "HAL/IConsoleManager.h"
#include "Serialization/ArchiveUObject.h"
#include "UObject/FastReferenceCollector.h"
#include "UObject/ObjectHandle.h"
#include "UObject/ObjectPtr.h"
#include "UObject/ObjectRef.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

class FAllReferencesProcessor : public FSimpleReferenceProcessorBase
{
	const TSparseSet<UObject*>& PotentiallyReferencedObjects;
	TSparseSet<UObject*>& ReferencingObjects;
	EReferencerFinderFlags Flags;
	// Optional, when set the referencers of each referencee are recorded as well
	TMap<UObject*, TSet<UObject*>>* ReferencersByReferencee;

public:
	FAllReferencesProcessor(const TSparseSet<UObject*>& InPotentiallyReferencedObjects, EReferencerFinderFlags InFlags, TSparseSet<UObject*>& OutReferencingObjects, TMap<UObject*, TSet<UObject*>>* OutReferencersByReferencee = nullptr)
		: PotentiallyReferencedObjects(InPotentiallyReferencedObjects)
		, ReferencingObjects(OutReferencingObjects)
		, Flags(InFlags)
		, ReferencersByReferencee(OutReferencersByReferencee)
	{
	}
	FORCEINLINE_DEBUGGABLE void HandleTokenStreamObjectReference(FGCArrayStruct& ObjectsToSerializeStruct, UObject* ReferencingObject, UObject*& Object, UE::GC::FTokenId, EGCTokenType, bool)
	{
		if (!ReferencingObject)
		{
			ReferencingObject = ObjectsToSerializeStruct.GetReferencingObject();
		}
		if (Object && ReferencingObject && Object != ReferencingObject)
		{
			if (PotentiallyReferencedObjects.Contains(Object))
			{
				if ((Flags & EReferencerFinderFlags::SkipInnerReferences) != EReferencerFinderFlags::None)
				{
					if (ReferencingObject->IsIn(Object))
					{
						return;
					}
				}
				ReferencingObjects.Add(ReferencingObject);
				if (ReferencersByReferencee)
				{
					ReferencersByReferencee->FindOrAdd(Object).Add(ReferencingObject);
				}
			}
		}
	}
};

class FAllReferencesCollector : public UE::GC::TDefaultCollector<FAllReferencesProcessor>
{
	using Super = UE::GC::TDefaultCollector<FAllReferencesProcessor>;
public:
	using Super::Super;

	// MarkWeakObjectReferenceForClearing is a strange function, it's used by raw pointers that need 
	// weak semantics. by returning true here we indicate that the reference does not need to be reported
	// to the collector. That's the case for us because the GC information no longer contains tokens
	// describing the location of weak references, so if we want to process weak references we need
	// to use the reflection data:
	virtual bool MarkWeakObjectReferenceForClearing(UObject** WeakReference, UObject* ReferenceOwner) override
	{
		return true;
	}
};

// Allow parallel reference collection to be overridden to single threaded via console command.
static int32 GAllowParallelReferenceCollection = 1;
static FAutoConsoleVariableRef CVarAllowParallelReferenceCollection(
	TEXT("ref.AllowParallelCollection"),
	GAllowParallelReferenceCollection,
	TEXT("Used to control parallel reference collection."),
	ECVF_Default
);

// Until all native UObject classes have been registered it's unsafe to run FReferencerFinder on multiple threads
static bool GUObjectRegistrationComplete = false;

void FReferencerFinder::NotifyRegistrationComplete()
{
	GUObjectRegistrationComplete = true;
}

static bool (*GIsObjectCompilingFunction)(const UObject*) = nullptr;

void FReferencerFinder::SetIsObjectCompilingFunction(bool (*InIsObjectCompilingFunction)(const UObject*))
{
	GIsObjectCompilingFunction = InIsObjectCompilingFunction;
}

namespace UE::Private
{

struct FReferencerFinderArchive : public FArchiveUObject
								, public FReferenceCollector
{
private:
	UObject* CurrentObject = nullptr;
	const TSparseSet<UObject*>& Targets;
	const TMap<FSoftObjectPath, UObject*>& SoftTargets;
	bool bDoesReferenceAnyTargets = false;
	const bool bSkipInnerReferences;

public:
	FReferencerFinderArchive(const TSparseSet<UObject*>& InTargets, const TMap<FSoftObjectPath, UObject*>& InSoftTargets, bool bInSkipInnerReferences)
		: FArchiveUObject()
		, Targets(InTargets)
		, SoftTargets(InSoftTargets)
		, bDoesReferenceAnyTargets(false)
		, bSkipInnerReferences(bInSkipInnerReferences)
	{
		SetIsSaving(true);
		SetShouldSkipCompilingAssets(true);
		SetWantBinaryPropertySerialization(true);
		SetUseUnversionedPropertySerialization(true);
		SetShouldSkipUpdateCustomVersion(true);
		// we aren't modifying, but we are searching weak references,
		// which per the comment on IsModifyingWeakAndStrongReferences() 
		// is a valid use of this flag. This pattern has been trailblazed
		// by FFindReferencersArchive and FFindLightmapsArchive:
		ArIsModifyingWeakAndStrongReferences = true;
		ArIsObjectReferenceCollector = true;
		ArShouldSkipBulkData = true;
	}

	// Crawls the provided object, returning true if we find any references to the 
	// objects in Targets:
	bool SearchForReferencesToTargets(UObject* Obj)
	{
		checkSlow(Obj);
		CurrentObject = Obj;
		bDoesReferenceAnyTargets = false;
		// Async build tasks modify the properties of compiling objects, so reading them here would race. Their
		// Serialize functions avoid this by checking ShouldSkipCompilingAssets, but SerializeBin bypasses Serialize.
		// Returning false still sends the object to the GC schema search for strong references.
		if (GIsObjectCompilingFunction && GIsObjectCompilingFunction(Obj))
		{
			return false;
		}
		// This could miss some things in a user serialize functions,
		// but there exist many user Serialize routines that are not threadsafe
		// and deadlocking would be disastrous.
		Obj->GetClass()->SerializeBin(*this, Obj);

		return bDoesReferenceAnyTargets;
	}
	
private:
	// FReferenceCollector:
	virtual bool IsIgnoringArchetypeRef() const override { return false; }
	virtual bool IsIgnoringTransient() const override { return false; }
	virtual void HandleObjectReference(UObject*& InObject, const UObject* InReferencingObject, const FProperty* InReferencingProperty) override
	{
		if (InObject != nullptr && 
			Targets.Contains(InObject) )
		{
			ProcessTargetObject(InObject);
		}
	}

	// FArchiveUObject
	virtual FArchive& operator<<(UObject*& ObjRef) override
	{
		if (ObjRef != nullptr && 
			Targets.Contains(ObjRef) )
		{
			ProcessTargetObject(ObjRef);
		}

		return *this;
	}

#if UE_WITH_OBJECT_HANDLE_LATE_RESOLVE
	virtual FArchive& operator<<(FObjectPtr& Value) override
	{
		// Resolving a pointer whose package is not in memory requests a package load. The threads that run this search cannot
		// wait for one, so the resolve would return null and store it in the pointer. Such a pointer references no target.
		const FObjectHandle Handle = Value.GetHandle();
		if (!IsObjectHandleResolved(Handle))
		{
			using namespace UE::CoreUObject::Private;
			const FObjectRef ObjectRef = MakeObjectRef(ReadObjectHandlePackedObjectRefNoCheck(Handle));
			if (StaticFindObjectFastInternal(UPackage::StaticClass(), nullptr, ObjectRef.PackageName) == nullptr)
			{
				return *this;
			}
		}
		return FArchiveUObject::operator<<(Value);
	}
#endif

	virtual FArchive& operator<<(FSoftObjectPtr& Value) override
	{
		// As a saving archive, soft object pointers only serialize their path, so match that against the targets rather than resolving it
		if (!SoftTargets.IsEmpty())
		{
			if (UObject* SoftTarget = SoftTargets.FindRef(Value.GetUniqueID()))
			{
				ProcessTargetObject(SoftTarget);
			}
		}
		return FArchiveUObject::operator<<(Value);
	}

	void ProcessTargetObject(UObject* Object)
	{
		if (bSkipInnerReferences && CurrentObject->IsIn(Object))
		{
			return;
		}

		bDoesReferenceAnyTargets = true;
	}
};

static TArray<UObject*> GetAllReferencersIncludingWeak(
	const TSparseSet<UObject*>& Referencees, const TMap<FSoftObjectPath, UObject*>& SoftReferencees, const TSet<UObject*>* ObjectsToIgnore, const bool bSkipInnerReferences)
{
	// Lock the global array so that nothing can add UObjects while we're iterating over it
	GUObjectArray.LockInternalArray();

	const int32 MaxNumberOfObjects = GUObjectArray.GetObjectArrayNum();
	const int32 NumThreads = GetNumCollectReferenceWorkers();
	const int32 NumberOfObjectsPerThread = (MaxNumberOfObjects / NumThreads) + 1;
	
	// Allocate per thread results, in this case each thread will produce a list of referencers
	TUniquePtr<TSparseSet<UObject*>[]> ThreadResultsAlloc = MakeUnique<TSparseSet<UObject*>[]>(NumThreads);
	TArrayView<TSparseSet<UObject*>> ThreadResults(ThreadResultsAlloc.Get(), NumThreads);

	ParallelFor(NumThreads, 
		[&Referencees,
		&SoftReferencees,
		ObjectsToIgnore,
		&ThreadResults,
		NumberOfObjectsPerThread, 
		NumThreads, 
		MaxNumberOfObjects, 
		bSkipInnerReferences](int32 ThreadIndex)
	{
		const EReferencerFinderFlags Flags = bSkipInnerReferences ? EReferencerFinderFlags::SkipInnerReferences : EReferencerFinderFlags::None;
		FReferencerFinderArchive ReferenceFinderArchive(Referencees, SoftReferencees, bSkipInnerReferences);
		TSparseSet<UObject*>& ThreadResult = ThreadResults[ThreadIndex];
		TArray<UObject*> ObjectsToSearch;
		ObjectsToSearch.Reserve(NumberOfObjectsPerThread);
		
		// Process the block of objects assigned to this thread:
		const int32 FirstObjectIndex = ThreadIndex * NumberOfObjectsPerThread;
		const int32 EndIndex = FMath::Min(FirstObjectIndex + NumberOfObjectsPerThread, MaxNumberOfObjects);
		for (int32 Index = FirstObjectIndex; Index < EndIndex; ++Index)
		{
			FUObjectItem& ObjectItem = GUObjectArray.GetObjectItemArrayUnsafe()[Index];
			// Skip any objects still being deserialized because it is not safe to access them until they are constructed correctly.
			if (!ObjectItem.GetObject() || ObjectItem.IsUnreachable() || ObjectItem.HasAnyFlags(EInternalObjectFlags::AsyncLoadingPhase1))
			{
				continue;
			}
			UObject* PotentialReferencer = static_cast<UObject*>(ObjectItem.GetObject());
			
			if(!IsValid(PotentialReferencer))
			{
				continue;
			}

			const bool bIsIgnored = ObjectsToIgnore && ObjectsToIgnore->Contains(PotentialReferencer);
			const bool bIsReferencee = Referencees.Contains(PotentialReferencer);
			if ( bIsIgnored || bIsReferencee )
			{
				continue;
			}

			// We could skip this for objects with no reflected object references
			// as mostly this is redundant to the faster path below (but both are 
			// mostly going to return false so no speedup reversing the order)
			if (ReferenceFinderArchive.SearchForReferencesToTargets(PotentialReferencer))
			{
				ThreadResult.Add(PotentialReferencer);
			}
			else
			{
				ObjectsToSearch.Add(PotentialReferencer);
			}
		}
		
		FAllReferencesProcessor Processor(Referencees, Flags, ThreadResult);
		FGCArrayStruct ArrayStruct;
		ArrayStruct.SetInitialObjectsUnpadded(ObjectsToSearch);
		{
			FGCScopeGuard GCGuard;
			CollectReferences(Processor, ArrayStruct);
		}
	},  (GUObjectRegistrationComplete && GAllowParallelReferenceCollection) ? 
			EParallelForFlags::None : EParallelForFlags::ForceSingleThread);
			
	// Release the global array lock
	GUObjectArray.UnlockInternalArray();

	TArray<UObject*> FinalResult;
	for(const TSparseSet<UObject*>& ThreadResult : ThreadResults)
	{
		FinalResult.Append(ThreadResult.Array());
	}

	return FinalResult;
}

static TArray<UObject*> GetAllReferencersExcludingWeak(
	const TSparseSet<UObject*>& Referencees, const TSet<UObject*>* ObjectsToIgnore, const EReferencerFinderFlags Flags,
	TMap<UObject*, TSet<UObject*>>* OutReferencersByReferencee = nullptr)
{
	// We can use the faster GC schema to find references when we don't need to include weak 
	// references:
	TArray<UObject*> Ret;
	FCriticalSection ResultCritical;

	// Lock the global array so that nothing can add UObjects while we're iterating over it
	GUObjectArray.LockInternalArray();

	const int32 MaxNumberOfObjects = GUObjectArray.GetObjectArrayNum();
	const int32 NumThreads = GetNumCollectReferenceWorkers();
	const int32 NumberOfObjectsPerThread = (MaxNumberOfObjects / NumThreads) + 1;

	ParallelFor(NumThreads, [&Referencees, ObjectsToIgnore, &ResultCritical, &Ret, OutReferencersByReferencee, NumberOfObjectsPerThread, NumThreads, MaxNumberOfObjects, Flags](int32 ThreadIndex)
	{
		TSparseSet<UObject*> ThreadResult;
		TMap<UObject*, TSet<UObject*>> ThreadReferencersByReferencee;
		FAllReferencesProcessor Processor(Referencees, Flags, ThreadResult, OutReferencersByReferencee ? &ThreadReferencersByReferencee : nullptr);
		TArray<UObject*> ObjectsToSerialize;
		ObjectsToSerialize.Reserve(NumberOfObjectsPerThread);
		
		const int32 FirstObjectIndex = ThreadIndex * NumberOfObjectsPerThread;
		const int32 EndIndex = FMath::Min(FirstObjectIndex + NumberOfObjectsPerThread, MaxNumberOfObjects);
		
		for (int32 Index = FirstObjectIndex; Index < EndIndex; ++Index)
		{
			FUObjectItem& ObjectItem = GUObjectArray.GetObjectItemArrayUnsafe()[Index];
			if (ObjectItem.GetObject() && !ObjectItem.IsUnreachable())
			{
				UObject* PotentialReferencer = static_cast<UObject*>(ObjectItem.GetObject());
				if (ObjectsToIgnore && ObjectsToIgnore->Contains(PotentialReferencer))
				{
					continue;
				}

				if (!Referencees.Contains(PotentialReferencer))
				{
					ObjectsToSerialize.Add(PotentialReferencer);
				}
			}
		}

		FGCArrayStruct ArrayStruct;
		ArrayStruct.SetInitialObjectsUnpadded(ObjectsToSerialize);
			
		{
			// Since ReferenceCollector is configured to automatically assemble reference token streams
			// for classes that require it, make sure GC is locked because UClass::AssembleReferenceTokenStream requires it
			FGCScopeGuard GCGuard;
			// Now check if any of the potential referencers is referencing any of the referencees
			CollectReferences(Processor, ArrayStruct);
		}

		if (ThreadResult.Num())
		{
			// We found objects referencing some of the referencees so add them to the final results array
			FScopeLock ResultLock(&ResultCritical);
			Ret.Append(ThreadResult.Array());
			if (OutReferencersByReferencee)
			{
				for (TPair<UObject*, TSet<UObject*>>& Pair : ThreadReferencersByReferencee)
				{
					OutReferencersByReferencee->FindOrAdd(Pair.Key).Append(MoveTemp(Pair.Value));
				}
			}
		}
	}, (GUObjectRegistrationComplete && GAllowParallelReferenceCollection) ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread);

	// Release the global array lock
	GUObjectArray.UnlockInternalArray();
	return Ret;
}

// Feature flag for disabling this reworked serialize based reference finding, as there is a risk
// of undiscovered race conditions:
static bool GUseSerializeToFindWeakReferencers = true;
static FAutoConsoleVariableRef CVar_UseSerializeToFindWeakReferencers(
	TEXT("UObject.UseSerializeToFindWeakReferencers"),
	GUseSerializeToFindWeakReferencers,
	TEXT("If true use Serialize routines to find objects that are referencing only via weak references - set to false to only use GC schema for reference finding")
);

TArray<UObject*> GetAllReferencers(
	const TSparseSet<UObject*>& Referencees, const TSet<UObject*>* ObjectsToIgnore, EReferencerFinderFlags Flags)
{
	if(Referencees.Num() == 0)
	{
		return TArray<UObject*>();
	}

	const bool bSkipWeakReferences = (Flags & EReferencerFinderFlags::SkipWeakReferences) 
		!= EReferencerFinderFlags::None;
	const bool bSkipInnerReferences = (Flags & EReferencerFinderFlags::SkipInnerReferences) 
		!= EReferencerFinderFlags::None;
	const bool bWithSoftReferences = (Flags & EReferencerFinderFlags::WithSoftReferences)
		!= EReferencerFinderFlags::None;

	if(!bSkipWeakReferences && UE::Private::GUseSerializeToFindWeakReferencers)
	{
		TMap<FSoftObjectPath, UObject*> SoftReferencees;

		if (bWithSoftReferences)
		{
			SoftReferencees.Reserve(Referencees.Num());
			for (UObject* Referencee : Referencees)
			{
				SoftReferencees.Add(FSoftObjectPath(Referencee), Referencee);
			}
		}

		return UE::Private::GetAllReferencersIncludingWeak(
			Referencees,
			SoftReferencees,
			ObjectsToIgnore,
			bSkipInnerReferences
		);
	}
	else
	{
		return UE::Private::GetAllReferencersExcludingWeak(
			Referencees,
			ObjectsToIgnore,
			Flags
		);
	}
}
}// namespace UE::Private

TArray<UObject*> FReferencerFinder::GetAllReferencers(
	const TArray<UObject*>& Referencees, const TSet<UObject*>* ObjectsToIgnore, EReferencerFinderFlags Flags)
{
	return UE::Private::GetAllReferencers(TSparseSet<UObject*>(Referencees), ObjectsToIgnore, Flags);
}

TMap<UObject*, TArray<UObject*>> FReferencerFinder::GetReferencersByReferencee(
	const TArray<UObject*>& Referencees, const TSet<UObject*>* ObjectsToIgnore, EReferencerFinderFlags Flags)
{
	TMap<UObject*, TArray<UObject*>> Result;
	if (Referencees.IsEmpty())
	{
		return Result;
	}

	// Strong references only: that's what the faster GC schema based search finds
	TMap<UObject*, TSet<UObject*>> ReferencersByReferencee;
	UE::Private::GetAllReferencersExcludingWeak(TSparseSet<UObject*>(Referencees), ObjectsToIgnore, Flags, &ReferencersByReferencee);

	Result.Reserve(ReferencersByReferencee.Num());
	for (const TPair<UObject*, TSet<UObject*>>& Pair : ReferencersByReferencee)
	{
		Result.Add(Pair.Key, Pair.Value.Array());
	}
	return Result;
}

TArray<UObject*> FReferencerFinder::GetAllReferencers(
	const TSet<UObject*>& Referencees, const TSet<UObject*>* ObjectsToIgnore, EReferencerFinderFlags Flags)
{
	TSparseSet<UObject*> AsSparse;
	for(UObject* Obj: Referencees)
	{
		AsSparse.Add(Obj);
	}
	return UE::Private::GetAllReferencers(AsSparse, ObjectsToIgnore, Flags);
}