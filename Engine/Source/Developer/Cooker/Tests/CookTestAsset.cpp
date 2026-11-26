// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "CookTestAsset.h"

#include "Serialization/ArchiveUObjectFromStructuredArchive.h"
#include "UObject/Class.h"
#include "UObject/GarbageCollectionSchema.h"

IMPLEMENT_INTRINSIC_CLASS(UCookTestAsset, NO_API, UObject, COREUOBJECT_API, CookerTests,
	{
		UE::GC::DeclareIntrinsicMembers(Class, { UE_GC_MEMBER(UCookTestAsset, Reference) });
	}
);

IMPLEMENT_FSTRUCTUREDARCHIVE_SERIALIZER(UCookTestAsset)

void UCookTestAsset::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);
	Ar << Reference << Value;
}

#endif // WITH_LOW_LEVEL_TESTS
