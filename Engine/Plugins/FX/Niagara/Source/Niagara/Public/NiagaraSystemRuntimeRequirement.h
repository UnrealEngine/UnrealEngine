// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/EnumClassFlags.h"

/**
 * Something an owner can provide to a Niagara simulation, and that a system can require of it.
 */
enum class ENiagaraSystemRuntimeRequirement : uint8
{
	None = 0,

	/** A USceneComponent that renderers and data interfaces can attach to and read a transform from. */
	AttachComponent = 1 << 0,

	/** The owner ticks the instance itself, as UNiagaraComponent does for solo mode. The world manager does not. */
	ComponentTick = 1 << 1,

	/**
	 * UNiagaraCullProxyComponent stands in for a UNiagaraComponent. Set when the effect type's scalability settings or the
	 * system's own scalability overrides cull to a proxy on any platform set, not only the current one. Conservative: an
	 * override that turns the effect type's proxy off is not subtracted.
	 */
	CullProxy = 1 << 2,

	All = AttachComponent | ComponentTick | CullProxy,
};
ENUM_CLASS_FLAGS(ENiagaraSystemRuntimeRequirement);

/** Names each capability in the set, separated by "; ", or "none" when the set is empty. */
inline FString LexToString(ENiagaraSystemRuntimeRequirement Capabilities)
{
	FString Result;

	if (EnumHasAnyFlags(Capabilities, ENiagaraSystemRuntimeRequirement::AttachComponent))
	{
		Result = TEXT("attach component");
	}

	if (EnumHasAnyFlags(Capabilities, ENiagaraSystemRuntimeRequirement::ComponentTick))
	{
		Result += Result.IsEmpty() ? TEXT("component tick") : TEXT("; component tick");
	}

	if (EnumHasAnyFlags(Capabilities, ENiagaraSystemRuntimeRequirement::CullProxy))
	{
		Result += Result.IsEmpty() ? TEXT("cull proxy") : TEXT("; cull proxy");
	}

	return Result.IsEmpty() ? TEXT("none") : Result;
}
