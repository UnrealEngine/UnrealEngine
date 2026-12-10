// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraParameterBindingAssetOperations.h"
#include "AssetOperations/NiagaraSimulationStageAssetOperations.h"
#include "AssetOperations/NiagaraStatelessAssetOperations.h"
#include "Editor.h"
#include "Engine/Texture2D.h"
#include "EditApi/NiagaraEditApiTypes.h"
#include "EditApi/NiagaraEditApiParameterBindings.h"
#include "EditApi/NiagaraEditApiSubsystem.h"
#include "Editor/Transactor.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "NiagaraComponentRendererProperties.h"
#include "NiagaraConstants.h"
#include "NiagaraDataInterfaceGrid2DCollection.h"
#include "NiagaraEditorData.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraGraph.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraParameterBindingInterface.h"
#include "NiagaraParameterPanelTypes.h"
#include "NiagaraParameterReferences.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "NiagaraUnusedParameterCleanup.h"
#include "ParameterBindings/NiagaraParameterBindingResolver.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraParameterPanelViewModel.h"
#include "ViewModels/NiagaraSystemSelectionViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackFunctionInput.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackModuleItem.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

namespace NiagaraParameterBindingInterfaceTestsPrivate
{
	FNiagaraParameterBindingHandle MakeHandle(UObject* Owner, const TCHAR* Path)
	{
		FPropertyBindingPath BindingPath;
		BindingPath.FromString(Path);
		return FNiagaraParameterBindingHandle(Owner, BindingPath);
	}

	bool AddWriters(UNiagaraEmitter& Emitter, TConstArrayView<FNiagaraVariableBase> Writes)
	{
		const FVersionedNiagaraEmitterData* EmitterData = Emitter.GetLatestEmitterData();
		const UNiagaraScriptSource* Source = EmitterData != nullptr ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
		if (Source == nullptr || Source->NodeGraph == nullptr)
		{
			return false;
		}
		for (const FNiagaraVariableBase& Write : Writes)
		{
			const ENiagaraScriptUsage Usage = Write.IsInNameSpace(FNiagaraConstants::ParticleAttributeNamespaceString) ? ENiagaraScriptUsage::ParticleUpdateScript : ENiagaraScriptUsage::EmitterSpawnScript;
			UNiagaraNodeOutput* Output = Source->NodeGraph->FindOutputNode(Usage);
			if (Output == nullptr || FNiagaraStackGraphUtilities::AddParameterModuleToStack({ FNiagaraVariable(Write) }, *Output, INDEX_NONE, { FString() }) == nullptr)
			{
				return false;
			}
		}
		return true;
	}

	UNiagaraSimulationStageGeneric* FirstStage(UNiagaraSystem& System)
	{
		const FVersionedNiagaraEmitterData* EmitterData = System.GetEmitterHandles()[0].GetEmitterData();
		return EmitterData != nullptr && EmitterData->GetSimulationStages().Num() > 0 ? Cast<UNiagaraSimulationStageGeneric>(EmitterData->GetSimulationStages()[0]) : nullptr;
	}

	TStrongObjectPtr<UNiagaraSystem> MakeSystemWithStage(TConstArrayView<FNiagaraVariableBase> Writes)
	{
		UNiagaraEmitter* Emitter = FNiagaraEditorTestUtilities::CreateEmptyTestEmitter();
		AddWriters(*Emitter, Writes);
		UE::Niagara::AssetOperations::AddSimulationStage(FVersionedNiagaraEmitter(Emitter, Emitter->GetExposedVersion().VersionGuid), UNiagaraSimulationStageGeneric::StaticClass(), INDEX_NONE, false);
		return TStrongObjectPtr<UNiagaraSystem>(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter));
	}
}

BEGIN_DEFINE_SPEC(FNiagaraParameterBindingInterfaceSpec, "Niagara.Editor.ParameterBindingInterface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> Source;
	UNiagaraSimulationStageGeneric* Stage = nullptr;
	UNiagaraMeshRendererProperties* Renderer = nullptr;
	FVersionedNiagaraEmitterBase EmitterBase;

	FNiagaraParameterBindingContext MakeContext(const TCHAR* PropertyName) const
	{
		FNiagaraParameterBindingContext Result;
		Result.Owner = Stage;
		Result.Emitter = &EmitterBase;
		Result.Property = UNiagaraSimulationStageGeneric::StaticClass()->FindPropertyByName(PropertyName);
		Result.SourceMode = ENiagaraRendererSourceDataMode::Emitter;
		return Result;
	}

	static FNiagaraVariableBase Variable(const FNiagaraTypeDefinition& TypeDef, const TCHAR* Name)
	{
		return FNiagaraVariableBase(TypeDef, FName(Name));
	}

	FNiagaraParameterBindingHandle Handle(const TCHAR* Property) const
	{
		return NiagaraParameterBindingInterfaceTestsPrivate::MakeHandle(Stage, Property);
	}
END_DEFINE_SPEC(FNiagaraParameterBindingInterfaceSpec)

void FNiagaraParameterBindingInterfaceSpec::Define()
{
	BeforeEach([this]()
	{
		Source.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		const FNiagaraTypeDefinition IntType = FNiagaraTypeDefinition::GetIntDef();
		const FNiagaraTypeDefinition BoolType = FNiagaraTypeDefinition::GetBoolDef();
		const FNiagaraVariableBase Writes[] =
		{
			Variable(IntType, TEXT("Emitter.Count")), Variable(IntType, TEXT("Emitter.First")), Variable(IntType, TEXT("Emitter.Second")),
			Variable(IntType, TEXT("Particles.CustomState")), Variable(IntType, TEXT("Particles.State")), Variable(IntType, TEXT("Emitter.State")),
			Variable(BoolType, TEXT("Emitter.Enabled")), Variable(BoolType, TEXT("Emitter.Flag")), Variable(BoolType, TEXT("Emitter.Old")), Variable(BoolType, TEXT("Emitter.Other")),
			Variable(FNiagaraTypeDefinition(UNiagaraDataInterfaceGrid2DCollection::StaticClass()), TEXT("Emitter.Grid")),
			Variable(IntType.ToStaticDef(), TEXT("Emitter.LOD")), Variable(IntType.ToStaticDef(), TEXT("Emitter.OtherLOD")),
			Variable(BoolType.ToStaticDef(), TEXT("Emitter.StaticFlag")), Variable(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Emitter.Position")),
			Variable(FNiagaraTypeDefinition::GetColorDef(), TEXT("Particles.Color")), Variable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Emitter.Scalar")),
			Variable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Scalar")),
			Variable(FNiagaraTypeDefinition::GetFloatDef().ToStaticDef(), TEXT("Emitter.StaticScalar")),
			Variable(IntType, TEXT("Emitter.Dual")), Variable(IntType.ToStaticDef(), TEXT("Emitter.Dual")),
		};
		TestTrue("The fixture writers are added", NiagaraParameterBindingInterfaceTestsPrivate::AddWriters(*Source, Writes));
		Stage = NewObject<UNiagaraSimulationStageGeneric>(Source.Get(), NAME_None, RF_Transactional);
		EmitterBase = FVersionedNiagaraEmitter(Source.Get(), Source->GetExposedVersion().VersionGuid).ToBase();
	});

	AfterEach([this]()
	{
		Stage = nullptr;
		Source.Reset();
	});

	Describe("FNiagaraParameterBinding", [this]()
	{
		It("reports a set parameter in both aliased and resolved form", [this]()
		{
			const FNiagaraVariableBase Aliased = Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count"));
			const FNiagaraVariableBase Resolved = Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("TestEmitter.Count"));

			TestTrue("The set is accepted", Stage->NumIterations.SetBoundParameter(Aliased, Resolved, MakeContext(TEXT("NumIterations"))));
			TestTrue("The aliased form is reported back", Stage->NumIterations.GetAliasedParameter() == Aliased);
			TestTrue("The resolved form is reported back", Stage->NumIterations.GetResolvedParameter() == Resolved);
		});

		It("gathers constraints that accept its own type and exclude particles", [this]()
		{
			FNiagaraParameterBindingConstraints Constraints;
			Stage->NumIterations.GatherConstraints(MakeContext(TEXT("NumIterations")), Constraints);

			TestTrue("The int type is accepted", Constraints.IsTypeAllowed(FNiagaraTypeDefinition::GetIntDef()));
			TestFalse("A float is not accepted", Constraints.IsTypeAllowed(FNiagaraTypeDefinition::GetFloatDef()));
			TestFalse("Particles are not accepted", Constraints.AllowParticleParameters());
		});

		It("refuses a parameter of the wrong type and one in a disallowed namespace", [this]()
		{
			const FNiagaraParameterBindingContext Context = MakeContext(TEXT("NumIterations"));

			TestTrue("An int in the emitter namespace is supported",
				Stage->NumIterations.IsSupportedParameter(Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count")), Context));
			TestFalse("A float in the emitter namespace is refused",
				Stage->NumIterations.IsSupportedParameter(Variable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Emitter.Count")), Context));
			TestFalse("An int in the particle namespace is refused",
				Stage->NumIterations.IsSupportedParameter(Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Particles.Count")), Context));
		});

		It("refuses a constant whose struct is not the constant type", [this]()
		{
			TestTrue("The binding allows a constant", Stage->NumIterations.AllowConstantValue());

			FInstancedStruct WrongType;
			WrongType.InitializeAs<FNiagaraVariableBase>();
			TestFalse("A mismatched struct is refused", Stage->NumIterations.SetConstantValue(FConstStructView(WrongType)));
		});
	});

	Describe("FNiagaraUserParameterBinding", [this]()
	{
		It("takes the name but preserves the type that constrains it", [this]()
		{
			FNiagaraUserParameterBinding Binding;
			const FNiagaraTypeDefinition ConstrainedType = Binding.Parameter.GetType();
			const FNiagaraVariableBase Incoming = Variable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Thing"));

			TestTrue("The set is accepted", Binding.SetBoundParameter(Incoming, Incoming, MakeContext(TEXT("NumIterations"))));
			TestTrue("The name is taken", Binding.Parameter.GetName() == FName(TEXT("User.Thing")));
			TestTrue("The constraining type is left alone", Binding.Parameter.GetType() == ConstrainedType);
		});

		It("accepts only the user namespace", [this]()
		{
			FNiagaraUserParameterBinding Binding;
			FNiagaraParameterBindingConstraints Constraints;
			Binding.GatherConstraints(MakeContext(TEXT("NumIterations")), Constraints);

			TestTrue("User parameters are accepted", Constraints.AllowUserParameters());
			TestFalse("System parameters are not accepted", Constraints.AllowSystemParameters());
			TestFalse("Emitter parameters are not accepted", Constraints.AllowEmitterParameters());
		});

		It("unbinds on clear and on reset, keeping the type that constrains it", [this]()
		{
			FNiagaraUserParameterBinding Binding(FNiagaraTypeDefinition::GetUTextureDef());
			const FNiagaraParameterBindingContext Context = MakeContext(TEXT("NumIterations"));
			TestTrue("It can be cleared", Binding.CanClearBoundParameter());
			TestTrue("An unbound binding is at its default", Binding.IsBindingAtDefault(nullptr, Context));

			Binding.Parameter.SetName(TEXT("User.Texture"));
			TestFalse("A bound one is not", Binding.IsBindingAtDefault(nullptr, Context));
			TestTrue("The clear succeeds", Binding.ClearBoundParameter(Context));
			TestTrue("It is unbound", Binding.Parameter.GetName().IsNone());
			TestTrue("The type is kept", Binding.Parameter.GetType() == FNiagaraTypeDefinition::GetUTextureDef());

			Binding.Parameter.SetName(TEXT("User.Texture"));
			TestTrue("The reset succeeds", Binding.ResetBindingToDefault(nullptr, Context));
			TestTrue("The reset unbinds", Binding.IsBindingAtDefault(nullptr, Context));
		});
	});

	Describe("FNiagaraVariableDataInterfaceBinding", [this]()
	{
		It("accepts a read write data interface and refuses one that is not", [this]()
		{
			const FNiagaraParameterBindingContext Context = MakeContext(TEXT("DataInterface"));
			const FNiagaraTypeDefinition GridType(UNiagaraDataInterfaceGrid2DCollection::StaticClass());

			TestTrue("A grid in the emitter namespace is supported",
				Stage->DataInterface.IsSupportedParameter(Variable(GridType, TEXT("Emitter.Grid")), Context));
			TestTrue("A grid as a user parameter is supported",
				Stage->DataInterface.IsSupportedParameter(Variable(GridType, TEXT("User.Grid")), Context));
			TestFalse("A float is refused",
				Stage->DataInterface.IsSupportedParameter(Variable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Emitter.Grid")), Context));
		});

		It("stores the aliased form rather than the resolved one", [this]()
		{
			const FNiagaraTypeDefinition GridType(UNiagaraDataInterfaceGrid2DCollection::StaticClass());
			const FNiagaraVariableBase Aliased = Variable(GridType, TEXT("Emitter.Grid"));
			const FNiagaraVariableBase Resolved = Variable(GridType, TEXT("NamedEmitter.Grid"));

			TestTrue("The set is accepted", Stage->DataInterface.SetBoundParameter(Aliased, Resolved, MakeContext(TEXT("DataInterface"))));
			TestTrue("The aliased name is stored", Stage->DataInterface.BoundVariable.GetName() == Aliased.GetName());
			TestTrue("The type is stored", Stage->DataInterface.BoundVariable.GetType() == GridType);
		});

		It("unbinds on clear", [this]()
		{
			Stage->IterationSource = ENiagaraIterationSource::DataInterface;
			const FNiagaraVariableBase Grid = Variable(FNiagaraTypeDefinition(UNiagaraDataInterfaceGrid2DCollection::StaticClass()), TEXT("Emitter.Grid"));
			TestTrue("The set succeeds", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->DataInterface, Grid));
			TestTrue("It can be cleared", Stage->DataInterface.CanClearBoundParameter());
			TestTrue("The clear succeeds", UE::Niagara::AssetOperations::ClearParameterBinding(*Stage, Stage->DataInterface));
			TestTrue("It is unbound", Stage->DataInterface.BoundVariable.GetName().IsNone());
		});
	});

	Describe("FNiagaraVariableAttributeBinding", [this]()
	{
		It("reports its display name as the aliased parameter", [this]()
		{
			Stage->EnabledBinding.SetValue(FName(TEXT("User.Enabled")), EmitterBase, ENiagaraRendererSourceDataMode::Emitter);

			TestTrue("The aliased name is the display name", Stage->EnabledBinding.GetAliasedParameter().GetName() == Stage->EnabledBinding.GetName());
			TestTrue("The aliased name is what was set", Stage->EnabledBinding.GetAliasedParameter().GetName() == FName(TEXT("User.Enabled")));
		});

		It("keeps a binding implicit when its namespace matches the source mode", [this]()
		{
			const FNiagaraVariableBase Attribute = Variable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Emitter.Enabled"));

			TestTrue("The set is accepted", Stage->EnabledBinding.SetBoundParameter(Attribute, Attribute, MakeContext(TEXT("EnabledBinding"))));
			TestTrue("The binding follows the source mode", Stage->EnabledBinding.GetBindingSource() == ENiagaraBindingSource::ImplicitFromSource);
			TestTrue("The binding reports that it can be implicit", Stage->EnabledBinding.SupportsImplicitBindingSource());
		});

		It("applies the simulation stage namespace rule rather than its own constraints", [this]()
		{
			Stage->EnabledBinding.SetValue(FName(TEXT("Emitter.Enabled")), EmitterBase, ENiagaraRendererSourceDataMode::Emitter);
			const FNiagaraParameterBindingContext Context = MakeContext(TEXT("EnabledBinding"));

			TestTrue("An emitter bool is supported",
				Stage->EnabledBinding.IsSupportedParameter(Variable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Emitter.Flag")), Context));
			TestTrue("A user bool is supported",
				Stage->EnabledBinding.IsSupportedParameter(Variable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("User.Flag")), Context));
			TestFalse("A particle bool is refused",
				Stage->EnabledBinding.IsSupportedParameter(Variable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Particles.Flag")), Context));
			TestFalse("An emitter int is refused",
				Stage->EnabledBinding.IsSupportedParameter(Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Flag")), Context));
		});

		It("describes itself by its variable, and cannot be cleared", [this]()
		{
			Stage->EnabledBinding.SetValue(FName(TEXT("Emitter.Enabled")), EmitterBase, ENiagaraRendererSourceDataMode::Emitter);
			const FString Description = Stage->EnabledBinding.GetBindingDescription(MakeContext(TEXT("EnabledBinding"))).ToString();
			TestTrue("The description names the variable", Description.Contains(TEXT("Emitter.Enabled")));
			TestFalse("It cannot be cleared", Stage->EnabledBinding.CanClearBoundParameter());
		});
	});

	Describe("Round trip", [this]()
	{
		It("leaves a parameter binding reporting something it still accepts", [this]()
		{
			const FNiagaraParameterBindingContext Context = MakeContext(TEXT("NumIterations"));
			const FNiagaraVariableBase Aliased = Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count"));
			Stage->NumIterations.SetBoundParameter(Aliased, Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("NamedEmitter.Count")), Context);

			TestTrue("The stored parameter is still supported", Stage->NumIterations.IsSupportedParameter(Stage->NumIterations.GetAliasedParameter(), Context));
		});

		It("leaves a data interface binding reporting something it still accepts", [this]()
		{
			const FNiagaraParameterBindingContext Context = MakeContext(TEXT("DataInterface"));
			const FNiagaraTypeDefinition GridType(UNiagaraDataInterfaceGrid2DCollection::StaticClass());
			Stage->DataInterface.SetBoundParameter(Variable(GridType, TEXT("Emitter.Grid")), Variable(GridType, TEXT("NamedEmitter.Grid")), Context);

			TestTrue("The stored parameter is still supported", Stage->DataInterface.IsSupportedParameter(Stage->DataInterface.GetAliasedParameter(), Context));
		});

		It("leaves an attribute binding reporting something it still accepts", [this]()
		{
			const FNiagaraParameterBindingContext Context = MakeContext(TEXT("EnabledBinding"));
			const FNiagaraVariableBase Aliased = Variable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Emitter.Enabled"));
			Stage->EnabledBinding.SetBoundParameter(Aliased, Aliased, Context);

			AddInfo(FString::Printf(TEXT("Attribute binding reports '%s' after a set of 'Emitter.Enabled'"), *Stage->EnabledBinding.GetAliasedParameter().GetName().ToString()));
			TestTrue("The stored parameter is still supported", Stage->EnabledBinding.IsSupportedParameter(Stage->EnabledBinding.GetAliasedParameter(), Context));
		});

		It("leaves a user parameter binding reporting something it still accepts", [this]()
		{
			const FNiagaraParameterBindingContext Context = MakeContext(TEXT("NumIterations"));
			FNiagaraUserParameterBinding Binding;
			const FNiagaraVariableBase Aliased = Variable(Binding.Parameter.GetType(), TEXT("User.Thing"));
			Binding.SetBoundParameter(Aliased, Aliased, Context);

			TestTrue("The stored parameter is still supported", Binding.IsSupportedParameter(Binding.GetAliasedParameter(), Context));
		});
	});

	Describe("Asset operations", [this]()
	{
		It("sets a binding through its owner and resolves the emitter namespace", [this]()
		{
			const FNiagaraVariableBase Aliased = Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count"));

			TestTrue("The set is gated as allowed", UE::Niagara::AssetOperations::CanSetParameterBinding(*Stage, Stage->NumIterations, Aliased));
			TestTrue("The set succeeds", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, Aliased));
			TestTrue("The aliased form is stored", Stage->NumIterations.GetAliasedParameter() == Aliased);
			TestTrue("The resolved form carries the emitter name",
				Stage->NumIterations.GetResolvedParameter().GetName() == FName(*FString::Printf(TEXT("%s.Count"), *Source->GetUniqueEmitterName())));
		});

		It("refuses a parameter the binding will not take and leaves it unchanged", [this]()
		{
			const FNiagaraVariableBase Good = Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count"));
			const FNiagaraVariableBase WrongType = Variable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Emitter.Count"));
			UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, Good);

			TestFalse("The gate refuses it", UE::Niagara::AssetOperations::CanSetParameterBinding(*Stage, Stage->NumIterations, WrongType));
			TestFalse("The set refuses it", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, WrongType));
			TestTrue("The previous binding is untouched", Stage->NumIterations.GetAliasedParameter() == Good);
		});

		It("refuses a binding that is not one of the owner's", [this]()
		{
			FNiagaraParameterBinding Stray;
			TestFalse("A stray binding is refused", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stray, Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count"))));
		});

		It("does not reach a deprecated binding", [this]()
		{
			const FNiagaraVariableBase Aliased = Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count"));

			TestNotNull("The deprecated property is still reflected", (const void*)UNiagaraSimulationStageGeneric::StaticClass()->FindPropertyByName(TEXT("ElementCountXBinding")));
			TestFalse("A deprecated binding is refused", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->ElementCountXBinding_DEPRECATED, Aliased));

			FNiagaraParameterBindingConstraints Constraints;
			TestFalse("A deprecated binding reports no constraints", UE::Niagara::ParameterBindings::GatherParameterBindingConstraints(*Stage, Stage->ElementCountXBinding_DEPRECATED, Constraints));
		});

		It("gathers constraints through the owner", [this]()
		{
			FNiagaraParameterBindingConstraints Constraints;
			TestTrue("The constraints are gathered", UE::Niagara::ParameterBindings::GatherParameterBindingConstraints(*Stage, Stage->NumIterations, Constraints));
			TestTrue("The int type is accepted", Constraints.IsTypeAllowed(FNiagaraTypeDefinition::GetIntDef()));
		});

		It("restores the previous binding on undo", [this]()
		{
			const FNiagaraVariableBase First = Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.First"));
			const FNiagaraVariableBase Second = Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Second"));

			UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, First);
			UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, Second);
			TestTrue("The second set took effect", Stage->NumIterations.GetAliasedParameter() == Second);

			GEditor->UndoTransaction();
			TestTrue("Undo restores the first binding", Stage->NumIterations.GetAliasedParameter() == First);

			GEditor->RedoTransaction();
			TestTrue("Redo reapplies the second binding", Stage->NumIterations.GetAliasedParameter() == Second);
		});

		It("refuses a binding the owner cannot currently edit", [this]()
		{
			const FNiagaraVariableBase Grid = Variable(FNiagaraTypeDefinition(UNiagaraDataInterfaceGrid2DCollection::StaticClass()), TEXT("Emitter.Grid"));

			Stage->IterationSource = ENiagaraIterationSource::Particles;
			TestFalse("The gate refuses it while the iteration source is particles", UE::Niagara::AssetOperations::CanSetParameterBinding(*Stage, Stage->DataInterface, Grid));
			TestFalse("The set refuses it", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->DataInterface, Grid));
			TestTrue("The binding is left unbound", Stage->DataInterface.BoundVariable.GetName().IsNone());

			Stage->IterationSource = ENiagaraIterationSource::DataInterface;
			TestTrue("The gate allows it once the iteration source matches", UE::Niagara::AssetOperations::CanSetParameterBinding(*Stage, Stage->DataInterface, Grid));
			TestTrue("The set now succeeds", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->DataInterface, Grid));
			TestTrue("The binding is stored", Stage->DataInterface.BoundVariable.GetName() == Grid.GetName());
		});

		It("resets an attribute binding to its default", [this]()
		{
			UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->EnabledBinding, Variable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Emitter.Enabled")));
			TestFalse("The binding is no longer at its default", UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*Stage, Stage->EnabledBinding));

			TestTrue("The reset succeeds", UE::Niagara::AssetOperations::ResetParameterBinding(*Stage, Stage->EnabledBinding));
			TestTrue("The binding matches its default again", UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*Stage, Stage->EnabledBinding));
		});

		It("treats setting the current value as a no-op: success, no transaction, no notification", [this]()
		{
			const FNiagaraVariableBase Count = Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count"));
			UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, Count);

			int32 Broadcasts = 0;
			const FDelegateHandle DelegateHandle = UE::Niagara::AssetOperations::OnParameterBindingChanged().AddLambda([&Broadcasts](UObject&) { ++Broadcasts; });
			const int32 QueueLength = GEditor->Trans->GetQueueLength();
			TestTrue("The repeated set succeeds", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, Count));
			UE::Niagara::AssetOperations::OnParameterBindingChanged().Remove(DelegateHandle);

			TestEqual("Nothing was broadcast", Broadcasts, 0);
			TestEqual("No transaction was recorded", GEditor->Trans->GetQueueLength(), QueueLength);
		});

		It("clears a binding so it uses its constant value, through undo", [this]()
		{
			const FNiagaraVariableBase Count = Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count"));
			UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, Count);

			TestTrue("The clear succeeds", UE::Niagara::AssetOperations::ClearParameterBinding(*Stage, Stage->NumIterations));
			TestTrue("The aliased parameter is cleared", Stage->NumIterations.GetAliasedParameter().GetName().IsNone());
			TestTrue("The resolved parameter is cleared", Stage->NumIterations.GetResolvedParameter().GetName().IsNone());

			GEditor->UndoTransaction();
			TestTrue("Undo restores the binding", Stage->NumIterations.GetAliasedParameter() == Count);
		});

		It("refuses to clear a binding kind that cannot be unbound", [this]()
		{
			UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->EnabledBinding, Variable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Emitter.Enabled")));
			TestFalse("The clear is refused", UE::Niagara::AssetOperations::ClearParameterBinding(*Stage, Stage->EnabledBinding));
			TestEqual("The binding is untouched", Stage->EnabledBinding.GetParamMapBindableVariable().GetName(), FName(TEXT("Emitter.Enabled")));
		});

		It("sets a constant value through its owner, refusing the wrong type, through undo", [this]()
		{
			FNiagaraInt32 Original;
			Original.Value = Stage->NumIterations.GetConstantValue().Get<FNiagaraInt32>().Value;
			FNiagaraInt32 Seven;
			Seven.Value = 7;
			TestTrue("The set succeeds", UE::Niagara::AssetOperations::SetParameterBindingConstant(*Stage, Stage->NumIterations, FConstStructView::Make(Seven)));
			TestEqual("The value is stored", Stage->NumIterations.GetConstantValue().Get<FNiagaraInt32>().Value, 7);

			FNiagaraFloat WrongType;
			WrongType.Value = 2.0f;
			TestFalse("A value of another type is refused", UE::Niagara::AssetOperations::SetParameterBindingConstant(*Stage, Stage->NumIterations, FConstStructView::Make(WrongType)));
			TestEqual("The value is untouched", Stage->NumIterations.GetConstantValue().Get<FNiagaraInt32>().Value, 7);

			int32 Broadcasts = 0;
			const FDelegateHandle DelegateHandle = UE::Niagara::AssetOperations::OnParameterBindingChanged().AddLambda([&Broadcasts](UObject&) { ++Broadcasts; });
			const int32 QueueLength = GEditor->Trans->GetQueueLength();
			TestTrue("Setting the same value succeeds", UE::Niagara::AssetOperations::SetParameterBindingConstant(*Stage, Stage->NumIterations, FConstStructView::Make(Seven)));
			UE::Niagara::AssetOperations::OnParameterBindingChanged().Remove(DelegateHandle);
			TestEqual("Without a broadcast", Broadcasts, 0);
			TestEqual("Or a transaction", GEditor->Trans->GetQueueLength(), QueueLength);

			GEditor->UndoTransaction();
			TestEqual("Undo restores the value", Stage->NumIterations.GetConstantValue().Get<FNiagaraInt32>().Value, Original.Value);
		});

		It("resolves an owner default once per class, not once per binding", [this]()
		{
			UE::Niagara::ParameterBindings::FResolvedParameterBinding First(*Stage, Stage->EnabledBinding);
			UE::Niagara::ParameterBindings::FResolvedParameterBinding Second(*Stage, Stage->EnabledBinding);
			const FNiagaraParameterBindingInterface* FirstDefault = First.FindDefault();
			TestNotNull("The default resolves", FirstDefault);
			TestTrue("The same default owner is reused", FirstDefault == Second.FindDefault());
		});

		It("refuses a constant value for a binding without one", [this]()
		{
			FNiagaraBool Value;
			TestFalse("The set is refused", UE::Niagara::AssetOperations::SetParameterBindingConstant(*Stage, Stage->EnabledBinding, FConstStructView::Make(Value)));
		});
	});

	Describe("Adversarial review", [this]()
	{
		It("restores a stage attribute binding to an initialized default, not the uninitialized class default", [this]()
		{
			const FNiagaraTypeDefinition OriginalType = Stage->EnabledBinding.GetType();
			UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->EnabledBinding, Variable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Emitter.Flag")));

			TestTrue("The reset succeeds", UE::Niagara::AssetOperations::ResetParameterBinding(*Stage, Stage->EnabledBinding));
			TestTrue("The type survives the reset", Stage->EnabledBinding.GetType() == OriginalType);
			TestTrue("A bool can still be bound afterwards", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->EnabledBinding, Variable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Emitter.Other"))));
		});

		It("resets the particle state binding in particle mode, back to Particles.StateIndex", [this]()
		{
			Stage->IterationSource = ENiagaraIterationSource::Particles;
			Stage->bParticleIterationStateEnabled = true;
			const FName DefaultName = Stage->ParticleIterationStateBinding.GetAliasedParameter().GetName();

			TestTrue("A custom particle int binds", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->ParticleIterationStateBinding, Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Particles.CustomState"))));
			TestFalse("It is no longer at its default", UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*Stage, Stage->ParticleIterationStateBinding));
			TestTrue("The reset succeeds", UE::Niagara::AssetOperations::ResetParameterBinding(*Stage, Stage->ParticleIterationStateBinding));
			TestEqual("It is back on the default attribute", Stage->ParticleIterationStateBinding.GetAliasedParameter().GetName(), DefaultName);
			TestTrue("It is still a particle binding", Stage->ParticleIterationStateBinding.IsParticleBinding());
		});

		It("treats an unbound particle state binding as particle-only, from the property rather than its contents", [this]()
		{
			Stage->IterationSource = ENiagaraIterationSource::Particles;
			Stage->bParticleIterationStateEnabled = true;
			const FName DefaultName = Stage->ParticleIterationStateBinding.GetAliasedParameter().GetName();
			Stage->ParticleIterationStateBinding.SetValue(NAME_None, EmitterBase, ENiagaraRendererSourceDataMode::Particles);

			TestFalse("An emitter int is refused, the stage only compiles particle attributes", UE::Niagara::AssetOperations::CanSetParameterBinding(*Stage, Stage->ParticleIterationStateBinding, Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.State"))));
			TestTrue("A particle int is accepted", UE::Niagara::AssetOperations::CanSetParameterBinding(*Stage, Stage->ParticleIterationStateBinding, Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Particles.State"))));

			TestTrue("The reset succeeds", UE::Niagara::AssetOperations::ResetParameterBinding(*Stage, Stage->ParticleIterationStateBinding));
			TestEqual("It restores the particle default, not an Emitter one", Stage->ParticleIterationStateBinding.GetAliasedParameter().GetName(), DefaultName);
			TestTrue("The restored binding is in the particle namespace", Stage->ParticleIterationStateBinding.GetResolvedParameter().IsInNameSpace(FNiagaraConstants::ParticleAttributeNamespaceString));
		});

		It("leaves the whole binding and the undo history untouched on a refused set", [this]()
		{
			UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->EnabledBinding, Variable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Emitter.Old")));
			const UScriptStruct* BindingStruct = FNiagaraVariableAttributeBinding::StaticStruct();
			FNiagaraVariableAttributeBinding Before = Stage->EnabledBinding;
			const int32 QueueLength = GEditor->Trans->GetQueueLength();

			TestFalse("A name that is not a candidate is refused", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->EnabledBinding, Variable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Emitter.None"))));
			TestTrue("Every field of the binding is unchanged", BindingStruct->CompareScriptStruct(&Before, &Stage->EnabledBinding, PPF_None));
			TestEqual("No transaction was recorded", GEditor->Trans->GetQueueLength(), QueueLength);
		});

		It("refuses a constant view with no memory behind it", [this]()
		{
			const UScriptStruct* ConstantStruct = Stage->NumIterations.GetConstantTypeDef().GetScriptStruct();
			TestNotNull("The constant has a struct", ConstantStruct);
			TestFalse("A memoryless view is refused", Stage->NumIterations.SetConstantValue(FConstStructView(ConstantStruct)));
		});

		It("resets a data interface binding by unbinding it, as the panel does", [this]()
		{
			Stage->IterationSource = ENiagaraIterationSource::DataInterface;
			UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->DataInterface, Variable(FNiagaraTypeDefinition(UNiagaraDataInterfaceGrid2DCollection::StaticClass()), TEXT("Emitter.Grid")));

			TestFalse("Bound is not the default", UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*Stage, Stage->DataInterface));
			TestTrue("The reset succeeds", UE::Niagara::AssetOperations::ResetParameterBinding(*Stage, Stage->DataInterface));
			TestTrue("The binding is unbound", Stage->DataInterface.BoundVariable.GetName().IsNone());
		});

		It("does not leak constraints from a reused output", [this]()
		{
			FNiagaraParameterBindingConstraints Constraints;
			UE::Niagara::ParameterBindings::GatherParameterBindingConstraints(*Stage, Stage->NumIterations, Constraints);
			UE::Niagara::ParameterBindings::GatherParameterBindingConstraints(*Stage, Stage->DataInterface, Constraints);
			TestFalse("The int from the previous binding is gone", Constraints.IsTypeAllowed(FNiagaraTypeDefinition::GetIntDef()));
		});

		It("broadcasts a change only for a committed edit", [this]()
		{
			int32 Broadcasts = 0;
			const FDelegateHandle DelegateHandle = UE::Niagara::AssetOperations::OnParameterBindingChanged().AddLambda([&Broadcasts](UObject&) { ++Broadcasts; });
			UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, Variable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Emitter.Wrong")));
			UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count")));
			UE::Niagara::AssetOperations::OnParameterBindingChanged().Remove(DelegateHandle);
			TestEqual("Only the accepted set broadcast", Broadcasts, 1);
		});
	});

	Describe("Adversarial review, round four", [this]()
	{
		It("refuses a parameter of an accepted type that no graph writes", [this]()
		{
			const FNiagaraVariableBase Missing = Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.DoesNotExist"));
			const FNiagaraVariableBase Previous = Stage->NumIterations.GetAliasedParameter();

			TestTrue("The type and namespace alone would be accepted", Stage->NumIterations.IsSupportedParameter(Missing, MakeContext(TEXT("NumIterations"))));
			TestFalse("The gate refuses it", UE::Niagara::AssetOperations::CanSetParameterBinding(*Stage, Stage->NumIterations, Missing));
			TestFalse("The set refuses it", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, Missing));
			TestTrue("The binding is unchanged", Stage->NumIterations.GetAliasedParameter() == Previous);
		});

		It("offers an exposed parameter to an ordinary binding but not to the iteration source", [this]()
		{
			const FNiagaraTypeDefinition GridType(UNiagaraDataInterfaceGrid2DCollection::StaticClass());
			const FNiagaraVariableBase ExposedGrid = Variable(GridType, TEXT("User.UnusedGrid"));
			const FNiagaraVariableBase ExposedCount = Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("User.ExposedCount"));
			TStrongObjectPtr<UNiagaraSystem> System = NiagaraParameterBindingInterfaceTestsPrivate::MakeSystemWithStage({});
			System->GetExposedParameters().AddParameter(FNiagaraVariable(ExposedGrid), true);
			System->GetExposedParameters().AddParameter(FNiagaraVariable(ExposedCount), true);
			UNiagaraSimulationStageGeneric* SystemStage = NiagaraParameterBindingInterfaceTestsPrivate::FirstStage(*System);
			if (!TestNotNull("The system has a stage", SystemStage))
			{
				return;
			}
			SystemStage->IterationSource = ENiagaraIterationSource::DataInterface;

			TestTrue("An exposed int is a candidate for the iteration count", UE::Niagara::ParameterBindings::GatherParameterBindingCandidates(*SystemStage, SystemStage->NumIterations).Contains(ExposedCount));
			TestFalse("An exposed grid no graph references is not a candidate for the iteration source", UE::Niagara::ParameterBindings::GatherParameterBindingCandidates(*SystemStage, SystemStage->DataInterface).Contains(ExposedGrid));
			TestFalse("Nor can it be set", UE::Niagara::AssetOperations::SetParameterBinding(*SystemStage, SystemStage->DataInterface, ExposedGrid));
			TestTrue("The iteration source is left unbound", SystemStage->DataInterface.BoundVariable.GetName().IsNone());
		});

		It("writes through the binding's current address when a modify listener reallocates its array", [this]()
		{
			UNiagaraMeshRendererProperties* MeshRenderer = NewObject<UNiagaraMeshRendererProperties>(Source.Get(), NAME_None, RF_Transactional);
			MeshRenderer->Meshes.SetNum(2);
			MeshRenderer->Meshes.Shrink();
			const FNiagaraVariableBase StaticLOD = Variable(FNiagaraTypeDefinition::GetIntDef().ToStaticDef(), TEXT("Emitter.LOD"));

			bool bReallocated = false;
			const FDelegateHandle DelegateHandle = FCoreUObjectDelegates::OnObjectModified.AddLambda([MeshRenderer, &bReallocated] AUTORTFM_ENABLE (UObject* Object)
			{
				if (Object == MeshRenderer && !bReallocated)
				{
					bReallocated = true;
					MeshRenderer->Meshes.Reserve(MeshRenderer->Meshes.Max() + 16);
				}
			});
			const bool bSet = UE::Niagara::AssetOperations::SetParameterBinding(*MeshRenderer, MeshRenderer->Meshes[0].LODLevelBinding, StaticLOD);
			FCoreUObjectDelegates::OnObjectModified.Remove(DelegateHandle);

			TestTrue("The listener moved the array", bReallocated);
			TestTrue("The set succeeds", bSet);
			TestTrue("The element now holds the parameter", MeshRenderer->Meshes[0].LODLevelBinding.GetAliasedParameter() == StaticLOD);
		});

		It("refuses without notifying when a modify listener removes the binding's element", [this]()
		{
			UNiagaraMeshRendererProperties* MeshRenderer = NewObject<UNiagaraMeshRendererProperties>(Source.Get(), NAME_None, RF_Transactional);
			MeshRenderer->Meshes.SetNum(2);
			const FNiagaraVariableBase StaticLOD = Variable(FNiagaraTypeDefinition::GetIntDef().ToStaticDef(), TEXT("Emitter.LOD"));

			int32 Broadcasts = 0;
			const FDelegateHandle ChangedHandle = UE::Niagara::AssetOperations::OnParameterBindingChanged().AddLambda([&Broadcasts](UObject&) { ++Broadcasts; });
			const FDelegateHandle ModifiedHandle = FCoreUObjectDelegates::OnObjectModified.AddLambda([MeshRenderer] AUTORTFM_ENABLE (UObject* Object)
			{
				if (Object == MeshRenderer)
				{
					MeshRenderer->Meshes.SetNum(1);
				}
			});
			const bool bSet = UE::Niagara::AssetOperations::SetParameterBinding(*MeshRenderer, MeshRenderer->Meshes[1].LODLevelBinding, StaticLOD);
			FCoreUObjectDelegates::OnObjectModified.Remove(ModifiedHandle);
			UE::Niagara::AssetOperations::OnParameterBindingChanged().Remove(ChangedHandle);

			TestFalse("The set is refused", bSet);
			TestEqual("Nothing was broadcast", Broadcasts, 0);
			TestTrue("The remaining element is untouched", MeshRenderer->Meshes[0].LODLevelBinding.GetAliasedParameter().GetName().IsNone());
		});

		It("refuses rather than write another element when a modify listener shifts the array under the binding", [this]()
		{
			UNiagaraMeshRendererProperties* MeshRenderer = NewObject<UNiagaraMeshRendererProperties>(Source.Get(), NAME_None, RF_Transactional);
			MeshRenderer->Meshes.SetNum(2);
			const FNiagaraVariableBase OtherLOD = Variable(FNiagaraTypeDefinition::GetIntDef().ToStaticDef(), TEXT("Emitter.OtherLOD"));
			TestTrue("The second element is bound first", UE::Niagara::AssetOperations::SetParameterBinding(*MeshRenderer, MeshRenderer->Meshes[1].LODLevelBinding, OtherLOD));
			FCoreUObjectDelegates::ObjectsModifiedThisFrame.Remove(MeshRenderer);

			int32 Broadcasts = 0;
			const FDelegateHandle ChangedHandle = UE::Niagara::AssetOperations::OnParameterBindingChanged().AddLambda([&Broadcasts](UObject&) { ++Broadcasts; });
			const FDelegateHandle ModifiedHandle = FCoreUObjectDelegates::OnObjectModified.AddLambda([MeshRenderer] AUTORTFM_ENABLE (UObject* Object)
			{
				if (Object == MeshRenderer && MeshRenderer->Meshes.Num() == 2)
				{
					MeshRenderer->Meshes.RemoveAt(0);
				}
			});
			const bool bSet = UE::Niagara::AssetOperations::SetParameterBinding(*MeshRenderer, MeshRenderer->Meshes[0].LODLevelBinding, Variable(FNiagaraTypeDefinition::GetIntDef().ToStaticDef(), TEXT("Emitter.LOD")));
			FCoreUObjectDelegates::OnObjectModified.Remove(ModifiedHandle);
			UE::Niagara::AssetOperations::OnParameterBindingChanged().Remove(ChangedHandle);

			TestEqual("The listener removed the first element", MeshRenderer->Meshes.Num(), 1);
			TestFalse("The set is refused", bSet);
			TestEqual("Nothing was broadcast", Broadcasts, 0);
			TestTrue("The element that moved into the index keeps its own binding", MeshRenderer->Meshes[0].LODLevelBinding.GetAliasedParameter() == OtherLOD);
		});

		It("finishes and recompiles a lightweight emitter after a module binding commit", [this]()
		{
			UClass* ModuleClass = FindObject<UClass>(nullptr, TEXT("/Script/Niagara.NiagaraStatelessModule_ScaleSpriteSize"));
			if (!TestNotNull("The scale sprite size module class exists", ModuleClass))
			{
				return;
			}
			TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter()));
			ON_SCOPE_EXIT
			{
				System->KillAllActiveCompilations();
			};
			UNiagaraStatelessEmitter* LightweightEmitter = NewObject<UNiagaraStatelessEmitter>(System.Get(), NAME_None, RF_Transactional);
			FNiagaraEmitterHandle& EmitterHandle = System->GetEmitterHandle(0);
			EmitterHandle.SetStatelessEmitter(LightweightEmitter);
			EmitterHandle.SetEmitterMode(*System, ENiagaraEmitterMode::Stateless);
			const FNiagaraVariableBase ScaleRange = Variable(FNiagaraTypeDefinition::GetVec2Def(), TEXT("User.ScaleRange"));
			System->GetExposedParameters().AddParameter(FNiagaraVariable(ScaleRange), true);

			UObject* Module = NewObject<UObject>(LightweightEmitter, ModuleClass, NAME_None, RF_Transactional);
			const FStructProperty* BindingProperty = CastField<FStructProperty>(ModuleClass->FindPropertyByName(TEXT("ScaleCurveRange")));
			if (!TestNotNull("The module has its scale range binding", BindingProperty))
			{
				return;
			}
			FNiagaraParameterBindingInterface& Binding = *BindingProperty->ContainerPtrToValuePtr<FNiagaraParameterBindingInterface>(Module);

			int32 EmitterChanges = 0;
			const FDelegateHandle DelegateHandle = UE::Niagara::AssetOperations::OnStatelessEmitterChanged().AddLambda([LightweightEmitter, &EmitterChanges](UNiagaraStatelessEmitter& Changed)
			{
				EmitterChanges += &Changed == LightweightEmitter ? 1 : 0;
			});
			const bool bSet = UE::Niagara::AssetOperations::SetParameterBinding(*Module, Binding, ScaleRange);
			UE::Niagara::AssetOperations::OnStatelessEmitterChanged().Remove(DelegateHandle);

			TestTrue("The set succeeds", bSet);
			TestTrue("The binding holds the parameter", Binding.GetAliasedParameter() == ScaleRange);
			TestEqual("The lightweight emitter was finished once", EmitterChanges, 1);
		});

		It("describes a simulation stage attribute binding with the namespaces the stage accepts", [this]()
		{
			FNiagaraParameterBindingConstraints Enabled;
			FNiagaraParameterBindingConstraints State;
			TestTrue("The enabled binding's constraints are gathered", UE::Niagara::ParameterBindings::GatherParameterBindingConstraints(*Stage, Stage->EnabledBinding, Enabled));
			TestTrue("The state binding's constraints are gathered", UE::Niagara::ParameterBindings::GatherParameterBindingConstraints(*Stage, Stage->ParticleIterationStateBinding, State));

			TestTrue("The enabled binding takes emitter parameters", Enabled.AllowEmitterParameters());
			TestFalse("But not particles", Enabled.AllowParticleParameters());
			TestFalse("Nor stack context", Enabled.AllowStackContextParameters());
			TestTrue("The state binding takes particles", State.AllowParticleParameters());
			TestFalse("Only particles", State.AllowEmitterParameters() || State.AllowUserParameters() || State.AllowSystemParameters());
		});

		It("does not report an attribute binding moved to another namespace as at its default", [this]()
		{
			UNiagaraMeshRendererProperties* MeshRenderer = NewObject<UNiagaraMeshRendererProperties>(Source.Get(), NAME_None, RF_Transactional);
			TestTrue("A fresh position binding is at its default", UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*MeshRenderer, MeshRenderer->PositionBinding));

			TestTrue("The emitter position binds", UE::Niagara::AssetOperations::SetParameterBinding(*MeshRenderer, MeshRenderer->PositionBinding, Variable(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Emitter.Position"))));
			TestFalse("Reading emitter data is not the particle default", UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*MeshRenderer, MeshRenderer->PositionBinding));

			TestTrue("The reset succeeds", UE::Niagara::AssetOperations::ResetParameterBinding(*MeshRenderer, MeshRenderer->PositionBinding));
			TestTrue("It is at its default again", UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*MeshRenderer, MeshRenderer->PositionBinding));
		});

		It("round trips a static attribute candidate through get_binding and set_binding", [this]()
		{
			const UNiagaraEditApiSubsystem* Api = GEditor->GetEditorSubsystem<UNiagaraEditApiSubsystem>();
			if (!TestNotNull("The subsystem exists", Api) || !TestNotNull("The binding area is created", Api->ParameterBindings.Get()))
			{
				return;
			}
			const FNiagaraVariableBase StaticFlag = Variable(FNiagaraTypeDefinition::GetBoolDef().ToStaticDef(), TEXT("Emitter.StaticFlag"));
			const FNiagaraParameterBindingHandle EnabledHandle = Handle(TEXT("EnabledBinding"));

			Api->ParameterBindings->SetBinding(EnabledHandle, FNiagaraApiVariableDescriptor::FromVariable(StaticFlag), true);
			TestEqual("The static candidate is bound", Stage->EnabledBinding.GetAliasedParameter().GetName(), StaticFlag.GetName());

			const FNiagaraApiVariableDescriptor Reported = Api->ParameterBindings->GetBinding(EnabledHandle);
			FNiagaraVariableBase ReportedVariable;
			FString Error;
			TestTrue("The reported descriptor converts back", Reported.ToVariable(ReportedVariable, Error));
			TestTrue("The reported form is accepted back", UE::Niagara::AssetOperations::CanSetParameterBinding(*Stage, Stage->EnabledBinding, ReportedVariable));
			Api->ParameterBindings->ResetBinding(EnabledHandle, true);
			TestFalse("The reset unbound it", Stage->EnabledBinding.GetAliasedParameter().GetName() == StaticFlag.GetName());
			Api->ParameterBindings->SetBinding(EnabledHandle, Reported, true);
			TestEqual("The reported form binds back through the facade", Stage->EnabledBinding.GetAliasedParameter().GetName(), StaticFlag.GetName());			TestFalse("A static request for a non-static writer is refused", UE::Niagara::AssetOperations::CanSetParameterBinding(*Stage, Stage->EnabledBinding, Variable(FNiagaraTypeDefinition::GetBoolDef().ToStaticDef(), TEXT("Emitter.Flag"))));
		});

		It("prefers an exact candidate over a same-name static one", [this]()
		{
			const FNiagaraVariableBase Dual = Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Dual"));
			const TArray<FNiagaraVariableBase> Candidates = UE::Niagara::ParameterBindings::GatherParameterBindingCandidates(*Stage, Stage->NumIterations);
			TestTrue("Both forms are candidates", Candidates.Contains(Dual) && Candidates.Contains(Variable(FNiagaraTypeDefinition::GetIntDef().ToStaticDef(), TEXT("Emitter.Dual"))));
			TestTrue("The set succeeds", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, Dual));
			TestFalse("The non-static form is bound", Stage->NumIterations.GetAliasedParameter().GetType().IsStatic());
		});

		It("binds a static parameter as static when it is requested in its non-static form", [this]()
		{
			UNiagaraMeshRendererProperties* MeshRenderer = NewObject<UNiagaraMeshRendererProperties>(Source.Get(), NAME_None, RF_Transactional);
			MeshRenderer->Meshes.SetNum(1);
			TestTrue("The set succeeds", UE::Niagara::AssetOperations::SetParameterBinding(*MeshRenderer, MeshRenderer->Meshes[0].LODLevelBinding, Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.LOD"))));
			TestTrue("The stored type is the static one", MeshRenderer->Meshes[0].LODLevelBinding.GetAliasedParameter().GetType().IsStatic());
		});

		It("returns a constant view for a binding whose value fills its type", [this]()
		{
			const FConstStructView Value = Stage->NumIterations.GetConstantValue();
			TestTrue("The view is valid", Value.IsValid());
			TestTrue("It is of the constant's struct", Value.GetScriptStruct() == Stage->NumIterations.GetConstantTypeDef().GetScriptStruct());
			TestTrue("Its own view is accepted back without copying over itself", Stage->NumIterations.SetConstantValue(Value));
		});

		It("treats resetting a renderer binding already at its default as a no-op", [this]()
		{
			UNiagaraMeshRendererProperties* MeshRenderer = NewObject<UNiagaraMeshRendererProperties>(Source.Get(), NAME_None, RF_Transactional);
			UE::Niagara::AssetOperations::ResetParameterBinding(*MeshRenderer, MeshRenderer->PositionBinding);

			int32 Broadcasts = 0;
			const FDelegateHandle DelegateHandle = UE::Niagara::AssetOperations::OnParameterBindingChanged().AddLambda([&Broadcasts](UObject&) { ++Broadcasts; });
			const int32 QueueLength = GEditor->Trans->GetQueueLength();
			TestTrue("The repeated reset succeeds", UE::Niagara::AssetOperations::ResetParameterBinding(*MeshRenderer, MeshRenderer->PositionBinding));
			UE::Niagara::AssetOperations::OnParameterBindingChanged().Remove(DelegateHandle);

			TestEqual("Nothing was broadcast", Broadcasts, 0);
			TestEqual("No transaction was recorded", GEditor->Trans->GetQueueLength(), QueueLength);
		});

		It("refuses a class default owner, including an abstract one, without constructing a default", [this]()
		{
			UNiagaraRendererProperties* AbstractDefault = GetMutableDefault<UNiagaraRendererProperties>();
			UNiagaraSimulationStageGeneric* StageDefault = GetMutableDefault<UNiagaraSimulationStageGeneric>();

			TestFalse("An abstract default is not at a default it can compare", UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*AbstractDefault, AbstractDefault->RendererEnabledBinding));
			TestFalse("An abstract default is not reset", UE::Niagara::AssetOperations::ResetParameterBinding(*AbstractDefault, AbstractDefault->RendererEnabledBinding));
			TestFalse("A concrete class default is not set", UE::Niagara::AssetOperations::SetParameterBinding(*StageDefault, StageDefault->NumIterations, Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count"))));
		});

		It("sets and resets through the facade without a transaction when asked", [this]()
		{
			const UNiagaraEditApiSubsystem* Api = GEditor->GetEditorSubsystem<UNiagaraEditApiSubsystem>();
			if (!TestNotNull("The subsystem exists", Api) || !TestNotNull("The binding area is created", Api->ParameterBindings.Get()))
			{
				return;
			}
			const FNiagaraVariableBase Count = Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count"));
			const int32 QueueLength = GEditor->Trans->GetQueueLength();

			Api->ParameterBindings->SetBinding(Handle(TEXT("NumIterations")), FNiagaraApiVariableDescriptor::FromVariable(Count), false);
			TestTrue("The set took effect", Stage->NumIterations.GetAliasedParameter() == Count);
			Api->ParameterBindings->ResetBinding(Handle(TEXT("NumIterations")), false);
			TestTrue("The reset took effect", UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*Stage, Stage->NumIterations));
			TestEqual("No transaction was recorded", GEditor->Trans->GetQueueLength(), QueueLength);
		});
	});

	Describe("Rename and remove", [this]()
	{
		It("follows a renamed parameter on top-level and nested renderer bindings, then restores their defaults on removal", [this]()
		{
			UNiagaraMeshRendererProperties* MeshRenderer = NewObject<UNiagaraMeshRendererProperties>(Source.Get(), NAME_None, RF_Transactional);
			MeshRenderer->Meshes.SetNum(1);
			const FNiagaraVariableBase Position = Variable(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Emitter.Position"));
			const FNiagaraVariableBase LOD = Variable(FNiagaraTypeDefinition::GetIntDef().ToStaticDef(), TEXT("Emitter.LOD"));
			TestTrue("The position binds", UE::Niagara::AssetOperations::SetParameterBinding(*MeshRenderer, MeshRenderer->PositionBinding, Position));
			TestTrue("The nested LOD binds", UE::Niagara::AssetOperations::SetParameterBinding(*MeshRenderer, MeshRenderer->Meshes[0].LODLevelBinding, LOD));

			const FNiagaraVariableBase MovedPosition = Variable(Position.GetType(), TEXT("Emitter.MovedPosition"));
			const FNiagaraVariableBase MovedLOD = Variable(LOD.GetType(), TEXT("Emitter.MovedLOD"));
			MeshRenderer->RenameVariable(Position, MovedPosition, EmitterBase);
			MeshRenderer->RenameVariable(LOD, MovedLOD, EmitterBase);
			TestEqual("The attribute binding follows the rename", MeshRenderer->PositionBinding.GetAliasedParameter().GetName(), MovedPosition.GetName());
			TestEqual("The nested parameter binding follows the rename", MeshRenderer->Meshes[0].LODLevelBinding.GetAliasedParameter().GetName(), MovedLOD.GetName());
			TestTrue("It resolves against the emitter", MeshRenderer->Meshes[0].LODLevelBinding.GetResolvedParameter().IsInNameSpace(Source->GetUniqueEmitterName()));

			MeshRenderer->RemoveVariable(MovedPosition, EmitterBase);
			MeshRenderer->RemoveVariable(MovedLOD, EmitterBase);
			TestTrue("The attribute binding is back at its default", UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*MeshRenderer, MeshRenderer->PositionBinding));
			TestTrue("The nested parameter binding is back at its default", MeshRenderer->Meshes[0].LODLevelBinding.IsSetToDefault());
		});

		It("resolves an attribute binding renamed in its aliased form exactly as a direct set would", [this]()
		{
			UNiagaraMeshRendererProperties* MeshRenderer = NewObject<UNiagaraMeshRendererProperties>(Source.Get(), NAME_None, RF_Transactional);
			const FNiagaraVariableBase Position = Variable(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Emitter.Position"));
			TestTrue("The position binds", UE::Niagara::AssetOperations::SetParameterBinding(*MeshRenderer, MeshRenderer->PositionBinding, Position));
			MeshRenderer->RenameVariable(Position, Variable(Position.GetType(), TEXT("Emitter.MovedPosition")), EmitterBase);

			FNiagaraVariableAttributeBinding Expected = MeshRenderer->PositionBinding;
			Expected.SetValue(FName(TEXT("Emitter.MovedPosition")), EmitterBase, MeshRenderer->GetCurrentSourceMode());
			TestTrue("The aliased form matches", MeshRenderer->PositionBinding.GetAliasedParameter() == Expected.GetAliasedParameter());
			TestTrue("The resolved form matches", MeshRenderer->PositionBinding.GetResolvedParameter() == Expected.GetResolvedParameter());
			TestTrue("The data set form matches", MeshRenderer->PositionBinding.GetDataSetBindableVariable() == Expected.GetDataSetBindableVariable());
			TestTrue("The source matches", MeshRenderer->PositionBinding.GetBindingSourceMode() == Expected.GetBindingSourceMode());
		});

		It("follows an Emitter namespace rename on a parameter binding only from the emitter it resolves against", [this]()
		{
			TStrongObjectPtr<UNiagaraEmitter> OtherEmitter(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
			OtherEmitter->SetUniqueEmitterName(TEXT("OtherEmitter"));
			const FVersionedNiagaraEmitterBase OtherBase = FVersionedNiagaraEmitter(OtherEmitter.Get(), OtherEmitter->GetExposedVersion().VersionGuid).ToBase();
			TestNotEqual("The emitters have different names", OtherEmitter->GetUniqueEmitterName(), Source->GetUniqueEmitterName());

			UNiagaraMeshRendererProperties* MeshRenderer = NewObject<UNiagaraMeshRendererProperties>(Source.Get(), NAME_None, RF_Transactional);
			MeshRenderer->Meshes.SetNum(1);
			const FNiagaraVariableBase LOD = Variable(FNiagaraTypeDefinition::GetIntDef().ToStaticDef(), TEXT("Emitter.LOD"));
			TestTrue("The nested LOD binds", UE::Niagara::AssetOperations::SetParameterBinding(*MeshRenderer, MeshRenderer->Meshes[0].LODLevelBinding, LOD));

			MeshRenderer->RenameVariable(LOD, Variable(LOD.GetType(), TEXT("Emitter.MovedLOD")), OtherBase);
			TestEqual("Another emitter's rename is ignored", MeshRenderer->Meshes[0].LODLevelBinding.GetAliasedParameter().GetName(), LOD.GetName());
		});

		It("re-resolves Emitter namespace bindings when the emitter is renamed", [this]()
		{
			UNiagaraMeshRendererProperties* MeshRenderer = NewObject<UNiagaraMeshRendererProperties>(Source.Get(), NAME_None, RF_Transactional);
			MeshRenderer->Meshes.SetNum(1);
			const FNiagaraVariableBase LOD = Variable(FNiagaraTypeDefinition::GetIntDef().ToStaticDef(), TEXT("Emitter.LOD"));
			TestTrue("The nested LOD binds", UE::Niagara::AssetOperations::SetParameterBinding(*MeshRenderer, MeshRenderer->Meshes[0].LODLevelBinding, LOD));

			const FName OldName(Source->GetUniqueEmitterName());
			TestTrue("The emitter is renamed", Source->SetUniqueEmitterName(TEXT("RenamedEmitter")));
			MeshRenderer->RenameEmitter(OldName, Source.Get());
			TestEqual("The aliased form is unchanged", MeshRenderer->Meshes[0].LODLevelBinding.GetAliasedParameter().GetName(), LOD.GetName());
			TestEqual("The resolved form follows the new name", MeshRenderer->Meshes[0].LODLevelBinding.GetResolvedParameter().GetName(), FName(TEXT("RenamedEmitter.LOD")));
		});

		It("leaves bindings to other parameters alone", [this]()
		{
			UNiagaraMeshRendererProperties* MeshRenderer = NewObject<UNiagaraMeshRendererProperties>(Source.Get(), NAME_None, RF_Transactional);
			const FNiagaraVariableBase Position = Variable(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Emitter.Position"));
			TestTrue("The position binds", UE::Niagara::AssetOperations::SetParameterBinding(*MeshRenderer, MeshRenderer->PositionBinding, Position));
			MeshRenderer->RenameVariable(Variable(Position.GetType(), TEXT("Emitter.Other")), Variable(Position.GetType(), TEXT("Emitter.Renamed")), EmitterBase);
			MeshRenderer->RemoveVariable(Variable(Position.GetType(), TEXT("Emitter.Other")), EmitterBase);
			TestEqual("The binding is unchanged", MeshRenderer->PositionBinding.GetAliasedParameter().GetName(), Position.GetName());
		});

		It("reads a simulation stage's particle state binding as particles and its other bindings as emitter", [this]()
		{
			TestTrue("Particle state", UE::Niagara::ParameterBindings::GetBindingSourceMode(*Stage, Stage->ParticleIterationStateBinding) == ENiagaraRendererSourceDataMode::Particles);
			TestTrue("Enabled", UE::Niagara::ParameterBindings::GetBindingSourceMode(*Stage, Stage->EnabledBinding) == ENiagaraRendererSourceDataMode::Emitter);
		});
	});

	Describe("Nanite per-instance bindings", [this]()
	{
		It("binds one entry to one component of a vector parameter, as the panel does", [this]()
		{
			UClass* RendererClass = FindObject<UClass>(nullptr, TEXT("/Script/NiagaraNanite.NiagaraNaniteRendererProperties"));
			if (RendererClass == nullptr)
			{
				AddInfo(TEXT("Skipped: the NiagaraNanite plugin is not enabled in this project"));
				return;
			}
			UObject* NaniteRenderer = NewObject<UObject>(Source.Get(), RendererClass, NAME_None, RF_Transactional);
			const FArrayProperty* BindingsProperty = CastField<FArrayProperty>(RendererClass->FindPropertyByName(TEXT("PerInstanceDataBindings")));
			const FStructProperty* EntryProperty = BindingsProperty != nullptr ? CastField<FStructProperty>(BindingsProperty->Inner) : nullptr;
			if (!TestNotNull("The renderer has per-instance bindings", EntryProperty))
			{
				return;
			}
			FScriptArrayHelper(BindingsProperty, BindingsProperty->ContainerPtrToValuePtr<void>(NaniteRenderer)).Resize(2);

			TArray<FString> Paths;
			for (const UE::Niagara::ParameterBindings::FParameterBindingLocation& Location : UE::Niagara::ParameterBindings::GetParameterBindingLocations(*NaniteRenderer))
			{
				Paths.Add(Location.ToDisplayString());
			}
			TestTrue("Each entry is enumerated", Paths.Contains(TEXT("PerInstanceDataBindings[0]")) && Paths.Contains(TEXT("PerInstanceDataBindings[1]")));

			auto Entry = [BindingsProperty, NaniteRenderer](int32 Index) -> FNiagaraParameterBindingInterface&
			{
				return *reinterpret_cast<FNiagaraParameterBindingInterface*>(FScriptArrayHelper(BindingsProperty, BindingsProperty->ContainerPtrToValuePtr<void>(NaniteRenderer)).GetRawPtr(Index));
			};
			auto ReadInt = [EntryProperty, &Entry](int32 Index, const TCHAR* Name)
			{
				return CastField<FIntProperty>(EntryProperty->Struct->FindPropertyByName(Name))->GetPropertyValue_InContainer(&Entry(Index));
			};
			auto ReadVariableName = [EntryProperty, &Entry](int32 Index, const TCHAR* Name)
			{
				return CastField<FStructProperty>(EntryProperty->Struct->FindPropertyByName(Name))->ContainerPtrToValuePtr<FNiagaraVariableBase>(&Entry(Index))->GetName();
			};

			const FNiagaraVariableBase Green = Variable(FNiagaraTypeDefinition::GetColorDef(), TEXT("Particles.Color.G"));
			const TArray<FNiagaraVariableBase> Candidates = UE::Niagara::ParameterBindings::GatherParameterBindingCandidates(*NaniteRenderer, Entry(1));
			TestTrue("A vector parameter is offered per component", Candidates.Contains(Green));
			TestTrue("A float parameter is offered whole", Candidates.Contains(Variable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Emitter.Scalar"))));
			TestFalse("The whole vector is not offered", Candidates.Contains(Variable(FNiagaraTypeDefinition::GetColorDef(), TEXT("Particles.Color"))));
			const FNiagaraVariableBase StaticScalar = Variable(FNiagaraTypeDefinition::GetFloatDef().ToStaticDef(), TEXT("Emitter.StaticScalar"));
			TestFalse("A static parameter is not offered, as the panel does not offer one", Candidates.Contains(StaticScalar));
			TestFalse("A static parameter is refused", UE::Niagara::AssetOperations::SetParameterBinding(*NaniteRenderer, Entry(1), StaticScalar));

			TestTrue("A component binds", UE::Niagara::AssetOperations::SetParameterBinding(*NaniteRenderer, Entry(1), Green));
			TestTrue("It reports the component as the panel shows it", Entry(1).GetAliasedParameter() == Green);
			TestEqual("It stores the vector parameter", ReadVariableName(1, TEXT("AliasedParameter")), FName(TEXT("Particles.Color")));
			TestEqual("It stores the component index", ReadInt(1, TEXT("Component")), 1);
			TestTrue("The other entry is untouched", Entry(0).GetAliasedParameter().GetName().IsNone());
			const FNiagaraVariableBase Color = Variable(FNiagaraTypeDefinition::GetColorDef(), TEXT("Particles.Color"));
			int32 VectorReported = 0;
			FNiagaraParameterReferenceWalk::ForEachReference(NaniteRenderer, [&VectorReported, &Entry, &Color](const FNiagaraParameterReference& Reference)
			{
				VectorReported += Reference.Binding == &Entry(1) && Reference.AliasedParameter == Color ? 1 : 0;
			});
			TestEqual("The reference walk reports the whole vector, as the panel lists it", VectorReported, 1);

			TestFalse("An unknown component is refused", UE::Niagara::AssetOperations::SetParameterBinding(*NaniteRenderer, Entry(1), Variable(FNiagaraTypeDefinition::GetColorDef(), TEXT("Particles.Color.Q"))));
			TestFalse("The whole vector is refused", UE::Niagara::AssetOperations::SetParameterBinding(*NaniteRenderer, Entry(1), Variable(FNiagaraTypeDefinition::GetColorDef(), TEXT("Particles.Color"))));
			TestTrue("The refusals left the binding alone", Entry(1).GetAliasedParameter() == Green);

			TestTrue("The clear succeeds", UE::Niagara::AssetOperations::ClearParameterBinding(*NaniteRenderer, Entry(1)));
			TestTrue("The component is unbound", Entry(1).GetAliasedParameter().GetName().IsNone() && ReadVariableName(1, TEXT("AliasedParameter")).IsNone());
			FNiagaraFloat Half;
			Half.Value = 0.5f;
			TestTrue("The constant is set through the owner", UE::Niagara::AssetOperations::SetParameterBindingConstant(*NaniteRenderer, Entry(1), FConstStructView::Make(Half)));
			TestTrue("And reads back", Entry(1).GetConstantValue().IsValid() && Entry(1).GetConstantValue().Get<FNiagaraFloat>().Value == 0.5f);
			TestTrue("The component binds again", UE::Niagara::AssetOperations::SetParameterBinding(*NaniteRenderer, Entry(1), Green));
			TestTrue("A bound component resets to its untyped default", UE::Niagara::AssetOperations::ResetParameterBinding(*NaniteRenderer, Entry(1)));
			TestTrue("It is unbound", Entry(1).GetAliasedParameter().GetName().IsNone());
			TestTrue("The component binds once more", UE::Niagara::AssetOperations::SetParameterBinding(*NaniteRenderer, Entry(1), Green));

			TestTrue("A float binds whole", UE::Niagara::AssetOperations::SetParameterBinding(*NaniteRenderer, Entry(1), Variable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Emitter.Scalar"))));
			TestEqual("At component zero", ReadInt(1, TEXT("Component")), 0);
			const FNiagaraVariableBase Renamed = Variable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Emitter.Renamed"));
			CastChecked<UNiagaraRendererProperties>(NaniteRenderer)->RenameVariable(Variable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Emitter.Scalar")), Renamed, EmitterBase);
			TestTrue("A renamed float reports the new name with no component suffix", Entry(1).GetAliasedParameter() == Renamed);

			const FName OldEmitterName(Source->GetUniqueEmitterName());
			TestTrue("The emitter is renamed", Source->SetUniqueEmitterName(TEXT("RenamedNaniteEmitter")));
			CastChecked<UNiagaraRendererProperties>(NaniteRenderer)->RenameEmitter(OldEmitterName, Source.Get());
			TestEqual("The binding re-resolves against the renamed emitter", ReadVariableName(1, TEXT("ResolvedParameter")), FName(TEXT("RenamedNaniteEmitter.Renamed")));

			int32 Reported = 0;
			FNiagaraParameterReferenceWalk::ForEachReference(NaniteRenderer, [&Reported, &Entry, &Renamed](const FNiagaraParameterReference& Reference)
			{
				Reported += Reference.Kind == ENiagaraParameterBindingKind::BindingInterface && Reference.Binding == &Entry(1) && Reference.Parameter.GetName().ToString().EndsWith(TEXT(".Renamed")) && Reference.AliasedParameter == Renamed ? 1 : 0;
			});
			TestEqual("The reference walk reports the per-instance binding once, with its aliased name", Reported, 1);

			CastChecked<UNiagaraRendererProperties>(NaniteRenderer)->RemoveVariable(Renamed, EmitterBase);
			TestTrue("Removing the parameter unbinds it", Entry(1).GetAliasedParameter().GetName().IsNone());

			FNiagaraFloat Constant;
			Constant.Value = 2.5f;
			TestTrue("The constant is set", Entry(1).SetConstantValue(FConstStructView::Make(Constant)));
			TestTrue("And reads back", Entry(1).GetConstantValue().IsValid() && Entry(1).GetConstantValue().Get<FNiagaraFloat>().Value == 2.5f);

			TestTrue("The reset succeeds", UE::Niagara::AssetOperations::ResetParameterBinding(*NaniteRenderer, Entry(1)));
			TestTrue("It is at its default", UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*NaniteRenderer, Entry(1)));
		});
	});

	Describe("Renderer material parameters", [this]()
	{
		It("load a value type over the float default without keeping the float's cached size", [this]()
		{
			const FNiagaraTypeDefinition Saved = FNiagaraTypeDefinition::GetColorDef();
			TArray<uint8> Bytes;
			{
				FMemoryWriter Writer(Bytes, true);
				FObjectAndNameAsStringProxyArchive Proxy(Writer, false);
				FNiagaraTypeDefinition ToSave = Saved;
				ToSave.Serialize(Proxy);
			}

			FNiagaraParameterBindingWithInlineValue Loaded;
			FNiagaraTypeDefinition LoadedType = Loaded.GetValueType();
			TestEqual("The default is a float with its size cached", LoadedType.GetSize(), 4);
			{
				FMemoryReader Reader(Bytes, true);
				FObjectAndNameAsStringProxyArchive Proxy(Reader, false);
				LoadedType.Serialize(Proxy);
			}
			TestTrue("The loaded type is the color", LoadedType == Saved);
			TestEqual("With the color's size, so a vector constant is applied whole", LoadedType.GetSize(), Saved.GetSize());
		});

		It("are bindings the asset operations can bind, set, rename, remove and reset", [this]()
		{
			using namespace UE::Niagara;

			UNiagaraSpriteRendererProperties* Sprite = NewObject<UNiagaraSpriteRendererProperties>(Source.Get(), NAME_None, RF_Transactional);
			FNiagaraRendererMaterialParameters& MaterialParameters = Sprite->MaterialParameters;
			MaterialParameters.FindOrAddParameter(FName("ScalarParameter"), FNiagaraTypeDefinition::GetFloatDef());
			MaterialParameters.FindOrAddParameter(FName("TextureParameter"), FNiagaraTypeDefinition::GetUTextureDef());
			MaterialParameters.FindOrAddParameter(FName("SwitchParameter"), FNiagaraTypeDefinition::GetBoolDef().ToStaticDef());
			FNiagaraRendererMaterialParameter& Scalar = MaterialParameters.Parameters[0];
			FNiagaraRendererMaterialParameter& Texture = MaterialParameters.Parameters[1];
			FNiagaraRendererMaterialParameter& Switch = MaterialParameters.Parameters[2];

			TArray<FString> Paths;
			for (const ParameterBindings::FParameterBindingLocation& Location : ParameterBindings::GetParameterBindingLocations(*Sprite))
			{
				Paths.Add(Location.ToDisplayString());
			}
			TestTrue("Each parameter in the nested list is enumerated", Paths.Contains(TEXT("MaterialParameters.Parameters[0]")) && Paths.Contains(TEXT("MaterialParameters.Parameters[2]")));
			TestFalse("The inner binding is not enumerated separately", Paths.ContainsByPredicate([](const FString& Path) { return Path.EndsWith(TEXT(".Binding")); }));

			const FNiagaraTypeDefinition GridType(UNiagaraDataInterfaceGrid2DCollection::StaticClass());
			const FNiagaraVariableBase EmitterScalar = Variable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Emitter.Scalar"));
			const FNiagaraVariableBase GridTexture = Variable(GridType, TEXT("Emitter.Grid.RenderTarget"));
			const FNiagaraVariableBase StaticFlag = Variable(FNiagaraTypeDefinition::GetBoolDef().ToStaticDef(), TEXT("Emitter.StaticFlag"));

			const TArray<FNiagaraVariableBase> ScalarCandidates = ParameterBindings::GatherParameterBindingCandidates(*Sprite, Scalar);
			TestTrue("A scalar offers a float", ScalarCandidates.Contains(EmitterScalar));
			TestFalse("A scalar does not offer a particle float", ScalarCandidates.Contains(Variable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Scalar"))));
			TestFalse("A scalar does not offer a position", ScalarCandidates.Contains(Variable(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Emitter.Position"))));
			TestFalse("A scalar does not offer a texture exposed by a data interface", ScalarCandidates.Contains(GridTexture));

			const TArray<FNiagaraVariableBase> TextureCandidates = ParameterBindings::GatherParameterBindingCandidates(*Sprite, Texture);
			TestTrue("A texture offers the variable a data interface exposes", TextureCandidates.Contains(GridTexture));
			TestFalse("A texture does not offer the data interface itself", TextureCandidates.Contains(Variable(GridType, TEXT("Emitter.Grid"))));
			TestTrue("A static switch offers a static bool", ParameterBindings::GatherParameterBindingCandidates(*Sprite, Switch).Contains(StaticFlag));

			TestFalse("A scalar refuses a static bool", AssetOperations::SetParameterBinding(*Sprite, Scalar, StaticFlag));
			TestFalse("A scalar refuses a static float", AssetOperations::SetParameterBinding(*Sprite, Scalar, Variable(FNiagaraTypeDefinition::GetFloatDef().ToStaticDef(), TEXT("Emitter.StaticScalar"))));
			TestFalse("A texture refuses the bare data interface", AssetOperations::SetParameterBinding(*Sprite, Texture, Variable(GridType, TEXT("Emitter.Grid"))));
			TestFalse("A texture refuses a variable the data interface does not expose", AssetOperations::SetParameterBinding(*Sprite, Texture, Variable(GridType, TEXT("Emitter.Grid.Missing"))));

			TestTrue("A scalar binds", AssetOperations::SetParameterBinding(*Sprite, Scalar, EmitterScalar));
			TestTrue("It reports the parameter", Scalar.GetAliasedParameter() == EmitterScalar);
			TestEqual("It resolves the emitter namespace", Scalar.Binding.ResolvedParameter.GetName(), FName(*(Source->GetUniqueEmitterName() + TEXT(".Scalar"))));

			const FNiagaraTypeDefinition FloatType = FNiagaraTypeDefinition::GetFloatDef();
			const FString UniqueEmitterName = Source->GetUniqueEmitterName();
			Sprite->RenameVariable(FNiagaraVariableBase(FloatType, FName(*(UniqueEmitterName + TEXT(".Scalar")))), FNiagaraVariableBase(FloatType, FName(*(UniqueEmitterName + TEXT(".RenamedScalar")))), EmitterBase);
			TestTrue("A rename reported with the emitter's unique name follows", Scalar.GetAliasedParameter() == Variable(FloatType, TEXT("Emitter.RenamedScalar")));
			Sprite->RenameVariable(Variable(FloatType, TEXT("Emitter.RenamedScalar")), EmitterScalar, EmitterBase);
			TestTrue("And renames back", Scalar.GetAliasedParameter() == EmitterScalar);
			Sprite->RenameVariable(Variable(FloatType.ToStaticDef(), TEXT("Emitter.Scalar")), Variable(FloatType.ToStaticDef(), TEXT("Emitter.StaticRenamed")), EmitterBase);
			TestTrue("A rename of a static variable of the same name leaves a non-static binding alone", Scalar.GetAliasedParameter() == EmitterScalar);

			TestTrue("A texture binds through the exposed variable", AssetOperations::SetParameterBinding(*Sprite, Texture, GridTexture));
			TestTrue("It reports the exposed variable as the panel shows it", Texture.GetAliasedParameter() == GridTexture);
			TestTrue("It stores the data interface", Texture.Binding.AliasedParameter == Variable(GridType, TEXT("Emitter.Grid")));
			TestEqual("It stores the exposed variable name", Texture.ExposedVariableName, FName("RenderTarget"));
			TestEqual("It sets texture parameters", Texture.GetMaterialParameterType(), EMaterialParameterType::Texture);

			TestTrue("A static switch binds", AssetOperations::SetParameterBinding(*Sprite, Switch, StaticFlag));
			TestEqual("It stays a static switch", Switch.GetMaterialParameterType(), EMaterialParameterType::StaticSwitch);
			Sprite->RenameVariable(Variable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Emitter.StaticFlag")), Variable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Emitter.RenamedFlag")), EmitterBase);
			TestTrue("It follows a rename reported without the static flag, keeping its static type", Switch.Binding.AliasedParameter == Variable(FNiagaraTypeDefinition::GetBoolDef().ToStaticDef(), TEXT("Emitter.RenamedFlag")));
			Switch.Binding.AliasedParameter = Variable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Emitter.StaticFlag"));
			Switch.Binding.ResolvedParameter = Switch.Binding.AliasedParameter;
			TestEqual("It stays a static switch when the bound variable lost its static flag", Switch.GetMaterialParameterType(), EMaterialParameterType::StaticSwitch);
			Switch.Binding.AliasedParameter = FNiagaraVariableBase();
			Switch.Binding.ResolvedParameter = FNiagaraVariableBase();
			FNiagaraBool True;
			True.SetValue(true);
			TestTrue("A static switch constant is set", Switch.SetConstantValue(FConstStructView::Make(True)));
			const FNiagaraRendererMaterialParameter SwitchCopy = Switch;
			TestTrue("A true static switch is identical to its copy, its bits are a NaN as a float", FNiagaraRendererMaterialParameter::StaticStruct()->CompareScriptStruct(&SwitchCopy, &Switch, PPF_None));

			int32 ScalarReported = 0;
			int32 InnerReported = 0;
			FNiagaraParameterReferenceWalk::ForEachReference(Sprite, [&](const FNiagaraParameterReference& Reference)
			{
				ScalarReported += Reference.Binding == &Scalar && Reference.Kind == ENiagaraParameterBindingKind::BindingInterface && Reference.AliasedParameter == EmitterScalar ? 1 : 0;
				InnerReported += Reference.Binding == &Scalar.Binding ? 1 : 0;
			});
			TestEqual("The reference walk reports the parameter once", ScalarReported, 1);
			TestEqual("The reference walk does not report the inner binding", InnerReported, 0);

			const FNiagaraVariableBase RenamedGrid = Variable(GridType, TEXT("Emitter.RenamedGrid"));
			Sprite->RenameVariable(Variable(GridType, TEXT("Emitter.Grid")), RenamedGrid, EmitterBase);
			TestTrue("A renamed data interface keeps the exposed variable", Texture.GetAliasedParameter() == Variable(GridType, TEXT("Emitter.RenamedGrid.RenderTarget")));

			Sprite->RemoveVariable(RenamedGrid, EmitterBase);
			TestFalse("Removing the data interface unbinds", Texture.Binding.IsBound());
			TestTrue("And clears the exposed variable", Texture.ExposedVariableName.IsNone());
			TestTrue("And returns to a texture constant", Texture.GetConstantTypeDef() == FNiagaraTypeDefinition::GetUTextureDef());

			UTexture2D* ConstantTexture = NewObject<UTexture2D>(GetTransientPackage());
			TestTrue("A texture constant is set", AssetOperations::SetParameterBindingConstantObject(*Sprite, Texture, ConstantTexture));
			TestTrue("And reads back", Texture.GetConstantObject() == ConstantTexture);
			TestFalse("An object of the wrong class is refused", AssetOperations::SetParameterBindingConstantObject(*Sprite, Texture, Sprite));
			Texture.Binding.SetValueType(FNiagaraTypeDefinition::GetUObjectDef());
			TestTrue("A texture with a generic object type takes texture constants", Texture.GetConstantTypeDef() == FNiagaraTypeDefinition::GetUTextureDef());
			TestFalse("And refuses other objects", Texture.SetConstantObject(Sprite));
			TestTrue("The texture binds again", AssetOperations::SetParameterBinding(*Sprite, Texture, GridTexture));
			TestTrue("And no longer references its constant texture", Texture.Binding.GetInlineObject() == nullptr);
			TestFalse("A scalar refuses an object constant", AssetOperations::SetParameterBindingConstantObject(*Sprite, Scalar, ConstantTexture));

			TestTrue("A scalar clears", AssetOperations::ClearParameterBinding(*Sprite, Scalar));
			FNiagaraFloat Quarter;
			Quarter.Value = 0.25f;
			TestTrue("A scalar constant is set", AssetOperations::SetParameterBindingConstant(*Sprite, Scalar, FConstStructView::Make(Quarter)));
			TestEqual("And reads back", Scalar.Binding.GetInlineValue<float>(), 0.25f);
			TestFalse("A constant away from the material default is not at default", AssetOperations::IsParameterBindingAtDefault(*Sprite, Scalar));

			TestTrue("The scalar binds over its constant", AssetOperations::SetParameterBinding(*Sprite, Scalar, EmitterScalar));
			Sprite->RemoveVariable(EmitterScalar, EmitterBase);
			TestFalse("Removing its parameter unbinds it", Scalar.Binding.IsBound());
			TestTrue("And the material's value applies again, not the constant from before it was bound", AssetOperations::IsParameterBindingAtDefault(*Sprite, Scalar));

			TestTrue("The scalar binds once more", AssetOperations::SetParameterBinding(*Sprite, Scalar, EmitterScalar));
			TestTrue("Adding a constant finds the bound entry", &MaterialParameters.FindOrAddConstant(FName("ScalarParameter"), FloatType) == &Scalar);
			TestFalse("And unbinds it so its value applies", Scalar.Binding.IsBound());

			TestTrue("The scalar resets", AssetOperations::ResetParameterBinding(*Sprite, Scalar));
			TestTrue("It is at its default", AssetOperations::IsParameterBindingAtDefault(*Sprite, Scalar));
			TestTrue("The texture resets", AssetOperations::ResetParameterBinding(*Sprite, Texture));
			TestTrue("Its object constant is cleared with no material to take a default from", Texture.GetConstantObject() == nullptr);
		});
	});

	Describe("Descriptors", [this]()
	{
		It("round trips a type exactly, keeping position and vector apart", [this]()
		{
			for (const FNiagaraTypeDefinition& TypeDefinition : { FNiagaraTypeDefinition::GetPositionDef(), FNiagaraTypeDefinition::GetVec3Def(), FNiagaraTypeDefinition::GetIntDef().ToStaticDef(), FNiagaraTypeDefinition(UNiagaraDataInterfaceGrid2DCollection::StaticClass()) })
			{
				FNiagaraTypeDefinition RoundTripped;
				FString Error;
				TestTrue(FString::Printf(TEXT("%s converts back"), *TypeDefinition.GetName()), FNiagaraApiTypeDescriptor::FromTypeDefinition(TypeDefinition).ToTypeDefinition(RoundTripped, Error));
				TestTrue(FString::Printf(TEXT("%s is unchanged"), *TypeDefinition.GetName()), RoundTripped == TypeDefinition);
			}
			TestFalse("Position and vector descriptors differ", FNiagaraApiTypeDescriptor::FromTypeDefinition(FNiagaraTypeDefinition::GetPositionDef()).ClassStructOrEnum == FNiagaraApiTypeDescriptor::FromTypeDefinition(FNiagaraTypeDefinition::GetVec3Def()).ClassStructOrEnum);
		});

		It("keeps an enum type's enum rather than its int storage", [this]()
		{
			const FNiagaraTypeDefinition EnumType(StaticEnum<ENiagaraIterationSource>());
			const FNiagaraApiTypeDescriptor Descriptor = FNiagaraApiTypeDescriptor::FromTypeDefinition(EnumType);
			TestTrue("The descriptor holds the enum", Descriptor.ClassStructOrEnum == StaticEnum<ENiagaraIterationSource>());

			FNiagaraTypeDefinition RoundTripped;
			FString Error;
			TestTrue("It converts back", Descriptor.ToTypeDefinition(RoundTripped, Error));
			TestTrue("To the same enum type", RoundTripped == EnumType);
		});

		It("refuses anything that is not a Niagara type, before constructing one", [this]()
		{
			FNiagaraTypeDefinition Unused;
			FString Error;

			TestFalse("An empty descriptor is refused", FNiagaraApiTypeDescriptor().ToTypeDefinition(Unused, Error));

			FNiagaraApiTypeDescriptor NotAType;
			NotAType.ClassStructOrEnum = GetTransientPackage();
			TestFalse("A package is refused", NotAType.ToTypeDefinition(Unused, Error));

			FNiagaraApiTypeDescriptor Unregistered;
			Unregistered.ClassStructOrEnum = FNiagaraVariableBase::StaticStruct();
			TestFalse("A struct that is not a Niagara type is refused", Unregistered.ToTypeDefinition(Unused, Error));
			TestFalse("The refusal says why", Error.IsEmpty());
		});

		It("carries a variable's name and type and nothing else", [this]()
		{
			const FNiagaraVariableBase Grid = Variable(FNiagaraTypeDefinition(UNiagaraDataInterfaceGrid2DCollection::StaticClass()), TEXT("Emitter.Grid"));
			FNiagaraVariableBase RoundTripped;
			FString Error;
			TestTrue("It converts back", FNiagaraApiVariableDescriptor::FromVariable(Grid).ToVariable(RoundTripped, Error));
			TestTrue("To the same variable", RoundTripped == Grid);
		});
	});

	Describe("Edit API subsystem", [this]()
	{
		It("composes the parameter binding area and reaches the bindings through it", [this]()
		{
			const UNiagaraEditApiSubsystem* Api = GEditor->GetEditorSubsystem<UNiagaraEditApiSubsystem>();
			if (!TestNotNull("The subsystem exists", Api) || !TestNotNull("The binding area is created", Api->ParameterBindings.Get()))
			{
				return;
			}

			const TArray<FNiagaraParameterBindingHandle> Handles = Api->ParameterBindings->GetBindings(Stage);
			TestTrue("The stage's bindings are enumerated", Handles.Contains(Handle(TEXT("NumIterations"))));
			TestFalse("A deprecated binding is not enumerated", Handles.Contains(Handle(TEXT("ElementCountXBinding"))));
			TestEqual("The bound parameter reads back through the area", Api->ParameterBindings->GetBinding(Handle(TEXT("DataInterface"))).Name, Stage->DataInterface.BoundVariable.GetName());
		});
	});

	Describe("Bindings nested in a struct array", [this]()
	{
		const FNiagaraVariableBase StaticLOD = Variable(FNiagaraTypeDefinition::GetIntDef().ToStaticDef(), TEXT("Emitter.LOD"));

		BeforeEach([this]()
		{
			Renderer = NewObject<UNiagaraMeshRendererProperties>(Source.Get(), NAME_None, RF_Transactional);
			Renderer->Meshes.SetNum(2);
		});

		AfterEach([this]()
		{
			Renderer = nullptr;
		});

		It("enumerates each element's bindings as handles and skips the deprecated one", [this]()
		{
			const UNiagaraEditApiSubsystem* Api = GEditor->GetEditorSubsystem<UNiagaraEditApiSubsystem>();
			if (!TestNotNull("The subsystem exists", Api) || !TestNotNull("The binding area is created", Api->ParameterBindings.Get()))
			{
				return;
			}
			const TArray<FNiagaraParameterBindingHandle> Handles = Api->ParameterBindings->GetBindings(Renderer);

			using NiagaraParameterBindingInterfaceTestsPrivate::MakeHandle;
			TestTrue("The first element's LOD binding is found", Handles.Contains(MakeHandle(Renderer, TEXT("Meshes[0].LODLevelBinding"))));
			TestTrue("The second element's LOD binding is found", Handles.Contains(MakeHandle(Renderer, TEXT("Meshes[1].LODLevelBinding"))));
			TestTrue("A sibling binding in the element is found", Handles.Contains(MakeHandle(Renderer, TEXT("Meshes[0].MeshParameterBinding"))));
			TestFalse("The deprecated user parameter binding is not", Handles.Contains(MakeHandle(Renderer, TEXT("Meshes[0].UserParamBinding"))));
			TestTrue("A binding on the renderer itself is still found", Handles.Contains(MakeHandle(Renderer, TEXT("MeshesBinding"))));
		});

		It("resolves only paths that stay on editable properties and end on a binding", [this]()
		{
			auto Resolves = [this](const TCHAR* PathString)
			{
				FPropertyBindingPath Path;
				UE::Niagara::ParameterBindings::FParameterBindingLocation Location;
				return Path.FromString(PathString) && UE::Niagara::ParameterBindings::ResolveParameterBindingPath(*Renderer, Path, Location);
			};
			TestTrue("An element's binding resolves", Resolves(TEXT("Meshes[1].LODLevelBinding")));
			TestTrue("A binding on the renderer resolves", Resolves(TEXT("MeshesBinding")));
			TestFalse("An index past the end does not", Resolves(TEXT("Meshes[5].LODLevelBinding")));
			TestFalse("A deprecated binding does not", Resolves(TEXT("Meshes[0].UserParamBinding")));
			TestFalse("A path ending on the element does not", Resolves(TEXT("Meshes[0]")));
			TestFalse("A path ending inside a binding does not", Resolves(TEXT("Meshes[0].LODLevelBinding.AliasedParameter")));
			TestFalse("An unknown property does not", Resolves(TEXT("Meshes[0].NotAProperty")));
		});

		It("locates a nested binding natively from the reference a caller holds", [this]()
		{
			UE::Niagara::ParameterBindings::FParameterBindingLocation Location;
			if (!TestTrue("The binding is located", UE::Niagara::ParameterBindings::FindParameterBindingLocation(*Renderer, Renderer->Meshes[1].LODLevelBinding, Location)))
			{
				return;
			}
			TestEqual("In the second element", Location.ToDisplayString(), FString(TEXT("Meshes[1].LODLevelBinding")));
			TestEqual("Under the Meshes member", Location.MemberProperty->GetFName(), FName(TEXT("Meshes")));
		});

		It("refuses a nested binding its element's EditCondition disables, and only in that element", [this, StaticLOD]()
		{
			Renderer->Meshes[0].LODMode = ENiagaraMeshLODMode::LODBias;
			Renderer->Meshes[1].LODMode = ENiagaraMeshLODMode::LODLevel;
			TestFalse("The LOD level is refused while the element uses LOD bias", UE::Niagara::AssetOperations::CanSetParameterBinding(*Renderer, Renderer->Meshes[0].LODLevelBinding, StaticLOD));
			TestFalse("The set is refused", UE::Niagara::AssetOperations::SetParameterBinding(*Renderer, Renderer->Meshes[0].LODLevelBinding, StaticLOD));
			TestTrue("The binding is left alone", Renderer->Meshes[0].LODLevelBinding.GetAliasedParameter().GetName() != StaticLOD.GetName());
			TestTrue("The other element, in LOD level mode, still accepts it", UE::Niagara::AssetOperations::SetParameterBinding(*Renderer, Renderer->Meshes[1].LODLevelBinding, StaticLOD));

			Renderer->Meshes[0].LODMode = ENiagaraMeshLODMode::LODLevel;
			TestTrue("Once the element uses LOD level the set is accepted", UE::Niagara::AssetOperations::SetParameterBinding(*Renderer, Renderer->Meshes[0].LODLevelBinding, StaticLOD));
		});

		It("sets one element without touching the other", [this, StaticLOD]()
		{
			TestTrue("The set succeeds", UE::Niagara::AssetOperations::SetParameterBinding(*Renderer, Renderer->Meshes[1].LODLevelBinding, StaticLOD));
			TestTrue("The second element is bound", Renderer->Meshes[1].LODLevelBinding.GetAliasedParameter() == StaticLOD);
			TestTrue("The first element is untouched", Renderer->Meshes[0].LODLevelBinding.GetAliasedParameter().GetName().IsNone());
		});

		It("applies the element binding's own constraints", [this]()
		{
			const UE::Niagara::ParameterBindings::FResolvedParameterBinding Resolved(*Renderer, Renderer->Meshes[0].LODLevelBinding);
			if (!TestTrue("The binding resolves", Resolved.IsValid()))
			{
				return;
			}
			TestTrue("A static emitter int is supported", Resolved.GetBinding().IsSupportedParameter(Variable(FNiagaraTypeDefinition::GetIntDef().ToStaticDef(), TEXT("Emitter.LOD")), Resolved.GetContext()));
			TestFalse("A plain int is refused, it must be static", Resolved.GetBinding().IsSupportedParameter(Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.LOD")), Resolved.GetContext()));
			TestFalse("A user parameter is refused", Resolved.GetBinding().IsSupportedParameter(Variable(FNiagaraTypeDefinition::GetIntDef().ToStaticDef(), TEXT("User.LOD")), Resolved.GetContext()));
		});

		It("refuses a binding that belongs to another owner", [this, StaticLOD]()
		{
			FNiagaraParameterBinding Stray;
			TestFalse("A stray binding is refused", UE::Niagara::AssetOperations::SetParameterBinding(*Renderer, Stray, StaticLOD));
			TestFalse("Another object's binding is refused", UE::Niagara::AssetOperations::SetParameterBinding(*Renderer, Stage->NumIterations, Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count"))));
		});

		It("resets an element binding and undoes through the transaction", [this, StaticLOD]()
		{
			UE::Niagara::AssetOperations::SetParameterBinding(*Renderer, Renderer->Meshes[0].LODLevelBinding, StaticLOD);
			TestFalse("The binding has moved off its default", UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*Renderer, Renderer->Meshes[0].LODLevelBinding));

			TestTrue("The reset succeeds", UE::Niagara::AssetOperations::ResetParameterBinding(*Renderer, Renderer->Meshes[0].LODLevelBinding));
			TestTrue("The binding is back at its default", UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*Renderer, Renderer->Meshes[0].LODLevelBinding));

			GEditor->UndoTransaction();
			TestTrue("Undo restores the bound parameter", Renderer->Meshes[0].LODLevelBinding.GetAliasedParameter() == StaticLOD);
		});
	});
}

BEGIN_DEFINE_SPEC(FNiagaraParameterBindingNotificationSpec, "Niagara.Editor.ParameterBindingInterface.Notifications",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraSystem> SystemA;
	TStrongObjectPtr<UNiagaraSystem> SystemB;
	TSharedPtr<FNiagaraSystemViewModel> ModelA;
	TSharedPtr<FNiagaraSystemViewModel> ModelB;

	static TSharedRef<FNiagaraSystemViewModel> OpenModel(UNiagaraSystem& System)
	{
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		TSharedRef<FNiagaraSystemViewModel> Model = MakeShared<FNiagaraSystemViewModel>();
		Model->Initialize(System, Options);
		Model->SetDeferModelUpdates(true);
		Model->SetDeferModelUpdates(false);
		Model->SetDeferModelUpdates(true);
		return Model;
	}

	static UNiagaraSimulationStageGeneric* FirstStage(UNiagaraSystem& System)
	{
		return NiagaraParameterBindingInterfaceTestsPrivate::FirstStage(System);
	}

	static TStrongObjectPtr<UNiagaraSystem> MakeSystemWithStage()
	{
		return NiagaraParameterBindingInterfaceTestsPrivate::MakeSystemWithStage({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count")) });
	}
END_DEFINE_SPEC(FNiagaraParameterBindingNotificationSpec)

void FNiagaraParameterBindingNotificationSpec::Define()
{
	BeforeEach([this]()
	{
		SystemA = MakeSystemWithStage();
		SystemB = MakeSystemWithStage();
		ModelA = OpenModel(*SystemA);
		ModelB = OpenModel(*SystemB);
	});

	AfterEach([this]()
	{
		for (const TSharedPtr<FNiagaraSystemViewModel>& Model : { ModelA, ModelB })
		{
			if (Model.IsValid())
			{
				Model->Cleanup();
			}
		}
		ModelA.Reset();
		ModelB.Reset();
		SystemA.Reset();
		SystemB.Reset();
	});

	It("notifies once with the edited owner, which belongs to the owning system only", [this]()
	{
		UNiagaraSimulationStageGeneric* Stage = FirstStage(*SystemA);
		if (!TestNotNull("System A has a stage", Stage))
		{
			return;
		}
		TArray<UObject*> Owners;
		const FDelegateHandle DelegateHandle = UE::Niagara::AssetOperations::OnParameterBindingChanged().AddLambda([&Owners](UObject& Owner) { Owners.Add(&Owner); });
		TestTrue("The set succeeds", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, FNiagaraVariableBase(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count"))));
		UE::Niagara::AssetOperations::OnParameterBindingChanged().Remove(DelegateHandle);

		if (TestEqual("One notification", Owners.Num(), 1))
		{
			TestTrue("It names the stage", Owners[0] == Stage);
			TestTrue("Which the owning system's view filters in", Owners[0]->GetTypedOuter<UNiagaraSystem>() == &ModelA->GetSystem());
			TestFalse("And the unrelated view filters out", Owners[0]->GetTypedOuter<UNiagaraSystem>() == &ModelB->GetSystem());
		}
	});

	It("does not notify for a refused or unchanged edit", [this]()
	{
		UNiagaraSimulationStageGeneric* Stage = FirstStage(*SystemA);
		if (!TestNotNull("System A has a stage", Stage))
		{
			return;
		}
		const FNiagaraVariableBase Count(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count"));
		UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, Count);

		int32 Broadcasts = 0;
		const FDelegateHandle DelegateHandle = UE::Niagara::AssetOperations::OnParameterBindingChanged().AddLambda([&Broadcasts](UObject&) { ++Broadcasts; });
		TestFalse("A refused set", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Emitter.Count"))));
		TestTrue("An unchanged set", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, Count));
		UE::Niagara::AssetOperations::OnParameterBindingChanged().Remove(DelegateHandle);
		TestEqual("Neither notified", Broadcasts, 0);
	});

	It("subscribes each open view once and unsubscribes it on cleanup", [this]()
	{
		TestTrue("View A is subscribed", UE::Niagara::AssetOperations::OnParameterBindingChanged().IsBoundToObject(ModelA.Get()));
		TestTrue("View B is subscribed", UE::Niagara::AssetOperations::OnParameterBindingChanged().IsBoundToObject(ModelB.Get()));

		ModelA->Cleanup();
		TestFalse("A cleaned up view is unsubscribed", UE::Niagara::AssetOperations::OnParameterBindingChanged().IsBoundToObject(ModelA.Get()));
		TestTrue("The other view stays subscribed", UE::Niagara::AssetOperations::OnParameterBindingChanged().IsBoundToObject(ModelB.Get()));
		ModelA.Reset();

		UNiagaraSimulationStageGeneric* Stage = FirstStage(*SystemA);
		if (TestNotNull("System A has a stage", Stage))
		{
			TestTrue("An edit after cleanup still succeeds", UE::Niagara::AssetOperations::SetParameterBinding(*Stage, Stage->NumIterations, FNiagaraVariableBase(FNiagaraTypeDefinition::GetIntDef(), TEXT("Emitter.Count"))));
		}
	});
}

BEGIN_DEFINE_SPEC(FNiagaraParameterBindingPanelSpec, "Niagara.Editor.ParameterBindingInterface.Panel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraSystem> System;
	TSharedPtr<FNiagaraSystemViewModel> Model;
	TSharedPtr<FNiagaraSystemToolkitParameterPanelViewModel> Panel;
	UNiagaraMeshRendererProperties* MeshRenderer = nullptr;
	UNiagaraSpriteRendererProperties* SpriteRenderer = nullptr;
	UNiagaraSimulationStageGeneric* Stage = nullptr;
	// Set per test: the spec is constructed at static init, which can run before Niagara registers its type definitions.
	FNiagaraVariableBase LOD;
	FNiagaraVariableBase Count;
	FNiagaraVariableBase Color;

	bool Bind(const TCHAR* What, UObject& Owner, FNiagaraParameterBindingInterface& Binding, const FNiagaraVariableBase& Parameter)
	{
		if (UE::Niagara::AssetOperations::SetParameterBinding(Owner, Binding, Parameter))
		{
			return true;
		}
		const UE::Niagara::ParameterBindings::FResolvedParameterBinding Resolved(Owner, Binding);
		const UNiagaraRendererProperties* Renderer = Cast<UNiagaraRendererProperties>(&Owner);
		const UNiagaraSimulationStageBase* OwnerStage = Cast<UNiagaraSimulationStageBase>(&Owner);
		const bool bHasEmitterData = Renderer != nullptr ? Renderer->GetEmitterData() != nullptr : OwnerStage != nullptr && OwnerStage->GetEmitterData() != nullptr;
		TArray<FString> CandidateNames;
		for (const FNiagaraVariableBase& Candidate : UE::Niagara::ParameterBindings::GatherParameterBindingCandidates(Owner, Binding))
		{
			CandidateNames.Add(FString::Printf(TEXT("%s (%s)"), *Candidate.GetName().ToString(), *Candidate.GetType().GetName()));
		}
		AddError(FString::Printf(TEXT("%s: %s (%s) was refused. Resolved %d, editable %d, emitter data %d, candidates [%s]"), What, *Parameter.GetName().ToString(), *Parameter.GetType().GetName(), Resolved.IsValid() ? 1 : 0, Resolved.IsValid() && Resolved.IsEditable() ? 1 : 0, bHasEmitterData ? 1 : 0, *FString::Join(CandidateNames, TEXT(", "))));
		return false;
	}

	TOptional<FNiagaraParameterPanelItem> FindItem(const FNiagaraVariableBase& Parameter) const
	{
		for (const FNiagaraParameterPanelItem& Item : Panel->GetViewedParameterItems())
		{
			if (Item.GetVariable() == Parameter)
			{
				return Item;
			}
		}
		return {};
	}

	bool RenameInPanel(const FNiagaraVariableBase& Parameter, FName NewName)
	{
		TOptional<FNiagaraParameterPanelItem> Item = FindItem(Parameter);
		if (!TestTrue(*FString::Printf(TEXT("The panel lists %s"), *Parameter.GetName().ToString()), Item.IsSet()))
		{
			return false;
		}
		FText Reason;
		if (!TestTrue(*FString::Printf(TEXT("The panel can rename %s"), *Parameter.GetName().ToString()), Panel->GetCanRenameParameterAndToolTip(*Item, FText::FromName(NewName), false, Reason)))
		{
			return false;
		}
		Panel->RenameParameter(*Item, NewName);
		return true;
	}

	bool RenameInStack(const FNiagaraVariableBase& Parameter, FName NewName)
	{
		TArray<UNiagaraStackModuleItem*> Modules;
		Model->GetEmitterHandleViewModels()[0]->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Modules, true);
		for (UNiagaraStackModuleItem* Module : Modules)
		{
			TArray<UNiagaraStackFunctionInput*> Inputs;
			Module->GetUnfilteredChildrenOfType(Inputs, true);
			for (UNiagaraStackFunctionInput* Input : Inputs)
			{
				if (Input->GetInputParameterHandle().GetName() == Parameter.GetName() && Input->SupportsRename())
				{
					Input->OnRenamed(FText::FromName(NewName));
					return true;
				}
			}
		}
		return TestTrue(*FString::Printf(TEXT("The stack has a renameable %s input"), *Parameter.GetName().ToString()), false);
	}

	bool DeleteInPanel(const FNiagaraVariableBase& Parameter)
	{
		TOptional<FNiagaraParameterPanelItem> Item = FindItem(Parameter);
		if (!TestTrue(*FString::Printf(TEXT("The panel lists %s"), *Parameter.GetName().ToString()), Item.IsSet()))
		{
			return false;
		}
		FText Reason;
		if (!TestTrue(*FString::Printf(TEXT("The panel can delete %s"), *Parameter.GetName().ToString()), Panel->GetCanDeleteParameterAndToolTip(*Item, Reason)))
		{
			return false;
		}
		Panel->DeleteParameters({ *Item });
		return true;
	}

	FString EmitterName() const
	{
		return System->GetEmitterHandle(0).GetInstance().Emitter->GetUniqueEmitterName();
	}
END_DEFINE_SPEC(FNiagaraParameterBindingPanelSpec)

void FNiagaraParameterBindingPanelSpec::Define()
{
	BeforeEach([this]()
	{
		LOD = FNiagaraVariableBase(FNiagaraTypeDefinition::GetIntDef().ToStaticDef(), FName("Emitter.TestLOD"));
		Count = FNiagaraVariableBase(FNiagaraTypeDefinition::GetIntDef(), FName("Emitter.TestCount"));
		Color = FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), FName("Particles.TestColor"));
		UNiagaraEmitter* Emitter = FNiagaraEditorTestUtilities::CreateEmptyTestEmitter();
		Emitter->bIsInheritable = false;
		TestTrue("The stack writes are added", NiagaraParameterBindingInterfaceTestsPrivate::AddWriters(*Emitter, { LOD, Count, Color }));
		UE::Niagara::AssetOperations::AddSimulationStage(FVersionedNiagaraEmitter(Emitter, Emitter->GetExposedVersion().VersionGuid), UNiagaraSimulationStageGeneric::StaticClass(), INDEX_NONE, false);
		Emitter->AddRenderer(NewObject<UNiagaraMeshRendererProperties>(Emitter, NAME_None, RF_Transactional), Emitter->GetExposedVersion().VersionGuid);
		Emitter->AddRenderer(NewObject<UNiagaraSpriteRendererProperties>(Emitter, NAME_None, RF_Transactional), Emitter->GetExposedVersion().VersionGuid);
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter));

		FVersionedNiagaraEmitterData* EmitterData = System->GetEmitterHandle(0).GetEmitterData();
		for (UNiagaraRendererProperties* Renderer : EmitterData->GetRenderers())
		{
			MeshRenderer = MeshRenderer != nullptr ? MeshRenderer : Cast<UNiagaraMeshRendererProperties>(Renderer);
			SpriteRenderer = SpriteRenderer != nullptr ? SpriteRenderer : Cast<UNiagaraSpriteRendererProperties>(Renderer);
		}
		Stage = NiagaraParameterBindingInterfaceTestsPrivate::FirstStage(*System);
		if (!TestNotNull("The mesh renderer is copied", MeshRenderer) || !TestNotNull("The sprite renderer is copied", SpriteRenderer) || !TestNotNull("The stage is copied", Stage))
		{
			return;
		}
		MeshRenderer->Meshes.SetNum(1);
		Bind(TEXT("The LOD binds"), *MeshRenderer, MeshRenderer->Meshes[0].LODLevelBinding, LOD);
		Bind(TEXT("The colour binds"), *SpriteRenderer, SpriteRenderer->ColorBinding, Color);
		Bind(TEXT("The iteration count binds"), *Stage, Stage->NumIterations, Count);

		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		Model = MakeShared<FNiagaraSystemViewModel>();
		Model->Initialize(*System, Options);
		Panel = MakeShared<FNiagaraSystemToolkitParameterPanelViewModel>(Model.ToSharedRef());
		Panel->Init({});
		Model->GetSelectionViewModel()->UpdateSelectedEntries({ Model->GetEmitterHandleViewModels()[0]->GetEmitterStackViewModel()->GetRootEntry() }, {}, true);
	});

	AfterEach([this]()
	{
		if (System.IsValid())
		{
			System->KillAllActiveCompilations();
		}
		if (Panel.IsValid())
		{
			Panel->Cleanup();
		}
		if (Model.IsValid())
		{
			Model->Cleanup();
		}
		Panel.Reset();
		Model.Reset();
		MeshRenderer = nullptr;
		SpriteRenderer = nullptr;
		Stage = nullptr;
		System.Reset();
	});

	It("follows a panel rename of a stack-written parameter on renderer and stage bindings, through undo and redo", [this]()
	{
		if (!RenameInPanel(LOD, FName("Emitter.RenamedLOD")) || !RenameInPanel(Count, FName("Emitter.RenamedCount")) || !RenameInPanel(Color, FName("Particles.RenamedColor")))
		{
			return;
		}
		TestEqual("The LOD binding follows", MeshRenderer->Meshes[0].LODLevelBinding.GetAliasedParameter().GetName(), FName("Emitter.RenamedLOD"));
		TestEqual("It resolves against the emitter", MeshRenderer->Meshes[0].LODLevelBinding.GetResolvedParameter().GetName(), FName(*(EmitterName() + TEXT(".RenamedLOD"))));
		TestEqual("The stage binding follows", Stage->NumIterations.GetAliasedParameter().GetName(), FName("Emitter.RenamedCount"));
		TestEqual("The colour binding follows", SpriteRenderer->ColorBinding.GetParamMapBindableVariable().GetName(), FName("Particles.RenamedColor"));

		System->WaitForCompilationComplete(false, false);
		TestTrue("Undo succeeds", GEditor->UndoTransaction());
		TestEqual("Undo restores the colour binding", SpriteRenderer->ColorBinding.GetParamMapBindableVariable().GetName(), Color.GetName());
		TestTrue("Redo succeeds", GEditor->RedoTransaction());
		TestEqual("Redo renames the colour binding again", SpriteRenderer->ColorBinding.GetParamMapBindableVariable().GetName(), FName("Particles.RenamedColor"));
	});

	It("follows a stack rename of a set parameters input on renderer and stage bindings", [this]()
	{
		if (!RenameInStack(Count, FName("Emitter.StackRenamedCount")) || !RenameInStack(Color, FName("Particles.StackRenamedColor")))
		{
			return;
		}
		TestEqual("The stage binding follows", Stage->NumIterations.GetAliasedParameter().GetName(), FName("Emitter.StackRenamedCount"));
		TestEqual("The colour binding follows", SpriteRenderer->ColorBinding.GetParamMapBindableVariable().GetName(), FName("Particles.StackRenamedColor"));
	});

	It("keeps bindings on a parameter a library module still writes after a stack rename", [this]()
	{
		const FNiagaraVariableBase LibraryColor(FNiagaraTypeDefinition::GetColorDef(), FName("Particles.Color"));
		UNiagaraScript* ColorModule = LoadObject<UNiagaraScript>(nullptr, TEXT("/Niagara/Modules/Update/Color/Color.Color"));
		FVersionedNiagaraEmitter Instance = System->GetEmitterHandle(0).GetInstance();
		const UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Instance.GetEmitterData()->GraphSource);
		UNiagaraNodeOutput* Output = Source->NodeGraph->FindOutputNode(ENiagaraScriptUsage::ParticleUpdateScript);
		if (!TestNotNull("The Color module loads", ColorModule) || !TestNotNull("The emitter has a particle update output", Output) || !TestNotNull("The Color module is added", FNiagaraStackGraphUtilities::AddScriptModuleToStack(ColorModule, *Output)))
		{
			return;
		}
		if (!TestTrue("A set parameters module also writes the colour", NiagaraParameterBindingInterfaceTestsPrivate::AddWriters(*Instance.Emitter, { LibraryColor })) || !TestTrue("The colour binds", UE::Niagara::AssetOperations::SetParameterBinding(*SpriteRenderer, SpriteRenderer->ColorBinding, LibraryColor)))
		{
			return;
		}
		Model->GetEmitterHandleViewModels()[0]->GetEmitterStackViewModel()->GetRootEntry()->RefreshChildren();
		if (!RenameInStack(LibraryColor, FName("Particles.StackRenamedColor")))
		{
			return;
		}
		TestTrue("The set parameters input is renamed", Model->GetGraphParameterReferences(FNiagaraVariable(LibraryColor.GetType(), FName("Particles.StackRenamedColor")), ENiagaraGetGraphParameterReferencesMode::AllGraphs).Num() > 0);
		TestEqual("The colour binding stays on the library module's write", SpriteRenderer->ColorBinding.GetParamMapBindableVariable().GetName(), LibraryColor.GetName());
	});

	It("renames a panel-owned parameter when its set parameters input is renamed in the stack", [this]()
	{
		UNiagaraEditorParametersAdapter* Adapter = Model->GetEditorOnlyParametersAdapter();
		UNiagaraScriptVariable* ScriptVariable = NewObject<UNiagaraScriptVariable>(Adapter, NAME_None, RF_Transactional);
		ScriptVariable->Init(FNiagaraVariable(Color), FNiagaraVariableMetaData());
		Adapter->GetParameters().Add(ScriptVariable);
		Panel->Refresh();
		if (!TestTrue("The panel lists the parameter", FindItem(Color).IsSet()) || !RenameInStack(Color, FName("Particles.StackRenamedColor")))
		{
			return;
		}
		TestEqual("The panel-owned parameter follows", ScriptVariable->Variable.GetName(), FName("Particles.StackRenamedColor"));
		TestFalse("The panel no longer lists the old name", FindItem(Color).IsSet());
	});

	It("re-resolves Emitter namespace bindings when the emitter is renamed from its handle", [this]()
	{
		Model->GetEmitterHandleViewModels()[0]->SetName(FName("PanelRenamedEmitter"));
		TestEqual("The emitter is renamed", EmitterName(), FString(TEXT("PanelRenamedEmitter")));
		TestEqual("The LOD keeps its aliased name", MeshRenderer->Meshes[0].LODLevelBinding.GetAliasedParameter().GetName(), LOD.GetName());
		TestEqual("The LOD resolves against the new name", MeshRenderer->Meshes[0].LODLevelBinding.GetResolvedParameter().GetName(), FName("PanelRenamedEmitter.TestLOD"));
		TestEqual("The stage binding resolves against the new name", Stage->NumIterations.GetResolvedParameter().GetName(), FName("PanelRenamedEmitter.TestCount"));
	});

	It("resets renderer and stage bindings when a stack-written parameter is deleted from the panel", [this]()
	{
		if (!DeleteInPanel(LOD) || !DeleteInPanel(Count) || !DeleteInPanel(Color))
		{
			return;
		}
		TestTrue("The LOD binding is back at its default", MeshRenderer->Meshes[0].LODLevelBinding.IsSetToDefault());
		TestTrue("The stage binding is unbound", Stage->NumIterations.GetAliasedParameter().GetName().IsNone());
		TestTrue("The colour binding is back at its default", UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*SpriteRenderer, SpriteRenderer->ColorBinding));
	});

	It("drops component renderer property bindings when their parameter is deleted from the panel", [this]()
	{
		FVersionedNiagaraEmitter Instance = System->GetEmitterHandle(0).GetInstance();
		UNiagaraComponentRendererProperties* ComponentRenderer = NewObject<UNiagaraComponentRendererProperties>(Instance.Emitter, NAME_None, RF_Transactional);
		Instance.Emitter->AddRenderer(ComponentRenderer, Instance.Version);
		FNiagaraComponentPropertyBinding ColorProperty;
		ColorProperty.AttributeBinding.Setup(FNiagaraVariable(Color), FNiagaraVariable(Color));
		ColorProperty.PropertyName = FName("TestColor");
		ComponentRenderer->PropertyBindings.Add(ColorProperty);
		FNiagaraComponentPropertyBinding UnrelatedProperty;
		UnrelatedProperty.AttributeBinding.Setup(FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), FName("Particles.Unrelated")), FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), FName("Particles.Unrelated")));
		UnrelatedProperty.PropertyName = FName("Unrelated");
		ComponentRenderer->PropertyBindings.Add(UnrelatedProperty);
		if (!DeleteInPanel(Color))
		{
			return;
		}
		if (TestEqual("Only the unrelated property binding is left", ComponentRenderer->PropertyBindings.Num(), 1))
		{
			TestEqual("It is the unrelated one", ComponentRenderer->PropertyBindings[0].PropertyName, FName("Unrelated"));
		}
	});

	It("follows a stack rename on component renderer property bindings", [this]()
	{
		FVersionedNiagaraEmitter Instance = System->GetEmitterHandle(0).GetInstance();
		UNiagaraComponentRendererProperties* ComponentRenderer = NewObject<UNiagaraComponentRendererProperties>(Instance.Emitter, NAME_None, RF_Transactional);
		Instance.Emitter->AddRenderer(ComponentRenderer, Instance.Version);
		FNiagaraComponentPropertyBinding ColorProperty;
		ColorProperty.AttributeBinding.Setup(FNiagaraVariable(Color), FNiagaraVariable(Color));
		ColorProperty.PropertyName = FName("TestColor");
		ComponentRenderer->PropertyBindings.Add(ColorProperty);
		if (!RenameInStack(Color, FName("Particles.StackRenamedColor")))
		{
			return;
		}
		if (TestEqual("The property binding is kept", ComponentRenderer->PropertyBindings.Num(), 1))
		{
			TestEqual("The property binding follows", ComponentRenderer->PropertyBindings[0].AttributeBinding.GetParamMapBindableVariable().GetName(), FName("Particles.StackRenamedColor"));
		}
	});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraParameterBindingSiblingCandidatesTest, "Niagara.Editor.ParameterBindingInterface.SiblingCandidates", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraParameterBindingSiblingCandidatesTest::RunTest(const FString& Parameters)
{
	const FNiagaraVariableBase SiblingCount(FNiagaraTypeDefinition::GetIntDef(), FName("Emitter.SiblingOnly"));
	const FNiagaraVariableBase SiblingColor(FNiagaraTypeDefinition::GetColorDef(), FName("Particles.SiblingColor"));
	TStrongObjectPtr<UNiagaraEmitter> Source(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
	Source->bIsInheritable = false;
	UE::Niagara::AssetOperations::AddSimulationStage(FVersionedNiagaraEmitter(Source.Get(), Source->GetExposedVersion().VersionGuid), UNiagaraSimulationStageGeneric::StaticClass(), INDEX_NONE, false);
	Source->AddRenderer(NewObject<UNiagaraSpriteRendererProperties>(Source.Get(), NAME_None, RF_Transactional), Source->GetExposedVersion().VersionGuid);
	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Source.Get()));
	FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Source, Source->GetExposedVersion().VersionGuid);
	ON_SCOPE_EXIT
	{
		System->KillAllActiveCompilations();
	};
	if (!TestEqual(TEXT("The system has two emitters"), System->GetNumEmitters(), 2))
	{
		return false;
	}

	UNiagaraEmitter* Sibling = System->GetEmitterHandle(1).GetInstance().Emitter;
	if (!TestTrue(TEXT("Only the sibling writes the parameters"), NiagaraParameterBindingInterfaceTestsPrivate::AddWriters(*Sibling, { SiblingCount, SiblingColor })))
	{
		return false;
	}

	const FVersionedNiagaraEmitterData* EmitterData = System->GetEmitterHandle(0).GetEmitterData();
	UNiagaraSimulationStageGeneric* Stage = NiagaraParameterBindingInterfaceTestsPrivate::FirstStage(*System);
	UNiagaraSpriteRendererProperties* Sprite = EmitterData->GetRenderers().Num() > 0 ? Cast<UNiagaraSpriteRendererProperties>(EmitterData->GetRenderers()[0]) : nullptr;
	if (!TestNotNull(TEXT("The first emitter has a stage"), Stage) || !TestNotNull(TEXT("And a sprite renderer"), Sprite))
	{
		return false;
	}
	TestFalse(TEXT("The stage is not offered the sibling's emitter parameter"), UE::Niagara::ParameterBindings::GatherParameterBindingCandidates(*Stage, Stage->NumIterations).ContainsByPredicate([&SiblingCount](const FNiagaraVariableBase& Candidate) { return Candidate.GetName() == SiblingCount.GetName(); }));
	TestFalse(TEXT("The sprite is not offered the sibling's particle attribute"), UE::Niagara::ParameterBindings::GatherParameterBindingCandidates(*Sprite, Sprite->ColorBinding).ContainsByPredicate([&SiblingColor](const FNiagaraVariableBase& Candidate) { return Candidate.GetName() == SiblingColor.GetName(); }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraParameterBindingUnusedCleanupScopeTest, "Niagara.Editor.ParameterBindingInterface.UnusedCleanupScope", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraParameterBindingUnusedCleanupScopeTest::RunTest(const FString& Parameters)
{
	const FNiagaraVariableBase Color(FNiagaraTypeDefinition::GetColorDef(), FName("Particles.CleanupColor"));
	TStrongObjectPtr<UNiagaraEmitter> Source(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
	Source->bIsInheritable = false;
	if (!TestTrue(TEXT("The source writes the colour"), NiagaraParameterBindingInterfaceTestsPrivate::AddWriters(*Source, { Color })))
	{
		return false;
	}
	Source->AddRenderer(NewObject<UNiagaraSpriteRendererProperties>(Source.Get(), NAME_None, RF_Transactional), Source->GetExposedVersion().VersionGuid);
	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Source.Get()));
	FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Source, Source->GetExposedVersion().VersionGuid);
	ON_SCOPE_EXIT
	{
		System->KillAllActiveCompilations();
	};
	if (!TestEqual(TEXT("The system has two emitters"), System->GetNumEmitters(), 2))
	{
		return false;
	}

	FVersionedNiagaraEmitter Used = System->GetEmitterHandle(1).GetInstance();
	UNiagaraSpriteRendererProperties* Sprite = Used.GetEmitterData()->GetRenderers().Num() > 0 ? Cast<UNiagaraSpriteRendererProperties>(Used.GetEmitterData()->GetRenderers()[0]) : nullptr;
	if (!TestNotNull(TEXT("The second emitter has a sprite renderer"), Sprite) || !TestTrue(TEXT("Its sprite binds the colour"), UE::Niagara::AssetOperations::SetParameterBinding(*Sprite, Sprite->ColorBinding, Color)))
	{
		return false;
	}
	UNiagaraComponentRendererProperties* ComponentRenderer = NewObject<UNiagaraComponentRendererProperties>(Used.Emitter, NAME_None, RF_Transactional);
	Used.Emitter->AddRenderer(ComponentRenderer, Used.Version);
	FNiagaraComponentPropertyBinding ColorProperty;
	ColorProperty.AttributeBinding.Setup(FNiagaraVariable(Color), FNiagaraVariable(Color));
	ColorProperty.PropertyName = FName("TestColor");
	ComponentRenderer->PropertyBindings.Add(ColorProperty);

	const FName UnusedEmitterName(System->GetEmitterHandle(0).GetUniqueInstanceName());
	const FNiagaraUnusedParameterAnalysis Analysis = FNiagaraUnusedParameterCleanup::Analyze(*System, ENiagaraParameterCleanupScope::ParticleParameters);
	const FNiagaraParameterUsage* Unused = Analysis.Usages.FindByPredicate([&Color, UnusedEmitterName](const FNiagaraParameterUsage& Usage) { return Usage.Parameter == Color && Usage.OwningEmitterName == UnusedEmitterName && Usage.Verdict == ENiagaraParameterUsageVerdict::Unused; });
	if (!TestNotNull(TEXT("The first emitter's colour is unused"), Unused))
	{
		return false;
	}
	TestEqual(TEXT("It is removed"), FNiagaraUnusedParameterCleanup::Remove(*System, { *Unused }).Num(), 1);
	TestEqual(TEXT("The other emitter keeps its sprite binding"), Sprite->ColorBinding.GetParamMapBindableVariable().GetName(), Color.GetName());
	TestEqual(TEXT("The other emitter keeps its component property binding"), ComponentRenderer->PropertyBindings.Num(), 1);
	return true;
}

#endif