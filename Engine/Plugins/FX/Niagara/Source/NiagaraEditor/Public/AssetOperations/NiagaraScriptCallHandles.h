// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetOperations/NiagaraStackHandle.h"
#include "Misc/Guid.h"
#include "NiagaraTypes.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "NiagaraScriptCallHandles.generated.h"

namespace UE::Niagara::AssetOperations::Private
{
	struct FHandleAccess;
}

/** What a script call is in the system or emitter that holds it. */
UENUM()
enum class ENiagaraScriptCallKind : uint8
{
	/** A module in one of the scripts of a system or emitter, a Set Parameters module included. */
	Module,

	/** A dynamic input supplying the value of an input of another script call. */
	DynamicInput,
};

/**
 * Identifies one call of a script placed in a stack: a module, or a dynamic input on an input of another call in that stack.
 *
 * The asset operations issue it, so a caller cannot assemble one for a call that is not there. It names its stack and the call's id and holds
 * nothing of either, so it stays good when a merge or an undo replaces the objects behind the call. Like its stack handle it names no system:
 * the asset operations that take one look the call up in the system they are given, and refuse a handle whose call that system's stack does
 * not have, as after the call is removed or moved to another stack. FNiagaraScriptCallInputHandle names one input of the call.
 */
USTRUCT()
struct FNiagaraScriptCallHandle
{
	GENERATED_BODY()

	FNiagaraScriptCallHandle() = default;

	/** False for a default-constructed handle, which names no call. Whether the call is still placed is for the system that has it to say. */
	bool IsValid() const
	{
		return Stack.IsValid() && NodeId.IsValid();
	}

	/** The stack the call is placed in; for a dynamic input, the stack of the module it supplies. */
	const FNiagaraStackHandle& GetStack() const
	{
		return Stack;
	}

	bool operator==(const FNiagaraScriptCallHandle& Other) const
	{
		return Stack == Other.Stack && NodeId == Other.NodeId;
	}

private:
	friend struct UE::Niagara::AssetOperations::Private::FHandleAccess;

	FNiagaraScriptCallHandle(const FNiagaraStackHandle& InStack, const FGuid& InNodeId)
		: Stack(InStack)
		, NodeId(InNodeId)
	{
	}

	UPROPERTY()
	FNiagaraStackHandle Stack;

	/** The id of the node that makes the call. Emitters made from the same emitter share node ids, so it names a call only within its stack. */
	UPROPERTY()
	FGuid NodeId;
};

template<>
struct TStructOpsTypeTraits<FNiagaraScriptCallHandle> : public TStructOpsTypeTraitsBase2<FNiagaraScriptCallHandle>
{
	enum
	{
		WithIdenticalViaEquality = true,
	};
};

/**
 * Identifies one input of a script call, as the called script declares it. An input a static switch currently hides keeps its handle and its value.
 *
 * The asset operations issue it, from the inputs they list for a call. An operation refuses it when the system it is given does not have its
 * call, as FNiagaraScriptCallHandle describes, and when the called script no longer declares the input.
 */
USTRUCT()
struct FNiagaraScriptCallInputHandle
{
	GENERATED_BODY()

	FNiagaraScriptCallInputHandle() = default;

	/** False for a default-constructed handle, which names no input. Whether its call is still placed is for the system that has it to say. */
	bool IsValid() const
	{
		return ScriptCall.IsValid();
	}

	const FNiagaraScriptCallHandle& GetScriptCall() const
	{
		return ScriptCall;
	}

	/** In its Module namespace, such as Module.SpawnRate. */
	FName GetName() const
	{
		return Variable.GetName();
	}

	const FNiagaraTypeDefinition& GetType() const
	{
		return Variable.GetType();
	}

	const FNiagaraVariableBase& GetVariable() const
	{
		return Variable;
	}

	bool operator==(const FNiagaraScriptCallInputHandle& Other) const
	{
		return ScriptCall == Other.ScriptCall && Variable == Other.Variable;
	}

private:
	friend struct UE::Niagara::AssetOperations::Private::FHandleAccess;

	UPROPERTY()
	FNiagaraScriptCallHandle ScriptCall;

	UPROPERTY()
	FNiagaraVariableBase Variable;
};

template<>
struct TStructOpsTypeTraits<FNiagaraScriptCallInputHandle> : public TStructOpsTypeTraitsBase2<FNiagaraScriptCallInputHandle>
{
	enum
	{
		WithIdenticalViaEquality = true,
	};
};
