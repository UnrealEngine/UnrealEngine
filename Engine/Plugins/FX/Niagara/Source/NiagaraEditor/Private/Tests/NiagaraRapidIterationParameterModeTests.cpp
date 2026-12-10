// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/IConsoleManager.h"
#include "NiagaraCompilationTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraParameterStore.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraSettings.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace NiagaraRapidIterationParameterModeTests
{
	static const TCHAR* ModeCVarName = TEXT("fx.Niagara.Compilation.RIParamMode");
	static const FName StaticInputName(TEXT("RIModeStaticInput"));

	/** The compile output of one script that must not depend on where the rapid iteration parameters were prepared. */
	struct FScriptSnapshot
	{
		/** Parameter name (with the emitter's unique name replaced) and type, to the parameter's value bytes. */
		TMap<FString, TArray<uint8>> RapidIterationParameters;
		TMap<FString, TArray<uint8>> StaticOutputs;
		ENiagaraScriptCompileStatus CompileStatus = ENiagaraScriptCompileStatus::NCS_Unknown;
	};

	/** Script label (usage) to snapshot, over every script the system compiles for the CPU. */
	using FSystemSnapshot = TMap<FString, FScriptSnapshot>;

	/** Set-parameter modules are named from a generated id, which differs between otherwise identical fixture systems. */
	FString NormaliseGeneratedModuleNames(const FString& Name)
	{
		static const FString Prefix(TEXT("SetVariables_"));
		FString Result = Name;
		for (int32 Start = Result.Find(Prefix); Start != INDEX_NONE; Start = Result.Find(Prefix, ESearchCase::CaseSensitive, ESearchDir::FromStart, Start + Prefix.Len()))
		{
			int32 End = Start + Prefix.Len();
			while (End < Result.Len() && FChar::IsHexDigit(Result[End]))
			{
				++End;
			}
			Result = Result.Left(Start + Prefix.Len()) + TEXT("<Id>") + Result.Mid(End);
		}
		return Result;
	}

	FScriptSnapshot SnapshotScript(const UNiagaraScript& Script, const FString& UniqueEmitterName)
	{
		FScriptSnapshot Snapshot;
		Snapshot.CompileStatus = Script.GetLastCompileStatus();
		const FNiagaraParameterStore& Store = Script.RapidIterationParameters;
		for (const FNiagaraVariableWithOffset& Parameter : Store.ReadParameterVariables())
		{
			FString Name = Parameter.GetName().ToString();
			if (!UniqueEmitterName.IsEmpty())
			{
				// Each fixture system owns its own emitter copy, whose unique name is not part of the contract.
				Name.ReplaceInline(*(UniqueEmitterName + TEXT(".")), TEXT("<Emitter>."), ESearchCase::CaseSensitive);
			}
			Name = NormaliseGeneratedModuleNames(Name);
			const FString Key = FString::Printf(TEXT("%s (%s%s)"), *Name, Parameter.GetType().IsStatic() ? TEXT("static ") : TEXT(""), *Parameter.GetType().GetName());
			const uint8* Data = Store.GetParameterData(Parameter);
			Snapshot.RapidIterationParameters.Add(Key, Data ? TArray<uint8>(Data, Parameter.GetSizeInBytes()) : TArray<uint8>());
		}
		for (const FNiagaraVariable& Baked : Script.GetVMExecutableData().BakedRapidIterationParameters)
		{
			FString Name = Baked.GetName().ToString();
			if (!UniqueEmitterName.IsEmpty())
			{
				Name.ReplaceInline(*(UniqueEmitterName + TEXT(".")), TEXT("<Emitter>."), ESearchCase::CaseSensitive);
			}
			const FString Key = FString::Printf(TEXT("baked %s (%s)"), *NormaliseGeneratedModuleNames(Name), *Baked.GetType().GetName());
			Snapshot.RapidIterationParameters.Add(Key, Baked.IsDataAllocated() ? TArray<uint8>(Baked.GetData(), Baked.GetSizeInBytes()) : TArray<uint8>());
		}
		for (const FNiagaraVariable& Variable : Script.GetVMExecutableData().StaticVariablesWritten)
		{
			FString Name = Variable.GetName().ToString();
			if (!UniqueEmitterName.IsEmpty())
			{
				Name.ReplaceInline(*(UniqueEmitterName + TEXT(".")), TEXT("<Emitter>."), ESearchCase::CaseSensitive);
			}
			const FString Key = FString::Printf(TEXT("%s (%s)"), *NormaliseGeneratedModuleNames(Name), *Variable.GetType().GetName());
			Snapshot.StaticOutputs.Add(Key, Variable.IsDataAllocated() ? TArray<uint8>(Variable.GetData(), Variable.GetSizeInBytes()) : TArray<uint8>());
		}
		return Snapshot;
	}

	FSystemSnapshot SnapshotSystem(UNiagaraSystem& System)
	{
		FSystemSnapshot Snapshot;
		Snapshot.Add(TEXT("SystemSpawn"), SnapshotScript(*System.GetSystemSpawnScript(), FString()));
		Snapshot.Add(TEXT("SystemUpdate"), SnapshotScript(*System.GetSystemUpdateScript(), FString()));

		const FVersionedNiagaraEmitter Instance = System.GetEmitterHandle(0).GetInstance();
		const FString UniqueEmitterName = Instance.Emitter ? Instance.Emitter->GetUniqueEmitterName() : FString();
		if (FVersionedNiagaraEmitterData* EmitterData = Instance.GetEmitterData())
		{
			Snapshot.Add(TEXT("EmitterSpawn"), SnapshotScript(*EmitterData->EmitterSpawnScriptProps.Script, UniqueEmitterName));
			Snapshot.Add(TEXT("EmitterUpdate"), SnapshotScript(*EmitterData->EmitterUpdateScriptProps.Script, UniqueEmitterName));
			Snapshot.Add(TEXT("ParticleSpawn"), SnapshotScript(*EmitterData->SpawnScriptProps.Script, UniqueEmitterName));
			Snapshot.Add(TEXT("ParticleUpdate"), SnapshotScript(*EmitterData->UpdateScriptProps.Script, UniqueEmitterName));
		}
		return Snapshot;
	}

	bool IsStaticParameterKey(const FString& Key)
	{
		return Key.Contains(TEXT("(static "));
	}
}

BEGIN_DEFINE_SPEC(FNiagaraRapidIterationParameterModeSpec, "Niagara.Editor.Compilation.RapidIterationParameters", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	int32 SavedMode = -1;
	EConsoleVariableFlags SavedModeSetBy = ECVF_SetByConstructor;
	TArray<TStrongObjectPtr<UNiagaraSystem>> Systems;
	TArray<TStrongObjectPtr<UNiagaraScript>> ModuleScripts;

	bool CompileWithMode(int32 Mode, bool bBakeOutRapidIteration, UNiagaraScript& StaticModule, NiagaraRapidIterationParameterModeTests::FSystemSnapshot& OutSnapshot);
	void TestModesAgree(bool bBakeOutRapidIteration, TConstArrayView<int32> ModesToCompare);
	void CompareWithReference(int32 Mode, const NiagaraRapidIterationParameterModeTests::FSystemSnapshot& Reference, const NiagaraRapidIterationParameterModeTests::FSystemSnapshot& Snapshot);
END_DEFINE_SPEC(FNiagaraRapidIterationParameterModeSpec)

bool FNiagaraRapidIterationParameterModeSpec::CompileWithMode(int32 Mode, bool bBakeOutRapidIteration, UNiagaraScript& StaticModule, NiagaraRapidIterationParameterModeTests::FSystemSnapshot& OutSnapshot)
{
	IConsoleVariable* ModeCVar = IConsoleManager::Get().FindConsoleVariable(NiagaraRapidIterationParameterModeTests::ModeCVarName);
	if (!TestNotNull(TEXT("The rapid iteration parameter mode console variable exists"), ModeCVar))
	{
		return false;
	}
	ModeCVar->Set(Mode, ECVF_SetByConsole);
	if (!TestEqual(TEXT("The requested RI parameter mode takes effect"), ModeCVar->GetInt(), Mode))
	{
		return false;
	}

	// A fresh system per mode, so no mode starts from parameters another mode already wrote back to the scripts.
	UNiagaraSystem* System = FNiagaraCompilationTestUtilities::CreateSystemWithCpuEmitter(true);
	Systems.Emplace(System);
	if (!TestTrue(TEXT("The fixture system has one emitter"), System->GetEmitterHandles().Num() == 1))
	{
		return false;
	}
	// A system module with a static input gives the system a system scoped static variable (Constants.<Module>.<Value>, with no
	// emitter part) and writes it to a System parameter. The snapshots compare its system-scoped static value across RI modes.
	UNiagaraScriptSource* SystemSource = Cast<UNiagaraScriptSource>(System->GetSystemSpawnScript()->GetLatestSource());
	UNiagaraNodeOutput* SystemSpawnOutput = SystemSource && SystemSource->NodeGraph ? SystemSource->NodeGraph->FindOutputNode(ENiagaraScriptUsage::SystemSpawnScript) : nullptr;
	if (!TestNotNull(TEXT("The system has a system spawn output node"), SystemSpawnOutput))
	{
		return false;
	}
	if (!TestNotNull(TEXT("The static module is added to the system spawn stack"), FNiagaraStackGraphUtilities::AddScriptModuleToStack(&StaticModule, *SystemSpawnOutput)))
	{
		return false;
	}
	System->SetBakeOutRapidIterationOnCook(bBakeOutRapidIteration);
	if (!TestEqual(TEXT("The fixture system keeps or bakes rapid iteration parameters as requested"), System->ShouldUseRapidIterationParameters(), !bBakeOutRapidIteration))
	{
		return false;
	}
	// The static variables a compile resolves against start from those already in the scripts' parameter stores, so a first
	// compile fills the stores, as for any system that has been compiled before, and the second compile is the one compared.
	if (!TestTrue(TEXT("The first fixture compile finishes"), FNiagaraCompilationTestUtilities::CompileSystem(*System)))
	{
		return false;
	}

	if (!TestTrue(TEXT("The second fixture compile finishes before snapshotting"), FNiagaraCompilationTestUtilities::CompileSystem(*System)))
	{
		return false;
	}
	OutSnapshot = NiagaraRapidIterationParameterModeTests::SnapshotSystem(*System);
	return true;
}

void FNiagaraRapidIterationParameterModeSpec::CompareWithReference(int32 Mode, const NiagaraRapidIterationParameterModeTests::FSystemSnapshot& Reference, const NiagaraRapidIterationParameterModeTests::FSystemSnapshot& Snapshot)
{
	using namespace NiagaraRapidIterationParameterModeTests;
	for (const TPair<FString, FScriptSnapshot>& ReferenceScript : Reference)
	{
		// In the task graph mode the parameters are only written back to the scripts that are compiled. Emitter scripts are
		// compiled into the system scripts, whose stores and baked values are compared, so their own stores are not.
		if (Mode == 2 && ReferenceScript.Key.StartsWith(TEXT("Emitter")))
		{
			continue;
		}
		const FScriptSnapshot* Script = Snapshot.Find(ReferenceScript.Key);
		if (!TestNotNull(*FString::Printf(TEXT("Mode %d compiles the %s script"), Mode, *ReferenceScript.Key), Script))
		{
			continue;
		}
		TestEqual(*FString::Printf(TEXT("Mode %d gives the %s script the same compile status as mode 0"), Mode, *ReferenceScript.Key),
			static_cast<int32>(Script->CompileStatus), static_cast<int32>(ReferenceScript.Value.CompileStatus));

		TestEqual(*FString::Printf(TEXT("Mode %d keeps the %s compiled static output count"), Mode, *ReferenceScript.Key), Script->StaticOutputs.Num(), ReferenceScript.Value.StaticOutputs.Num());
		for (const TPair<FString, TArray<uint8>>& Output : ReferenceScript.Value.StaticOutputs)
		{
			const TArray<uint8>* Value = Script->StaticOutputs.Find(Output.Key);
			TestTrue(*FString::Printf(TEXT("Mode %d keeps the %s compiled static output %s"), Mode, *ReferenceScript.Key, *Output.Key), Value != nullptr && *Value == Output.Value);
		}
		for (const TPair<FString, TArray<uint8>>& Parameter : ReferenceScript.Value.RapidIterationParameters)
		{
			const TArray<uint8>* Value = Script->RapidIterationParameters.Find(Parameter.Key);
			if (!TestNotNull(*FString::Printf(TEXT("Mode %d keeps the %s rapid iteration parameter %s"), Mode, *ReferenceScript.Key, *Parameter.Key), Value))
			{
				continue;
			}
			TestTrue(*FString::Printf(TEXT("Mode %d gives the %s rapid iteration parameter %s the same value as mode 0"), Mode, *ReferenceScript.Key, *Parameter.Key), *Value == Parameter.Value);
		}
		// The worker thread modes never remove parameters from a script's store (they cannot know whether the game thread
		// still uses them), so they may keep extra entries; those are listed but do not change the compiled result.
		for (const TPair<FString, TArray<uint8>>& Parameter : Script->RapidIterationParameters)
		{
			if (!ReferenceScript.Value.RapidIterationParameters.Contains(Parameter.Key))
			{
				if (Parameter.Key.StartsWith(TEXT("baked "), ESearchCase::CaseSensitive))
				{
					// Additional baked defaults are permitted; the reference values above must still match.
					AddInfo(FString::Printf(TEXT("Mode %d retains additional baked parameter %s in %s"), Mode, *Parameter.Key, *ReferenceScript.Key));
				}
				else
				{
					AddInfo(FString::Printf(TEXT("Mode %d keeps the %s rapid iteration parameter %s that mode 0 does not have"), Mode, *ReferenceScript.Key, *Parameter.Key));
				}
			}
		}
	}
}

void FNiagaraRapidIterationParameterModeSpec::Define()
{
	BeforeEach([this]()
	{
		const IConsoleVariable* ModeCVar = IConsoleManager::Get().FindConsoleVariable(NiagaraRapidIterationParameterModeTests::ModeCVarName);
		SavedMode = ModeCVar ? ModeCVar->GetInt() : -1;
		SavedModeSetBy = ModeCVar ? EConsoleVariableFlags(ModeCVar->GetFlags() & ECVF_SetByMask) : ECVF_SetByConstructor;
	});

	AfterEach([this]()
	{
		if (IConsoleVariable* ModeCVar = IConsoleManager::Get().FindConsoleVariable(NiagaraRapidIterationParameterModeTests::ModeCVarName))
		{
			if (SavedModeSetBy == ECVF_SetByConsole)
			{
				ModeCVar->Set(SavedMode, ECVF_SetByConsole);
			}
			else
			{
				ModeCVar->Unset(ECVF_SetByConsole);
			}
		}
		Systems.Reset();
		ModuleScripts.Reset();
	});

	// Rapid iteration parameters prepared on the game thread (mode 0), from digested graphs with the game thread waiting (mode 1)
	// and inside the compilation task graph (mode 2) must give every script the same parameter values and compile result,
	// including the system-scoped static input. The compiling manager picks mode 1
	// for systems that keep their parameters and mode 2 only for systems that bake them, so each configuration is compared
	// against mode 0 over the modes it can be compiled with.
	It(TEXT("ModesAgree"), [this]()
	{
		TestModesAgree(false, { 1 });
	});

	It(TEXT("BakedModesAgree"), [this]()
	{
		TestModesAgree(true, { 1, 2 });
	});
}

void FNiagaraRapidIterationParameterModeSpec::TestModesAgree(bool bBakeOutRapidIteration, TConstArrayView<int32> ModesToCompare)
{
	using namespace NiagaraRapidIterationParameterModeTests;
	// Finish existing requests before changing process-wide compilation settings.
	for (TObjectIterator<UNiagaraSystem> ExistingSystem; ExistingSystem; ++ExistingSystem)
	{
		if (ExistingSystem->HasActiveCompilations())
		{
			ExistingSystem->WaitForCompilationComplete_SkipPendingOnDemand(false, false);
			if (!TestFalse(TEXT("Existing compilation finishes before changing RI settings"), ExistingSystem->HasActiveCompilations()))
			{
				return;
			}
		}
	}
	FNiagaraTestScopedUndoBuffer UndoBuffer;
	TGuardValue<ENiagaraCompilationMode> CompilationMode(GetMutableDefault<UNiagaraSettings>()->CompilationMode, ENiagaraCompilationMode::AsyncTasks);
	// One module script shared by every fixture system, so its function call, and the parameter names derived from it, match.
	UNiagaraScript* StaticModule = FNiagaraCompilationTestUtilities::CreateStaticPassThroughModule(StaticInputName, TEXT("System.RIModeStatic"));
	if (!TestNotNull(TEXT("The static pass-through module is created"), StaticModule))
	{
		return;
	}
	ModuleScripts.Emplace(StaticModule);
	const FString StaticVariableKey = FString::Printf(TEXT("Constants.%s.%s (static NiagaraBool)"), *StaticModule->GetName(), *StaticInputName.ToString());

	FSystemSnapshot Reference;
	if (!CompileWithMode(0, bBakeOutRapidIteration, *StaticModule, Reference))
	{
		return;
	}

	int32 NumParameters = 0;
	int32 NumStaticParameters = 0;
	int32 NumBakedParameters = 0;
	int32 NumStaticOutputs = 0;
	FString Listing;
	for (const TPair<FString, FScriptSnapshot>& Script : Reference)
	{
		// Emitter scripts are compiled into the system scripts and have no compile status of their own.
		if (!Script.Key.StartsWith(TEXT("Emitter")))
		{
			const bool bCompiled = Script.Value.CompileStatus == ENiagaraScriptCompileStatus::NCS_UpToDate || Script.Value.CompileStatus == ENiagaraScriptCompileStatus::NCS_UpToDateWithWarnings;
			TestTrue(*FString::Printf(TEXT("Mode 0 compiles the %s script without errors"), *Script.Key), bCompiled);
		}
		NumStaticOutputs += Script.Value.StaticOutputs.Num();
		for (const TPair<FString, TArray<uint8>>& Parameter : Script.Value.RapidIterationParameters)
		{
			++NumParameters;
			NumBakedParameters += Parameter.Key.StartsWith(TEXT("baked "), ESearchCase::CaseSensitive) ? 1 : 0;
			NumStaticParameters += IsStaticParameterKey(Parameter.Key) ? 1 : 0;
			Listing.Appendf(TEXT("\n  %s: %s"), *Script.Key, *Parameter.Key);
		}
	}
	AddInfo(TEXT("Mode 0 rapid iteration parameters:") + Listing);
	TestTrue(TEXT("The fixture has rapid iteration parameters to compare"), NumParameters > 0);
	TestTrue(TEXT("The fixture has static variables to compare"), NumStaticParameters > 0);
	TestTrue(TEXT("The fixture has compiled static outputs to compare"), NumStaticOutputs > 0);
	if (bBakeOutRapidIteration)
	{
		TestTrue(TEXT("The baked fixture has baked rapid iteration values to compare"), NumBakedParameters > 0);
	}
	const FScriptSnapshot* SystemSpawn = Reference.Find(TEXT("SystemSpawn"));
	TestTrue(*FString::Printf(TEXT("The system spawn script has the system scoped static variable %s"), *StaticVariableKey),
		SystemSpawn && SystemSpawn->RapidIterationParameters.Contains(StaticVariableKey));

	for (int32 Mode : ModesToCompare)
	{
		FSystemSnapshot Snapshot;
		if (CompileWithMode(Mode, bBakeOutRapidIteration, *StaticModule, Snapshot))
		{
			CompareWithReference(Mode, Reference, Snapshot);
		}
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
