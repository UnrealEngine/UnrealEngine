// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/AnyOf.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackFunctionInput.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackRoot.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

BEGIN_DEFINE_SPEC(FNiagaraStackAvailableParametersSpec, "Niagara.Editor.Stack.AvailableParameters", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraSystem> System;
	TSharedPtr<FNiagaraSystemViewModel> Model;

	// Built in BeforeEach: the spec is constructed during static init, before Niagara's types are registered
	FNiagaraTypeDefinition CurveType;
	FNiagaraVariableBase SpawnValue;
	FNiagaraVariableBase SpawnCurve;
	FNiagaraVariableBase UpdateValue;
	FNiagaraVariableBase UpdateCurve;

	bool AddWrite(UNiagaraGraph& Graph, ENiagaraScriptUsage Usage, TArray<FNiagaraVariable> Writes)
	{
		UNiagaraNodeOutput* Output = Graph.FindOutputNode(Usage, FGuid());
		TArray<FString> DefaultValues;
		DefaultValues.SetNum(Writes.Num());
		return TestNotNull(TEXT("The stack has an output"), Output) && TestNotNull(TEXT("The set parameters module is added"), FNiagaraStackGraphUtilities::AddParameterModuleToStack(Writes, *Output, INDEX_NONE, DefaultValues));
	}

	bool CanLink(const FNiagaraVariableBase& Target, const FNiagaraVariableBase& Source)
	{
		TArray<UNiagaraStackFunctionInput*> Inputs;
		Model->GetEmitterHandleViewModels()[0]->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Inputs, true);
		UNiagaraStackFunctionInput** Input = Inputs.FindByPredicate([&Target](const UNiagaraStackFunctionInput* Candidate) { return Candidate->GetInputParameterHandle().GetName() == Target.GetName(); });
		if (!TestNotNull(*FString::Printf(TEXT("The stack has a %s input"), *Target.GetName().ToString()), Input))
		{
			return false;
		}
		TSet<UNiagaraStackFunctionInput::FNiagaraAvailableParameterInfo> Available;
		(*Input)->GetAvailableParameters(Available, UNiagaraStackFunctionInput::FGetAvailableParameterArgs());
		return Algo::AnyOf(Available, [&Source](const UNiagaraStackFunctionInput::FNiagaraAvailableParameterInfo& Info) { return Info.Variable == Source; });
	}
END_DEFINE_SPEC(FNiagaraStackAvailableParametersSpec)

void FNiagaraStackAvailableParametersSpec::Define()
{
	BeforeEach([this]()
	{
		CurveType = FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass());
		SpawnValue = FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), FName("Emitter.SpawnValue"));
		SpawnCurve = FNiagaraVariableBase(CurveType, FName("Emitter.SpawnCurve"));
		UpdateValue = FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), FName("Particles.UpdateValue"));
		UpdateCurve = FNiagaraVariableBase(CurveType, FName("Particles.UpdateCurve"));

		UNiagaraEmitter* Emitter = FNiagaraEditorTestUtilities::CreateEmptyTestEmitter();
		Emitter->bIsInheritable = false;
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter));

		const FVersionedNiagaraEmitterData* EmitterData = System->GetEmitterHandle(0).GetEmitterData();
		UNiagaraScriptSource* Source = EmitterData != nullptr ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
		if (!TestNotNull(TEXT("The emitter has a graph"), Source))
		{
			return;
		}
		AddWrite(*Source->NodeGraph, ENiagaraScriptUsage::EmitterSpawnScript, { FNiagaraVariable(SpawnValue), FNiagaraVariable(SpawnCurve) });
		AddWrite(*Source->NodeGraph, ENiagaraScriptUsage::ParticleUpdateScript, { FNiagaraVariable(UpdateValue), FNiagaraVariable(UpdateCurve) });

		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		Model = MakeShared<FNiagaraSystemViewModel>();
		Model->Initialize(*System, Options);
	});

	AfterEach([this]()
	{
		if (Model.IsValid())
		{
			Model->Cleanup();
		}
		Model.Reset();
		System.Reset();
	});

	It("offers the initial value of a value written in a spawn script", [this]()
	{
		TestTrue(TEXT("Update can link to the spawn value"), CanLink(UpdateValue, SpawnValue));
		TestTrue(TEXT("Update can link to the spawn value's initial value"), CanLink(UpdateValue, FNiagaraVariableBase(SpawnValue.GetType(), FName("Emitter.Initial.SpawnValue"))));
	});

	It("offers no initial value of a data interface written in a spawn script", [this]()
	{
		TestTrue(TEXT("Update can link to the spawn data interface"), CanLink(UpdateCurve, SpawnCurve));
		TestFalse(TEXT("Update can't link to the spawn data interface's initial value"), CanLink(UpdateCurve, FNiagaraVariableBase(CurveType, FName("Emitter.Initial.SpawnCurve"))));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
