// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraCompileReadiness.h"

#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "ShaderCompilerCore.h"

namespace UE::Niagara::CompileReadiness
{
	TArray<FCompiledScript> GetCompiledScripts(const UNiagaraSystem& System)
	{
		TArray<FCompiledScript> CompiledScripts;
		for (const UNiagaraScript* SystemScript : { System.GetSystemSpawnScript(), System.GetSystemUpdateScript() })
		{
			if (SystemScript != nullptr)
			{
				CompiledScripts.Add({ SystemScript, FGuid(), NAME_None });
			}
		}

		// Matches what RequestCompile builds; disabled emitters and stages keep invalidated results that never resync.
		for (const FNiagaraEmitterHandle& Handle : System.GetEmitterHandles())
		{
			const FVersionedNiagaraEmitterData* EmitterData = Handle.GetEmitterData();
			if (EmitterData == nullptr || !Handle.GetIsEnabled())
			{
				continue;
			}
			TArray<UNiagaraScript*> EmitterScripts;
			EmitterData->GetScripts(EmitterScripts, false, true);
			for (UNiagaraScript* Script : EmitterScripts)
			{
				if (Script != nullptr && Script->IsCompilable())
				{
					CompiledScripts.Add({ Script, Handle.GetId(), Handle.GetName() });
				}
			}
		}
		return CompiledScripts;
	}

	EScriptState GetScriptState(const UNiagaraScript& Script)
	{
		// Without shader compiling the sync check always fails and nothing can recompile, so the last compile is all there is.
		if (AllowShaderCompiling() && !Script.AreScriptAndSourceSynchronized())
		{
			return EScriptState::Stale;
		}
		return Script.GetLastCompileStatus() == ENiagaraScriptCompileStatus::NCS_Error ? EScriptState::Failed : EScriptState::UpToDate;
	}

	bool IsCompiling(const UNiagaraSystem& System)
	{
		return System.HasActiveCompilations() || System.HasOutstandingCompilationRequests(true);
	}
}
