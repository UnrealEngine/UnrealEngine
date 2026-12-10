// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectPtr.h"
#include "Verse/VersePathRegistry.h"

class FArchive;
class FReferenceCollector;

namespace Verse
{
struct FStructuredArchiveVisitor;

// Stores a Verse object's Verse path and ties the path's lifetime to the VM object holding FVersePathData
struct FVersePathData
{
	// UVersePathRegistryPayload UObject that keeps this object's package's Verse paths registered for as long as it is
	// referenced. VerseVM cells keep it alive by marking it in VisitReferences(). BPVM UObjects keep it alive by reporting
	// it from their AddReferencedObjects via our AddReferencedObjects below.
	TObjectPtr<UObject> PathRegistryPayload;

	// Stores this object's Verse path and resolves FWeakVersePath / FPathHandle via the payload. Its storage layout is an
	// implementation detail of FVersePathStorage, so it is serialized by hand rather than reflected.
	UE::VersePathRegistry::FVersePathStorage PathStorage;

	// Sets both the payload and the stored blob index together. Registry must be non-null.
	COREUOBJECT_API void SetVersePathRegistryPayloadAndPath(UE::VersePathRegistry::UVersePathRegistryPayload* Registry, const UE::Core::FStrongVersePath& VersePath);

	// Returns this object's Verse path, or an invalid handle if it has no addressable Verse path.
	UE::Core::FWeakVersePath GetWeakVersePath() const
	{
		return PathStorage.GetWeakVersePath(PathRegistryPayload);
	}

	// Returns this object's VersePathRegistry handle, or FPathHandle::Null if it has no addressable Verse path.
	UE::VersePathRegistry::FPathHandle GetVersePathHandle() const
	{
		return PathStorage.GetVersePathHandle(PathRegistryPayload);
	}

	// BPVM methods

	// Keeps the payload alive under UObject GC. The payload is not a UPROPERTY, so the owner must report it here
	COREUOBJECT_API void AddReferencedObjects(FReferenceCollector& Collector);

	// Serializes the payload reference and the blob index through a UObject archive.
	COREUOBJECT_API void Serialize(FArchive& Ar);

	// VerseVM methods

	// Marks the payload for the VM GC.
	template <typename TVisitor>
	void VisitReferences(TVisitor& Visitor)
	{
		Visitor.Visit(PathRegistryPayload, TEXT("PathRegistryPayload"));
	}

	// Serializes the payload reference and the blob index through the VM structured archive
	COREUOBJECT_API void Serialize(FStructuredArchiveVisitor& Visitor);
};
} // namespace Verse
