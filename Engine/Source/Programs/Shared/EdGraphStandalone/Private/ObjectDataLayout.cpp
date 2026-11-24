// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectDataLayout.h"

#include "LayoutArchive.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "UObject/LazyObjectPtr.h"
#include "UObject/UObjectThreadContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ObjectDataLayout)

UObject* FObjectDataLayout::GetSerializedExport()
{
	return FUObjectThreadContext::Get().GetSerializeContext()->SerializedObject;
}

bool FObjectDataLayout::Serialize(FArchive& Ar)
{
	UObject* Object = GetSerializedExport();
	// An object that has a guid is not read: reading the guid registers it for the object.
	if (!Object || (Ar.IsLoading() && UE::EdGraphStandalone::Private::PeekUInt32(Ar) != 0))
	{
		Ar.SetError();
		return false;
	}

	// The end of UObject::Serialize.
	FStructuredArchiveFromArchive StructuredArchive(Ar);
	FLazyObjectPtr::PossiblySerializeObjectGuid(Object, StructuredArchive.GetSlot().EnterRecord());
	return !Ar.IsError();
}
