// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseVM/VVMVersePathData.h"

#include "Misc/VersePath.h"
#include "Serialization/Archive.h"
#include "UObject/ObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "Verse/VersePathRegistry.h"

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMStructuredArchiveVisitor.h"
#endif

namespace Verse
{
void FVersePathData::SetVersePathRegistryPayloadAndPath(UE::VersePathRegistry::UVersePathRegistryPayload* Registry, const UE::Core::FStrongVersePath& VersePath)
{
	check(Registry);
	PathRegistryPayload = Registry;
	PathStorage.SetBlobIndex(Registry->GetPathIndex(VersePath));
}

void FVersePathData::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(PathRegistryPayload);
}

void FVersePathData::Serialize(FArchive& Ar)
{
	Ar << PathRegistryPayload;
	PathStorage.Serialize(Ar, PathRegistryPayload);
}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
void FVersePathData::Serialize(FStructuredArchiveVisitor& Visitor)
{
	// Serialize the payload through the compact UObject* overload rather than wrapping it in a VValue, which would add a type tag. 
	// Not all cells have a payload so we conditionally visit.
	bool bHasPayload = (PathRegistryPayload != nullptr);
	Visitor.Visit(bHasPayload, TEXT("HasPathRegistryPayload"));

	if (bHasPayload)
	{
		UObject* Payload = PathRegistryPayload.Get();
		Visitor.Visit(Payload, TEXT("PathRegistryPayload"));
		if (Visitor.IsLoading())
		{
			PathRegistryPayload = Payload;
		}
	}
	else if (Visitor.IsLoading())
	{
		PathRegistryPayload = nullptr;
	}

	PathStorage.Serialize(Visitor, PathRegistryPayload);
}
#endif
} // namespace Verse
