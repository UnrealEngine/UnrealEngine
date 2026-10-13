// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/UObjectHash.h"
#include "UObject/LinkerLoad.h"
#include "UObject/LinkerSave.h"

/**
 * INTERNAL USE ONLY -- Do not use any of these functions in external code.
 * The internal use case is the experimental new serialization stack.
 */
namespace UE::Private::Serialization
{

UE_INTERNAL COREUOBJECT_API UObject* ResolveResource(FLinkerLoad& LinkerLoad, FPackageIndex ResourceIndex)
{
	return LinkerLoad.ResolveResource(ResourceIndex);
}

UE_INTERNAL COREUOBJECT_API bool IsUnsaveable(const FLinkerSave& LinkerSave, const UObject* Object)
{
	return LinkerSave.IsUnsaveable(const_cast<UObject*>(Object));
}

UE_INTERNAL COREUOBJECT_API void HashObject(UObjectBase* Object)
{
	AutoRTFM::UnreachableIfClosed();
	::HashObject(Object);
}

UE_INTERNAL COREUOBJECT_API void UnhashObject(UObjectBase* Object)
{
	AutoRTFM::UnreachableIfClosed();
	::UnhashObject(Object);
}

} // namespace UE::Private::Serialization
