// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraCompilationTestUtilities.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "UObject/UObjectGlobals.h"
#include "Modules/ModuleManager.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraCompilationPrivate.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterFactoryNew.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraModule.h"
#include "NiagaraNodeCustomHlsl.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraPrecompileContainer.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"
#include "UObject/Package.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

FNiagaraTestScopedUndoBuffer::FNiagaraTestScopedUndoBuffer()
	: OriginalBuffer(GEditor->Trans.Get())
	, TestBuffer(NewObject<UTransBuffer>(GetTransientPackage()))
	, BufferGuard(GEditor->Trans, TestBuffer.Get())
	, TransactionGuard(GUndo, nullptr)
{
	TestBuffer->Initialize(1024 * 1024);
}

UNiagaraSystem* FNiagaraCompilationTestUtilities::CreateSystemWithCpuEmitter(bool bAddDefaultModules)
{
	FNiagaraTestScopedUndoBuffer UndoBuffer;
	UNiagaraEmitter* Emitter = NewObject<UNiagaraEmitter>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
	UNiagaraEmitterFactoryNew::InitializeEmitter(Emitter, bAddDefaultModules);
	if (FVersionedNiagaraEmitterData* EmitterData = Emitter->GetLatestEmitterData())
	{
		EmitterData->SimTarget = ENiagaraSimTarget::CPUSim;
	}

	UNiagaraSystem* System = NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
	UNiagaraSystemFactoryNew::InitializeSystem(System, bAddDefaultModules);
	FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Emitter, Emitter->GetExposedVersion().VersionGuid);
	return System;
}

UNiagaraScript* FNiagaraCompilationTestUtilities::CreateStaticPassThroughModule(FName InputName, FName OutputName)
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

	const FNiagaraTypeDefinition StaticBool = FNiagaraTypeDefinition::GetBoolDef().ToStaticDef();
	FGraphNodeCreator<UNiagaraNodeParameterMapGet> GetCreator(*Graph);
	UNiagaraNodeParameterMapGet* GetNode = GetCreator.CreateNode();
	GetCreator.Finalize();
	FGraphNodeCreator<UNiagaraNodeParameterMapSet> SetCreator(*Graph);
	UNiagaraNodeParameterMapSet* SetNode = SetCreator.CreateNode();
	SetCreator.Finalize();

	const FName ModuleInputName(*(FString(TEXT("Module.")) + InputName.ToString()));
	FNiagaraStackGraphUtilities::AddNewVariableToParameterMapNode(GetNode, false, FNiagaraVariable(StaticBool, ModuleInputName));
	FNiagaraStackGraphUtilities::AddNewVariableToParameterMapNode(SetNode, true, FNiagaraVariable(StaticBool, OutputName));
	UEdGraphPin* ReadPin = GetNode->FindPin(ModuleInputName, EGPD_Output);
	UEdGraphPin* WritePin = SetNode->FindPin(OutputName, EGPD_Input);
	UEdGraphPin* GetMapPin = FNiagaraStackGraphUtilities::GetParameterMapInputPin(*GetNode);
	UEdGraphPin* SetMapInPin = FNiagaraStackGraphUtilities::GetParameterMapInputPin(*SetNode);
	UEdGraphPin* SetMapOutPin = FNiagaraStackGraphUtilities::GetParameterMapOutputPin(*SetNode);
	if (!ReadPin || !WritePin || !GetMapPin || !SetMapInPin || !SetMapOutPin)
	{
		return nullptr;
	}

	OutputMapPin->BreakAllPinLinks();
	InputMapPin->MakeLinkTo(GetMapPin);
	InputMapPin->MakeLinkTo(SetMapInPin);
	ReadPin->MakeLinkTo(WritePin);
	SetMapOutPin->MakeLinkTo(OutputMapPin);
	Graph->NotifyGraphChanged();
	return ModuleScript;
}

UNiagaraScript* FNiagaraCompilationTestUtilities::CreateCustomHlslModule(const FString& Hlsl)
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

	FGraphNodeCreator<UNiagaraNodeCustomHlsl> NodeCreator(*Graph);
	UNiagaraNodeCustomHlsl* CustomNode = NodeCreator.CreateNode();
	CustomNode->ScriptUsage = ENiagaraScriptUsage::Module;
	NodeCreator.Finalize();
	const FNiagaraTypeDefinition MapType = FNiagaraTypeDefinition::GetParameterMapDef();
	// Adding a pin or setting the body can rebuild the node's pins, so find them once the node is complete.
	CustomNode->RequestNewTypedPin(EGPD_Input, MapType, TEXT("MapIn"));
	CustomNode->RequestNewTypedPin(EGPD_Output, MapType, TEXT("MapOut"));
	CustomNode->SetCustomHlsl(Hlsl);
	UEdGraphPin* CustomMapInPin = CustomNode->FindPin(TEXT("MapIn"), EGPD_Input);
	UEdGraphPin* CustomMapOutPin = CustomNode->FindPin(TEXT("MapOut"), EGPD_Output);
	if (!CustomMapInPin || !CustomMapOutPin)
	{
		return nullptr;
	}

	OutputMapPin->BreakAllPinLinks();
	InputMapPin->MakeLinkTo(CustomMapInPin);
	CustomMapOutPin->MakeLinkTo(OutputMapPin);
	Graph->NotifyGraphChanged();
	return ModuleScript;
}

FVersionedNiagaraEmitterData* FNiagaraCompilationTestUtilities::GetFirstEmitterData(UNiagaraSystem& System)
{
	return System.GetEmitterHandles().Num() > 0 ? System.GetEmitterHandle(0).GetEmitterData() : nullptr;
}

UNiagaraGraph* FNiagaraCompilationTestUtilities::GetFirstEmitterGraph(UNiagaraSystem& System)
{
	const FVersionedNiagaraEmitterData* EmitterData = GetFirstEmitterData(System);
	const UNiagaraScriptSource* Source = EmitterData ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
	return Source ? Source->NodeGraph : nullptr;
}

bool FNiagaraCompilationTestUtilities::Translate(UNiagaraScript& Script, UNiagaraSystem& OwningSystem, FNiagaraTranslateResults& OutResults, FString& OutFailure, ENiagaraSimTarget SimTarget, FString* OutHlsl)
{
	if (Script.Usage == ENiagaraScriptUsage::EmitterSpawnScript || Script.Usage == ENiagaraScriptUsage::EmitterUpdateScript)
	{
		OutFailure = TEXT("Emitter spawn and update stacks are translated as part of system scripts, not standalone scripts.");
		return false;
	}
	// Emitter and particle scripts are translated from the system's request, through the emitter's dependent request, as the
	// compile does: the emitter request carries the static variables the emitter inherits from the system.
	INiagaraModule& NiagaraModule = FModuleManager::LoadModuleChecked<INiagaraModule>(TEXT("Niagara"));
	UNiagaraPrecompileContainer* Container = NewObject<UNiagaraPrecompileContainer>(GetTransientPackage(), NAME_None, RF_Transient);
	Container->System = &OwningSystem;
	Container->Scripts = { OwningSystem.GetSystemSpawnScript(), OwningSystem.GetSystemUpdateScript() };
	for (const FNiagaraEmitterHandle& Handle : OwningSystem.GetEmitterHandles())
	{
		if (const FVersionedNiagaraEmitterData* EmitterData = Handle.GetEmitterData())
		{
			TArray<UNiagaraScript*> EmitterScripts;
			EmitterData->GetScripts(EmitterScripts, true);
			Container->Scripts.Append(EmitterScripts);
		}
	}
	TSharedPtr<FNiagaraCompileRequestDataBase, ESPMode::ThreadSafe> SystemData = NiagaraModule.Precompile(Container, FGuid());
	if (!SystemData.IsValid())
	{
		OutFailure = TEXT("the system precompile returned no request");
		return false;
	}

	const bool bIsSystemScript = Script.IsSystemSpawnScript() || Script.IsSystemUpdateScript();
	const int32 EmitterIndex = bIsSystemScript ? INDEX_NONE : OwningSystem.GetEmitterHandles().IndexOfByPredicate([&Script](const FNiagaraEmitterHandle& Handle)
	{
		TArray<UNiagaraScript*> EmitterScripts;
		if (const FVersionedNiagaraEmitterData* EmitterData = Handle.GetEmitterData())
		{
			EmitterData->GetScripts(EmitterScripts, false);
		}
		return EmitterScripts.Contains(&Script);
	});
	if (!bIsSystemScript && (EmitterIndex == INDEX_NONE || EmitterIndex >= SystemData->GetDependentRequestCount()))
	{
		OutFailure = FString::Printf(TEXT("no emitter request for the script (emitter index %d, %d emitter requests)"), EmitterIndex, SystemData->GetDependentRequestCount());
		return false;
	}
	UNiagaraEmitter* OwningEmitter = bIsSystemScript ? nullptr : OwningSystem.GetEmitterHandle(EmitterIndex).GetInstance().Emitter.Get();

	TSharedPtr<FNiagaraCompileRequestDuplicateDataBase, ESPMode::ThreadSafe> SystemDuplicateData = NiagaraModule.PrecompileDuplicate(SystemData.Get(), &OwningSystem, OwningEmitter, &Script, FGuid());
	if (!SystemDuplicateData.IsValid())
	{
		OutFailure = TEXT("the precompile duplicate returned no data");
		return false;
	}
	TSharedPtr<FNiagaraCompileRequestDataBase, ESPMode::ThreadSafe> RequestData = bIsSystemScript ? SystemData : SystemData->GetDependentRequest(EmitterIndex);
	TSharedPtr<FNiagaraCompileRequestDuplicateDataBase, ESPMode::ThreadSafe> DuplicateData = bIsSystemScript ? SystemDuplicateData : SystemDuplicateData->GetDependentRequest(EmitterIndex);
	if (!RequestData.IsValid() || !DuplicateData.IsValid())
	{
		OutFailure = TEXT("the emitter request or its duplicate data is missing");
		return false;
	}

	TUniquePtr<INiagaraHlslTranslator> Translator = INiagaraHlslTranslator::CreateTranslator(RequestData.Get(), DuplicateData.Get());
	if (!Translator.IsValid())
	{
		OutFailure = TEXT("no translator was created");
		return false;
	}

	FNiagaraVMExecutableDataId CompileId;
	Script.ComputeVMCompilationId(CompileId, FGuid(), nullptr);
	FNiagaraCompileOptions CompileOptions(Script.GetUsage(), Script.GetUsageId(), Script.GetLatestScriptData()->ModuleUsageBitmask, Script.GetPathName(), Script.GetFullName(), Script.GetName());
	CompileOptions.AdditionalDefines = CompileId.AdditionalDefines;
	CompileOptions.AdditionalDefines.Remove(FNiagaraCompileOptions::CpuScriptDefine);
	CompileOptions.AdditionalDefines.Remove(FNiagaraCompileOptions::GpuScriptDefine);
	CompileOptions.AdditionalVariables = CompileId.AdditionalVariables;
	if (SimTarget == ENiagaraSimTarget::CPUSim)
	{
		CompileOptions.SetCpuScript();
	}
	else
	{
		CompileOptions.SetGpuScript();
	}
	FHlslNiagaraTranslatorOptions TranslateOptions;
	TranslateOptions.SimTarget = SimTarget;
	TranslateOptions.bParameterRapidIteration = RequestData->GetUseRapidIterationParams();
	TranslateOptions.bDisableDebugSwitches = RequestData->GetDisableDebugSwitches();
	const FNiagaraCompileRequestData* CompileRequest = static_cast<const FNiagaraCompileRequestData*>(RequestData.Get());
	TranslateOptions.OverrideModuleConstants = RequestData->GetUseRapidIterationParams() ? TArray<FNiagaraVariable>() : CompileRequest->RapidIterationParams;
	OutResults = Translator->Translate(CompileOptions, TranslateOptions);
	if (OutHlsl != nullptr)
	{
		*OutHlsl = Translator->GetTranslatedHLSL();
	}
	SystemDuplicateData->ReleaseCompilationCopies();
	return true;
}

bool FNiagaraCompilationTestUtilities::CompileSystem(UNiagaraSystem& System)
{
	System.RequestCompile(true);
	System.WaitForCompilationComplete(false, false);
	return !System.HasOutstandingCompilationRequests();
}

TArray<FNiagaraCompileEvent> FNiagaraCompilationTestUtilities::GetEvents(const FNiagaraTranslateResults& Results, ENiagaraCompileEventSeverity Severity)
{
	return Results.CompileEvents.FilterByPredicate([Severity](const FNiagaraCompileEvent& Event) { return Event.Severity == Severity; });
}

FString FNiagaraCompilationTestUtilities::DescribeEvents(const FNiagaraTranslateResults& Results)
{
	FString Description;
	for (const FNiagaraCompileEvent& Event : Results.CompileEvents)
	{
		Description.Appendf(TEXT("\n  [%s] %s"), *UEnum::GetValueAsString(Event.Severity), *Event.Message);
	}
	return Description.IsEmpty() ? FString(TEXT(" (no events)")) : Description;
}

#endif // WITH_DEV_AUTOMATION_TESTS
