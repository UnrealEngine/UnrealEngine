// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/WorldContextResolver.h"

namespace UE::ToolsetRegistry
{
	namespace
	{
		// File-static holder for the installed resolver. Returned by reference so
		// SetWorldContextResolver can assign into it.
		TFunction<UObject*()>& GetWorldContextResolverSlot()
		{
			static TFunction<UObject*()> Resolver;
			return Resolver;
		}
	}

	void SetWorldContextResolver(TFunction<UObject*()> Resolver)
	{
		GetWorldContextResolverSlot() = MoveTemp(Resolver);
	}

	UObject* ResolveWorldContext()
	{
		const TFunction<UObject*()>& Resolver = GetWorldContextResolverSlot();
		return Resolver ? Resolver() : nullptr;
	}
}
