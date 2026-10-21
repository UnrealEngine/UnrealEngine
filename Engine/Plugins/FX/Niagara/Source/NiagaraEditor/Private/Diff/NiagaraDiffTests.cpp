// Copyright Epic Games, Inc. All Rights Reserved.

#include "Diff/NiagaraDiffTests.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetToolsModule.h"
#include "Diff/NiagaraDiffAssetLoading.h"
#include "Diff/NiagaraDiffLibrary.h"
#include "Diff/NiagaraDiffStackFocus.h"
#include "Diff/NiagaraDiffUtilities.h"
#include "Diff/NiagaraSystemDiffer.h"
#include "Diff/SNiagaraSystemDiffStackPane.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_Niagara.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/ISlateNullRendererModule.h"
#include "IAssetTools.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "NiagaraComponentRendererProperties.h"
#include "NiagaraDataInterface.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraMergeable.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraRibbonRendererProperties.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "NiagaraUserRedirectionParameterStore.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/NiagaraStatelessModule.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackClipboardUtilities.h"
#include "ViewModels/Stack/NiagaraStackFunctionInput.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackItem.h"
#include "ViewModels/Stack/NiagaraStackItemGroup.h"
#include "ViewModels/Stack/NiagaraStackModuleItem.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

namespace NiagaraDiffTestsPrivate
{
	using namespace UE::Niagara::Diff;

	struct FMutationContext
	{
		UNiagaraSystem& System;
		TArray<FString> ExpectedPatterns;
		FString SkipReason;
	};

	struct FMutationCase
	{
		const TCHAR* Name;
		void (*Mutate)(FMutationContext& Context);

		/** Applied to both copies before Mutate, for content the template doesn't have. */
		void (*Prepare)(UNiagaraSystem& System) = nullptr;
	};

	struct FStackModules
	{
		UNiagaraScript* Script = nullptr;
		TArray<UNiagaraNodeFunctionCall*> Modules;
	};

	FNiagaraEmitterHandle* FindStandardEmitterHandle(UNiagaraSystem& System)
	{
		for (FNiagaraEmitterHandle& Handle : System.GetEmitterHandles())
		{
			if (Handle.GetEmitterMode() == ENiagaraEmitterMode::Standard && Handle.GetEmitterData() != nullptr)
			{
				return &Handle;
			}
		}
		return nullptr;
	}

	FStackModules GetStackModules(const FNiagaraEmitterHandle& Handle, ENiagaraScriptUsage Usage)
	{
		FStackModules Result;
		FVersionedNiagaraEmitterData* EmitterData = Handle.GetEmitterData();
		Result.Script = EmitterData->GetScript(Usage, FGuid());
		UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(EmitterData->GraphSource);
		UNiagaraNodeOutput* OutputNode = Source ? Source->NodeGraph->FindEquivalentOutputNode(Usage, FGuid()) : nullptr;
		if (OutputNode != nullptr)
		{
			FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*OutputNode, Result.Modules);
		}
		return Result;
	}

	FString GetModuleLabel(const UNiagaraNodeFunctionCall& Node)
	{
		return Node.GetNodeTitle(ENodeTitleType::ListView).ToString().Replace(TEXT("\n"), TEXT(" "));
	}

	FString GetPropertyDisplayName(const UStruct* Struct, const TCHAR* PropertyName)
	{
		return FindFProperty<FProperty>(Struct, PropertyName)->GetDisplayNameText().ToString();
	}

	FString GetEmitterName(const FNiagaraEmitterHandle& Handle)
	{
		return Handle.GetName().ToString();
	}

	bool RequireStandardEmitter(FMutationContext& Context, FNiagaraEmitterHandle*& OutHandle)
	{
		OutHandle = FindStandardEmitterHandle(Context.System);
		if (OutHandle == nullptr)
		{
			Context.SkipReason = TEXT("no standard emitter");
		}
		return OutHandle != nullptr;
	}

	bool RequireStatelessEmitter(FMutationContext& Context, FNiagaraEmitterHandle*& OutHandle)
	{
		OutHandle = Context.System.GetEmitterHandles().FindByPredicate([](const FNiagaraEmitterHandle& Handle) { return Handle.GetEmitterMode() == ENiagaraEmitterMode::Stateless && Handle.GetStatelessEmitter() != nullptr; });
		if (OutHandle == nullptr)
		{
			Context.SkipReason = TEXT("no stateless emitter");
		}
		return OutHandle != nullptr;
	}

	UNiagaraGraph* GetEmitterGraph(const FNiagaraEmitterHandle& Handle)
	{
		UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Handle.GetEmitterData()->GraphSource);
		return Source ? Source->NodeGraph : nullptr;
	}

	/** Changes the first simple editable property of an object and returns its display name. */
	FString MutateFirstSimpleProperty(UObject& Object, const UClass* StopAtClass)
	{
		for (TFieldIterator<FProperty> PropertyIt(Object.GetClass()); PropertyIt; ++PropertyIt)
		{
			FProperty* Property = *PropertyIt;
			if (!Property->HasAnyPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(CPF_Transient) || Property->GetOwnerClass() == StopAtClass)
			{
				continue;
			}
			if (FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
			{
				BoolProperty->SetPropertyValue_InContainer(&Object, !BoolProperty->GetPropertyValue_InContainer(&Object));
				return Property->GetDisplayNameText().ToString();
			}
			if (FIntProperty* IntProperty = CastField<FIntProperty>(Property))
			{
				IntProperty->SetPropertyValue_InContainer(&Object, IntProperty->GetPropertyValue_InContainer(&Object) + 1);
				return Property->GetDisplayNameText().ToString();
			}
			if (FFloatProperty* FloatProperty = CastField<FFloatProperty>(Property))
			{
				FloatProperty->SetPropertyValue_InContainer(&Object, FloatProperty->GetPropertyValue_InContainer(&Object) + 1.0f);
				return Property->GetDisplayNameText().ToString();
			}
		}
		return FString();
	}

	/** Bumps the first float local value of a function call node, returning the input name. */
	/** Bumps a float local value of a function call node, skipping the first NumToSkip candidates, and returns the input name. */
	FString MutateLocalFloatInput(UNiagaraNodeFunctionCall& Node, UNiagaraScript& OwningScript, const FVersionedNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, int32 NumToSkip = 0)
	{
		TArray<FNiagaraVariable> Inputs;
		FNiagaraStackGraphUtilities::GetStackFunctionInputs(Node, Inputs, FCompileConstantResolver(Emitter, Usage), FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly);
		for (const FNiagaraVariable& Input : Inputs)
		{
			if (Input.GetType() != FNiagaraTypeDefinition::GetFloatDef())
			{
				continue;
			}

			const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), &Node);
			UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(Node, AliasedHandle);
			const FNiagaraVariable RapidIterationParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Emitter.Emitter->GetUniqueEmitterName(), Usage, AliasedHandle.GetParameterHandleString(), Input.GetType());
			const uint8* Data = OverridePin == nullptr ? OwningScript.RapidIterationParameters.GetParameterData(RapidIterationParameter) : nullptr;
			const bool bIsLocalPinValue = OverridePin != nullptr && OverridePin->LinkedTo.IsEmpty();
			if (Data == nullptr && !bIsLocalPinValue)
			{
				continue;
			}
			if (NumToSkip-- > 0)
			{
				continue;
			}

			if (bIsLocalPinValue)
			{
				OverridePin->DefaultValue = FString::SanitizeFloat(FCString::Atof(*OverridePin->DefaultValue) + 1.5f);
			}
			else
			{
				const float NewValue = *reinterpret_cast<const float*>(Data) + 1.5f;
				OwningScript.RapidIterationParameters.SetParameterData(reinterpret_cast<const uint8*>(&NewValue), RapidIterationParameter);
			}
			return FNiagaraParameterHandle(Input.GetName()).GetName().ToString();
		}
		return FString();
	}

	// Prepared content is created separately in both copies, so it shares the ids a real revision of one asset would have.
	const FGuid BoolSetParametersNodeGuid(0x4E494147, 0x41524144, 0x49464654, 0x45535434);
	const FName DataInterfaceUserParameterName("User.DiffGroup.DiffCurve");
	const FGuid PreparedRendererMergeId(0x4E494147, 0x41524144, 0x49464654, 0x45535435);
	const FGuid SetParametersNodeGuid(0x4E494147, 0x41524144, 0x49464654, 0x45535431);
	const FGuid SimulationStageNodeGuid(0x4E494147, 0x41524144, 0x49464654, 0x45535432);
	const FGuid SimulationStageUsageId(0x4E494147, 0x41524144, 0x49464654, 0x45535433);

	void AddSetParametersModule(UNiagaraNodeOutput& OutputNode, UNiagaraScript& Script, const FVersionedNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, const FGuid& NodeGuid)
	{
		const TArray<FNiagaraVariable> Targets = { FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), FName("Particles.DiffTestA")), FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), FName("Particles.DiffTestB")) };
		UNiagaraNodeAssignment* AssignmentNode = FNiagaraStackGraphUtilities::AddParameterModuleToStack(Targets, OutputNode, 0, { TEXT("1.0"), TEXT("2.0") });
		if (AssignmentNode == nullptr)
		{
			return;
		}
		AssignmentNode->NodeGuid = NodeGuid;

		// Rapid iteration values are only created when the stack is next compiled, so seed them the way the editor would.
		TArray<FNiagaraVariable> Inputs;
		FNiagaraStackGraphUtilities::GetStackFunctionInputs(*AssignmentNode, Inputs, FCompileConstantResolver(Emitter, Usage), FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly);
		float SeedValue = 1.0f;
		for (const FNiagaraVariable& Input : Inputs)
		{
			const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), AssignmentNode);
			FNiagaraVariable RapidIterationParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Emitter.Emitter->GetUniqueEmitterName(), Usage, AliasedHandle.GetParameterHandleString(), Input.GetType());
			Script.RapidIterationParameters.SetParameterData(reinterpret_cast<const uint8*>(&SeedValue), RapidIterationParameter, true);
			SeedValue += 1.0f;
		}
	}

	void PrepareSetParametersModule(UNiagaraSystem& System)
	{
		FNiagaraEmitterHandle* Handle = FindStandardEmitterHandle(System);
		UNiagaraScriptSource* Source = Handle ? Cast<UNiagaraScriptSource>(Handle->GetEmitterData()->GraphSource) : nullptr;
		UNiagaraNodeOutput* OutputNode = Source ? Source->NodeGraph->FindEquivalentOutputNode(ENiagaraScriptUsage::ParticleUpdateScript, FGuid()) : nullptr;
		UNiagaraScript* Script = Handle ? Handle->GetEmitterData()->GetScript(ENiagaraScriptUsage::ParticleUpdateScript, FGuid()) : nullptr;
		if (OutputNode != nullptr && Script != nullptr)
		{
			AddSetParametersModule(*OutputNode, *Script, Handle->GetInstance(), ENiagaraScriptUsage::ParticleUpdateScript, SetParametersNodeGuid);
		}
	}

	void PrepareSimulationStageModule(UNiagaraSystem& System)
	{
		FNiagaraEmitterHandle* Handle = FindStandardEmitterHandle(System);
		UNiagaraScriptSource* Source = Handle ? Cast<UNiagaraScriptSource>(Handle->GetEmitterData()->GraphSource) : nullptr;
		if (Source == nullptr)
		{
			return;
		}

		const FVersionedNiagaraEmitter Emitter = Handle->GetInstance();
		UNiagaraSimulationStageBase* Stage = NewObject<UNiagaraSimulationStageGeneric>(Emitter.Emitter, NAME_None, RF_Transactional);
		Stage->Script = NewObject<UNiagaraScript>(Stage, MakeUniqueObjectName(Stage, UNiagaraScript::StaticClass(), "SimulationStage"), RF_Transactional);
		Stage->Script->SetUsage(ENiagaraScriptUsage::ParticleSimulationStageScript);
		Stage->Script->SetUsageId(SimulationStageUsageId);
		Stage->Script->SetLatestSource(Source);
		Emitter.Emitter->AddSimulationStage(Stage, Emitter.Version);
		FNiagaraStackGraphUtilities::ResetGraphForOutput(*Source->NodeGraph, ENiagaraScriptUsage::ParticleSimulationStageScript, SimulationStageUsageId);

		UNiagaraNodeOutput* OutputNode = Source->NodeGraph->FindEquivalentOutputNode(ENiagaraScriptUsage::ParticleSimulationStageScript, SimulationStageUsageId);
		if (OutputNode != nullptr)
		{
			AddSetParametersModule(*OutputNode, *Stage->Script, Emitter, ENiagaraScriptUsage::ParticleSimulationStageScript, SimulationStageNodeGuid);
		}
	}

	struct FUnitTestReporter
	{
		explicit FUnitTestReporter(int32& InNumFailed) : NumFailed(InNumFailed) {}

		void operator()(const TCHAR* CaseName, bool bPassed, const FString& Details) const
		{
			if (bPassed)
			{
				UE_LOGF(LogNiagaraEditor, Display, "[PASS] %ls", CaseName);
				return;
			}
			UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: %ls", CaseName, *Details);
			++NumFailed;
		}

		int32& NumFailed;
	};

	void AddPreparedRenderer(UNiagaraSystem& System, UClass* RendererClass)
	{
		FNiagaraEmitterHandle* Handle = FindStandardEmitterHandle(System);
		if (Handle == nullptr)
		{
			return;
		}
		const FVersionedNiagaraEmitter Emitter = Handle->GetInstance();
		UNiagaraRendererProperties* Renderer = NewObject<UNiagaraRendererProperties>(Emitter.Emitter, RendererClass, NAME_None, RF_Transactional);

		// The merge id has no setter, and the stack panes find renderers by it.
		static const FStructProperty* MergeIdProperty = FindFProperty<FStructProperty>(UNiagaraMergeable::StaticClass(), FName("MergeId"));
		*MergeIdProperty->ContainerPtrToValuePtr<FGuid>(Renderer) = PreparedRendererMergeId;

		if (UNiagaraMeshRendererProperties* MeshRenderer = Cast<UNiagaraMeshRendererProperties>(Renderer))
		{
			if (MeshRenderer->Meshes.IsEmpty())
			{
				MeshRenderer->Meshes.AddDefaulted();
			}
		}
		Emitter.Emitter->AddRenderer(Renderer, Emitter.Version);
	}

	void PrepareRibbonRenderer(UNiagaraSystem& System)
	{
		AddPreparedRenderer(System, UNiagaraRibbonRendererProperties::StaticClass());
	}

	void PrepareComponentRenderer(UNiagaraSystem& System)
	{
		AddPreparedRenderer(System, UNiagaraComponentRendererProperties::StaticClass());
	}

	void PrepareMeshRenderer(UNiagaraSystem& System)
	{
		AddPreparedRenderer(System, UNiagaraMeshRendererProperties::StaticClass());
	}

	UNiagaraRendererProperties* FindPreparedRenderer(const FNiagaraEmitterHandle& Handle)
	{
		for (UNiagaraRendererProperties* Renderer : Handle.GetEmitterData()->GetRenderers())
		{
			if (Renderer != nullptr && Renderer->GetMergeId() == PreparedRendererMergeId)
			{
				return Renderer;
			}
		}
		return nullptr;
	}

	void PrepareBoolSetParametersModule(UNiagaraSystem& System)
	{
		FNiagaraEmitterHandle* Handle = FindStandardEmitterHandle(System);
		UNiagaraScriptSource* Source = Handle ? Cast<UNiagaraScriptSource>(Handle->GetEmitterData()->GraphSource) : nullptr;
		UNiagaraNodeOutput* OutputNode = Source ? Source->NodeGraph->FindEquivalentOutputNode(ENiagaraScriptUsage::ParticleUpdateScript, FGuid()) : nullptr;
		if (OutputNode == nullptr)
		{
			return;
		}
		// Bools aren't rapid iteration parameters, so their default lives on the Set Parameters node itself.
		const TArray<FNiagaraVariable> Targets = { FNiagaraVariable(FNiagaraTypeDefinition::GetBoolDef(), FName("Particles.DiffTestBool")) };
		if (UNiagaraNodeAssignment* AssignmentNode = FNiagaraStackGraphUtilities::AddParameterModuleToStack(Targets, *OutputNode, 0, { TEXT("false") }))
		{
			AssignmentNode->NodeGuid = BoolSetParametersNodeGuid;
		}
	}

	void PrepareDataInterfaceUserParameter(UNiagaraSystem& System)
	{
		const FNiagaraVariable Parameter(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), DataInterfaceUserParameterName);
		FNiagaraUserRedirectionParameterStore& Store = System.GetExposedParameters();
		Store.AddParameter(Parameter, true, true);
		if (Store.GetDataInterface(Parameter) == nullptr)
		{
			Store.SetDataInterface(NewObject<UNiagaraDataInterfaceCurve>(&System), Parameter);
		}
	}

	void MutateNothing(FMutationContext& Context)
	{
	}

	void MutateEmitterEnabled(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (RequireStandardEmitter(Context, Handle))
		{
			Handle->SetIsEnabled(!Handle->GetIsEnabled(), Context.System, false);
			Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Enabled"), *GetEmitterName(*Handle)));
		}
	}

	void MutateEmitterName(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (RequireStandardEmitter(Context, Handle))
		{
			Handle->SetName(FName(GetEmitterName(*Handle) + TEXT("Renamed")), Context.System);
			Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Name"), *GetEmitterName(*Handle)));
		}
	}

	void MutateEmitterProperty(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (RequireStandardEmitter(Context, Handle))
		{
			Handle->GetEmitterData()->bLocalSpace = !Handle->GetEmitterData()->bLocalSpace;
			Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Emitter Properties > %s"), *GetEmitterName(*Handle), *GetPropertyDisplayName(FVersionedNiagaraEmitterData::StaticStruct(), TEXT("bLocalSpace"))));
		}
	}

	void MutateEmitterRemoved(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (RequireStandardEmitter(Context, Handle))
		{
			const FString EmitterName = GetEmitterName(*Handle);
			Context.System.RemoveEmitterHandlesById({ Handle->GetId() });
			Context.ExpectedPatterns.Add(FString::Printf(TEXT("Removed | * > %s"), *EmitterName));
		}
	}

	void MutateEmitterAdded(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (RequireStandardEmitter(Context, Handle))
		{
			// Copied because duplicating appends to the handle array, which can reallocate under the source reference.
			const FNiagaraEmitterHandle SourceHandle = *Handle;
			const FNiagaraEmitterHandle AddedHandle = Context.System.DuplicateEmitterHandle(SourceHandle, FName(GetEmitterName(SourceHandle) + TEXT("Copy")));
			Context.ExpectedPatterns.Add(FString::Printf(TEXT("Added | * > %s"), *GetEmitterName(AddedHandle)));
		}
	}

	void MutateEmitterOrder(FMutationContext& Context)
	{
		TArray<FNiagaraEmitterHandle>& Handles = Context.System.GetEmitterHandles();
		if (Handles.Num() < 2)
		{
			Context.SkipReason = TEXT("fewer than two emitters");
			return;
		}
		Handles.Swap(0, 1);
		Context.ExpectedPatterns.Add(TEXT("Moved | * > *"));
	}

	void MutateModuleEnabled(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		FStackModules Stack = GetStackModules(*Handle, ENiagaraScriptUsage::ParticleUpdateScript);
		if (Stack.Modules.IsEmpty())
		{
			Context.SkipReason = TEXT("no particle update modules");
			return;
		}
		UNiagaraNodeFunctionCall& Module = *Stack.Modules[0];
		FNiagaraStackGraphUtilities::SetModuleIsEnabled(Module, !FNiagaraStackGraphUtilities::GetModuleIsEnabled(Module).Get(true));
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Particle Update > %s > Enabled"), *GetEmitterName(*Handle), *GetModuleLabel(Module)));
	}

	void MutateModuleRemoved(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		FStackModules Stack = GetStackModules(*Handle, ENiagaraScriptUsage::ParticleUpdateScript);
		if (Stack.Modules.IsEmpty())
		{
			Context.SkipReason = TEXT("no particle update modules");
			return;
		}
		const FString ModuleLabel = GetModuleLabel(*Stack.Modules.Last());
		FNiagaraStackGraphUtilities::RemoveModuleFromStack(*Stack.Script, *Stack.Modules.Last());
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Removed | * > %s > Particle Update > %s"), *GetEmitterName(*Handle), *ModuleLabel));
	}

	void MutateModuleMovedWithinStack(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		FStackModules Stack = GetStackModules(*Handle, ENiagaraScriptUsage::ParticleUpdateScript);
		if (Stack.Modules.Num() < 2)
		{
			Context.SkipReason = TEXT("fewer than two particle update modules");
			return;
		}
		UNiagaraNodeFunctionCall* MovedModule = nullptr;
		FNiagaraStackGraphUtilities::MoveModule(*Stack.Script, *Stack.Modules.Last(), Context.System, Handle->GetId(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), 0, false, MovedModule);
		if (MovedModule == nullptr)
		{
			Context.SkipReason = TEXT("MoveModule failed");
			return;
		}
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Moved | * > %s > Particle Update > %s"), *GetEmitterName(*Handle), *GetModuleLabel(*MovedModule)));
	}

	void MutateModuleMovedAcrossStacks(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		FStackModules Stack = GetStackModules(*Handle, ENiagaraScriptUsage::ParticleUpdateScript);
		if (Stack.Modules.IsEmpty())
		{
			Context.SkipReason = TEXT("no particle update modules");
			return;
		}
		UNiagaraNodeFunctionCall* MovedModule = nullptr;
		FNiagaraStackGraphUtilities::MoveModule(*Stack.Script, *Stack.Modules[0], Context.System, Handle->GetId(), ENiagaraScriptUsage::ParticleSpawnScript, FGuid(), 0, false, MovedModule);
		if (MovedModule == nullptr)
		{
			Context.SkipReason = TEXT("MoveModule failed");
			return;
		}
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Moved | * > %s > Particle Spawn > %s"), *GetEmitterName(*Handle), *GetModuleLabel(*MovedModule)));
	}

	void MutateLocalValue(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		FStackModules Stack = GetStackModules(*Handle, ENiagaraScriptUsage::ParticleUpdateScript);
		for (UNiagaraNodeFunctionCall* Module : Stack.Modules)
		{
			const FString InputName = MutateLocalFloatInput(*Module, *Stack.Script, Handle->GetInstance(), ENiagaraScriptUsage::ParticleUpdateScript);
			if (!InputName.IsEmpty())
			{
				Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Particle Update > %s > %s"), *GetEmitterName(*Handle), *GetModuleLabel(*Module), *InputName));
				return;
			}
		}
		Context.SkipReason = TEXT("no local float input in particle update");
	}

	void MutateSetParameterValue(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		FStackModules Stack = GetStackModules(*Handle, ENiagaraScriptUsage::ParticleUpdateScript);
		TArray<FString> FoundInputs;
		for (UNiagaraNodeFunctionCall* Module : Stack.Modules)
		{
			if (Module->IsA<UNiagaraNodeAssignment>())
			{
				// The second target, so the test proves the focus picks the changed value rather than the first one.
				const FString InputName = MutateLocalFloatInput(*Module, *Stack.Script, Handle->GetInstance(), ENiagaraScriptUsage::ParticleUpdateScript, 1);
				if (!InputName.IsEmpty())
				{
					Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Particle Update > %s > %s"), *GetEmitterName(*Handle), *GetModuleLabel(*Module), *InputName));
					return;
				}

				TArray<FNiagaraVariable> Inputs;
				FNiagaraStackGraphUtilities::GetStackFunctionInputs(*Module, Inputs, FCompileConstantResolver(Handle->GetInstance(), ENiagaraScriptUsage::ParticleUpdateScript), FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly);
				for (const FNiagaraVariable& Input : Inputs)
				{
					FoundInputs.Add(FString::Printf(TEXT("%s:%s"), *Input.GetName().ToString(), *Input.GetType().GetName()));
				}
			}
		}
		Context.SkipReason = FString::Printf(TEXT("no Set Parameters module with two local float values; assignment inputs found: [%s]"), *FString::Join(FoundInputs, TEXT(", ")));
	}

	void MutateSetParameterTargetAdded(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		for (UNiagaraNodeFunctionCall* Module : GetStackModules(*Handle, ENiagaraScriptUsage::ParticleUpdateScript).Modules)
		{
			if (UNiagaraNodeAssignment* Assignment = Cast<UNiagaraNodeAssignment>(Module))
			{
				// AddParameter changes the stack title, so the expectation matches the module by its prefix.
				Assignment->AddParameter(FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), FName("Particles.DiffTestC")), TEXT("3.0"));
				Context.ExpectedPatterns.Add(FString::Printf(TEXT("Added | * > %s > Particle Update > Set (PARTICLES)* > *DiffTestC"), *GetEmitterName(*Handle)));
				return;
			}
		}
		Context.SkipReason = TEXT("no Set Parameters module");
	}

	void MutateDynamicInputValue(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		TArray<UNiagaraNodeFunctionCall*> FunctionNodes;
		GetEmitterGraph(*Handle)->GetNodesOfClass(FunctionNodes);
		for (UNiagaraNodeFunctionCall* Node : FunctionNodes)
		{
			if (Node->FunctionScript == nullptr || Node->FunctionScript->GetUsage() != ENiagaraScriptUsage::DynamicInput)
			{
				continue;
			}
			const UNiagaraNodeOutput* OutputNode = FNiagaraStackGraphUtilities::GetEmitterOutputNodeForStackNode(*Node);
			UNiagaraScript* OwningScript = OutputNode ? Handle->GetEmitterData()->GetScript(OutputNode->GetUsage(), OutputNode->GetUsageId()) : nullptr;
			if (OwningScript == nullptr)
			{
				continue;
			}
			const FString InputName = MutateLocalFloatInput(*Node, *OwningScript, Handle->GetInstance(), OutputNode->GetUsage());
			if (!InputName.IsEmpty())
			{
				Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > *(%s)* > %s"), *GetEmitterName(*Handle), *GetModuleLabel(*Node), *InputName));
				return;
			}
		}
		Context.SkipReason = TEXT("no dynamic input with a local float input");
	}

	void MutateDataInterfaceInput(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		TArray<UNiagaraNodeInput*> InputNodes;
		GetEmitterGraph(*Handle)->GetNodesOfClass(InputNodes);
		for (UNiagaraNodeInput* InputNode : InputNodes)
		{
			UNiagaraDataInterface* DataInterface = InputNode->IsDataInterface() ? InputNode->GetDataInterface() : nullptr;
			const bool bIsConnected = InputNode->Pins.ContainsByPredicate([](const UEdGraphPin* Pin) { return Pin->Direction == EGPD_Output && Pin->LinkedTo.Num() > 0; });
			if (DataInterface == nullptr || !bIsConnected)
			{
				continue;
			}
			const FString PropertyName = MutateFirstSimpleProperty(*DataInterface, UNiagaraDataInterface::StaticClass());
			if (!PropertyName.IsEmpty())
			{
				Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > * > %s"), *GetEmitterName(*Handle), *PropertyName));
				return;
			}
		}
		Context.SkipReason = TEXT("no data interface input with a simple property");
	}

	void MutateStaticSwitch(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		const FVersionedNiagaraEmitter Emitter = Handle->GetInstance();
		for (const ENiagaraScriptUsage Usage : { ENiagaraScriptUsage::ParticleSpawnScript, ENiagaraScriptUsage::ParticleUpdateScript })
		{
			for (UNiagaraNodeFunctionCall* Module : GetStackModules(*Handle, Usage).Modules)
			{
				FCompileConstantResolver Resolver(Emitter, Usage);
				TArray<UEdGraphPin*> SwitchPins;
				TSet<UEdGraphPin*> HiddenSwitchPins;
				FNiagaraStackGraphUtilities::GetStackFunctionStaticSwitchPins(*Module, SwitchPins, HiddenSwitchPins, Resolver);
				for (UEdGraphPin* SwitchPin : SwitchPins)
				{
					if (SwitchPin->DefaultValue == TEXT("true") || SwitchPin->DefaultValue == TEXT("false"))
					{
						SwitchPin->DefaultValue = SwitchPin->DefaultValue == TEXT("true") ? TEXT("false") : TEXT("true");
						Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > * > %s > %s"), *GetEmitterName(*Handle), *GetModuleLabel(*Module), *SwitchPin->PinName.ToString()));
						return;
					}
				}
			}
		}
		Context.SkipReason = TEXT("no bool static switch");
	}

	void MutateRendererProperty(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		const TArray<UNiagaraRendererProperties*>& Renderers = Handle->GetEmitterData()->GetRenderers();
		if (Renderers.IsEmpty())
		{
			Context.SkipReason = TEXT("no renderers");
			return;
		}
		Renderers[0]->SortOrderHint += 1;
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Renderers > * > %s"), *GetEmitterName(*Handle), *GetPropertyDisplayName(UNiagaraRendererProperties::StaticClass(), TEXT("SortOrderHint"))));
	}

	void MutateRendererAdded(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		const FVersionedNiagaraEmitter Emitter = Handle->GetInstance();
		const TArray<UNiagaraRendererProperties*>& Renderers = Emitter.GetEmitterData()->GetRenderers();
		if (Renderers.IsEmpty())
		{
			Context.SkipReason = TEXT("no renderers");
			return;
		}
		Emitter.Emitter->AddRenderer(Renderers[0]->StaticDuplicateWithNewMergeId(Emitter.Emitter), Emitter.Version);
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Added | * > %s > Renderers > *"), *GetEmitterName(*Handle)));
	}

	void MutateStatelessModuleEnabled(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStatelessEmitter(Context, Handle))
		{
			return;
		}
		UNiagaraStatelessModule* Module = Handle->GetStatelessEmitter()->GetModules().IsEmpty() ? nullptr : Handle->GetStatelessEmitter()->GetModules()[0].Get();
		if (Module == nullptr)
		{
			Context.SkipReason = TEXT("no stateless modules");
			return;
		}
		Module->SetIsModuleEnabled(!Module->IsModuleEnabled());
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Modules > * > %s"), *GetEmitterName(*Handle), *GetPropertyDisplayName(UNiagaraStatelessModule::StaticClass(), TEXT("bModuleEnabled"))));
	}

	void MutateStatelessDistribution(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStatelessEmitter(Context, Handle))
		{
			return;
		}
		for (UNiagaraStatelessModule* Module : Handle->GetStatelessEmitter()->GetModules())
		{
			for (TFieldIterator<FStructProperty> PropertyIt(Module->GetClass()); PropertyIt; ++PropertyIt)
			{
				if (!PropertyIt->HasAnyPropertyFlags(CPF_Edit) || !PropertyIt->Struct->IsChildOf(FNiagaraDistributionBase::StaticStruct()))
				{
					continue;
				}
				FNiagaraDistributionBase* Distribution = PropertyIt->ContainerPtrToValuePtr<FNiagaraDistributionBase>(Module);
				if (Distribution->ChannelConstantsAndRanges.IsEmpty())
				{
					continue;
				}
				Distribution->ChannelConstantsAndRanges[0] += 1.0f;
				Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Modules > * > %s: ?* -> ?*"), *GetEmitterName(*Handle), *PropertyIt->GetDisplayNameText().ToString()));
				return;
			}
		}
		Context.SkipReason = TEXT("no stateless distribution with constants");
	}

	struct FStatelessDistributionRef
	{
		FNiagaraDistributionBase* Distribution = nullptr;
		const FStructProperty* Property = nullptr;
	};

	/** The first editable distribution, optionally one that accepts the given mode. */
	FStatelessDistributionRef FindStatelessDistribution(UNiagaraSystem& System, TOptional<ENiagaraDistributionMode> RequiredMode)
	{
		for (FNiagaraEmitterHandle& Handle : System.GetEmitterHandles())
		{
			UNiagaraStatelessEmitter* Emitter = Handle.GetEmitterMode() == ENiagaraEmitterMode::Stateless ? Handle.GetStatelessEmitter() : nullptr;
			if (Emitter == nullptr)
			{
				continue;
			}
			for (UNiagaraStatelessModule* Module : Emitter->GetModules())
			{
				if (Module == nullptr)
				{
					continue;
				}
				for (TFieldIterator<FStructProperty> PropertyIt(Module->GetClass()); PropertyIt; ++PropertyIt)
				{
					if (!PropertyIt->HasAnyPropertyFlags(CPF_Edit) || !PropertyIt->Struct->IsChildOf(FNiagaraDistributionBase::StaticStruct()))
					{
						continue;
					}
					FNiagaraDistributionBase* Distribution = PropertyIt->ContainerPtrToValuePtr<FNiagaraDistributionBase>(Module);
					if (!RequiredMode.IsSet() || Distribution->AllowDistributionMode(RequiredMode.GetValue(), *PropertyIt))
					{
						return { Distribution, *PropertyIt };
					}
				}
			}
		}
		return {};
	}

	void MutateStatelessDerivedDataOnly(FMutationContext& Context)
	{
		// Min, Max and lookup tables are rebuilt from the authored members, so changing only them must not show up.
		const FStatelessDistributionRef Found = FindStatelessDistribution(Context.System, {});
		if (Found.Distribution == nullptr)
		{
			Context.SkipReason = TEXT("no stateless distribution");
			return;
		}
		bool bMutated = false;
		for (TFieldIterator<FProperty> PropertyIt(Found.Property->Struct); PropertyIt && !bMutated; ++PropertyIt)
		{
			if (PropertyIt->GetOwnerStruct() == FNiagaraDistributionBase::StaticStruct())
			{
				continue;
			}
			if (const FFloatProperty* FloatProperty = CastField<FFloatProperty>(*PropertyIt))
			{
				FloatProperty->SetPropertyValue_InContainer(Found.Distribution, FloatProperty->GetPropertyValue_InContainer(Found.Distribution) + 1.0f);
				bMutated = true;
			}
			else if (const FStructProperty* StructProperty = CastField<FStructProperty>(*PropertyIt))
			{
				for (TFieldIterator<FFloatProperty> MemberIt(StructProperty->Struct); MemberIt && !bMutated; ++MemberIt)
				{
					void* StructData = StructProperty->ContainerPtrToValuePtr<void>(Found.Distribution);
					MemberIt->SetPropertyValue_InContainer(StructData, MemberIt->GetPropertyValue_InContainer(StructData) + 1.0f);
					bMutated = true;
				}
			}
		}
		if (!bMutated)
		{
			Context.SkipReason = TEXT("no stateless distribution with derived float data");
		}
	}

	void PrepareStatelessCurveDistribution(UNiagaraSystem& System)
	{
		const FStatelessDistributionRef Found = FindStatelessDistribution(System, ENiagaraDistributionMode::UniformCurve);
		if (Found.Distribution == nullptr)
		{
			return;
		}
		FRichCurve Curve;
		for (const float Time : { 0.0f, 1.0f })
		{
			const FKeyHandle KeyHandle = Curve.AddKey(Time, Time);
			Curve.SetKeyInterpMode(KeyHandle, RCIM_Cubic);
			Curve.SetKeyTangentMode(KeyHandle, RCTM_User);
		}
		Found.Distribution->Mode = ENiagaraDistributionMode::UniformCurve;
		Found.Distribution->ChannelCurves = { Curve };
		Found.Distribution->UpdateValuesFromDistribution();
	}

	void MutateStatelessCurveTangent(FMutationContext& Context)
	{
		const FStatelessDistributionRef Found = FindStatelessDistribution(Context.System, ENiagaraDistributionMode::UniformCurve);
		if (Found.Distribution == nullptr || !Found.Distribution->IsCurve() || Found.Distribution->ChannelCurves.IsEmpty() || Found.Distribution->ChannelCurves[0].GetNumKeys() == 0)
		{
			Context.SkipReason = TEXT("no prepared stateless curve distribution");
			return;
		}
		// Only the tangent changes, so the compact time/value summary alone would read the same on both sides.
		FRichCurveKey& Key = Found.Distribution->ChannelCurves[0].Keys[0];
		Key.ArriveTangent += 0.5f;
		Key.LeaveTangent += 0.5f;
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > Modules > * > %s: ?* -> ?*"), *Found.Property->GetDisplayNameText().ToString()));
	}

	void MutateStatelessRendererProperty(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStatelessEmitter(Context, Handle))
		{
			return;
		}
		const TArray<UNiagaraRendererProperties*>& Renderers = Handle->GetStatelessEmitter()->GetRenderers();
		if (Renderers.IsEmpty())
		{
			Context.SkipReason = TEXT("no renderers");
			return;
		}
		Renderers[0]->SortOrderHint += 1;
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Renderers > * > %s"), *GetEmitterName(*Handle), *GetPropertyDisplayName(UNiagaraRendererProperties::StaticClass(), TEXT("SortOrderHint"))));
	}

	void MutateUserParameterAdded(FMutationContext& Context)
	{
		Context.System.GetExposedParameters().AddParameter(FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), FName("User.DiffTestParameter")), true, true);
		Context.ExpectedPatterns.Add(TEXT("Added | * > User Parameters > DiffTestParameter"));
	}

	void MutateDataInterfaceUserParameter(FMutationContext& Context)
	{
		UNiagaraDataInterface* DataInterface = Context.System.GetExposedParameters().GetDataInterface(FNiagaraVariable(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), DataInterfaceUserParameterName));
		const FString PropertyName = DataInterface ? MutateFirstSimpleProperty(*DataInterface, UNiagaraDataInterface::StaticClass()) : FString();
		if (PropertyName.IsEmpty())
		{
			Context.SkipReason = TEXT("no data interface user parameter with a simple property");
			return;
		}
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > User Parameters > DiffGroup.DiffCurve > %s*"), *PropertyName));
	}

	void MutateSimulationStageModuleValue(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Handle->GetEmitterData()->GraphSource);
		UNiagaraNodeOutput* OutputNode = Source ? Source->NodeGraph->FindEquivalentOutputNode(ENiagaraScriptUsage::ParticleSimulationStageScript, SimulationStageUsageId) : nullptr;
		UNiagaraScript* Script = Handle->GetEmitterData()->GetScript(ENiagaraScriptUsage::ParticleSimulationStageScript, SimulationStageUsageId);
		TArray<UNiagaraNodeFunctionCall*> Modules;
		if (OutputNode != nullptr)
		{
			FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*OutputNode, Modules);
		}
		const FString InputName = Script && Modules.Num() == 1 ? MutateLocalFloatInput(*Modules[0], *Script, Handle->GetInstance(), ENiagaraScriptUsage::ParticleSimulationStageScript, 1) : FString();
		if (InputName.IsEmpty())
		{
			Context.SkipReason = TEXT("no prepared simulation stage module");
			return;
		}
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Simulation Stage: * > %s > %s"), *GetEmitterName(*Handle), *GetModuleLabel(*Modules[0]), *InputName));
	}

	void MutateSimulationStageDisabled(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		// bEnabled isn't editable in the details panel, so this checks the diff compares it anyway.
		for (UNiagaraSimulationStageBase* Stage : Handle->GetEmitterData()->GetSimulationStages())
		{
			if (Stage != nullptr && Stage->Script != nullptr && Stage->Script->GetUsageId() == SimulationStageUsageId)
			{
				Stage->bEnabled = false;
				Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Simulation Stage: * > Enabled"), *GetEmitterName(*Handle)));
				return;
			}
		}
		Context.SkipReason = TEXT("no prepared simulation stage");
	}

	void MutateRibbonLinkOrder(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		UNiagaraRendererProperties* Renderer = RequireStandardEmitter(Context, Handle) ? FindPreparedRenderer(*Handle) : nullptr;
		const FBoolProperty* LinkOrderProperty = FindFProperty<FBoolProperty>(UNiagaraRibbonRendererProperties::StaticClass(), FName("bLinkOrderUseUniqueID"));
		if (!Cast<UNiagaraRibbonRendererProperties>(Renderer) || LinkOrderProperty == nullptr)
		{
			Context.SkipReason = TEXT("no prepared ribbon renderer");
			return;
		}
		LinkOrderProperty->SetPropertyValue_InContainer(Renderer, !LinkOrderProperty->GetPropertyValue_InContainer(Renderer));
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Renderers > * > %s"), *GetEmitterName(*Handle), *LinkOrderProperty->GetDisplayNameText().ToString()));
	}

	void MutateComponentRendererBinding(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		UNiagaraComponentRendererProperties* Renderer = RequireStandardEmitter(Context, Handle) ? Cast<UNiagaraComponentRendererProperties>(FindPreparedRenderer(*Handle)) : nullptr;
		if (Renderer == nullptr)
		{
			Context.SkipReason = TEXT("no prepared component renderer");
			return;
		}
		FNiagaraComponentPropertyBinding Binding;
		Binding.PropertyName = FName("DiffTestProperty");
		Renderer->PropertyBindings.Add(Binding);
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Renderers > * > %s"), *GetEmitterName(*Handle), *GetPropertyDisplayName(UNiagaraComponentRendererProperties::StaticClass(), TEXT("PropertyBindings"))));
	}

	void MutateMeshRendererArrayElement(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		UNiagaraMeshRendererProperties* Renderer = RequireStandardEmitter(Context, Handle) ? Cast<UNiagaraMeshRendererProperties>(FindPreparedRenderer(*Handle)) : nullptr;
		if (Renderer == nullptr || Renderer->Meshes.IsEmpty())
		{
			Context.SkipReason = TEXT("no prepared mesh renderer");
			return;
		}
		// The label is "Meshes[0].Scale", whose bracket comes before its dot, so the focus has to cut at the bracket.
		Renderer->Meshes[0].Scale.X += 1.0;
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Renderers > * > %s*"), *GetEmitterName(*Handle), *GetPropertyDisplayName(UNiagaraMeshRendererProperties::StaticClass(), TEXT("Meshes"))));
	}

	void MutateLinkedDefaultToLiteral(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		// An explicit value equal to the unused literal on a connected default pin still changes behavior.
		const FVersionedNiagaraEmitter Emitter = Handle->GetInstance();
		for (const ENiagaraScriptUsage Usage : { ENiagaraScriptUsage::EmitterSpawnScript, ENiagaraScriptUsage::EmitterUpdateScript, ENiagaraScriptUsage::ParticleSpawnScript, ENiagaraScriptUsage::ParticleUpdateScript })
		{
			FStackModules Stack = GetStackModules(*Handle, Usage);
			if (Stack.Script == nullptr)
			{
				continue;
			}
			const FCompileConstantResolver Resolver(Emitter, Usage);
			for (UNiagaraNodeFunctionCall* Module : Stack.Modules)
			{
				if (Module->IsA<UNiagaraNodeAssignment>())
				{
					continue;
				}
				TArray<FNiagaraVariable> Inputs;
				FNiagaraStackGraphUtilities::GetStackFunctionInputs(*Module, Inputs, Resolver, FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly);
				TArray<FName> InputNames;
				for (const FNiagaraVariable& Input : Inputs)
				{
					InputNames.Add(Input.GetName());
				}
				TArray<UEdGraphPin*> DefaultPins;
				DefaultPins.AddZeroed(Inputs.Num());
				Module->FindParameterMapDefaultValuePins(InputNames, Usage, Resolver, DefaultPins);

				for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
				{
					const FNiagaraVariable& Input = Inputs[InputIndex];
					UEdGraphPin* DefaultPin = DefaultPins[InputIndex];
					if (!Input.IsValid() || DefaultPin == nullptr || DefaultPin->LinkedTo.IsEmpty() || !FNiagaraStackGraphUtilities::IsRapidIterationType(Input.GetType()))
					{
						continue;
					}
					const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), Module);
					const FNiagaraVariable RapidIterationParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Emitter.Emitter->GetUniqueEmitterName(), Usage, AliasedHandle.GetParameterHandleString(), Input.GetType());
					const FNiagaraVariable Literal = UEdGraphSchema_Niagara::PinToNiagaraVariable(DefaultPin);
					const bool bHasValue = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*Module, AliasedHandle) != nullptr || Stack.Script->RapidIterationParameters.GetParameterData(RapidIterationParameter) != nullptr;
					if (bHasValue || !Literal.IsDataAllocated() || Literal.GetSizeInBytes() != RapidIterationParameter.GetSizeInBytes())
					{
						continue;
					}
					Stack.Script->RapidIterationParameters.SetParameterData(Literal.GetData(), RapidIterationParameter, true);
					Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > * > %s > %s"), *GetEmitterName(*Handle), *GetModuleLabel(*Module), *FNiagaraParameterHandle(Input.GetName()).GetName().ToString()));
					return;
				}
			}
		}
		Context.SkipReason = TEXT("no module input with a connected default and no value");
	}

	void MutateBoolSetParametersDefault(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		const FStackModules Stack = GetStackModules(*Handle, ENiagaraScriptUsage::ParticleUpdateScript);
		UNiagaraNodeFunctionCall* const* Found = Stack.Modules.FindByPredicate([](const UNiagaraNodeFunctionCall* Module) { return Module->NodeGuid == BoolSetParametersNodeGuid; });
		if (Found == nullptr)
		{
			Context.SkipReason = TEXT("no prepared bool Set Parameters module");
			return;
		}
		UNiagaraNodeFunctionCall& Module = **Found;
		const FCompileConstantResolver Resolver(Handle->GetInstance(), ENiagaraScriptUsage::ParticleUpdateScript);
		TArray<FNiagaraVariable> Inputs;
		FNiagaraStackGraphUtilities::GetStackFunctionInputs(Module, Inputs, Resolver, FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly);
		TArray<FName> InputNames;
		for (const FNiagaraVariable& Input : Inputs)
		{
			InputNames.Add(Input.GetName());
		}
		TArray<UEdGraphPin*> DefaultPins;
		DefaultPins.AddZeroed(Inputs.Num());
		Module.FindParameterMapDefaultValuePins(InputNames, ENiagaraScriptUsage::ParticleUpdateScript, Resolver, DefaultPins);
		for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
		{
			if (Inputs[InputIndex].GetType() == FNiagaraTypeDefinition::GetBoolDef() && DefaultPins[InputIndex] != nullptr)
			{
				DefaultPins[InputIndex]->DefaultValue = DefaultPins[InputIndex]->DefaultValue == TEXT("true") ? TEXT("false") : TEXT("true");
				Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > %s > Particle Update > * > *DiffTestBool"), *GetEmitterName(*Handle)));
				return;
			}
		}
		Context.SkipReason = TEXT("no default pin for the bool Set Parameters target");
	}

	void MutateSystemProperty(FMutationContext& Context)
	{
		const FFloatProperty* WarmupProperty = FindFProperty<FFloatProperty>(UNiagaraSystem::StaticClass(), FName("WarmupTime"));
		float* WarmupTime = WarmupProperty->ContainerPtrToValuePtr<float>(&Context.System);
		*WarmupTime += 1.0f;
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > System Properties > %s"), *WarmupProperty->GetDisplayNameText().ToString()));
	}

	const FMutationCase MutationCases[] =
	{
		{ TEXT("NoChange"), &MutateNothing },
		{ TEXT("EmitterEnabled"), &MutateEmitterEnabled },
		{ TEXT("EmitterRenamed"), &MutateEmitterName },
		{ TEXT("EmitterProperty"), &MutateEmitterProperty },
		{ TEXT("EmittersReordered"), &MutateEmitterOrder },
		{ TEXT("EmitterRemoved"), &MutateEmitterRemoved },
		{ TEXT("EmitterAdded"), &MutateEmitterAdded },
		{ TEXT("ModuleDisabled"), &MutateModuleEnabled },
		{ TEXT("ModuleRemoved"), &MutateModuleRemoved },
		{ TEXT("ModuleMovedWithinStack"), &MutateModuleMovedWithinStack },
		{ TEXT("ModuleMovedAcrossStacks"), &MutateModuleMovedAcrossStacks },
		{ TEXT("LocalValueChanged"), &MutateLocalValue },
		{ TEXT("SetParameterValueChanged"), &MutateSetParameterValue, &PrepareSetParametersModule },
		{ TEXT("SetParameterTargetAdded"), &MutateSetParameterTargetAdded, &PrepareSetParametersModule },
		{ TEXT("DynamicInputValueChanged"), &MutateDynamicInputValue },
		{ TEXT("DataInterfaceInputChanged"), &MutateDataInterfaceInput },
		{ TEXT("StaticSwitchChanged"), &MutateStaticSwitch },
		{ TEXT("RendererProperty"), &MutateRendererProperty },
		{ TEXT("RendererAdded"), &MutateRendererAdded },
		{ TEXT("RibbonLinkOrderChanged"), &MutateRibbonLinkOrder, &PrepareRibbonRenderer },
		{ TEXT("ComponentRendererBindingAdded"), &MutateComponentRendererBinding, &PrepareComponentRenderer },
		{ TEXT("MeshRendererArrayElementChanged"), &MutateMeshRendererArrayElement, &PrepareMeshRenderer },
		{ TEXT("LinkedDefaultReplacedByValue"), &MutateLinkedDefaultToLiteral },
		{ TEXT("BoolSetParameterDefaultChanged"), &MutateBoolSetParametersDefault, &PrepareBoolSetParametersModule },
		{ TEXT("SimulationStageModuleValueChanged"), &MutateSimulationStageModuleValue, &PrepareSimulationStageModule },
		{ TEXT("SimulationStageDisabled"), &MutateSimulationStageDisabled, &PrepareSimulationStageModule },
		{ TEXT("StatelessModuleDisabled"), &MutateStatelessModuleEnabled },
		{ TEXT("StatelessDistributionChanged"), &MutateStatelessDistribution },
		{ TEXT("StatelessRendererProperty"), &MutateStatelessRendererProperty },
		{ TEXT("StatelessDerivedDataOnly"), &MutateStatelessDerivedDataOnly },
		{ TEXT("StatelessCurveTangentChanged"), &MutateStatelessCurveTangent, &PrepareStatelessCurveDistribution },
		{ TEXT("UserParameterAdded"), &MutateUserParameterAdded },
		{ TEXT("DataInterfaceUserParameterChanged"), &MutateDataInterfaceUserParameter, &PrepareDataInterfaceUserParameter },
		{ TEXT("SystemProperty"), &MutateSystemProperty },
	};

	struct FTestContentPair
	{
		const TCHAR* TemplatePath;
		const TCHAR* BaseName;
		TArray<void (*)(FMutationContext&)> Mutations;
	};

	UNiagaraSystem* DuplicateSystem(IAssetTools& AssetTools, UNiagaraSystem& Source, const FString& PackagePath, const FString& AssetName)
	{
		if (FPackageName::DoesPackageExist(PackagePath / AssetName))
		{
			UE_LOGF(LogNiagaraEditor, Error, "%ls/%ls already exists; delete it to regenerate the test content", *PackagePath, *AssetName);
			return nullptr;
		}
		return Cast<UNiagaraSystem>(AssetTools.DuplicateAsset(AssetName, PackagePath, &Source));
	}

	/** Changes a reader can't see: no values, or old and new values that read the same. */
	void GatherUnreadableChanges(const FNiagaraDiffEntry& Entry, TArray<FString>& OutLabels)
	{
		if (Entry.Kind == ENiagaraDiffKind::Changed && Entry.OldValue.ToString() == Entry.NewValue.ToString())
		{
			OutLabels.Add(FString::Printf(TEXT("%s (%s)"), *Entry.Label.ToString(), Entry.OldValue.IsEmpty() ? TEXT("no values") : *Entry.OldValue.ToString()));
		}
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Entry.Children)
		{
			GatherUnreadableChanges(*Child, OutLabels);
		}
	}

	TArray<TWeakObjectPtr<UNiagaraStackEntry>> GatherStackEntries(FNiagaraSystemViewModel& ViewModel)
	{
		TArray<UNiagaraStackViewModel*> StackViewModels = { ViewModel.GetSystemStackViewModel() };
		for (const TSharedRef<FNiagaraEmitterHandleViewModel>& EmitterHandleViewModel : ViewModel.GetEmitterHandleViewModels())
		{
			StackViewModels.Add(EmitterHandleViewModel->GetEmitterStackViewModel());
		}

		TArray<TWeakObjectPtr<UNiagaraStackEntry>> WeakEntries;
		for (UNiagaraStackViewModel* StackViewModel : StackViewModels)
		{
			TArray<UNiagaraStackEntry*> Entries;
			StackViewModel->GetRootEntry()->GetUnfilteredChildrenOfType(Entries, true);
			for (UNiagaraStackEntry* Entry : Entries)
			{
				WeakEntries.Add(Entry);
			}
		}
		return WeakEntries;
	}

	/** Returns the number of entries that still expose a way to add children. */
	int32 AttemptStackEdits(FNiagaraSystemViewModel& ViewModel, bool bOnlyToggleEnabled)
	{
		int32 NumExposedAddUtilities = 0;
		for (const TWeakObjectPtr<UNiagaraStackEntry>& WeakEntry : GatherStackEntries(ViewModel))
		{
			UNiagaraStackEntry* Entry = WeakEntry.Get();
			if (Entry == nullptr || Entry->IsFinalized())
			{
				continue;
			}

			if (UNiagaraStackItem* Item = Cast<UNiagaraStackItem>(Entry))
			{
				if (Item->SupportsChangeEnabled())
				{
					Item->SetIsEnabled(!Item->GetIsEnabled());
				}
			}
			if (bOnlyToggleEnabled)
			{
				continue;
			}

			if (const UNiagaraStackItemGroup* Group = Cast<UNiagaraStackItemGroup>(Entry))
			{
				NumExposedAddUtilities += Group->GetAddUtilities() != nullptr ? 1 : 0;
			}
			if (UNiagaraStackModuleItem* Module = Cast<UNiagaraStackModuleItem>(Entry))
			{
				NumExposedAddUtilities += Module->GetGroupAddUtilities() != nullptr ? 1 : 0;
			}
			if (UNiagaraStackFunctionInput* Input = Cast<UNiagaraStackFunctionInput>(Entry))
			{
				if (Input->CanReset())
				{
					Input->Reset();
				}
			}

			const TArray<UNiagaraStackEntry*> Selection = { Entry };
			FText Message;
			Entry->OnRenamed(FText::FromString(TEXT("ReadOnlyTestRename")));
			Entry->AddStackNote();
			FNiagaraStackClipboardUtilities::CopySelection(Selection);
			FNiagaraStackClipboardUtilities::PasteSelection(Selection, Message);
			FNiagaraStackClipboardUtilities::CutSelection(Selection);
			FNiagaraStackClipboardUtilities::DeleteSelection(Selection);
		}
		return NumExposedAddUtilities;
	}

	bool bCreatedHeadlessSlate = false;

	/** The diff view models build the same widgets the editor does (property customizations, sequencer), which need Slate with font services. */
	void EnsureHeadlessSlate()
	{
		if (FSlateApplication::IsInitialized() == false)
		{
			ISlateNullRendererModule& NullRendererModule = FModuleManager::LoadModuleChecked<ISlateNullRendererModule>(TEXT("SlateNullRenderer"));
			FSlateApplication::InitializeAsStandaloneApplication(NullRendererModule.CreateSlateNullRenderer());
			bCreatedHeadlessSlate = true;
		}
	}

	void DumpStackSubtree(const UNiagaraStackEntry& Entry, int32 Depth = 0)
	{
		UE_LOGF(LogNiagaraEditor, Display, "    %ls%ls '%ls'", *FString::ChrN(Depth * 2, TEXT(' ')), *Entry.GetClass()->GetName(), *Entry.GetDisplayName().ToString());
		TArray<UNiagaraStackEntry*> Children;
		Entry.GetUnfilteredChildren(Children);
		for (const UNiagaraStackEntry* Child : Children)
		{
			DumpStackSubtree(*Child, Depth + 1);
		}
	}

	void GatherLeafChains(const FNiagaraDiffEntry& Entry, TArray<const FNiagaraDiffEntry*>& InOutChain, TArray<TArray<const FNiagaraDiffEntry*>>& OutChains)
	{
		InOutChain.Add(&Entry);
		if (Entry.Kind != ENiagaraDiffKind::Container && !Entry.bCosmetic)
		{
			OutChains.Add(InOutChain);
		}
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Entry.Children)
		{
			GatherLeafChains(*Child, InOutChain, OutChains);
		}
		InOutChain.Pop();
	}

	/** Every reported difference must lead the diff window's stack panes to a row on each side it exists on. */
	TArray<FString> FindUnresolvedFocuses(UNiagaraSystem& OldSystem, UNiagaraSystem& NewSystem, const FNiagaraDiffEntry& Root)
	{
		TArray<TArray<const FNiagaraDiffEntry*>> Chains;
		TArray<const FNiagaraDiffEntry*> Chain;
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Root.Children)
		{
			GatherLeafChains(*Child, Chain, Chains);
		}

		TSharedRef<FNiagaraSystemViewModel> OldViewModel = CreateDiffSystemViewModel(OldSystem, true);
		TSharedRef<FNiagaraSystemViewModel> NewViewModel = CreateDiffSystemViewModel(NewSystem, true);
		TArray<FString> Unresolved;
		for (const TArray<const FNiagaraDiffEntry*>& LeafChain : Chains)
		{
			const FNiagaraDiffEntry& Leaf = *LeafChain.Last();
			const FNiagaraDiffStackFocus Focus = MakeStackFocus(LeafChain);
			const bool bNeedsRow = Focus.Section != ENiagaraDiffStackSection::None || LeafChain.ContainsByPredicate([](const FNiagaraDiffEntry* Link) { return Link->Category == ENiagaraDiffCategory::Module || Link->Category == ENiagaraDiffCategory::StatelessModule || (Link->Category == ENiagaraDiffCategory::Renderer && Link->Locator.RendererMergeId.IsValid()); });

			for (const bool bIsOldSide : { true, false })
			{
				if (Focus.IsEmpty())
				{
					continue;
				}
				FNiagaraSystemViewModel& ViewModel = bIsOldSide ? *OldViewModel : *NewViewModel;
				const bool bExistsOnSide = bIsOldSide ? Leaf.Kind != ENiagaraDiffKind::Added : Leaf.Kind != ENiagaraDiffKind::Removed;
				if (!bExistsOnSide)
				{
					// A pane must show nothing for an emitter its side doesn't have.
					if (Leaf.Category == ENiagaraDiffCategory::Emitter && FindFocusOwnerRoot(ViewModel, Focus) != nullptr)
					{
						Unresolved.Add(FString::Printf(TEXT("%s side, '%s': found an emitter that should be missing"), bIsOldSide ? TEXT("old") : TEXT("new"), *Leaf.Label.ToString()));
					}
					continue;
				}
				// Stack rows are top-level properties; user parameter names may legitimately contain dots.
				int32 NestedSeparatorIndex = INDEX_NONE;
				if (Focus.Section != ENiagaraDiffStackSection::UserParameters && (Focus.PropertyName.FindChar(TEXT('.'), NestedSeparatorIndex) || Focus.PropertyName.FindChar(TEXT('['), NestedSeparatorIndex)))
				{
					Unresolved.Add(FString::Printf(TEXT("%s side, '%s': property name '%s' is not a top-level property"), bIsOldSide ? TEXT("old") : TEXT("new"), *Leaf.Label.ToString(), *Focus.PropertyName));
				}

				if (Focus.Section == ENiagaraDiffStackSection::UserParameters && !Focus.PropertyName.IsEmpty())
				{
					TArray<FNiagaraVariable> UserParameters;
					(bIsOldSide ? OldSystem : NewSystem).GetExposedParameters().GetUserParameters(UserParameters);
					if (!UserParameters.ContainsByPredicate([&Focus](const FNiagaraVariable& Parameter) { return Parameter.GetName().ToString() == Focus.PropertyName; }))
					{
						Unresolved.Add(FString::Printf(TEXT("%s side, '%s': highlight name '%s' is not a user parameter"), bIsOldSide ? TEXT("old") : TEXT("new"), *Leaf.Label.ToString(), *Focus.PropertyName));
					}
				}

				UNiagaraStackEntry* OwnerRoot = FindFocusOwnerRoot(ViewModel, Focus);
				UNiagaraStackEntry* Row = OwnerRoot ? FindFocusRow(*OwnerRoot, Focus) : nullptr;

				// Items and groups are headers; a change to one input or property must land on that row, not its header.
				// Hidden inputs, such as static switches the module doesn't display, have no row, so their header is the best target.
				const FString& ValueName = Focus.InputName.IsEmpty() ? Focus.PropertyName : Focus.InputName;
				const bool bValueIsShown = OwnerRoot != nullptr && HasRowNamed(*OwnerRoot, ValueName);
				const bool bWantsValueRow = bValueIsShown && (!Focus.InputName.IsEmpty() || (!Focus.PropertyName.IsEmpty() && Focus.Section != ENiagaraDiffStackSection::UserParameters));
				const bool bRowIsHeader = Row != nullptr && (Row->IsA<UNiagaraStackItem>() || Row->IsA<UNiagaraStackItemGroup>());
				if (OwnerRoot == nullptr || (bNeedsRow && Row == nullptr) || (bWantsValueRow && bRowIsHeader))
				{
					Unresolved.Add(FString::Printf(TEXT("%s side, '%s': %s -> row '%s'"), bIsOldSide ? TEXT("old") : TEXT("new"), *Leaf.Label.ToString(), *Focus.ToString(), Row ? *Row->GetDisplayName().ToString() : TEXT("<none>")));
					if (OwnerRoot != nullptr)
					{
						DumpStackSubtree(*OwnerRoot);
					}
				}
			}
		}
		OldViewModel->Cleanup();
		NewViewModel->Cleanup();
		return Unresolved;
	}

	bool EvaluateCase(const FMutationCase& Case, const FMutationContext& Context, const FNiagaraDiffEntry& Root)
	{
		TArray<FString> LeafPaths;
		Root.GatherLeafPaths(false, LeafPaths);

		TArray<FString> ChangesWithoutValues;
		GatherUnreadableChanges(Root, ChangesWithoutValues);
		for (const FString& Label : ChangesWithoutValues)
		{
			UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: '%ls' is reported as changed but old and new read the same", Case.Name, *Label);
		}

		TArray<FString> MissingPatterns;
		for (const FString& Pattern : Context.ExpectedPatterns)
		{
			const FString PatternWithValues = Pattern + TEXT("*");
			if (!LeafPaths.ContainsByPredicate([&PatternWithValues](const FString& LeafPath) { return LeafPath.MatchesWildcard(PatternWithValues, ESearchCase::CaseSensitive); }))
			{
				MissingPatterns.Add(Pattern);
			}
		}

		if (MissingPatterns.IsEmpty() && ChangesWithoutValues.IsEmpty() && LeafPaths.Num() == Context.ExpectedPatterns.Num())
		{
			UE_LOGF(LogNiagaraEditor, Display, "[PASS] %ls (%d difference(s))", Case.Name, LeafPaths.Num());
			return true;
		}

		UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: expected %d difference(s), got %d", Case.Name, Context.ExpectedPatterns.Num(), LeafPaths.Num());
		for (const FString& Pattern : MissingPatterns)
		{
			UE_LOGF(LogNiagaraEditor, Error, "    missing: %ls", *Pattern);
		}
		for (const FString& LeafPath : LeafPaths)
		{
			UE_LOGF(LogNiagaraEditor, Error, "    got:     %ls", *LeafPath);
		}
		return false;
	}

	FString DescribeChangeColor(const TOptional<FLinearColor>& Color)
	{
		return Color.IsSet() ? Color->ToString() : FString(TEXT("none"));
	}

	void CheckChangeColouring(const FUnitTestReporter& Check)
	{
		EnsureHeadlessSlate();

		const FSoftObjectPath TemplatePath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion"));
		UNiagaraSystem* OldSystem = LoadSystemCopy(TemplatePath);
		UNiagaraSystem* NewSystem = LoadSystemCopy(TemplatePath);
		FNiagaraEmitterHandle* NewHandle = NewSystem ? FindStandardEmitterHandle(*NewSystem) : nullptr;
		if (OldSystem == nullptr || NewHandle == nullptr)
		{
			Check(TEXT("ChangeColouringSetup"), false, TEXT("could not load the template"));
			return;
		}
		FMutationContext Context{ *NewSystem };
		MutateLocalValue(Context);
		MutateRendererAdded(Context);
		const TSharedRef<FNiagaraDiffEntry> Root = DiffSystems(*OldSystem, *NewSystem);

		TArray<TArray<const FNiagaraDiffEntry*>> Chains;
		TArray<const FNiagaraDiffEntry*> Chain;
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Root->Children)
		{
			GatherLeafChains(*Child, Chain, Chains);
		}
		const TArray<const FNiagaraDiffEntry*>* ChangedInput = Chains.FindByPredicate([](const TArray<const FNiagaraDiffEntry*>& Candidate) { return Candidate.Last()->Kind == ENiagaraDiffKind::Changed && Candidate.Last()->Category == ENiagaraDiffCategory::Input; });
		const TArray<const FNiagaraDiffEntry*>* AddedRenderer = Chains.FindByPredicate([](const TArray<const FNiagaraDiffEntry*>& Candidate) { return Candidate.Last()->Kind == ENiagaraDiffKind::Added && Candidate.Last()->Category == ENiagaraDiffCategory::Renderer; });
		if (ChangedInput == nullptr || AddedRenderer == nullptr)
		{
			Check(TEXT("ChangeColouringSetup"), false, TEXT("the mutations didn't produce a changed input and an added renderer"));
			return;
		}

		const TSharedRef<SNiagaraSystemDiffStackPane> OldPane = SNew(SNiagaraSystemDiffStackPane).System(OldSystem);
		const TSharedRef<SNiagaraSystemDiffStackPane> NewPane = SNew(SNiagaraSystemDiffStackPane).System(NewSystem);
		OldPane->MarkChanges(*Root, true);
		NewPane->MarkChanges(*Root, false);

		const FNiagaraDiffStackFocus InputFocus = MakeStackFocus(*ChangedInput);
		for (const bool bIsOldSide : { true, false })
		{
			const SNiagaraSystemDiffStackPane& Pane = bIsOldSide ? *OldPane : *NewPane;
			UNiagaraStackEntry* Row = Pane.FindRowForFocus(InputFocus);
			UNiagaraStackEntry* Parent = Row ? Row->GetTypedOuter<UNiagaraStackEntry>() : nullptr;
			const TOptional<FLinearColor> RowColor = Row ? Pane.GetChangeColor(*Row) : TOptional<FLinearColor>();
			const TOptional<FLinearColor> ParentColor = Parent ? Pane.GetChangeColor(*Parent) : TOptional<FLinearColor>();
			const bool bPassed = RowColor.IsSet() && RowColor->A == 1.0f && ParentColor.IsSet() && ParentColor->A < 1.0f;
			Check(bIsOldSide ? TEXT("ChangedInputMarkedOnOldSide") : TEXT("ChangedInputMarkedOnNewSide"), bPassed, FString::Printf(TEXT("row %s, parent %s"), *DescribeChangeColor(RowColor), *DescribeChangeColor(ParentColor)));
		}

		const FNiagaraDiffStackFocus RendererFocus = MakeStackFocus(*AddedRenderer);
		UNiagaraStackEntry* NewRendererRow = NewPane->FindRowForFocus(RendererFocus);
		const TOptional<FLinearColor> NewRendererColor = NewRendererRow ? NewPane->GetChangeColor(*NewRendererRow) : TOptional<FLinearColor>();
		Check(TEXT("AddedRendererMarkedOnNewSide"), NewRendererColor.IsSet() && NewRendererColor->A == 1.0f, DescribeChangeColor(NewRendererColor));

		TSet<FGuid> ChangedModuleGuids;
		for (const TArray<const FNiagaraDiffEntry*>& ChangeChain : Chains)
		{
			for (const FNiagaraDiffEntry* Link : ChangeChain)
			{
				ChangedModuleGuids.Add(Link->Locator.ModuleNodeGuid);
			}
		}
		const FStackModules SpawnModules = GetStackModules(*NewHandle, ENiagaraScriptUsage::ParticleSpawnScript);
		UNiagaraNodeFunctionCall* const* UnchangedModule = SpawnModules.Modules.FindByPredicate([&ChangedModuleGuids](const UNiagaraNodeFunctionCall* Module) { return !ChangedModuleGuids.Contains(Module->NodeGuid); });
		if (UnchangedModule == nullptr)
		{
			Check(TEXT("UnchangedModuleNotMarked"), false, TEXT("no unchanged particle spawn module to check"));
			return;
		}
		FNiagaraDiffStackFocus UnchangedFocus;
		UnchangedFocus.EmitterHandleId = NewHandle->GetId();
		UnchangedFocus.EmitterName = NewHandle->GetName().ToString();
		UnchangedFocus.ModuleNodeGuid = (*UnchangedModule)->NodeGuid;
		for (const bool bIsOldSide : { true, false })
		{
			const SNiagaraSystemDiffStackPane& Pane = bIsOldSide ? *OldPane : *NewPane;
			UNiagaraStackEntry* Row = Pane.FindRowForFocus(UnchangedFocus);
			const TOptional<FLinearColor> RowColor = Row ? Pane.GetChangeColor(*Row) : TOptional<FLinearColor>();
			Check(bIsOldSide ? TEXT("UnchangedModuleNotMarkedOnOldSide") : TEXT("UnchangedModuleNotMarkedOnNewSide"), Row != nullptr && !RowColor.IsSet(), Row ? DescribeChangeColor(RowColor) : FString(TEXT("row not found")));
		}
	}
}

namespace UE::Niagara::Diff::Tests
{
	void ShutdownHeadlessSlate()
	{
		using namespace NiagaraDiffTestsPrivate;

		if (bCreatedHeadlessSlate && FSlateApplication::IsInitialized())
		{
			// Let view models released by the tests finish tearing down before Slate goes away.
			CollectGarbage(RF_NoFlags);
			FSlateApplication::Shutdown();
			bCreatedHeadlessSlate = false;
		}
	}

	int32 RunSelfTests(const FString& PackagePath, int32 MaxSystems, bool bWithViewModel)
	{
		if (bWithViewModel)
		{
			NiagaraDiffTestsPrivate::EnsureHeadlessSlate();
		}

		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		AssetRegistry.SearchAllAssets(true);

		FARFilter Filter;
		Filter.PackagePaths.Add(FName(PackagePath));
		Filter.bRecursivePaths = true;
		Filter.ClassPaths.Add(UNiagaraSystem::StaticClass()->GetClassPathName());
		TArray<FAssetData> Assets;
		AssetRegistry.GetAssets(Filter, Assets);
		Assets.Sort([](const FAssetData& A, const FAssetData& B) { return A.PackageName.LexicalLess(B.PackageName); });

		int32 NumTested = 0;
		int32 NumFailed = 0;
		int32 NumCosmeticOnly = 0;
		int32 NumLoadErrors = 0;
		for (const FAssetData& Asset : Assets)
		{
			if (MaxSystems >= 0 && NumTested >= MaxSystems)
			{
				break;
			}

			UNiagaraSystem* Original = Cast<UNiagaraSystem>(Asset.GetAsset());
			UNiagaraSystem* Copy = Original ? LoadSystemCopy(Asset.GetSoftObjectPath()) : nullptr;
			if (Copy == nullptr)
			{
				UE_LOGF(LogNiagaraEditor, Warning, "[LOAD ERROR] %ls", *Asset.GetObjectPathString());
				++NumLoadErrors;
				continue;
			}
			++NumTested;
			UE_LOGF(LogNiagaraEditor, Verbose, "Self test: %ls", *Asset.GetObjectPathString());

			TSharedPtr<FNiagaraSystemViewModel> EditorViewModel = bWithViewModel ? CreateDiffSystemViewModel(*Original, false).ToSharedPtr() : nullptr;
			const TSharedRef<FNiagaraDiffEntry> Root = DiffSystems(*Copy, *Original);
			if (EditorViewModel.IsValid())
			{
				EditorViewModel->Cleanup();
			}
			const int32 NumDifferences = Root->CountDifferences(false);
			const int32 NumCosmetic = Root->CountDifferences(true) - NumDifferences;
			if (NumDifferences > 0)
			{
				++NumFailed;
				UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: %d difference(s) against itself", *Asset.GetObjectPathString(), NumDifferences);
				Root->DumpToLog(true);
			}
			else if (NumCosmetic > 0)
			{
				++NumCosmeticOnly;
				UE_LOGF(LogNiagaraEditor, Warning, "[COSMETIC] %ls: %d cosmetic difference(s) against itself", *Asset.GetObjectPathString(), NumCosmetic);
				Root->DumpToLog(true);
			}

			if (NumTested % 25 == 0)
			{
				CollectGarbage(RF_NoFlags);
			}
		}

		UE_LOGF(LogNiagaraEditor, Display, "Self test: %d tested, %d failed, %d cosmetic only, %d load errors", NumTested, NumFailed, NumCosmeticOnly, NumLoadErrors);
		return NumFailed + NumLoadErrors;
	}

	int32 RunMutationTests(const FSoftObjectPath& SystemPath)
	{
		using namespace NiagaraDiffTestsPrivate;

		EnsureHeadlessSlate();

		int32 NumFailed = 0;
		int32 NumSkipped = 0;
		for (const FMutationCase& Case : MutationCases)
		{
			UNiagaraSystem* OldSystem = LoadSystemCopy(SystemPath);
			UNiagaraSystem* NewSystem = LoadSystemCopy(SystemPath);
			if (OldSystem == nullptr || NewSystem == nullptr)
			{
				UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: could not load '%ls'", Case.Name, *SystemPath.ToString());
				++NumFailed;
				continue;
			}

			if (Case.Prepare != nullptr)
			{
				Case.Prepare(*OldSystem);
				Case.Prepare(*NewSystem);
			}

			FMutationContext Context{ *NewSystem };
			Case.Mutate(Context);
			if (!Context.SkipReason.IsEmpty())
			{
				UE_LOGF(LogNiagaraEditor, Warning, "[SKIP] %ls: %ls", Case.Name, *Context.SkipReason);
				++NumSkipped;
				continue;
			}

			const TSharedRef<FNiagaraDiffEntry> Root = DiffSystems(*OldSystem, *NewSystem);
			bool bPassed = EvaluateCase(Case, Context, *Root);
			for (const FString& Unresolved : FindUnresolvedFocuses(*OldSystem, *NewSystem, *Root))
			{
				UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: no stack row for %ls", Case.Name, *Unresolved);
				bPassed = false;
			}
			if (!bPassed)
			{
				++NumFailed;
			}
		}

		UE_LOGF(LogNiagaraEditor, Display, "Mutation test on %ls: %d case(s), %d failed, %d skipped", *SystemPath.ToString(), int32(UE_ARRAY_COUNT(MutationCases)), NumFailed, NumSkipped);

		// Cases skip when the system lacks what they mutate, but a system that exercises none of them proves nothing.
		const int32 NumRunBeyondNoChange = int32(UE_ARRAY_COUNT(MutationCases)) - NumSkipped - 1;
		if (NumRunBeyondNoChange <= 0)
		{
			UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: every mutation case was skipped", *SystemPath.ToString());
			++NumFailed;
		}
		return NumFailed;
	}

	int32 RunReadOnlyTests(const FSoftObjectPath& SystemPath)
	{
		using namespace NiagaraDiffTestsPrivate;

		EnsureHeadlessSlate();

		int32 NumFailed = 0;
		for (const bool bIsReadOnly : { true, false })
		{
			UNiagaraSystem* Pristine = LoadSystemCopy(SystemPath);
			UNiagaraSystem* Edited = LoadSystemCopy(SystemPath);
			if (Pristine == nullptr || Edited == nullptr)
			{
				return NumFailed + 1;
			}

			TSharedRef<FNiagaraSystemViewModel> ViewModel = CreateDiffSystemViewModel(*Edited, bIsReadOnly);
			const int32 NumEntries = GatherStackEntries(*ViewModel).Num();
			const int32 NumExposedAddUtilities = AttemptStackEdits(*ViewModel, bIsReadOnly == false);
			ViewModel->Cleanup();

			const TSharedRef<FNiagaraDiffEntry> Root = DiffSystems(*Pristine, *Edited);
			const int32 NumDifferences = Root->CountDifferences(true);
			const bool bPassed = bIsReadOnly ? NumDifferences == 0 && NumExposedAddUtilities == 0 : NumDifferences > 0;
			const TCHAR* CaseName = bIsReadOnly ? TEXT("ReadOnlyStackRejectsEdits") : TEXT("EditableStackAcceptsEdits");
			if (bPassed)
			{
				UE_LOGF(LogNiagaraEditor, Display, "[PASS] %ls (%d stack entries, %d difference(s))", CaseName, NumEntries, NumDifferences);
				continue;
			}

			++NumFailed;
			UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: %d stack entries, %d difference(s), %d add utilities exposed", CaseName, NumEntries, NumDifferences, NumExposedAddUtilities);
			Root->DumpToLog(true);
		}

		UE_LOGF(LogNiagaraEditor, Display, "Read-only test on %ls: %d failed", *SystemPath.ToString(), NumFailed);
		return NumFailed;
	}

	int32 RunUnitTests()
	{
		using namespace NiagaraDiffTestsPrivate;

		int32 NumFailed = 0;
		FUnitTestReporter Check(NumFailed);

		const FSoftObjectPath TemplatePath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion"));
		UNiagaraSystem* Original = Cast<UNiagaraSystem>(TemplatePath.TryLoad());
		UNiagaraSystem* Copy = LoadSystemCopy(TemplatePath);
		FNiagaraEmitterHandle* CopyHandle = Copy ? FindStandardEmitterHandle(*Copy) : nullptr;
		UNiagaraGraph* Graph = CopyHandle ? GetEmitterGraph(*CopyHandle) : nullptr;
		if (Original == nullptr || Graph == nullptr)
		{
			Check(TEXT("UnitTestSetup"), false, TEXT("could not load the template or its emitter graph"));
			return NumFailed;
		}

		// Scratch pad changes are detected through this fingerprint, so it must react to compile-affecting edits.
		UEdGraphNode* FunctionNode = nullptr;
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (Node != nullptr && Node->IsA<UNiagaraNodeFunctionCall>())
			{
				FunctionNode = Node;
				break;
			}
		}
		const FString FingerprintBefore = BuildGraphFingerprint(*Graph);
		if (FunctionNode != nullptr)
		{
			FunctionNode->SetEnabledState(ENodeEnabledState::Disabled, false);
		}
		Check(TEXT("FingerprintTracksNodeEnabledState"), FunctionNode != nullptr && BuildGraphFingerprint(*Graph) != FingerprintBefore, TEXT("disabling a node did not change the fingerprint"));

		UEdGraphPin* TypedPin = nullptr;
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			UEdGraphPin* const* Found = Node ? Node->Pins.FindByPredicate([](const UEdGraphPin* Pin) { return Pin->PinType.PinSubCategoryObject.IsValid(); }) : nullptr;
			if (Found != nullptr)
			{
				TypedPin = *Found;
				break;
			}
		}
		const FString FingerprintBeforeType = BuildGraphFingerprint(*Graph);
		if (TypedPin != nullptr)
		{
			UScriptStruct* FloatStruct = FNiagaraTypeDefinition::GetFloatDef().GetScriptStruct();
			TypedPin->PinType.PinSubCategoryObject = TypedPin->PinType.PinSubCategoryObject == FloatStruct ? FNiagaraTypeDefinition::GetVec3Def().GetScriptStruct() : FloatStruct;
		}
		Check(TEXT("FingerprintTracksPinType"), TypedPin != nullptr && BuildGraphFingerprint(*Graph) != FingerprintBeforeType, TEXT("changing a pin type did not change the fingerprint"));

		// The Python and Blueprint entry points, called the way a script would.
		const FString NoDifferences = TEXT("0 difference(s)");
		const FString SelfReport = UNiagaraDiffLibrary::DiffSystems(Original, LoadSystemCopy(TemplatePath));
		Check(TEXT("LibraryDiffSystemsUnchanged"), SelfReport.Contains(NoDifferences), SelfReport);

		UNiagaraSystem* Edited = LoadSystemCopy(TemplatePath);
		FMutationContext Context{ *Edited };
		MutateSystemProperty(Context);
		const FString EditedReport = UNiagaraDiffLibrary::DiffSystems(Original, Edited);
		Check(TEXT("LibraryDiffSystemsChanged"), EditedReport.Contains(TEXT("Warmup Time")) && !EditedReport.Contains(NoDifferences), EditedReport);

		const FString SavedReport = UNiagaraDiffLibrary::DiffSystemAgainstSaved(Original);
		Check(TEXT("LibraryDiffAgainstSaved"), SavedReport.Contains(NoDifferences), SavedReport);

		FPackagePath TemplateFile;
		const bool bHasFile = FPackageName::DoesPackageExist(FPackagePath::FromPackageNameChecked(TemplatePath.GetLongPackageName()), &TemplateFile);
		const FString FileReport = bHasFile ? UNiagaraDiffLibrary::DiffSystemAgainstFile(TemplateFile.GetLocalFullPath(), Original) : FString();
		Check(TEXT("LibraryDiffAgainstFile"), FileReport.Contains(NoDifferences), FileReport);

		Check(TEXT("LibraryNullSystem"), UNiagaraDiffLibrary::DiffSystems(nullptr, Original).IsEmpty() && UNiagaraDiffLibrary::DiffSystemAgainstSaved(nullptr).IsEmpty(), TEXT("expected empty reports for a null system"));

		CheckChangeColouring(Check);

		UE_LOGF(LogNiagaraEditor, Display, "Unit tests: %d failed", NumFailed);
		return NumFailed;
	}

	bool CreateTestContent(const FString& PackagePath)
	{
		using namespace NiagaraDiffTestsPrivate;

		const FTestContentPair Pairs[] =
		{
			{ TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion"), TEXT("NS_DiffStandard"), { &MutateEmitterProperty, &MutateModuleMovedWithinStack, &MutateModuleEnabled, &MutateLocalValue, &MutateStaticSwitch, &MutateRendererProperty, &MutateRendererAdded, &MutateUserParameterAdded, &MutateSystemProperty } },
			{ TEXT("/Niagara/DefaultAssets/Templates/Systems/FountainLightweight.FountainLightweight"), TEXT("NS_DiffStateless"), { &MutateStatelessModuleEnabled, &MutateStatelessDistribution, &MutateStatelessRendererProperty, &MutateSystemProperty } },
		};

		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
		TArray<UPackage*> PackagesToSave;
		for (const FTestContentPair& Pair : Pairs)
		{
			UNiagaraSystem* Template = LoadObject<UNiagaraSystem>(nullptr, Pair.TemplatePath);
			UNiagaraSystem* Base = Template ? DuplicateSystem(AssetTools, *Template, PackagePath, FString(Pair.BaseName) + TEXT("_Base")) : nullptr;
			UNiagaraSystem* Edited = Base ? DuplicateSystem(AssetTools, *Base, PackagePath, FString(Pair.BaseName) + TEXT("_Edited")) : nullptr;
			if (Edited == nullptr)
			{
				return false;
			}

			FMutationContext Context{ *Edited };
			for (void (*Mutate)(FMutationContext&) : Pair.Mutations)
			{
				Mutate(Context);
				if (!Context.SkipReason.IsEmpty())
				{
					UE_LOGF(LogNiagaraEditor, Warning, "%ls: skipped a mutation: %ls", Pair.BaseName, *Context.SkipReason);
					Context.SkipReason.Reset();
				}
			}

			UE_LOGF(LogNiagaraEditor, Display, "%ls -> %ls:", *Base->GetPathName(), *Edited->GetPathName());
			DiffSystems(*Base, *Edited)->DumpToLog(true);
			PackagesToSave.Add(Base->GetPackage());
			PackagesToSave.Add(Edited->GetPackage());
		}
		return UEditorLoadingAndSavingUtils::SavePackages(PackagesToSave, false);
	}
}
