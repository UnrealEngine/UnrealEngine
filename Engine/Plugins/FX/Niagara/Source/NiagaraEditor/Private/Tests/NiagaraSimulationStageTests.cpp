// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "NiagaraDataInterfaceGrid2DCollection.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraSimulationStageBase.h"
#include "UObject/StrongObjectPtr.h"

BEGIN_DEFINE_SPEC(FNiagaraSimulationStageSpec, "Niagara.Editor.SimulationStage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> Source;
	UNiagaraSimulationStageGeneric* Stage = nullptr;

	FVersionedNiagaraEmitter Emitter() const
	{
		return FVersionedNiagaraEmitter(Source.Get(), Source->GetExposedVersion().VersionGuid);
	}

	bool CanEdit(const TCHAR* PropertyName) const
	{
		const FProperty* Property = UNiagaraSimulationStageGeneric::StaticClass()->FindPropertyByName(PropertyName);
		return Property != nullptr && Stage->CanEditChange(Property);
	}
END_DEFINE_SPEC(FNiagaraSimulationStageSpec)

void FNiagaraSimulationStageSpec::Define()
{
	BeforeEach([this]()
	{
		Source.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		Stage = NewObject<UNiagaraSimulationStageGeneric>(Source.Get());
	});

	AfterEach([this]()
	{
		Stage = nullptr;
		Source.Reset();
	});

	Describe("Bindings", [this]()
	{
		It("follows a renamed particle attribute and restores the default when it is removed", [this]()
		{
			const FNiagaraVariableBase Original = Stage->ParticleIterationStateBinding.GetParamMapBindableVariable();
			const FNiagaraVariableBase Renamed(Original.GetType(), FName("Particles.RenamedState"));

			Stage->RenameVariable(Original, Renamed, Emitter());
			TestTrue("Rename updates the particle-state reference", Stage->ParticleIterationStateBinding.GetParamMapBindableVariable() == Renamed);
			TestTrue("Rename preserves the particle source mode", Stage->ParticleIterationStateBinding.IsParticleBinding());

			Stage->RemoveVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), Renamed.GetName()), Emitter());
			TestTrue("Removing another type preserves the binding", Stage->ParticleIterationStateBinding.GetParamMapBindableVariable() == Renamed);

			Stage->RemoveVariable(Renamed, Emitter());
			TestTrue("Removal restores the particle-state default", Stage->ParticleIterationStateBinding.GetParamMapBindableVariable() == Original);
		});

		It("follows a renamed enabled binding and clears it when it is removed", [this]()
		{
			const FNiagaraVariable Enabled(FNiagaraTypeDefinition::GetBoolDef(), FName("User.Enabled"));
			const FNiagaraVariableBase Renamed(Enabled.GetType(), FName("User.RenamedEnabled"));

			Stage->EnabledBinding.SetValue(Enabled.GetName(), Emitter().ToBase(), ENiagaraRendererSourceDataMode::Emitter);
			Stage->RenameVariable(Enabled, Renamed, Emitter());
			TestTrue("Rename updates the enabled binding", Stage->EnabledBinding.GetParamMapBindableVariable() == Renamed);

			Stage->RemoveVariable(Renamed, Emitter());
			TestTrue("Removal clears the enabled binding", Stage->EnabledBinding.GetName().IsNone());
		});

		It("follows a renamed data interface and clears it when it is removed", [this]()
		{
			const FNiagaraVariable Grid(FNiagaraTypeDefinition(UNiagaraDataInterfaceGrid2DCollection::StaticClass()), FName("User.Grid"));
			const FNiagaraVariableBase Renamed(Grid.GetType(), FName("User.RenamedGrid"));

			Stage->DataInterface.BoundVariable = Grid;
			Stage->RenameVariable(Grid, Renamed, Emitter());
			TestTrue("Rename updates the data interface binding", Stage->DataInterface.BoundVariable == Renamed);

			Stage->RemoveVariable(Renamed, Emitter());
			TestFalse("Removal clears the data interface binding", Stage->DataInterface.BoundVariable.IsValid());
		});
	});

	Describe("EditCondition", [this]()
	{
		BeforeEach([this]()
		{
			Stage->bOverrideGpuDispatchNumThreads = true;
		});

		It("offers only the dimensions a direct dispatch uses", [this]()
		{
			Stage->IterationSource = ENiagaraIterationSource::DirectSet;

			Stage->DirectDispatchType = ENiagaraGpuDispatchType::OneD;
			TestTrue("X on a 1D dispatch", CanEdit(TEXT("OverrideGpuDispatchNumThreadsX")));
			TestFalse("Y on a 1D dispatch", CanEdit(TEXT("OverrideGpuDispatchNumThreadsY")));
			TestFalse("Z on a 1D dispatch", CanEdit(TEXT("OverrideGpuDispatchNumThreadsZ")));

			Stage->DirectDispatchType = ENiagaraGpuDispatchType::TwoD;
			TestTrue("Y on a 2D dispatch", CanEdit(TEXT("OverrideGpuDispatchNumThreadsY")));
			TestFalse("Z on a 2D dispatch", CanEdit(TEXT("OverrideGpuDispatchNumThreadsZ")));

			Stage->DirectDispatchType = ENiagaraGpuDispatchType::ThreeD;
			TestTrue("Y on a 3D dispatch", CanEdit(TEXT("OverrideGpuDispatchNumThreadsY")));
			TestTrue("Z on a 3D dispatch", CanEdit(TEXT("OverrideGpuDispatchNumThreadsZ")));
		});

		It("offers every dimension to a data interface stage, which supplies its own dispatch type", [this]()
		{
			// DirectDispatchType is only editable for a direct set, so it stays at its OneD default here while the interface may still be 2D or 3D.
			Stage->IterationSource = ENiagaraIterationSource::DataInterface;
			Stage->DirectDispatchType = ENiagaraGpuDispatchType::OneD;
			Stage->DataInterface.BoundVariable = FNiagaraVariable(FNiagaraTypeDefinition(UNiagaraDataInterfaceGrid2DCollection::StaticClass()), FName("User.Grid"));

			TestTrue("X is offered", CanEdit(TEXT("OverrideGpuDispatchNumThreadsX")));
			TestTrue("Y is offered", CanEdit(TEXT("OverrideGpuDispatchNumThreadsY")));
			TestTrue("Z is offered", CanEdit(TEXT("OverrideGpuDispatchNumThreadsZ")));
		});

		It("withholds every dimension while the override is off", [this]()
		{
			Stage->IterationSource = ENiagaraIterationSource::DataInterface;
			Stage->bOverrideGpuDispatchNumThreads = false;

			TestFalse("X", CanEdit(TEXT("OverrideGpuDispatchNumThreadsX")));
			TestFalse("Y", CanEdit(TEXT("OverrideGpuDispatchNumThreadsY")));
			TestFalse("Z", CanEdit(TEXT("OverrideGpuDispatchNumThreadsZ")));
		});

		It("gates the element counts and the dispatch type on a direct set", [this]()
		{
			Stage->IterationSource = ENiagaraIterationSource::DirectSet;
			Stage->DirectDispatchType = ENiagaraGpuDispatchType::ThreeD;
			TestTrue("ElementCountX", CanEdit(TEXT("ElementCountX")));
			TestTrue("ElementCountY", CanEdit(TEXT("ElementCountY")));
			TestTrue("ElementCountZ", CanEdit(TEXT("ElementCountZ")));
			TestTrue("DirectDispatchType", CanEdit(TEXT("DirectDispatchType")));

			Stage->IterationSource = ENiagaraIterationSource::DataInterface;
			TestFalse("ElementCountX off a direct set", CanEdit(TEXT("ElementCountX")));
			TestFalse("DirectDispatchType off a direct set", CanEdit(TEXT("DirectDispatchType")));
			TestTrue("DataInterface", CanEdit(TEXT("DataInterface")));
			TestTrue("bGpuDispatchForceLinear", CanEdit(TEXT("bGpuDispatchForceLinear")));
		});

		It("gates the particle settings on a particle iteration source", [this]()
		{
			Stage->IterationSource = ENiagaraIterationSource::Particles;
			Stage->bParticleIterationStateEnabled = false;
			TestTrue("bDisablePartialParticleUpdate", CanEdit(TEXT("bDisablePartialParticleUpdate")));
			TestTrue("bParticleIterationStateEnabled", CanEdit(TEXT("bParticleIterationStateEnabled")));
			TestFalse("ParticleIterationStateBinding while disabled", CanEdit(TEXT("ParticleIterationStateBinding")));

			Stage->bParticleIterationStateEnabled = true;
			TestTrue("ParticleIterationStateBinding once enabled", CanEdit(TEXT("ParticleIterationStateBinding")));
			TestTrue("ParticleIterationStateRange once enabled", CanEdit(TEXT("ParticleIterationStateRange")));

			Stage->IterationSource = ENiagaraIterationSource::DataInterface;
			TestFalse("bDisablePartialParticleUpdate off particles", CanEdit(TEXT("bDisablePartialParticleUpdate")));
			TestFalse("ParticleIterationStateBinding off particles", CanEdit(TEXT("ParticleIterationStateBinding")));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
