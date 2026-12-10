// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraCodeModuleAssetOperations.h"
#include "Customizations/NiagaraTypeCustomizations.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraGraph.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraDefaultBindingCandidatesTest, "Niagara.Editor.Parameters.DefaultBindingCandidates", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraDefaultBindingCandidatesTest::RunTest(const FString& Parameters)
{
	const FNiagaraVariableBase SystemValue(FNiagaraTypeDefinition::GetFloatDef(), FName("System.MyValue"));
	const FNiagaraVariableBase ParticleValue(FNiagaraTypeDefinition::GetFloatDef(), FName("Particles.Other"));
	const FNiagaraVariableBase ParticleVector(FNiagaraTypeDefinition::GetVec3Def(), FName("Particles.OtherVector"));

	UE::Niagara::AssetOperations::FCodeModuleDefinition Definition;
	Definition.Inputs.Add({ ParticleValue, TEXT("Other") });
	Definition.Inputs.Add({ ParticleVector, TEXT("OtherVector") });
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), FName("Module.Scale")), TEXT("Scale") });
	Definition.Outputs.Add({ SystemValue, TEXT("OutValue") });
	Definition.Code = TEXT("OutValue = Other * Scale + OtherVector.x;");

	// Building the graph opens transactions, which must stay out of the editor's undo history
	FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer Transactions;
	TStrongObjectPtr<UNiagaraScript> Script(NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional));
	Script->Usage = ENiagaraScriptUsage::Module;
	UNiagaraScriptSource* Source = NewObject<UNiagaraScriptSource>(Script.Get(), NAME_None, RF_Transactional);
	Source->NodeGraph = NewObject<UNiagaraGraph>(Source, NAME_None, RF_Transactional);
	Script->SetLatestSource(Source);
	UE::Niagara::AssetOperations::BuildCodeModuleGraph(*Source->NodeGraph, Definition);

	const TArray<FName> Names = FNiagaraScriptVariableBindingCustomization::GetGraphParameterBindingNames(*Source->NodeGraph, SystemValue);
	TestFalse(TEXT("A variable is not offered as its own default"), Names.Contains(SystemValue.GetName()));
	TestTrue(TEXT("Another parameter of the same type is offered"), Names.Contains(ParticleValue.GetName()));
	TestFalse(TEXT("A parameter of another type is not offered"), Names.Contains(ParticleVector.GetName()));
	TestFalse(TEXT("Module inputs are not offered"), Names.Contains(FName("Module.Scale")));

	const TArray<FName> ParticleNames = FNiagaraScriptVariableBindingCustomization::GetGraphParameterBindingNames(*Source->NodeGraph, ParticleValue);
	TestFalse(TEXT("A read parameter is not offered as its own default"), ParticleNames.Contains(ParticleValue.GetName()));
	TestTrue(TEXT("The written parameter is offered to the read one"), ParticleNames.Contains(SystemValue.GetName()));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
