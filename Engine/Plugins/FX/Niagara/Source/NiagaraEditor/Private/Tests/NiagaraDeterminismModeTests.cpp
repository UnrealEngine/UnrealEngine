// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraphPin.h"
#include "Internationalization/Regex.h"
#include "NiagaraCommon.h"
#include "NiagaraCompilationTestUtilities.h"
#include "NiagaraConstants.h"
#include "NiagaraCustomVersion.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace NiagaraDeterminismModeTests
{
	static const FName ParticleCallIdName(TEXT("Particles.DeterminismCallId"));
	static const FName EmitterCallIdName(TEXT("Emitter.DeterminismCallId"));
	static const FName EmitterNestedCallIdName(TEXT("Emitter.DeterminismNestedCallId"));

	/**
	 * A module that writes the call id read inside a plain function script. Unlike modules, function bodies are shared by every caller
	 * with the same permutation, which is how stock functions such as Random Range Float reach the call id.
	 */
	UNiagaraScript* CreateNestedCallIdModule(FName CallIdAttributeName)
	{
		FNiagaraTestScopedUndoBuffer UndoBuffer;
		UNiagaraScript* FunctionScript = NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
		FunctionScript->Usage = ENiagaraScriptUsage::Function;
		UNiagaraScriptSource* FunctionSource = NewObject<UNiagaraScriptSource>(FunctionScript, NAME_None, RF_Transient | RF_Transactional);
		UNiagaraGraph* FunctionGraph = NewObject<UNiagaraGraph>(FunctionSource, NAME_None, RF_Transient | RF_Transactional);
		FunctionSource->NodeGraph = FunctionGraph;
		FunctionScript->SetLatestSource(FunctionSource);

		FGraphNodeCreator<UNiagaraNodeInput> CallIdCreator(*FunctionGraph);
		UNiagaraNodeInput* CallIdNode = CallIdCreator.CreateNode();
		CallIdNode->Usage = ENiagaraInputNodeUsage::TranslatorConstant;
		CallIdNode->Input = TRANSLATOR_PARAM_CALL_ID;
		CallIdNode->ExposureOptions.bExposed = false;
		CallIdCreator.Finalize();

		FGraphNodeCreator<UNiagaraNodeOutput> FunctionOutputCreator(*FunctionGraph);
		UNiagaraNodeOutput* FunctionOutput = FunctionOutputCreator.CreateNode();
		FunctionOutput->SetUsage(ENiagaraScriptUsage::Function);
		FunctionOutput->Outputs.Emplace(FNiagaraTypeDefinition::GetIntDef(), TEXT("CallId"));
		FunctionOutputCreator.Finalize();

		UEdGraphPin* CallIdPin = CallIdNode->GetOutputPin(0);
		UEdGraphPin* FunctionResultPin = FunctionOutput->FindPin(TEXT("CallId"), EGPD_Input);
		if (!CallIdPin || !FunctionResultPin)
		{
			return nullptr;
		}
		CallIdPin->MakeLinkTo(FunctionResultPin);
		FunctionGraph->NotifyGraphChanged();

		UNiagaraScript* ModuleScript = NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
		ModuleScript->Usage = ENiagaraScriptUsage::Module;
		UNiagaraScriptSource* ModuleSource = NewObject<UNiagaraScriptSource>(ModuleScript, NAME_None, RF_Transient | RF_Transactional);
		UNiagaraGraph* ModuleGraph = NewObject<UNiagaraGraph>(ModuleSource, NAME_None, RF_Transient | RF_Transactional);
		ModuleSource->NodeGraph = ModuleGraph;
		ModuleScript->SetSource(ModuleSource, FGuid());

		UNiagaraNodeOutput* ModuleOutput = FNiagaraStackGraphUtilities::ResetGraphForOutput(*ModuleGraph, ENiagaraScriptUsage::Module, FGuid());
		UEdGraphPin* OutputMapPin = ModuleOutput ? FNiagaraStackGraphUtilities::GetParameterMapInputPin(*ModuleOutput) : nullptr;
		UEdGraphPin* InputMapPin = OutputMapPin && OutputMapPin->LinkedTo.Num() == 1 ? OutputMapPin->LinkedTo[0] : nullptr;
		if (InputMapPin == nullptr)
		{
			return nullptr;
		}

		FGraphNodeCreator<UNiagaraNodeFunctionCall> CallCreator(*ModuleGraph);
		UNiagaraNodeFunctionCall* CallNode = CallCreator.CreateNode();
		CallNode->FunctionScript = FunctionScript;
		CallCreator.Finalize();

		FGraphNodeCreator<UNiagaraNodeParameterMapSet> SetCreator(*ModuleGraph);
		UNiagaraNodeParameterMapSet* SetNode = SetCreator.CreateNode();
		SetCreator.Finalize();
		FNiagaraStackGraphUtilities::AddNewVariableToParameterMapNode(SetNode, true, FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(), CallIdAttributeName));

		UEdGraphPin* CallResultPin = CallNode->FindPin(TEXT("CallId"), EGPD_Output);
		UEdGraphPin* WritePin = SetNode->FindPin(CallIdAttributeName, EGPD_Input);
		UEdGraphPin* SetMapInPin = FNiagaraStackGraphUtilities::GetParameterMapInputPin(*SetNode);
		UEdGraphPin* SetMapOutPin = FNiagaraStackGraphUtilities::GetParameterMapOutputPin(*SetNode);
		if (!CallResultPin || !WritePin || !SetMapInPin || !SetMapOutPin)
		{
			return nullptr;
		}

		OutputMapPin->BreakAllPinLinks();
		InputMapPin->MakeLinkTo(SetMapInPin);
		CallResultPin->MakeLinkTo(WritePin);
		SetMapOutPin->MakeLinkTo(OutputMapPin);
		ModuleGraph->NotifyGraphChanged();
		return ModuleScript;
	}

	/**
	 * A module that writes the translator's call id to a particle attribute. Seeded random functions such as Calculate Random Range read
	 * the same constant, so the translated value is what decides whether their results depend on the emitter.
	 */
	UNiagaraScript* CreateCallIdModule(FName CallIdAttributeName)
	{
		FNiagaraTestScopedUndoBuffer UndoBuffer;
		UNiagaraScript* ModuleScript = NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
		ModuleScript->Usage = ENiagaraScriptUsage::Module;
		UNiagaraScriptSource* ScriptSource = NewObject<UNiagaraScriptSource>(ModuleScript, NAME_None, RF_Transient | RF_Transactional);
		UNiagaraGraph* Graph = NewObject<UNiagaraGraph>(ScriptSource, NAME_None, RF_Transient | RF_Transactional);
		ScriptSource->NodeGraph = Graph;
		ModuleScript->SetSource(ScriptSource, FGuid());

		UNiagaraNodeOutput* OutputNode = FNiagaraStackGraphUtilities::ResetGraphForOutput(*Graph, ENiagaraScriptUsage::Module, FGuid());
		UEdGraphPin* OutputMapPin = OutputNode ? FNiagaraStackGraphUtilities::GetParameterMapInputPin(*OutputNode) : nullptr;
		UEdGraphPin* InputMapPin = OutputMapPin && OutputMapPin->LinkedTo.Num() == 1 ? OutputMapPin->LinkedTo[0] : nullptr;
		if (InputMapPin == nullptr)
		{
			return nullptr;
		}

		FGraphNodeCreator<UNiagaraNodeInput> CallIdCreator(*Graph);
		UNiagaraNodeInput* CallIdNode = CallIdCreator.CreateNode();
		CallIdNode->Usage = ENiagaraInputNodeUsage::TranslatorConstant;
		CallIdNode->Input = TRANSLATOR_PARAM_CALL_ID;
		CallIdNode->ExposureOptions.bExposed = false;
		CallIdCreator.Finalize();

		FGraphNodeCreator<UNiagaraNodeParameterMapSet> SetCreator(*Graph);
		UNiagaraNodeParameterMapSet* SetNode = SetCreator.CreateNode();
		SetCreator.Finalize();
		FNiagaraStackGraphUtilities::AddNewVariableToParameterMapNode(SetNode, true, FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(), CallIdAttributeName));

		UEdGraphPin* CallIdPin = CallIdNode->GetOutputPin(0);
		UEdGraphPin* WritePin = SetNode->FindPin(CallIdAttributeName, EGPD_Input);
		UEdGraphPin* SetMapInPin = FNiagaraStackGraphUtilities::GetParameterMapInputPin(*SetNode);
		UEdGraphPin* SetMapOutPin = FNiagaraStackGraphUtilities::GetParameterMapOutputPin(*SetNode);
		if (!CallIdPin || !WritePin || !SetMapInPin || !SetMapOutPin)
		{
			return nullptr;
		}

		OutputMapPin->BreakAllPinLinks();
		InputMapPin->MakeLinkTo(SetMapInPin);
		CallIdPin->MakeLinkTo(WritePin);
		SetMapOutPin->MakeLinkTo(OutputMapPin);
		Graph->NotifyGraphChanged();
		return ModuleScript;
	}

	/** Function names and comments embed the object name of the script copy each translation makes, so they differ between any two translations. */
	FString NormalizeScriptCopyNames(const FString& Hlsl)
	{
		const FRegexPattern ScriptCopyName(TEXT("NiagaraScript_[0-9]+"));
		FRegexMatcher Matcher(ScriptCopyName, Hlsl);
		FString Normalized;
		Normalized.Reserve(Hlsl.Len());
		int32 CopiedUpTo = 0;
		while (Matcher.FindNext())
		{
			Normalized.Append(Hlsl.Mid(CopiedUpTo, Matcher.GetMatchBeginning() - CopiedUpTo));
			Normalized.Append(TEXT("NiagaraScript_N"));
			CopiedUpTo = Matcher.GetMatchEnding();
		}
		Normalized.Append(Hlsl.Mid(CopiedUpTo));
		return Normalized;
	}

	/** The first line that differs between two translations, so a failure shows what else the emitter name reached. */
	FString DescribeFirstDifference(const FString& First, const FString& Second)
	{
		TArray<FString> FirstLines;
		TArray<FString> SecondLines;
		First.ParseIntoArrayLines(FirstLines, false);
		Second.ParseIntoArrayLines(SecondLines, false);
		const int32 CommonLineCount = FMath::Min(FirstLines.Num(), SecondLines.Num());
		for (int32 LineIndex = 0; LineIndex < CommonLineCount; ++LineIndex)
		{
			if (FirstLines[LineIndex] != SecondLines[LineIndex])
			{
				return FString::Printf(TEXT("line %d: '%s' vs '%s'"), LineIndex + 1, *FirstLines[LineIndex].TrimStartAndEnd(), *SecondLines[LineIndex].TrimStartAndEnd());
			}
		}
		return FString::Printf(TEXT("line counts %d vs %d"), FirstLines.Num(), SecondLines.Num());
	}
}

/**
 * Seeded random functions read a call id that the translator bakes into the script. In Unique mode the ids are offset by the emitter
 * name, so renaming or duplicating an emitter changes its results; in Fixed mode they must not depend on the name.
 */
BEGIN_DEFINE_SPEC(FNiagaraDeterminismModeSpec, "Niagara.Editor.Compilation.Translator.DeterminismMode", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraSystem> System;
	TStrongObjectPtr<UNiagaraScript> CallIdModule;
	TUniquePtr<FNiagaraTestScopedUndoBuffer> UndoBuffer;

	bool TranslateParticleSpawnWithEmitterName(FName EmitterName, FString& OutHlsl);
	bool TranslateBeforeAndAfterRename(FString& OutHlsl, FString& OutRenamedHlsl);
	bool TranslateEmitterSpawnCallIds(ENiagaraDeterminismMode Mode, bool bCallSharedFunctionFirst, FString& OutFirstCallId, FString& OutSecondCallId);
END_DEFINE_SPEC(FNiagaraDeterminismModeSpec)

bool FNiagaraDeterminismModeSpec::TranslateEmitterSpawnCallIds(ENiagaraDeterminismMode Mode, bool bCallSharedFunctionFirst, FString& OutFirstCallId, FString& OutSecondCallId)
{
	UNiagaraGraph* Graph = FNiagaraCompilationTestUtilities::GetFirstEmitterGraph(*System);
	UNiagaraNodeOutput* EmitterSpawnOutput = Graph ? Graph->FindEquivalentOutputNode(ENiagaraScriptUsage::EmitterSpawnScript) : nullptr;
	if (!TestNotNull(TEXT("The emitter has an emitter spawn output node"), EmitterSpawnOutput))
	{
		return false;
	}

	TStrongObjectPtr<UNiagaraScript> NestedCallIdModule;
	if (bCallSharedFunctionFirst)
	{
		NestedCallIdModule.Reset(NiagaraDeterminismModeTests::CreateNestedCallIdModule(NiagaraDeterminismModeTests::EmitterNestedCallIdName));
		if (!TestTrue(TEXT("The nested call id module is created"), NestedCallIdModule.IsValid())
			|| !TestNotNull(TEXT("The nested call id module is added to emitter spawn"), FNiagaraStackGraphUtilities::AddScriptModuleToStack(NestedCallIdModule.Get(), *EmitterSpawnOutput)))
		{
			return false;
		}
	}

	TStrongObjectPtr<UNiagaraScript> EmitterCallIdModule(NiagaraDeterminismModeTests::CreateCallIdModule(NiagaraDeterminismModeTests::EmitterCallIdName));
	if (!TestTrue(TEXT("The emitter call id module is created"), EmitterCallIdModule.IsValid())
		|| !TestNotNull(TEXT("The call id module is added to emitter spawn"), FNiagaraStackGraphUtilities::AddScriptModuleToStack(EmitterCallIdModule.Get(), *EmitterSpawnOutput)))
	{
		return false;
	}

	FNiagaraCompilationTestUtilities::GetFirstEmitterData(*System)->DeterminismMode = Mode;
	System->GetEmitterHandle(0).SetName(TEXT("DeterminismA"), *System);
	System->DuplicateEmitterHandle(System->GetEmitterHandle(0), TEXT("DeterminismB"));
	if (!TestEqual(TEXT("The system has the original and duplicated emitters"), System->GetEmitterHandles().Num(), 2))
	{
		return false;
	}
	// The system scripts only translate emitters that have an emitter node in the system graph.
	FNiagaraStackGraphUtilities::RebuildEmitterNodes(*System);

	FNiagaraTranslateResults Results;
	FString Failure;
	FString Hlsl;
	const bool bTranslated = FNiagaraCompilationTestUtilities::Translate(*System->GetSystemSpawnScript(), *System, Results, Failure, ENiagaraSimTarget::CPUSim, &Hlsl);
	if (!TestTrue(*(TEXT("The system spawn script translates ") + Failure + FNiagaraCompilationTestUtilities::DescribeEvents(Results)), bTranslated && Results.bHLSLGenSucceeded))
	{
		return false;
	}

	// Each emitter's spawn stack becomes a function in the system script, defined before Simulate(). Simulate() also zeroes the
	// attribute when it initializes the parameter map, so only the module functions hold the call ids.
	const int32 SimulateStart = Hlsl.Find(TEXT("void Simulate("));
	const FString ModuleFunctions = SimulateStart == INDEX_NONE ? Hlsl : Hlsl.Left(SimulateStart);
	const FRegexPattern CallIdWrite(TEXT("int\\s+(Constant[0-9]*)\\s*=\\s*\\(?\\s*(-?[0-9]+)\\s*\\)?\\s*;\\s*Context\\.Map\\.(DeterminismA|DeterminismB)\\.DeterminismCallId\\s*=\\s*\\1\\s*;"));
	FRegexMatcher WriteMatcher(CallIdWrite, ModuleFunctions);
	while (WriteMatcher.FindNext())
	{
		(WriteMatcher.GetCaptureGroup(3) == TEXT("DeterminismA") ? OutFirstCallId : OutSecondCallId) = WriteMatcher.GetCaptureGroup(2);
	}
	if (OutFirstCallId.IsEmpty() || OutSecondCallId.IsEmpty() || !OutFirstCallId.IsNumeric() || !OutSecondCallId.IsNumeric())
	{
		TArray<FString> Lines;
		Hlsl.ParseIntoArrayLines(Lines);
		const TArray<FString> CallIdLines = Lines.FilterByPredicate([](const FString& Line) { return Line.Contains(TEXT("DeterminismCallId")) || Line.Contains(TEXT("Constant")); });
		AddError(FString::Printf(TEXT("Expected a call id constant written for both emitters, found '%s' and '%s' in:\n%s"), *OutFirstCallId, *OutSecondCallId, *FString::Join(CallIdLines, TEXT("\n"))));
		return false;
	}
	return true;
}

bool FNiagaraDeterminismModeSpec::TranslateParticleSpawnWithEmitterName(FName EmitterName, FString& OutHlsl)
{
	FNiagaraEmitterHandle& Handle = System->GetEmitterHandle(0);
	Handle.SetName(EmitterName, *System);
	if (!TestEqual(TEXT("The emitter takes the requested name"), Handle.GetName(), EmitterName))
	{
		return false;
	}

	FVersionedNiagaraEmitterData* EmitterData = FNiagaraCompilationTestUtilities::GetFirstEmitterData(*System);
	UNiagaraScript* Script = EmitterData ? EmitterData->SpawnScriptProps.Script.Get() : nullptr;
	if (!TestNotNull(TEXT("The emitter has a particle spawn script"), Script))
	{
		return false;
	}

	FNiagaraTranslateResults Results;
	FString Failure;
	FString Hlsl;
	const bool bTranslated = FNiagaraCompilationTestUtilities::Translate(*Script, *System, Results, Failure, ENiagaraSimTarget::CPUSim, &Hlsl);
	OutHlsl = NiagaraDeterminismModeTests::NormalizeScriptCopyNames(Hlsl);
	return TestTrue(*(TEXT("The particle spawn script translates ") + Failure + FNiagaraCompilationTestUtilities::DescribeEvents(Results)), bTranslated && Results.bHLSLGenSucceeded)
		&& TestFalse(TEXT("The particle spawn script produces HLSL"), OutHlsl.IsEmpty());
}

bool FNiagaraDeterminismModeSpec::TranslateBeforeAndAfterRename(FString& OutHlsl, FString& OutRenamedHlsl)
{
	// The first translation of a new emitter writes different parameter comments than later ones, so it is not compared.
	FString WarmUpHlsl;
	return TranslateParticleSpawnWithEmitterName(TEXT("DeterminismA"), WarmUpHlsl)
		&& TranslateParticleSpawnWithEmitterName(TEXT("DeterminismA"), OutHlsl)
		&& TranslateParticleSpawnWithEmitterName(TEXT("DeterminismB"), OutRenamedHlsl);
}

void FNiagaraDeterminismModeSpec::Define()
{
	BeforeEach([this]()
	{
		UndoBuffer = MakeUnique<FNiagaraTestScopedUndoBuffer>();
		System.Reset(FNiagaraCompilationTestUtilities::CreateSystemWithCpuEmitter(true));
		CallIdModule.Reset(NiagaraDeterminismModeTests::CreateCallIdModule(NiagaraDeterminismModeTests::ParticleCallIdName));
		FVersionedNiagaraEmitterData* EmitterData = FNiagaraCompilationTestUtilities::GetFirstEmitterData(*System);
		UNiagaraGraph* Graph = FNiagaraCompilationTestUtilities::GetFirstEmitterGraph(*System);
		UNiagaraNodeOutput* SpawnOutput = Graph ? Graph->FindEquivalentOutputNode(ENiagaraScriptUsage::ParticleSpawnScript) : nullptr;
		if (TestNotNull(TEXT("The fixture system has an emitter"), EmitterData)
			&& TestNotNull(TEXT("The emitter has a particle spawn output node"), SpawnOutput)
			&& TestTrue(TEXT("The call id module is created"), CallIdModule.IsValid()))
		{
			EmitterData->DeterminismMode = ENiagaraDeterminismMode::Unique;
			TestNotNull(TEXT("The call id module is added to particle spawn"), FNiagaraStackGraphUtilities::AddScriptModuleToStack(CallIdModule.Get(), *SpawnOutput));
		}
	});

	AfterEach([this]()
	{
		System.Reset();
		CallIdModule.Reset();
		UndoBuffer.Reset();
	});

	It(TEXT("UniqueModeSeedsRandomsFromTheEmitterName"), [this]()
	{
		FString FirstHlsl;
		FString RenamedHlsl;
		if (!TranslateBeforeAndAfterRename(FirstHlsl, RenamedHlsl))
		{
			return;
		}
		TestNotEqual(TEXT("Renaming a Unique mode emitter changes the translated call id (else the Fixed test checks nothing)"), RenamedHlsl, FirstHlsl);
	});

	It(TEXT("FixedModeIgnoresTheEmitterName"), [this]()
	{
		FNiagaraCompilationTestUtilities::GetFirstEmitterData(*System)->DeterminismMode = ENiagaraDeterminismMode::Fixed;
		FString FirstHlsl;
		FString RenamedHlsl;
		if (!TranslateBeforeAndAfterRename(FirstHlsl, RenamedHlsl))
		{
			return;
		}
		if (RenamedHlsl != FirstHlsl)
		{
			AddError(FString::Printf(TEXT("Renaming a Fixed mode emitter changed the translated spawn script, so duplicated or renamed emitters get different randoms: %s"),
				*NiagaraDeterminismModeTests::DescribeFirstDifference(FirstHlsl, RenamedHlsl)));
		}
	});

	It(TEXT("UniqueEmittersInASystemGetDifferentEmitterStageCallIds"), [this]()
	{
		FString FirstCallId;
		FString SecondCallId;
		if (TranslateEmitterSpawnCallIds(ENiagaraDeterminismMode::Unique, false, FirstCallId, SecondCallId))
		{
			TestNotEqual(TEXT("Unique emitters share the system script's call id counter (else the Fixed test checks nothing)"), SecondCallId, FirstCallId);
		}
	});

	It(TEXT("FixedEmittersInASystemGetTheSameEmitterStageCallIds"), [this]()
	{
		FString FirstCallId;
		FString SecondCallId;
		if (TranslateEmitterSpawnCallIds(ENiagaraDeterminismMode::Fixed, false, FirstCallId, SecondCallId))
		{
			TestEqual(TEXT("Duplicated Fixed emitters get the same call ids in emitter spawn, so emitter stage randoms match"), SecondCallId, FirstCallId);
		}
	});

	It(TEXT("SharedFunctionsDoNotShiftFixedEmitterCallIds"), [this]()
	{
		// A function body shared with the first emitter would not consume the second emitter's call id, shifting the id after it.
		FString FirstCallId;
		FString SecondCallId;
		if (TranslateEmitterSpawnCallIds(ENiagaraDeterminismMode::Fixed, true, FirstCallId, SecondCallId))
		{
			TestEqual(TEXT("A call id read after a shared function call matches between duplicated Fixed emitters"), SecondCallId, FirstCallId);
		}
	});

	It(TEXT("SwitchingAnEmitterToFixedChangesTheSystemCompileId"), [this]()
	{
		UNiagaraScript* SystemSpawnScript = System->GetSystemSpawnScript();
		FNiagaraVMExecutableDataId UniqueId;
		SystemSpawnScript->ComputeVMCompilationId(UniqueId, FGuid(), nullptr);
		FNiagaraCompilationTestUtilities::GetFirstEmitterData(*System)->DeterminismMode = ENiagaraDeterminismMode::Fixed;
		FNiagaraVMExecutableDataId FixedId;
		SystemSpawnScript->ComputeVMCompilationId(FixedId, FGuid(), nullptr);
		TestFalse(TEXT("Emitter stacks are translated into system scripts, so their compile id must include Fixed (else stale call ids are reused)"), FixedId == UniqueId);
	});

	It(TEXT("EmittersSavedWithTheDeterminismBoolLoadAsUnique"), [this]()
	{
		FVersionedNiagaraEmitterData* EmitterData = FNiagaraCompilationTestUtilities::GetFirstEmitterData(*System);
		EmitterData->DeterminismMode = ENiagaraDeterminismMode::Disabled;

		// Tagged serialization matches the saved name, so the deprecated property must still be registered as bDeterminism.
		const FBoolProperty* LegacyProperty = CastField<FBoolProperty>(FVersionedNiagaraEmitterData::StaticStruct()->FindPropertyByName(TEXT("bDeterminism")));
		if (!TestNotNull(TEXT("Assets saved with bDeterminism still have a property to load it into"), LegacyProperty))
		{
			return;
		}
		LegacyProperty->SetPropertyValue_InContainer(EmitterData, true);
		EmitterData->PostLoad(*System->GetEmitterHandle(0).GetInstance().Emitter, FNiagaraCustomVersion::LatestVersion);
		TestTrue(TEXT("A deterministic emitter saved with the bool loads as Unique, keeping its results"), EmitterData->DeterminismMode == ENiagaraDeterminismMode::Unique);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
