// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/TestHarnessAdapter.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "NiagaraEmitter.h"
#include "NiagaraScript.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

TEST_CASE_NAMED(FAutoRTFMNiagaraCompileHashAllDataInterfacesTests, "AutoRTFM.Niagara.CompileHashAllDataInterfaces", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext][SupportsAutoRTFM]")
{
	// RF_NeedLoad suppresses constructor-time setup that requires a fully loaded
	// emitter. Clear it before using each transient object.
	UNiagaraEmitter* const Emitter = NewObject<UNiagaraEmitter>(GetTransientPackage(), NAME_None, RF_Transient | RF_NeedLoad);
	Emitter->ClearFlags(RF_NeedLoad);
	Emitter->CheckVersionDataAvailable();
	FVersionedNiagaraEmitterData* const EmitterData = Emitter->GetLatestEmitterData();
	check(EmitterData);

	auto MakeScript = [Emitter](ENiagaraScriptUsage Usage)
	{
		UNiagaraScript* NewScript = NewObject<UNiagaraScript>(Emitter, NAME_None, RF_Transient | RF_NeedLoad);
		NewScript->ClearFlags(RF_NeedLoad);
		NewScript->CheckVersionDataAvailable();
		NewScript->SetUsage(Usage);
		return NewScript;
	};

	UNiagaraScript* const Script = MakeScript(ENiagaraScriptUsage::ParticleSpawnScript);
	EmitterData->SpawnScriptProps.Script = Script;
	EmitterData->UpdateScriptProps.Script = MakeScript(ENiagaraScriptUsage::ParticleUpdateScript);
	EmitterData->EmitterSpawnScriptProps.Script = MakeScript(ENiagaraScriptUsage::EmitterSpawnScript);
	EmitterData->EmitterUpdateScriptProps.Script = MakeScript(ENiagaraScriptUsage::EmitterUpdateScript);

	FNiagaraVMExecutableDataId Id;
	FNiagaraScriptHashCollector Collector(/* bCollectHashSources */ true);
	Script->ComputeVMCompilationId(Id, FGuid(), nullptr, &Collector);

	bool bFoundAllDataInterfaceHashes = false;
	for (const FNiagaraCompileHash& Hash : Id.ReferencedCompileHashes)
	{
		if (const TArray<FString>* Sources = Collector.ReferencedHashSources.Find(Hash))
		{
			bFoundAllDataInterfaceHashes |= Sources->Contains(TEXT("AllDataInterfaceHashes"));
		}
	}
	CHECK(bFoundAllDataInterfaceHashes);
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
