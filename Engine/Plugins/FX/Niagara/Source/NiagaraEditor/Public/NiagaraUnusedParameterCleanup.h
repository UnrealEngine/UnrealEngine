// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Optional.h"
#include "NiagaraTypes.h"

class UNiagaraSystem;

#if WITH_EDITORONLY_DATA

enum class ENiagaraParameterCleanupScope : uint8
{
	None = 0,
	UserParameters = 1 << 0,
	SystemParameters = 1 << 1,
	EmitterParameters = 1 << 2,
	ParticleParameters = 1 << 3,
	All = UserParameters | SystemParameters | EmitterParameters | ParticleParameters,
};
ENUM_CLASS_FLAGS(ENiagaraParameterCleanupScope)

enum class ENiagaraParameterUsageVerdict : uint8
{
	Unused,
	Referenced,
	/** Engine defined or explicitly reserved. Never offered, even with no consumer. */
	Reserved,
};

struct FNiagaraParameterUsage
{
	/** Unaliased, so pair it with OwningEmitterName to identify an Emitter or Particles parameter. */
	FNiagaraVariableBase Parameter;

	/** None for User and System parameters. */
	FName OwningEmitterName;

	ENiagaraParameterUsageVerdict Verdict = ENiagaraParameterUsageVerdict::Referenced;

	FText ReferencedBy;

	NIAGARAEDITOR_API FText GetGroupDisplayName() const;

	bool operator==(const FNiagaraParameterUsage& Other) const { return Parameter == Other.Parameter && OwningEmitterName == Other.OwningEmitterName; }
};

/** When Error is set the scan did not complete, which is not evidence that anything is unused. */
struct FNiagaraUnusedParameterAnalysis
{
	TArray<FNiagaraParameterUsage> Usages;

	TOptional<FText> Error;
};

/**
 * Finds and removes parameters that nothing in a system consumes.
 *
 * Dead means no read and no binding; a write alone does not keep a parameter alive, and the writes
 * are what removal deletes. See IsDead(), the single place that rule lives.
 *
 * For Emitter and Particles only what this asset's own Set Parameters modules write is offered,
 * since an attribute a module script authors cannot be removed without deleting that module.
 *
 * Disabled modules and nodes count as references, unlike the parameter panel's usage counts.
 *
 * Not proof of runtime liveness: a Blueprint, data asset, C++ caller or sim cache that consumes a
 * parameter by name is invisible to it.
 */
struct FNiagaraUnusedParameterCleanup
{
	/** Does not modify System, and is safe to run while it is open in an editor. */
	static NIAGARAEDITOR_API FNiagaraUnusedParameterAnalysis Analyze(UNiagaraSystem& System, ENiagaraParameterCleanupScope Scope);

	/**
	 * Removes the parameters in a single transaction, along with the Set Parameters assignments that
	 * wrote them and any module left with nothing to assign.
	 *
	 * Re-analyses first, so a stale caller cannot delete a parameter that has since been consumed.
	 * Takes usages rather than parameters because two emitters can each author a dead parameter of
	 * the same name.
	 *
	 * @return The usages verified absent afterwards.
	 */
	static NIAGARAEDITOR_API TArray<FNiagaraParameterUsage> Remove(UNiagaraSystem& System, TConstArrayView<FNiagaraParameterUsage> Usages);
};

#endif // WITH_EDITORONLY_DATA
