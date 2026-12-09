// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class UParticleEmitter;

/**
 * Static, coarse classification of whether a Cascade emitter can become a Lightweight (stateless) Niagara emitter.
 * A Cascade emitter maps to the stateless (LWE) pipeline only if its renderer/typedata and every enabled module map to
 * the fixed stateless module palette (UNiagaraStatelessModule_*), whose values are distributions (const/range/curve)
 * with no per-particle state, dynamic-input chains, events or inter-emitter reads. This inspects the Cascade module set
 * only; it does not attempt the conversion. Unmapped module classes report as NeedsReview rather than silently passing.
 */
namespace CascadeConvLWE
{
	enum class EVerdict : uint8 { Eligible = 0, Partial = 1, NeedsReview = 2, Blocked = 3 };

	const TCHAR* VerdictToString(EVerdict Verdict);

	/** Worst (highest-severity) of two verdicts. */
	EVerdict Worse(EVerdict A, EVerdict B);

	struct FModuleResult
	{
		FString ModuleName;
		EVerdict Verdict = EVerdict::Eligible;
		FString Reason;
	};

	struct FEmitterResult
	{
		FString EmitterName;
		FString TypeData;
		EVerdict Verdict = EVerdict::Eligible;
		TArray<FModuleResult> Modules; // Only the modules/typedata that gate eligibility are typically of interest.
	};

	/** Classify a single Cascade emitter's LOD0 module set + typedata. */
	FEmitterResult ClassifyEmitter(UParticleEmitter* Emitter);
}
