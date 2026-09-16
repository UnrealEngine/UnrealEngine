// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessDeclare.h"
#include "Containers/Map.h"
#include "Templates/RefCounting.h"

namespace UE::Ness { struct FRefCountedCustomBinding; }

class FInterfaceProperty;

namespace UE::Ness
{

class FInterfaceBindings
{
	const FType ScriptInterface;
	FStructDeclarationPtr Declaration;

	// Cached bindings shared per interface class, released when the last bound property unbinds
	TMap<FBindId, FRefCountedCustomBinding*> Bindings;

public:
	FInterfaceBindings();
	~FInterfaceBindings();

	FBindId Bind(FInterfaceProperty* Property);
	void Unbind(FBindId Id);
};

} // namespace UE::Ness
