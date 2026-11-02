// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "NiagaraDataInterfaceGrid2DCollection.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraSimulationStageBase.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraSimulationStageBindingTest, "Niagara.Editor.SimulationStage.Bindings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraSimulationStageBindingTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UNiagaraEmitter> Source(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
	const FVersionedNiagaraEmitter Emitter(Source.Get(), Source->GetExposedVersion().VersionGuid);
	UNiagaraSimulationStageGeneric* Stage = NewObject<UNiagaraSimulationStageGeneric>(Source.Get());
	const FNiagaraVariableBase Original = Stage->ParticleIterationStateBinding.GetParamMapBindableVariable();
	const FNiagaraVariableBase Renamed(Original.GetType(), FName("Particles.RenamedState"));
	Stage->RenameVariable(Original, Renamed, Emitter);
	TestTrue(TEXT("Rename updates the particle-state reference"), Stage->ParticleIterationStateBinding.GetParamMapBindableVariable() == Renamed);
	TestTrue(TEXT("Rename preserves the particle source mode"), Stage->ParticleIterationStateBinding.IsParticleBinding());
	Stage->RemoveVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), Renamed.GetName()), Emitter);
	TestTrue(TEXT("Removing another type preserves the binding"), Stage->ParticleIterationStateBinding.GetParamMapBindableVariable() == Renamed);
	Stage->RemoveVariable(Renamed, Emitter);
	TestTrue(TEXT("Removal restores the particle-state default"), Stage->ParticleIterationStateBinding.GetParamMapBindableVariable() == Original);

	const FNiagaraVariable Enabled(FNiagaraTypeDefinition::GetBoolDef(), FName("User.Enabled"));
	const FNiagaraVariableBase EnabledRenamed(Enabled.GetType(), FName("User.RenamedEnabled"));
	Stage->EnabledBinding.SetValue(Enabled.GetName(), Emitter.ToBase(), ENiagaraRendererSourceDataMode::Emitter);
	Stage->RenameVariable(Enabled, EnabledRenamed, Emitter);
	TestTrue(TEXT("Rename updates the enabled binding"), Stage->EnabledBinding.GetParamMapBindableVariable() == EnabledRenamed);
	Stage->RemoveVariable(EnabledRenamed, Emitter);
	TestTrue(TEXT("Removal clears the enabled binding"), Stage->EnabledBinding.GetName().IsNone());

	const FNiagaraVariable Grid(FNiagaraTypeDefinition(UNiagaraDataInterfaceGrid2DCollection::StaticClass()), FName("User.Grid"));
	const FNiagaraVariableBase GridRenamed(Grid.GetType(), FName("User.RenamedGrid"));
	Stage->DataInterface.BoundVariable = Grid;
	Stage->RenameVariable(Grid, GridRenamed, Emitter);
	TestTrue(TEXT("Rename updates the data interface binding"), Stage->DataInterface.BoundVariable == GridRenamed);
	Stage->RemoveVariable(GridRenamed, Emitter);
	TestFalse(TEXT("Removal clears the data interface binding"), Stage->DataInterface.BoundVariable.IsValid());
	return !HasAnyErrors();
}

#endif
