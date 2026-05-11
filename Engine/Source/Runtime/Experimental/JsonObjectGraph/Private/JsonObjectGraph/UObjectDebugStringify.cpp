// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/Build.h"
#if !UE_BUILD_SHIPPING

#include "JsonObjectGraph/Stringify.h"
#include "UObject/Object.h"
#include "UObject/UObjectDebugHelpers.h"

namespace
{
	FUtf8String StringifyImpl(const UObject* Obj)
	{
		const UObject* ObjArray[] = { Obj };
		return UE::JsonObjectGraph::Stringify(ObjArray);
	}

	// Registers StringifyImpl with CoreUObject when this DLL is loaded.
	struct FStringifyRegistrar
	{
		FStringifyRegistrar() { FUObjectDebugHelpers::RegisterStringify(&StringifyImpl); }
	} GStringifyRegistrar;
}

#endif // !UE_BUILD_SHIPPING
