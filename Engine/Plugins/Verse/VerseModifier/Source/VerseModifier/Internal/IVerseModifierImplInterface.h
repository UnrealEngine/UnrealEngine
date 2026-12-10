// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Interface.h"
#include "InterfaceInstance.h"
#include "IVerseModifierImplInterface.generated.h"

namespace verse
{
	class modifier_stack;
	class cancelable;
}

UINTERFACE()
class UVerseModifierImplInterface : public UInterface
{
	GENERATED_BODY()
};

// Interface for native modifiers that have private implementations.
// A modifier joins a stack immediately; the stack notifies the impl of membership changes via:
// - OnModifierAdded       Called when a user calls AddModifier, or if a modifier is replicated as added to the stack.
// - OnModifierRemoved     Called when a user calls Cancel() on the modifier's returned cancelable, or if a modifier is replicated as removed.
// Resource lifetime is no longer driven by these callbacks (it lives on the modifier via OnCreateModifier/LazyCreate),
// and the former single-owner BindToStack/UnbindFromStack binding has been removed so a modifier can live in
// multiple stacks at once. UAF graph construction and readiness are driven by the Evaluate traversal.
class IVerseModifierImplInterface
{
	GENERATED_BODY()

public:
	// Called when a user calls AddModifier, or if a modifier is replicated as added to the stack.
	virtual void OnModifierAdded() {};

	// Called when a user calls Cancel() on the modifier's returned cancelable, or if a modifier is replicated as removed from the stack.
	virtual void OnModifierRemoved() {};
};

