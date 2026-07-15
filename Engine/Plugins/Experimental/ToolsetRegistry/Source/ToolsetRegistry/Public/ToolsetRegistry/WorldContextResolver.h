// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/Function.h"

class UObject;

namespace UE::ToolsetRegistry
{
	// Installs the callback used to resolve the implicit "WorldContextObject" parameter of
	// dispatched UFunctions. Called by ToolsetRegistryEngine at startup with a GEngine-
	// backed lookup; consumers without a running UEngine (headless tools, commandlets
	// that don't need a game world) can skip the ToolsetRegistryEngine module and the
	// resolver stays empty so WorldContextObject params are left unset at dispatch.
	//
	// Pass an empty TFunction to clear a previously installed resolver.
	TOOLSETREGISTRY_API void SetWorldContextResolver(TFunction<UObject*()> Resolver);

	// Invokes the installed resolver and returns its result. Returns nullptr when no
	// resolver has been installed.
	TOOLSETREGISTRY_API UObject* ResolveWorldContext();
}
