// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NiagaraCommon.h"

class UNiagaraSystem;

/** Stable machine-readable codes explaining how a playback type was resolved. Append only, the names are used by tools. */
enum class ENiagaraPlaybackTypeReasonCode : uint8
{
	/** The system state ends the system (Once or Multiple). */
	SystemStateFinite,
	/** The system state never ends the system (Infinite loop behavior). */
	SystemStateInfinite,
	/** The system has no life cycle module, so it never ends by itself. */
	SystemStateMissing,
	/** The system runs the lightweight fast path which does not apply the system state, so the emitters decide. */
	SystemStateNotApplied,
	/** The emitter ends by itself. */
	EmitterFinite,
	/** The emitter loops forever. */
	EmitterInfiniteLoop,
	/** The emitter loops once with an infinite duration. */
	EmitterInfiniteDuration,
	/** The emitter follows a system state that never ends. */
	EmitterFollowsEndlessSystem,
	/** The emitter manages its own loops but is made inactive when the system state ends the system. */
	EmitterEndedBySystem,
	/** The emitter does not end by itself and ignores the system state ending, so the system never completes. */
	EmitterOutlivesSystem,
	/** Advisory: the emitter ends but its particles may never die, so with Inactive Response Complete it may never complete. */
	ParticlesMayNeverDie,
	/** A module other than the stock state modules writes Emitter.ExecutionState or System.ExecutionState. */
	CustomExecutionStateWriter,
	/** The legacy Emitter Life Cycle module's MaxLoopCount is not a local constant. */
	LegacyLoopCountNotConstant,
	/** More than one module decides the life cycle. */
	MultipleStateModules,
	/** No stock state module was found. */
	NoStateModule,
	/** A life cycle input is linked, dynamic or bound to a parameter where a constant was expected. */
	InputNotConstant,
	/** A life cycle input could not be read or has a value the resolver does not know. */
	InputUnreadable,
	/** The system has no enabled emitters. */
	NoEnabledEmitters,
	/** The system or emitter has no script graph to inspect. */
	MissingGraph,
};

/** One reason contributing to a resolved playback type. */
struct FNiagaraPlaybackTypeReason
{
	ENiagaraPlaybackTypeReasonCode Code = ENiagaraPlaybackTypeReasonCode::InputUnreadable;

	/** Unique instance name of the emitter the reason applies to, NAME_None for the system. */
	FName EmitterName;

	FString Text;
};

/** The result of resolving a system's playback type. */
struct FNiagaraPlaybackTypeResult
{
	ENiagaraSystemPlaybackType PlaybackType = ENiagaraSystemPlaybackType::Undefined;

	TArray<FNiagaraPlaybackTypeReason> Reasons;

	bool HasReason(ENiagaraPlaybackTypeReasonCode Code) const
	{
		return Reasons.ContainsByPredicate([Code](const FNiagaraPlaybackTypeReason& Reason) { return Reason.Code == Code; });
	}
};

namespace FNiagaraSystemPlaybackTypeResolver
{
	/**
	 * Works out from the asset whether the system ends by itself, ignoring the system's PlaybackTypeMode.
	 * Only reads the graphs, it never compiles or modifies the system.
	 */
	NIAGARAEDITOR_API FNiagaraPlaybackTypeResult Resolve(const UNiagaraSystem& System);
}

/** Stable name of a reason code, for logs and tools. */
NIAGARAEDITOR_API const TCHAR* LexToString(ENiagaraPlaybackTypeReasonCode Code);
