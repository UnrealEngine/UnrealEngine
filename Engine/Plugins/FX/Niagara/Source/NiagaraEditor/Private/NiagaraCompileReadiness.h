// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Misc/Guid.h"
#include "UObject/NameTypes.h"

class UNiagaraScript;
class UNiagaraSystem;

namespace UE::Niagara::CompileReadiness
{
	enum class EScriptState : uint8
	{
		UpToDate,
		/** The source changed after the last compile, so the compiled script is not what the stack shows. */
		Stale,
		/** The last compile of the current source failed. */
		Failed,
	};

	struct FCompiledScript
	{
		const UNiagaraScript* Script = nullptr;
		/** Invalid for the system's own scripts. */
		FGuid EmitterHandleId;
		FName EmitterName;
	};

	/** The scripts a compile of the system builds: the system's own, then each enabled standard emitter's, in handle order. */
	TArray<FCompiledScript> GetCompiledScripts(const UNiagaraSystem& System);

	/** Compares the compiled ids with the current source, since the last compile's status alone still reads up to date after an edit. */
	EScriptState GetScriptState(const UNiagaraScript& Script);

	/** A compile is queued, running, or still building GPU shaders. */
	bool IsCompiling(const UNiagaraSystem& System);
}
