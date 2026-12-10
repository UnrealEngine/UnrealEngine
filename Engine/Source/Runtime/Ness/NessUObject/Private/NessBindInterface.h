// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessDeclare.h"
#include "Containers/Map.h"
#include "Templates/RefCounting.h"
#include "Templates/UniquePtr.h"

class FInterfaceProperty;

namespace Ness::UE
{

struct FRefCountedCustomBinding;

class FInterfaceBindings
{
	const FType ScriptInterface;
	FStructDeclarationPtr Declaration;

	// Cached bindings shared per interface class, released when the last bound property unbinds
	TMap<FBindId, TUniquePtr<FRefCountedCustomBinding>> Bindings;

public:
	FInterfaceBindings();
	~FInterfaceBindings();

	FBindId Bind(FInterfaceProperty* Property);
	void Unbind(FBindId Id);
};

} // namespace Ness::UE
