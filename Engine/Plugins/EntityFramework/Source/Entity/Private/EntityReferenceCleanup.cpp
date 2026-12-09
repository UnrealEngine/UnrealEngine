// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityReferenceCleanup.h"

#if WITH_EDITOR

#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

namespace UE::SceneGraphAPI
{
	FScopedEntityReferenceCleanup::~FScopedEntityReferenceCleanup()
	{
		if (ObjectsToDestroy.IsEmpty())
		{
			return;
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(FScopedEntityReferenceCleanup::ClearReferences);

		ArIsObjectReferenceCollector = true;
		ArIsModifyingWeakAndStrongReferences = true;
		ArIgnoreArchetypeRef = true;
		ArIgnoreOuterRef = true;

		DestroyedObjects.Append(ObjectsToDestroy);

		// Phase 1: gather the referencing objects in parallel via the GC token stream.
		GatherReferencingObjects();

		// Phase 2: Modify() then null the references on the game thread.
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FScopedEntityReferenceCleanup::NullReferences);
			for (UObject* ReferencingObject : ReferencingObjects)
			{
				CurrentObject = ReferencingObject;
				bCurrentObjectModified = false;
				CurrentObject->Serialize(*this);
			}
		}
	}

	void FScopedEntityReferenceCleanup::GatherReferencingObjects()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FScopedEntityReferenceCleanup::Gather);

		// Fast path: if every destroyed object is package-private (not RF_Public), no object outside its
		// package can legally reference it, so restrict the search to those packages instead of every live
		// object. Any public object (referenceable cross-package) or transient-package object falls back to
		// the full scan below. Note that since entities can be externally packaged, we use the package of the
		// outermost object to avoid only cleaning the externally packaged entity's package.
		{
			bool bAllPrivate = true;
			TSet<UPackage*> DestroyedPackages;
			for (UObject* DestroyedObject : DestroyedObjects)
			{
				UPackage* Package = DestroyedObject->GetPackage();
				if (DestroyedObject->HasAnyFlags(RF_Public) || !Package || Package == GetTransientPackage())
				{
					bAllPrivate = false;
					break;
				}
				DestroyedPackages.Add(DestroyedObject->GetOutermostObject()->GetPackage());
			}

			if (bAllPrivate)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FScopedEntityReferenceCleanup::CollectReferences);

				// The package iteration prunes at every external package, and the outer iteration reroutes to it when
				// handed a package. Taking the top-level objects from the package and walking outers down from each of
				// them follows the real outer chain through the external files, so the whole graph is covered like it
				// was when it sat in a single package
				TArray<UObject*> ObjectsToSerialize;
				for (UPackage* Package : DestroyedPackages)
				{
					ForEachObjectWithPackage(Package, [&ObjectsToSerialize](UObject* TopLevelObject)
					{
						ObjectsToSerialize.Add(TopLevelObject);
						GetObjectsWithOuter(TopLevelObject, ObjectsToSerialize, EGetObjectsFlags::IncludeNestedObjects, RF_NoFlags, EInternalObjectFlags::Garbage);
						return true;
					}, EGetObjectsFlags::None, RF_NoFlags, EInternalObjectFlags::Garbage);
				}

				FScopedEntityReferenceCleanup& Processor = *this;
				UE::GC::FWorkerContext Context;
				Context.SetInitialObjectsUnpadded(ObjectsToSerialize);
				{
					// CollectReferences walks the token stream; keep GC locked.
					FGCScopeGuard GCGuard;
					CollectReferences(Processor, Context);
				}
				return;
			}
		}

		// Slow path: find object references through out the entire engine
		const int32 MaxNumberOfObjects = GUObjectArray.GetObjectArrayNum();
		const int32 NumThreads = GetNumCollectReferenceWorkers();
		const int32 NumberOfObjectsPerThread = (MaxNumberOfObjects / NumThreads) + 1;
		FScopedEntityReferenceCleanup& Processor = *this;

		ParallelFor(TEXT("ClearDestroyedEntityRefs.Gather"), NumThreads, 1,
			[&Processor, NumberOfObjectsPerThread, NumThreads, MaxNumberOfObjects](int32 ThreadIndex)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FScopedEntityReferenceCleanup::CollectReferences);

			const int32 FirstObjectIndex = ThreadIndex * NumberOfObjectsPerThread;
			const int32 NumObjects = (ThreadIndex < (NumThreads - 1)) ? NumberOfObjectsPerThread : (MaxNumberOfObjects - (NumThreads - 1) * NumberOfObjectsPerThread);

			TArray<UObject*> ObjectsToSerialize;
			ObjectsToSerialize.Reserve(NumberOfObjectsPerThread);

			for (int32 ObjectIndex = 0; ObjectIndex < NumObjects && (FirstObjectIndex + ObjectIndex) < MaxNumberOfObjects; ++ObjectIndex)
			{
				FUObjectItem& ObjectItem = GUObjectArray.GetObjectItemArrayUnsafe()[FirstObjectIndex + ObjectIndex];
				if (ObjectItem.GetObject() && ObjectItem.GetObject() != FGCObject::GGCObjectReferencer)
				{
					ObjectsToSerialize.Add(static_cast<UObject*>(ObjectItem.GetObject()));
				}
			}

			UE::GC::FWorkerContext Context;
			Context.SetInitialObjectsUnpadded(ObjectsToSerialize);
			{
				// CollectReferences runs across multiple threads here; keep GC locked.
				FGCScopeGuard GCGuard;
				CollectReferences(Processor, Context);
			}
		});
	}

	FArchive& FScopedEntityReferenceCleanup::operator<<(UObject*& Obj)
	{
		if (Obj && DestroyedObjects.Contains(Obj))
		{
			if (!bCurrentObjectModified)
			{
				// Non-transactional objects don't participate in undo: nulling their references here
				// would leave them dangling after an undo because Modify() is a no-op without
				// RF_Transactional. Skip them and let the GC clear the reference when it next runs.
				if (!CurrentObject->HasAnyFlags(RF_Transactional))
				{
					return *this;
				}
				// Capture pre-change state before nulling the first reference in this object.
				CurrentObject->Modify(/*bAlwaysMarkDirty*/false);
				bCurrentObjectModified = true;
			}
			Obj = nullptr;
		}
		return *this;
	}
}

#endif // WITH_EDITOR
