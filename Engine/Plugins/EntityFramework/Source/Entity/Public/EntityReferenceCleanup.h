// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR
#include "Async/ParallelFor.h"
#include "Serialization/ArchiveUObject.h"
#include "UObject/FastReferenceCollector.h"
#include "UObject/GarbageCollection.h"
#include "UObject/GCObject.h"
#endif // WITH_EDITOR

namespace UE::SceneGraphAPI
{
#if WITH_EDITOR
	/**
	 * RAII batch that nulls all live editor references to a destroyed entity hierarchy. Destroyed objects are
	 * accumulated via Add() across one or more destroy operations; when this goes out of scope it runs a single
	 * two-phase reference sweep:
	 *  - Phase 1 (parallel): walk the GC token stream across all live objects to gather the small set of live,
	 *    transactional, non-CDO objects holding a strong reference into the destroyed set.
	 *  - Phase 2 (game thread): serialize only those gathered objects through this archive, calling Modify()
	 *    before nulling the first reference in each so the operation stays undoable.
	 *
	 * Declaring one around a deletion loop collapses the otherwise per-entity O(all live objects) sweep into one.
	 * Inherits FSimpleReferenceProcessorBase for the phase-1 token-stream callback and FArchiveUObject for the
	 * phase-2 nulling.
	 *
	 * Note: the token stream does not visit weak references (TWeakObjectPtr has no GC token); those already
	 * resolve to null once the referenced object is marked garbage, so eager nulling is unnecessary.
	 */
	struct FScopedEntityReferenceCleanup : public FArchiveUObject, public FSimpleReferenceProcessorBase
	{
		FScopedEntityReferenceCleanup() = default;
		ENTITY_API ~FScopedEntityReferenceCleanup();

		FScopedEntityReferenceCleanup(const FScopedEntityReferenceCleanup&) = delete;
		FScopedEntityReferenceCleanup& operator=(const FScopedEntityReferenceCleanup&) = delete;

		/** Record a destroyed object whose live references should be nulled when this batch goes out of scope. */
		void Add(UObject* ObjectToDestroy)
		{
			ObjectsToDestroy.Add(ObjectToDestroy);
		}

		// Phase 1 GC token-stream callback (FSimpleReferenceProcessorBase contract; do not make virtual).
		FORCEINLINE void HandleTokenStreamObjectReference(UE::GC::FWorkerContext& Context, UObject* ReferencingObject, UObject*& Object, UE::GC::FMemberId MemberId, UE::GC::EOrigin Origin, bool bAllowReferenceElimination)
		{
			if (Object && bAllowReferenceElimination && DestroyedObjects.Contains(Object))
			{
				if (ReferencingObject
					&& ReferencingObject != Object
					&& ReferencingObject->HasAnyFlags(RF_Transactional)
					&& !ReferencingObject->HasAnyFlags(RF_ClassDefaultObject)
					&& !ReferencingObject->HasAnyInternalFlags(EInternalObjectFlags::Garbage))
				{
					FScopeLock ScopeLock(&ReferencingObjectsCS);
					ReferencingObjects.Add(ReferencingObject);
				}
			}
		}

	private:
		// Phase 1: gather the referencing objects in parallel via the GC token stream.
		void GatherReferencingObjects();

		// Phase 2 archive callback: null references to objects in the destroyed set.
		// ENTITY_API so other modules' vtables for this struct resolve the override across the DLL boundary.
		ENTITY_API virtual FArchive& operator<<(UObject*& Obj) override;

		TArray<UObject*> ObjectsToDestroy;
		TSet<UObject*> DestroyedObjects;
		TSet<UObject*> ReferencingObjects;
		FCriticalSection ReferencingObjectsCS;
		UObject* CurrentObject = nullptr;
		bool bCurrentObjectModified = false;
	};
#else // WITH_EDITOR
	/**
	 * Reference cleanup is editor-only; outside the editor this is an inert collector so it can be threaded
	 * through the all-configs destroy path at no cost.
	 */
	struct FScopedEntityReferenceCleanup
	{
		void Add(UObject* /*ObjectToDestroy*/) {}
	};
#endif // WITH_EDITOR
}
