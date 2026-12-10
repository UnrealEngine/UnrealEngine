// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/NiagaraDiffTests.h"

#include "Algo/AllOf.h"
#include "AssetOperations/NiagaraScratchPadAssetOperations.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetToolsModule.h"
#include "Diff/NiagaraDiffApply.h"
#include "Diff/NiagaraDiffAssetLoading.h"
#include "Diff/NiagaraDiffLibrary.h"
#include "Diff/NiagaraDiffStackFocus.h"
#include "Diff/NiagaraDiffUtilities.h"
#include "Diff/NiagaraEmitterDiffer.h"
#include "Diff/NiagaraScriptDiffer.h"
#include "Diff/NiagaraSystemDiffer.h"
#include "Diff/SNiagaraEmitterDiff.h"
#include "Diff/SNiagaraScriptDiff.h"
#include "Diff/SNiagaraSystemDiff.h"
#include "Diff/SNiagaraSystemDiffStackPane.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphSchema_Niagara.h"
#include "Editor.h"
#include "Editor/Transactor.h"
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
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraNodeReroute.h"
#include "NiagaraParameterBinding.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraRibbonRendererProperties.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "NiagaraUserRedirectionParameterStore.h"
#include "NiagaraValidationRules.h"
#include "ScopedTransaction.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/NiagaraStatelessModule.h"
#include "ToolMenus.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraScratchPadScriptViewModel.h"
#include "ViewModels/NiagaraScratchPadViewModel.h"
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

	UNiagaraGraph& GetExposedGraph(UNiagaraScript& Script)
	{
		return *CastChecked<UNiagaraScriptSource>(Script.GetSource(Script.GetExposedVersion().VersionGuid))->NodeGraph;
	}

	TArray<UEdGraphPin*> FindMapGetPins(UNiagaraGraph& Graph, FName ParameterName)
	{
		TArray<UEdGraphPin*> Pins;
		for (UEdGraphNode* Node : Graph.Nodes)
		{
			if (Node == nullptr || !Node->IsA<UNiagaraNodeParameterMapGet>())
			{
				continue;
			}
			for (UEdGraphPin* Pin : Node->Pins)
			{
				if (Pin->Direction == EGPD_Output && !Pin->bHidden && Pin->PinName == ParameterName)
				{
					Pins.Add(Pin);
				}
			}
		}
		return Pins;
	}

	UNiagaraNodeReroute* AddRerouteNode(UNiagaraGraph& Graph)
	{
		FGraphNodeCreator<UNiagaraNodeReroute> NodeCreator(Graph);
		UNiagaraNodeReroute* Node = NodeCreator.CreateNode();
		NodeCreator.Finalize();
		return Node;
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
	const FGuid EventHandlerModuleGuid(0x4E494147, 0x41524144, 0x49464654, 0x45535438);
	const FGuid EventHandlerUsageId(0x4E494147, 0x41524144, 0x49464654, 0x45535439);
	const FGuid PreparedRendererMergeId(0x4E494147, 0x41524144, 0x49464654, 0x45535435);
	const FGuid PreparedShapeLocationGuid(0x4E494147, 0x41524144, 0x49464654, 0x45535436);
	const FGuid ReguidedModuleNodeGuid(0x4E494147, 0x41524144, 0x49464654, 0x45535441);
	const FGuid ReguidedRendererMergeId(0x4E494147, 0x41524144, 0x49464654, 0x45535442);
	const FGuid SecondPreparedRendererMergeId(0x4E494147, 0x41524144, 0x49464654, 0x45535437);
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

	/** The merge id has no setter, and the stack panes find renderers by it. */
	void SetRendererMergeId(UNiagaraRendererProperties& Renderer, const FGuid& MergeId)
	{
		static const FStructProperty* MergeIdProperty = FindFProperty<FStructProperty>(UNiagaraMergeable::StaticClass(), FName("MergeId"));
		*MergeIdProperty->ContainerPtrToValuePtr<FGuid>(&Renderer) = MergeId;
	}

	void AddPreparedRenderer(UNiagaraSystem& System, UClass* RendererClass, const FGuid& MergeId = PreparedRendererMergeId)
	{
		FNiagaraEmitterHandle* Handle = FindStandardEmitterHandle(System);
		if (Handle == nullptr)
		{
			return;
		}
		const FVersionedNiagaraEmitter Emitter = Handle->GetInstance();
		UNiagaraRendererProperties* Renderer = NewObject<UNiagaraRendererProperties>(Emitter.Emitter, RendererClass, NAME_None, RF_Transactional);
		SetRendererMergeId(*Renderer, MergeId);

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

	void PrepareScratchPad(UNiagaraSystem& System)
	{
		if (UNiagaraScript* Source = LoadObject<UNiagaraScript>(nullptr, TEXT("/Niagara/Modules/Update/Color/ScaleColor.ScaleColor")))
		{
			UNiagaraScript* ScratchPad = CastChecked<UNiagaraScript>(StaticDuplicateObject(Source, &System, FName("DiffTestScratchPad")));
			ScratchPad->ClearFlags(RF_Standalone);
			System.ScratchPadScripts.Add(ScratchPad);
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
		// Edited as the details panel would, which also updates the derived tick count.
		FFloatProperty* WarmupProperty = FindFProperty<FFloatProperty>(UNiagaraSystem::StaticClass(), FName("WarmupTime"));
		const FProperty* TickCountProperty = FindFProperty<FProperty>(UNiagaraSystem::StaticClass(), FName("WarmupTickCount"));
		Context.System.PreEditChange(WarmupProperty);
		*WarmupProperty->ContainerPtrToValuePtr<float>(&Context.System) += 1.0f;
		FPropertyChangedEvent ChangedEvent(WarmupProperty, EPropertyChangeType::ValueSet);
		Context.System.PostEditChangeProperty(ChangedEvent);
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > System Properties > %s"), *WarmupProperty->GetDisplayNameText().ToString()));
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > System Properties > %s"), *TickCountProperty->GetDisplayNameText().ToString()));
	}

	void MutateScratchPadGraph(FMutationContext& Context)
	{
		TObjectPtr<UNiagaraScript>* ScratchPad = Context.System.ScratchPadScripts.FindByPredicate([](const TObjectPtr<UNiagaraScript>& Script) { return Script != nullptr && Script->GetFName() == FName("DiffTestScratchPad"); });
		if (ScratchPad == nullptr)
		{
			Context.SkipReason = TEXT("the scratch pad could not be prepared");
			return;
		}
		AddRerouteNode(GetExposedGraph(**ScratchPad));
		Context.ExpectedPatterns.Add(TEXT("Added | * > System > Scratch Pad Scripts > DiffTestScratchPad > Graph > "));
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
		{ TEXT("ScratchPadGraphChanged"), &MutateScratchPadGraph, &PrepareScratchPad },
	};

	void MutateRenderersReordered(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		const TArray<UNiagaraRendererProperties*> Renderers(Handle->GetEmitterData()->GetRenderers());
		if (Renderers.Num() < 2)
		{
			Context.SkipReason = TEXT("fewer than two renderers");
			return;
		}
		Handle->GetInstance().Emitter->MoveRenderer(Renderers.Last(), 0, Handle->GetInstance().Version);
	}

	void MutateRendererRemoved(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		const TArray<UNiagaraRendererProperties*> Renderers(Handle->GetEmitterData()->GetRenderers());
		if (Renderers.IsEmpty())
		{
			Context.SkipReason = TEXT("no renderers");
			return;
		}
		Handle->GetInstance().Emitter->RemoveRenderer(Renderers[0], Handle->GetInstance().Version);
	}

	void MutateSimulationStageAdded(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (RequireStandardEmitter(Context, Handle))
		{
			PrepareSimulationStageModule(Context.System);
		}
	}

	/** Fixed ids, so adding it to both sides gives the same handler on each. */
	void AddDiffTestEventHandler(FNiagaraEmitterHandle& Handle, const FGuid& SourceEmitterId)
	{
		const FVersionedNiagaraEmitter Emitter = Handle.GetInstance();
		UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Handle.GetEmitterData()->GraphSource);
		const FGuid& UsageId = EventHandlerUsageId;
		FNiagaraEventScriptProperties EventHandler;
		EventHandler.SourceEmitterID = SourceEmitterId;
		EventHandler.Script = NewObject<UNiagaraScript>(Emitter.Emitter, MakeUniqueObjectName(Emitter.Emitter, UNiagaraScript::StaticClass(), "EventScript"), RF_Transactional);
		EventHandler.Script->SetUsage(ENiagaraScriptUsage::ParticleEventScript);
		EventHandler.Script->SetUsageId(UsageId);
		EventHandler.Script->SetLatestSource(Source);
		EventHandler.SourceEventName = FName("DiffTestEvent");
		Emitter.Emitter->AddEventHandler(EventHandler, Emitter.Version);
		FNiagaraStackGraphUtilities::ResetGraphForOutput(*Source->NodeGraph, ENiagaraScriptUsage::ParticleEventScript, UsageId);
		if (UNiagaraNodeOutput* OutputNode = Source->NodeGraph->FindEquivalentOutputNode(ENiagaraScriptUsage::ParticleEventScript, UsageId))
		{
			AddSetParametersModule(*OutputNode, *EventHandler.Script, Emitter, ENiagaraScriptUsage::ParticleEventScript, EventHandlerModuleGuid);
		}
	}

	void MutateEventHandlerAdded(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (RequireStandardEmitter(Context, Handle))
		{
			AddDiffTestEventHandler(*Handle, FGuid());
		}
	}

	/** Taking it back copies the module's dynamic input and data interface across too. */
	void MutateModuleWithDynamicInputRemoved(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		FStackModules Stack = GetStackModules(*Handle, ENiagaraScriptUsage::ParticleUpdateScript);
		UNiagaraNodeFunctionCall* const* ScaleColor = Stack.Modules.FindByPredicate([](const UNiagaraNodeFunctionCall* Module) { return GetModuleLabel(*Module) == TEXT("Scale Color"); });
		if (ScaleColor == nullptr)
		{
			Context.SkipReason = TEXT("no Scale Color module");
			return;
		}
		FNiagaraStackGraphUtilities::RemoveModuleFromStack(*Stack.Script, **ScaleColor);
	}

	UNiagaraScript* FindDiffTestScratchPad(UNiagaraSystem& System)
	{
		TObjectPtr<UNiagaraScript>* ScratchPad = System.ScratchPadScripts.FindByPredicate([](const TObjectPtr<UNiagaraScript>& Script) { return Script != nullptr && Script->GetFName() == FName("DiffTestScratchPad"); });
		return ScratchPad ? ScratchPad->Get() : nullptr;
	}

	void AddScratchPadModule(FMutationContext& Context)
	{
		UNiagaraScript* ScratchPad = FindDiffTestScratchPad(Context.System);
		FNiagaraEmitterHandle* Handle = nullptr;
		if (ScratchPad == nullptr || !RequireStandardEmitter(Context, Handle))
		{
			Context.SkipReason = TEXT("no scratch pad or standard emitter");
			return;
		}
		UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Handle->GetEmitterData()->GraphSource);
		UNiagaraNodeOutput* OutputNode = Source ? Source->NodeGraph->FindEquivalentOutputNode(ENiagaraScriptUsage::ParticleUpdateScript, FGuid()) : nullptr;
		if (OutputNode != nullptr)
		{
			FNiagaraStackGraphUtilities::AddScriptModuleToStack(ScratchPad, *OutputNode);
		}
	}

	/** Both sides have the scratch pad; only the new side calls it. */
	void MutateScratchPadModuleAdded(FMutationContext& Context)
	{
		AddScratchPadModule(Context);
	}

	/** Taking the new side has to bring the scratch pad across with the module calling it. */
	void MutateNewScratchPadAndModuleAdded(FMutationContext& Context)
	{
		PrepareScratchPad(Context.System);
		AddScratchPadModule(Context);
	}

	/** As above with a scratch pad added the way the editor adds one, private to its system, so copying the module into the other system drops its call. */
	void MutateNewPrivateScratchPadAndModuleAdded(FMutationContext& Context)
	{
		UNiagaraScript* Source = LoadObject<UNiagaraScript>(nullptr, TEXT("/Niagara/Modules/Update/Color/ScaleColor.ScaleColor"));
		if (Source == nullptr || UE::Niagara::AssetOperations::AddScratchPad(Context.System, Context.System.ScratchPadScripts, *Source, FName("DiffTestScratchPad"), false, false) == nullptr)
		{
			Context.SkipReason = TEXT("could not add the scratch pad");
			return;
		}
		AddScratchPadModule(Context);
	}

	void MutateStatelessModuleRemoved(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStatelessEmitter(Context, Handle))
		{
			return;
		}
		UNiagaraStatelessEmitter* Emitter = Handle->GetStatelessEmitter();
		FArrayProperty* ModulesProperty = FindFProperty<FArrayProperty>(UNiagaraStatelessEmitter::StaticClass(), FName("Modules"));
		TArray<TObjectPtr<UNiagaraStatelessModule>>& Modules = *ModulesProperty->ContainerPtrToValuePtr<TArray<TObjectPtr<UNiagaraStatelessModule>>>(Emitter);
		if (Modules.Num() < 2)
		{
			Context.SkipReason = TEXT("fewer than two lightweight modules");
			return;
		}
		Modules.RemoveAt(1);
		FPropertyChangedEvent ChangedEvent(ModulesProperty, EPropertyChangeType::ArrayRemove);
		Emitter->PostEditChangeProperty(ChangedEvent);
	}

	/** Taken back in one go, each module lands after a neighbour that may itself still be moving. */
	void MutateModulesReversed(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		FStackModules Stack = GetStackModules(*Handle, ENiagaraScriptUsage::ParticleUpdateScript);
		if (Stack.Modules.Num() < 3)
		{
			Context.SkipReason = TEXT("fewer than three particle update modules");
			return;
		}
		for (int32 Index = 1; Index < Stack.Modules.Num(); ++Index)
		{
			UNiagaraNodeFunctionCall* MovedModule = nullptr;
			FNiagaraStackGraphUtilities::MoveModule(*Stack.Script, *Stack.Modules[Index], Context.System, Handle->GetId(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), 0, false, MovedModule);
		}
	}

	void PrepareTwoRenderers(UNiagaraSystem& System)
	{
		AddPreparedRenderer(System, UNiagaraRibbonRendererProperties::StaticClass());
		AddPreparedRenderer(System, UNiagaraComponentRendererProperties::StaticClass(), SecondPreparedRendererMergeId);
	}

	void MutateRenderersReversed(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		const TArray<UNiagaraRendererProperties*> Renderers(Handle->GetEmitterData()->GetRenderers());
		if (Renderers.Num() < 3)
		{
			Context.SkipReason = TEXT("fewer than three renderers");
			return;
		}
		for (int32 Index = 1; Index < Renderers.Num(); ++Index)
		{
			Handle->GetInstance().Emitter->MoveRenderer(Renderers[Index], 0, Handle->GetInstance().Version);
		}
	}

	/** The copy calls a system scratch pad, which taking it has to point at the target's own. */
	void MutateEmitterCallingScratchPadAdded(FMutationContext& Context)
	{
		UNiagaraScript* ScratchPad = FindDiffTestScratchPad(Context.System);
		FNiagaraEmitterHandle* Handle = nullptr;
		if (ScratchPad == nullptr || !RequireStandardEmitter(Context, Handle))
		{
			Context.SkipReason = TEXT("no scratch pad or standard emitter");
			return;
		}
		const FNiagaraEmitterHandle SourceHandle = *Handle;
		const FGuid AddedId = Context.System.DuplicateEmitterHandle(SourceHandle, FName(GetEmitterName(SourceHandle) + TEXT("Copy"))).GetId();
		FNiagaraEmitterHandle* AddedHandle = Context.System.GetEmitterHandles().FindByPredicate([&AddedId](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == AddedId; });
		UNiagaraScriptSource* Source = AddedHandle ? Cast<UNiagaraScriptSource>(AddedHandle->GetEmitterData()->GraphSource) : nullptr;
		UNiagaraNodeOutput* OutputNode = Source ? Source->NodeGraph->FindEquivalentOutputNode(ENiagaraScriptUsage::ParticleUpdateScript, FGuid()) : nullptr;
		if (OutputNode != nullptr)
		{
			FNiagaraStackGraphUtilities::AddScriptModuleToStack(ScratchPad, *OutputNode);
		}
	}

	FNiagaraEmitterHandle* FindEmitterHandleById(UNiagaraSystem& System, const FGuid& Id)
	{
		return System.GetEmitterHandles().FindByPredicate([&Id](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == Id; });
	}

	/** The handler reads an emitter added alongside it, which has to exist before the handler can point at it. */
	void MutateEventHandlerReadsAddedEmitter(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		const FGuid ReceiverId = Handle->GetId();
		const FNiagaraEmitterHandle ReceiverHandle = *Handle;
		const FGuid GeneratorId = Context.System.DuplicateEmitterHandle(ReceiverHandle, FName(GetEmitterName(ReceiverHandle) + TEXT("Generator"))).GetId();
		if (FNiagaraEmitterHandle* Receiver = FindEmitterHandleById(Context.System, ReceiverId))
		{
			AddDiffTestEventHandler(*Receiver, GeneratorId);
		}
	}

	/** Prepared on both sides: the receiver reads a generator, which one side then renames. */
	void PrepareEventGenerator(UNiagaraSystem& System)
	{
		FMutationContext Context{ System };
		MutateEventHandlerReadsAddedEmitter(Context);
	}

	/** The handler's source emitter differs by name until the rename is taken, so the rename goes first. */
	void MutateEventGeneratorRenamed(FMutationContext& Context)
	{
		TArray<FNiagaraEmitterHandle>& Handles = Context.System.GetEmitterHandles();
		FNiagaraEmitterHandle* Generator = Handles.FindByPredicate([](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetName().ToString().EndsWith(TEXT("Generator")); });
		if (Generator == nullptr)
		{
			Context.SkipReason = TEXT("no generator emitter");
			return;
		}
		Generator->SetName(FName(Generator->GetName().ToString() + TEXT("Renamed")), Context.System);
	}

	/** Both copies are added, the receiver before the generator it reads, whose copy gets a new handle id. */
	void MutateEventReceiverAndGeneratorAdded(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		const FNiagaraEmitterHandle SourceHandle = *Handle;
		const FGuid ReceiverId = Context.System.DuplicateEmitterHandle(SourceHandle, FName(GetEmitterName(SourceHandle) + TEXT("Receiver"))).GetId();
		const FGuid GeneratorId = Context.System.DuplicateEmitterHandle(SourceHandle, FName(GetEmitterName(SourceHandle) + TEXT("Generator"))).GetId();
		if (FNiagaraEmitterHandle* Receiver = FindEmitterHandleById(Context.System, ReceiverId))
		{
			AddDiffTestEventHandler(*Receiver, GeneratorId);
		}
	}

	/** A script-level setting the whole-scratch take has to carry, with an instanced rule the target must own. */
	void MutateScratchPadValidationRuleAdded(FMutationContext& Context)
	{
		UNiagaraScript* ScratchPad = FindDiffTestScratchPad(Context.System);
		if (ScratchPad == nullptr)
		{
			Context.SkipReason = TEXT("no scratch pad");
			return;
		}
		ScratchPad->ValidationRules.Add(NewObject<UNiagaraValidationRule_NoWarmupTime>(ScratchPad));
	}

	/** Deleting leaves the script in its outer for undo, under the name taking it back has to use. */
	void MutateScratchPadDeleted(FMutationContext& Context)
	{
		UNiagaraScript* ScratchPad = FindDiffTestScratchPad(Context.System);
		if (ScratchPad == nullptr)
		{
			Context.SkipReason = TEXT("no scratch pad");
			return;
		}
		Context.System.ScratchPadScripts.Remove(ScratchPad);
	}

	const FSoftObjectPath ShapeLocationPath(TEXT("/Niagara/Modules/Spawn/Location/V2/ShapeLocation.ShapeLocation"));

	void PrepareShapeLocationModule(UNiagaraSystem& System)
	{
		FNiagaraEmitterHandle* Handle = FindStandardEmitterHandle(System);
		UNiagaraScript* ShapeLocation = Cast<UNiagaraScript>(ShapeLocationPath.TryLoad());
		UNiagaraScriptSource* Source = Handle ? Cast<UNiagaraScriptSource>(Handle->GetEmitterData()->GraphSource) : nullptr;
		UNiagaraNodeOutput* OutputNode = Source ? Source->NodeGraph->FindEquivalentOutputNode(ENiagaraScriptUsage::ParticleSpawnScript, FGuid()) : nullptr;
		if (ShapeLocation != nullptr && OutputNode != nullptr)
		{
			FNiagaraStackGraphUtilities::AddScriptModuleToStack(ShapeLocation, *OutputNode)->NodeGuid = PreparedShapeLocationGuid;
		}
	}

	/** Shape Location has several versions; the new side runs a different one. */
	void MutateModuleVersionChanged(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		FStackModules Stack = GetStackModules(*Handle, ENiagaraScriptUsage::ParticleSpawnScript);
		UNiagaraNodeFunctionCall* const* ModulePtr = Stack.Modules.FindByPredicate([](const UNiagaraNodeFunctionCall* Candidate) { return Candidate->NodeGuid == PreparedShapeLocationGuid; });
		UNiagaraNodeFunctionCall* Module = ModulePtr ? *ModulePtr : nullptr;
		if (Module == nullptr || Module->FunctionScript == nullptr)
		{
			Context.SkipReason = TEXT("no Shape Location module with another version");
			return;
		}
		const TArray<FNiagaraAssetVersion> Versions = Module->FunctionScript->GetAllAvailableVersions();
		const FGuid SelectedVersion = Module->SelectedScriptVersion;
		const FNiagaraAssetVersion* OtherVersion = Versions.FindByPredicate([&SelectedVersion](const FNiagaraAssetVersion& Version) { return Version.VersionGuid != SelectedVersion; });
		if (OtherVersion == nullptr)
		{
			Context.SkipReason = TEXT("no Shape Location module with another version");
			return;
		}
		Module->ChangeScriptVersion(OtherVersion->VersionGuid, FNiagaraScriptVersionUpgradeContext());
	}

	/** The module is paired by name, as it has a different node guid on each side, so taking its enabled state has to find it by each side's own guid. */
	void MutateReguidedModuleDisabled(FMutationContext& Context)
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
		Module.Modify();
		Module.NodeGuid = ReguidedModuleNodeGuid;
		FNiagaraStackGraphUtilities::SetModuleIsEnabled(Module, !FNiagaraStackGraphUtilities::GetModuleIsEnabled(Module).Get(true));
	}

	/** The ribbon is paired by class, as it has a different merge id on each side, and the renderer removed after it has to go back after it. */
	void MutateRendererAfterReguidedRemoved(FMutationContext& Context)
	{
		FNiagaraEmitterHandle* Handle = nullptr;
		if (!RequireStandardEmitter(Context, Handle))
		{
			return;
		}
		const FVersionedNiagaraEmitter Emitter = Handle->GetInstance();
		UNiagaraRendererProperties* Ribbon = nullptr;
		UNiagaraRendererProperties* Component = nullptr;
		for (UNiagaraRendererProperties* Renderer : Handle->GetEmitterData()->GetRenderers())
		{
			if (Renderer != nullptr && Renderer->GetMergeId() == PreparedRendererMergeId)
			{
				Ribbon = Renderer;
			}
			else if (Renderer != nullptr && Renderer->GetMergeId() == SecondPreparedRendererMergeId)
			{
				Component = Renderer;
			}
		}
		if (Ribbon == nullptr || Component == nullptr)
		{
			Context.SkipReason = TEXT("no prepared renderers");
			return;
		}
		Ribbon->Modify();
		SetRendererMergeId(*Ribbon, ReguidedRendererMergeId);
		Emitter.Emitter->RemoveRenderer(Component, Emitter.Version);
	}

	/** Merge test only: what these report isn't checked, only that every change can be taken back in either direction. */
	const FMutationCase MergeOnlyCases[] =
	{
		{ TEXT("RenderersReordered"), &MutateRenderersReordered, &PrepareRibbonRenderer },
		{ TEXT("RendererRemoved"), &MutateRendererRemoved },
		{ TEXT("SimulationStageAdded"), &MutateSimulationStageAdded },
		{ TEXT("EventHandlerAdded"), &MutateEventHandlerAdded },
		{ TEXT("ModuleWithDynamicInputRemoved"), &MutateModuleWithDynamicInputRemoved },
		{ TEXT("ScratchPadModuleAdded"), &MutateScratchPadModuleAdded, &PrepareScratchPad },
		{ TEXT("NewScratchPadAndModuleAdded"), &MutateNewScratchPadAndModuleAdded },
		{ TEXT("NewPrivateScratchPadAndModuleAdded"), &MutateNewPrivateScratchPadAndModuleAdded },
		{ TEXT("StatelessModuleRemoved"), &MutateStatelessModuleRemoved },
		{ TEXT("ModuleVersionChanged"), &MutateModuleVersionChanged, &PrepareShapeLocationModule },
		{ TEXT("ModulesReversed"), &MutateModulesReversed },
		{ TEXT("RenderersReversed"), &MutateRenderersReversed, &PrepareTwoRenderers },
		{ TEXT("EmitterCallingScratchPadAdded"), &MutateEmitterCallingScratchPadAdded, &PrepareScratchPad },
		{ TEXT("EventHandlerReadsAddedEmitter"), &MutateEventHandlerReadsAddedEmitter },
		{ TEXT("ScratchPadDeleted"), &MutateScratchPadDeleted, &PrepareScratchPad },
		{ TEXT("EventGeneratorRenamed"), &MutateEventGeneratorRenamed, &PrepareEventGenerator },
		{ TEXT("EventReceiverAndGeneratorAdded"), &MutateEventReceiverAndGeneratorAdded },
		{ TEXT("ScratchPadValidationRuleAdded"), &MutateScratchPadValidationRuleAdded, &PrepareScratchPad },
		{ TEXT("ReguidedModuleDisabled"), &MutateReguidedModuleDisabled },
		{ TEXT("RendererAfterReguidedRemoved"), &MutateRendererAfterReguidedRemoved, &PrepareTwoRenderers },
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

	bool EvaluateCase(const TCHAR* CaseName, TConstArrayView<FString> ExpectedPatterns, const FNiagaraDiffEntry& Root)
	{
		TArray<FString> LeafPaths;
		Root.GatherLeafPaths(false, LeafPaths);

		TArray<FString> ChangesWithoutValues;
		GatherUnreadableChanges(Root, ChangesWithoutValues);
		for (const FString& Label : ChangesWithoutValues)
		{
			UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: '%ls' is reported as changed but old and new read the same", CaseName, *Label);
		}

		TArray<FString> MissingPatterns;
		for (const FString& Pattern : ExpectedPatterns)
		{
			const FString PatternWithValues = Pattern + TEXT("*");
			if (!LeafPaths.ContainsByPredicate([&PatternWithValues](const FString& LeafPath) { return LeafPath.MatchesWildcard(PatternWithValues, ESearchCase::CaseSensitive); }))
			{
				MissingPatterns.Add(Pattern);
			}
		}

		if (MissingPatterns.IsEmpty() && ChangesWithoutValues.IsEmpty() && LeafPaths.Num() == ExpectedPatterns.Num())
		{
			UE_LOGF(LogNiagaraEditor, Display, "[PASS] %ls (%d difference(s))", CaseName, LeafPaths.Num());
			return true;
		}

		UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: expected %d difference(s), got %d", CaseName, ExpectedPatterns.Num(), LeafPaths.Num());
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

	/** An unbound parameter binding loses its type when saved, which isn't a change; binding it is. */
	void CheckUnboundBindingNoise(const FUnitTestReporter& Check)
	{
		const UClass* DataInterfaceClass = FindObject<UClass>(nullptr, TEXT("/Script/Niagara.NiagaraDataInterfaceMaterialInstanceDynamic"));
		const FStructProperty* BindingProperty = DataInterfaceClass ? FindFProperty<FStructProperty>(DataInterfaceClass, FName("InstancedMaterialParamBinding")) : nullptr;
		if (BindingProperty == nullptr || BindingProperty->Struct != FNiagaraParameterBinding::StaticStruct())
		{
			Check(TEXT("UnboundBindingSetup"), false, TEXT("could not find the material instance dynamic data interface's binding"));
			return;
		}
		UObject* Fresh = NewObject<UObject>(GetTransientPackage(), DataInterfaceClass, NAME_None, RF_Transient);
		UObject* Saved = DuplicateObject<UObject>(Fresh, GetTransientPackage());
		TSharedRef<FNiagaraDiffEntry> Root = MakeShared<FNiagaraDiffEntry>(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Root, FText::GetEmpty());
		DiffObjects(Fresh, Saved, {}, *Root);
		Check(TEXT("UnboundBindingNoNoise"), Root->CountDifferences(false) == 0, BuildTextReport(*Root, TEXT("data interface"), TEXT("fresh"), TEXT("duplicate"), false));

		BindingProperty->ContainerPtrToValuePtr<FNiagaraParameterBinding>(Saved)->ResolvedParameter.SetName(FName("User.DiffTestBinding"));
		Root = MakeShared<FNiagaraDiffEntry>(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Root, FText::GetEmpty());
		DiffObjects(Fresh, Saved, {}, *Root);
		Check(TEXT("BoundBindingReported"), Root->CountDifferences(false) == 1, BuildTextReport(*Root, TEXT("data interface"), TEXT("fresh"), TEXT("bound"), false));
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
		if (OldSystem == nullptr || NewSystem == nullptr || NewHandle == nullptr)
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

	struct FScriptMutationContext
	{
		UNiagaraScript& Script;
		TArray<FString> ExpectedPatterns;
		bool bExpectCosmetic = false;
		FString SkipReason;

		/** Replaces DiffScripts(Old, New) for cases that compare something else, such as two versions. */
		TFunction<TSharedRef<FNiagaraDiffEntry>(UNiagaraScript& OldScript, UNiagaraScript& NewScript)> Diff;
	};

	struct FScriptMutationCase
	{
		const TCHAR* Name;
		void (*Mutate)(FScriptMutationContext& Context);

		/** Applied to both copies before Mutate. */
		void (*Prepare)(UNiagaraScript& Script) = nullptr;
	};

	const FGuid PreparedRerouteGuid(0x4E696167, 0x61726144, 0x69666654, 0x65737431);

	FVersionedNiagaraScriptData& GetExposedScriptData(UNiagaraScript& Script)
	{
		return *Script.GetScriptData(Script.GetExposedVersion().VersionGuid);
	}

	/** A single version's entries sit directly under the root; with several they sit under the version's entry. */
	FString GetVersionPrefix(const FNiagaraVersionedObject& Script)
	{
		if (Script.GetAllAvailableVersions().Num() == 1)
		{
			return FString();
		}
		const FNiagaraAssetVersion Version = Script.GetExposedVersion();
		return FString::Printf(TEXT("Version %d.%d > "), Version.MajorVersion, Version.MinorVersion);
	}

	FString GetVersionPropertiesPrefix(const UNiagaraScript& Script)
	{
		const FString VersionPrefix = GetVersionPrefix(Script);
		return VersionPrefix.IsEmpty() ? FString(TEXT("Script Properties > ")) : VersionPrefix + TEXT("Version Properties > ");
	}

	UNiagaraScriptVariable* FindModuleInput(UNiagaraGraph& Graph, TFunctionRef<bool(const UNiagaraScriptVariable&)> Predicate)
	{
		TArray<UNiagaraScriptVariable*> Candidates;
		for (const TPair<FNiagaraVariable, TObjectPtr<UNiagaraScriptVariable>>& Pair : Graph.GetAllMetaData())
		{
			if (Pair.Value != nullptr && Pair.Key.GetName().ToString().StartsWith(TEXT("Module.")) && !Pair.Value->GetIsSubscribedToParameterDefinitions() && Predicate(*Pair.Value))
			{
				Candidates.Add(Pair.Value);
			}
		}
		Candidates.Sort([](const UNiagaraScriptVariable& A, const UNiagaraScriptVariable& B) { return A.Variable.GetName().LexicalLess(B.Variable.GetName()); });
		return Candidates.IsEmpty() ? nullptr : Candidates[0];
	}

	TArray<UEdGraphNode*> GetSortedGraphNodes(UNiagaraGraph& Graph)
	{
		TArray<UEdGraphNode*> Nodes;
		for (UEdGraphNode* Node : Graph.Nodes)
		{
			if (Node != nullptr && !Node->IsA<UEdGraphNode_Comment>())
			{
				Nodes.Add(Node);
			}
		}
		Nodes.Sort([](const UEdGraphNode& A, const UEdGraphNode& B) { return A.NodeGuid < B.NodeGuid; });
		return Nodes;
	}

	UEdGraphPin* FindInputPin(UNiagaraGraph& Graph, TFunctionRef<bool(const UEdGraphPin&)> Predicate)
	{
		for (UEdGraphNode* Node : GetSortedGraphNodes(Graph))
		{
			for (UEdGraphPin* Pin : Node->Pins)
			{
				if (Pin->Direction == EGPD_Input && !Pin->bHidden && Predicate(*Pin))
				{
					return Pin;
				}
			}
		}
		return nullptr;
	}

	void PrepareRerouteNode(UNiagaraScript& Script)
	{
		AddRerouteNode(GetExposedGraph(Script))->NodeGuid = PreparedRerouteGuid;
	}

	int32 GetLatestMinorVersion(const FNiagaraVersionedObject& Script, int32 MajorVersion)
	{
		int32 LatestMinorVersion = 0;
		for (const FNiagaraAssetVersion& Version : Script.GetAllAvailableVersions())
		{
			if (Version.MajorVersion == MajorVersion)
			{
				LatestMinorVersion = FMath::Max(LatestMinorVersion, Version.MinorVersion);
			}
		}
		return LatestMinorVersion;
	}

	/** One past the exposed major's latest minor, so it never already exists; AddNewVersion copies that latest minor. */
	FGuid AddMinorVersion(FNiagaraVersionedObject& Script)
	{
		const int32 MajorVersion = Script.GetExposedVersion().MajorVersion;
		return Script.AddNewVersion(MajorVersion, GetLatestMinorVersion(Script, MajorVersion) + 1);
	}

	/** Versions are kept sorted, so this is the one AddNewVersion copied a new version from. */
	FGuid FindPreviousVersion(const FNiagaraVersionedObject& Script, const FGuid& VersionGuid)
	{
		const TArray<FNiagaraAssetVersion> Versions = Script.GetAllAvailableVersions();
		const int32 VersionIndex = Versions.IndexOfByPredicate([&VersionGuid](const FNiagaraAssetVersion& Version) { return Version.VersionGuid == VersionGuid; });
		return VersionIndex > 0 ? Versions[VersionIndex - 1].VersionGuid : FGuid();
	}

	void PrepareVersioning(UNiagaraScript& Script)
	{
		if (!Script.IsVersioningEnabled())
		{
			Script.EnableVersioning();
		}
	}

	/** AddNewVersion leaves the change description empty, which would otherwise be the one difference from the version it copies. */
	void PrepareMinorVersion(UNiagaraScript& Script)
	{
		PrepareVersioning(Script);
		const FGuid PreparedVersion = AddMinorVersion(Script);
		Script.GetScriptData(PreparedVersion)->VersionChangeDescription = Script.GetScriptData(FindPreviousVersion(Script, PreparedVersion))->VersionChangeDescription;
	}

	void MutateScriptNothing(FScriptMutationContext& Context)
	{
	}

	void MutateScriptDescription(FScriptMutationContext& Context)
	{
		GetExposedScriptData(Context.Script).Description = FText::FromString(TEXT("Diff test description"));
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | %s%s"), *GetVersionPropertiesPrefix(Context.Script), *GetPropertyDisplayName(FVersionedNiagaraScriptData::StaticStruct(), TEXT("Description"))));
	}

	void MutateVersionChangeDescription(FScriptMutationContext& Context)
	{
		GetExposedScriptData(Context.Script).VersionChangeDescription = FText::FromString(TEXT("Diff test change"));
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | %s%s"), *GetVersionPropertiesPrefix(Context.Script), *GetPropertyDisplayName(FVersionedNiagaraScriptData::StaticStruct(), TEXT("VersionChangeDescription"))));
	}

	void MutateParameterTooltip(FScriptMutationContext& Context)
	{
		UNiagaraScriptVariable* Variable = FindModuleInput(GetExposedGraph(Context.Script), [](const UNiagaraScriptVariable&) { return true; });
		if (Variable == nullptr)
		{
			Context.SkipReason = TEXT("no module inputs");
			return;
		}
		Variable->Metadata.Description = FText::FromString(TEXT("Diff test tooltip"));
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | %sParameters > %s > %s"), *GetVersionPrefix(Context.Script), *Variable->Variable.GetName().ToString(), *GetPropertyDisplayName(FNiagaraVariableMetaData::StaticStruct(), TEXT("Description"))));
	}

	void MutateParameterDefault(FScriptMutationContext& Context)
	{
		UNiagaraScriptVariable* Variable = FindModuleInput(GetExposedGraph(Context.Script), [](const UNiagaraScriptVariable& Candidate) { return Candidate.Variable.GetType() == FNiagaraTypeDefinition::GetFloatDef() && Candidate.DefaultMode == ENiagaraDefaultMode::Value && Candidate.GetDefaultValueData() != nullptr && !Candidate.GetIsStaticSwitch(); });
		if (Variable == nullptr)
		{
			Context.SkipReason = TEXT("no float module input with a value default");
			return;
		}
		float Value = 0.0f;
		FMemory::Memcpy(&Value, Variable->GetDefaultValueData(), sizeof(float));
		Value += 1.5f;
		Variable->SetDefaultValueData(reinterpret_cast<const uint8*>(&Value));
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | %sParameters > %s > Default Value"), *GetVersionPrefix(Context.Script), *Variable->Variable.GetName().ToString()));
	}

	void MutateParameterAdded(FScriptMutationContext& Context)
	{
		GetExposedGraph(Context.Script).AddParameter(FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), FName("Module.DiffTestParameter")));
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Added | %sParameters > Module.DiffTestParameter"), *GetVersionPrefix(Context.Script)));
	}

	void MutateParameterRenamed(FScriptMutationContext& Context)
	{
		UNiagaraGraph& Graph = GetExposedGraph(Context.Script);
		UNiagaraScriptVariable* Variable = FindModuleInput(Graph, [](const UNiagaraScriptVariable&) { return true; });
		if (Variable == nullptr)
		{
			Context.SkipReason = TEXT("no module inputs");
			return;
		}
		// Only the parameter itself is renamed, not its pins, so the guid is all that ties the two together.
		const FNiagaraVariable OldKey = Variable->Variable;
		const FName NewName(OldKey.GetName().ToString() + TEXT("Renamed"));
		Graph.GetAllMetaData().Remove(OldKey);
		Variable->Variable.SetName(NewName);
		Graph.GetAllMetaData().Add(Variable->Variable, Variable);
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | %sParameters > %s > Name"), *GetVersionPrefix(Context.Script), *NewName.ToString()));
	}

	void MutateNodeAdded(FScriptMutationContext& Context)
	{
		AddRerouteNode(GetExposedGraph(Context.Script));
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Added | %sGraph > "), *GetVersionPrefix(Context.Script)));
	}

	void MutateNodeRemoved(FScriptMutationContext& Context)
	{
		UNiagaraGraph& Graph = GetExposedGraph(Context.Script);
		TObjectPtr<UEdGraphNode>* PreparedNode = Graph.Nodes.FindByPredicate([](const TObjectPtr<UEdGraphNode>& Node) { return Node != nullptr && Node->NodeGuid == PreparedRerouteGuid; });
		Graph.RemoveNode(*PreparedNode);
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Removed | %sGraph > "), *GetVersionPrefix(Context.Script)));
	}

	void MutateNodeMoved(FScriptMutationContext& Context)
	{
		TArray<UEdGraphNode*> Nodes = GetSortedGraphNodes(GetExposedGraph(Context.Script));
		if (Nodes.IsEmpty())
		{
			Context.SkipReason = TEXT("empty graph");
			return;
		}
		Nodes[0]->NodePosX += 64;
		Context.bExpectCosmetic = true;
	}

	void MutatePinDefault(FScriptMutationContext& Context)
	{
		UEdGraphPin* Pin = FindInputPin(GetExposedGraph(Context.Script), [](const UEdGraphPin& Candidate) { return Candidate.LinkedTo.IsEmpty() && Candidate.DefaultObject == nullptr && !Candidate.DefaultValue.IsEmpty(); });
		if (Pin == nullptr)
		{
			Context.SkipReason = TEXT("no unlinked input pin with a default value");
			return;
		}
		Pin->DefaultValue += TEXT("1");
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | %sGraph > * > Default Value"), *GetVersionPrefix(Context.Script)));
	}

	void MutateLinkBroken(FScriptMutationContext& Context)
	{
		UEdGraphPin* Pin = FindInputPin(GetExposedGraph(Context.Script), [](const UEdGraphPin& Candidate) { return Candidate.LinkedTo.Num() == 1; });
		if (Pin == nullptr)
		{
			Context.SkipReason = TEXT("no input pin with a single link");
			return;
		}
		Pin->BreakLinkTo(Pin->LinkedTo[0]);
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | %sGraph > * > Links"), *GetVersionPrefix(Context.Script)));
	}

	void MutateGraphDataInterface(FScriptMutationContext& Context)
	{
		for (UEdGraphNode* Node : GetSortedGraphNodes(GetExposedGraph(Context.Script)))
		{
			for (TFieldIterator<FObjectPropertyBase> PropertyIt(Node->GetClass()); PropertyIt; ++PropertyIt)
			{
				UNiagaraDataInterface* DataInterface = Cast<UNiagaraDataInterface>(PropertyIt->GetObjectPropertyValue_InContainer(Node));
				const FString MutatedProperty = DataInterface ? MutateFirstSimpleProperty(*DataInterface, UNiagaraDataInterface::StaticClass()) : FString();
				if (!MutatedProperty.IsEmpty())
				{
					Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | %sGraph > * > %s > %s"), *GetVersionPrefix(Context.Script), *PropertyIt->GetDisplayNameText().ToString(), *MutatedProperty));
					return;
				}
			}
		}
		Context.SkipReason = TEXT("no data interface owned by a graph node");
	}

	void MutateVersionAdded(FScriptMutationContext& Context)
	{
		int32 LatestMajorVersion = 0;
		for (const FNiagaraAssetVersion& Version : Context.Script.GetAllAvailableVersions())
		{
			LatestMajorVersion = FMath::Max(LatestMajorVersion, Version.MajorVersion);
		}
		Context.Script.AddNewVersion(LatestMajorVersion + 1, 0);
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Added | Version %d.0"), LatestMajorVersion + 1));
	}

	/** The minor version PrepareMinorVersion added, the latest in the exposed major. */
	FGuid FindPreparedMinorVersion(const FNiagaraVersionedObject& Script)
	{
		const int32 MajorVersion = Script.GetExposedVersion().MajorVersion;
		const int32 MinorVersion = GetLatestMinorVersion(Script, MajorVersion);
		const TArray<FNiagaraAssetVersion> Versions = Script.GetAllAvailableVersions();
		const FNiagaraAssetVersion* PreparedVersion = Versions.FindByPredicate([MajorVersion, MinorVersion](const FNiagaraAssetVersion& Version) { return Version.MajorVersion == MajorVersion && Version.MinorVersion == MinorVersion; });
		return PreparedVersion ? PreparedVersion->VersionGuid : FGuid();
	}

	void MutateExposedVersion(FScriptMutationContext& Context)
	{
		Context.Script.ExposeVersion(FindPreparedMinorVersion(Context.Script));
		Context.ExpectedPatterns.Add(TEXT("Changed | Script Properties > Exposed Version"));
	}

	void CompareCopiedWithPreparedVersion(FScriptMutationContext& Context)
	{
		const FGuid PreparedVersion = FindPreparedMinorVersion(Context.Script);
		const FGuid CopiedVersion = FindPreviousVersion(Context.Script, PreparedVersion);
		Context.Diff = [CopiedVersion, PreparedVersion](UNiagaraScript& OldScript, UNiagaraScript& NewScript) { return DiffScriptVersions(NewScript, CopiedVersion, NewScript, PreparedVersion); };
	}

	void MutateNothingBetweenVersions(FScriptMutationContext& Context)
	{
		CompareCopiedWithPreparedVersion(Context);
	}

	void MutatePreparedVersion(FScriptMutationContext& Context)
	{
		const FGuid PreparedVersion = FindPreparedMinorVersion(Context.Script);
		Context.Script.GetScriptData(PreparedVersion)->Description = FText::FromString(TEXT("Diff test description"));
		AddRerouteNode(*CastChecked<UNiagaraScriptSource>(Context.Script.GetSource(PreparedVersion))->NodeGraph);
		CompareCopiedWithPreparedVersion(Context);
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | Script Properties > %s"), *GetPropertyDisplayName(FVersionedNiagaraScriptData::StaticStruct(), TEXT("Description"))));
		Context.ExpectedPatterns.Add(TEXT("Added | Graph > "));
	}

	const FScriptMutationCase ScriptMutationCases[] =
	{
		{ TEXT("ScriptNoChange"), &MutateScriptNothing },
		{ TEXT("ScriptDescription"), &MutateScriptDescription },
		{ TEXT("ScriptVersionChangeDescription"), &MutateVersionChangeDescription },
		{ TEXT("ScriptParameterTooltip"), &MutateParameterTooltip },
		{ TEXT("ScriptParameterDefault"), &MutateParameterDefault },
		{ TEXT("ScriptParameterAdded"), &MutateParameterAdded },
		{ TEXT("ScriptParameterRenamed"), &MutateParameterRenamed },
		{ TEXT("ScriptNodeAdded"), &MutateNodeAdded },
		{ TEXT("ScriptNodeRemoved"), &MutateNodeRemoved, &PrepareRerouteNode },
		{ TEXT("ScriptNodeMovedIsCosmetic"), &MutateNodeMoved },
		{ TEXT("ScriptPinDefault"), &MutatePinDefault },
		{ TEXT("ScriptLinkBroken"), &MutateLinkBroken },
		{ TEXT("ScriptGraphDataInterface"), &MutateGraphDataInterface },
		{ TEXT("ScriptVersionAdded"), &MutateVersionAdded, &PrepareVersioning },
		{ TEXT("ScriptExposedVersion"), &MutateExposedVersion, &PrepareMinorVersion },
		{ TEXT("ScriptVersionsIdentical"), &MutateNothingBetweenVersions, &PrepareMinorVersion },
		{ TEXT("ScriptVersionsEdited"), &MutatePreparedVersion, &PrepareMinorVersion },
	};

	/** Builds the script diff window headless and checks its graph highlights point at the changed node and pin on the right sides. */
	void CheckScriptDiffHighlights(const FUnitTestReporter& Check)
	{
		EnsureHeadlessSlate();

		const FSoftObjectPath ScriptPath(TEXT("/Niagara/Modules/Update/Color/ScaleColor.ScaleColor"));
		UNiagaraScript* OldScript = LoadScriptCopy(ScriptPath);
		UNiagaraScript* NewScript = LoadScriptCopy(ScriptPath);
		UEdGraphPin* ChangedPin = NewScript ? FindInputPin(GetExposedGraph(*NewScript), [](const UEdGraphPin& Candidate) { return Candidate.LinkedTo.IsEmpty() && Candidate.DefaultObject == nullptr && !Candidate.DefaultValue.IsEmpty(); }) : nullptr;
		if (OldScript == nullptr || NewScript == nullptr || ChangedPin == nullptr)
		{
			Check(TEXT("ScriptDiffHighlightsSetup"), false, TEXT("could not load the script or find a pin to change"));
			return;
		}
		ChangedPin->DefaultValue += TEXT("1");
		UNiagaraNodeReroute* AddedNode = AddRerouteNode(GetExposedGraph(*NewScript));

		const TSharedRef<SNiagaraScriptDiff> Window = SNew(SNiagaraScriptDiff).OldScript(OldScript).NewScript(NewScript);
		const TArray<FDiffSingleResult>& Results = Window->GetDiffResults();
		const bool bAddedOnNewSideOnly = Results.ContainsByPredicate([AddedNode](const FDiffSingleResult& Result) { return Result.Category == EDiffType::ADDITION && Result.Node2 == AddedNode && Result.Node1 == nullptr; });
		Check(TEXT("ScriptDiffHighlightsAddedNode"), bAddedOnNewSideOnly, FString::Printf(TEXT("%d result(s)"), Results.Num()));
		const bool bPinOnBothSides = Results.ContainsByPredicate([ChangedPin](const FDiffSingleResult& Result) { return Result.Category == EDiffType::MODIFICATION && Result.Pin2 == ChangedPin && Result.Pin1 != nullptr && Result.Pin1->PinName == ChangedPin->PinName; });
		Check(TEXT("ScriptDiffHighlightsChangedPin"), bPinOnBothSides, FString::Printf(TEXT("%d result(s)"), Results.Num()));
		Check(TEXT("ScriptDiffHighlightsOnlyChanges"), Results.Num() == 2, FString::Printf(TEXT("expected 2 results, got %d"), Results.Num()));
	}

	/** Transactions that can be undone; one recording nothing is dropped, so it doesn't count. */
	/** Changes when a transaction is recorded, unlike the queue length, which the undo buffer can trim as one begins. */
	FGuid GetUndoTransactionId()
	{
		return GEditor != nullptr && GEditor->Trans != nullptr ? GEditor->Trans->GetUndoContext(false).TransactionId : FGuid();
	}

	/** A module removed and added again elsewhere is paired by name though its id differs, so taking the move must refuse rather than remove or duplicate it. */
	void CheckPairedByNameMoveRefused(const FUnitTestReporter& Check)
	{
		EnsureHeadlessSlate();

		const FSoftObjectPath SystemPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion"));
		for (const bool bApplyToNew : { true, false })
		{
			UNiagaraSystem* OldSystem = LoadSystemCopy(SystemPath);
			UNiagaraSystem* NewSystem = LoadSystemCopy(SystemPath);
			FNiagaraEmitterHandle* Handle = NewSystem ? FindStandardEmitterHandle(*NewSystem) : nullptr;
			const FStackModules Stack = Handle ? GetStackModules(*Handle, ENiagaraScriptUsage::ParticleUpdateScript) : FStackModules();
			UNiagaraScriptSource* Source = Handle ? Cast<UNiagaraScriptSource>(Handle->GetEmitterData()->GraphSource) : nullptr;
			UNiagaraNodeOutput* OutputNode = Source ? Source->NodeGraph->FindEquivalentOutputNode(ENiagaraScriptUsage::ParticleUpdateScript, FGuid()) : nullptr;
			if (OldSystem == nullptr || OutputNode == nullptr || Stack.Modules.Num() < 2)
			{
				Check(TEXT("PairedByNameSetup"), false, TEXT("could not load the system"));
				return;
			}
			UNiagaraScript* ReaddedScript = Stack.Modules.Last()->FunctionScript;
			FNiagaraStackGraphUtilities::RemoveModuleFromStack(*Stack.Script, *Stack.Modules.Last());
			FNiagaraStackGraphUtilities::AddScriptModuleToStack(ReaddedScript, *OutputNode, 0);

			const TSharedRef<FNiagaraDiffEntry> Root = DiffSystems(*OldSystem, *NewSystem);
			TArray<TArray<const FNiagaraDiffEntry*>> Chains;
			TArray<const FNiagaraDiffEntry*> Chain;
			for (const TSharedRef<FNiagaraDiffEntry>& Child : Root->Children)
			{
				GatherLeafChains(*Child, Chain, Chains);
			}
			const TArray<const FNiagaraDiffEntry*>* MovedChain = Chains.FindByPredicate([](const TArray<const FNiagaraDiffEntry*>& Candidate) { return Candidate.Last()->Category == ENiagaraDiffCategory::Module && Candidate.Last()->Kind == ENiagaraDiffKind::Moved; });
			if (MovedChain == nullptr)
			{
				Check(TEXT("PairedByNameSetup"), false, TEXT("the re-added module wasn't paired with the removed one"));
				return;
			}

			UNiagaraSystem& Target = bApplyToNew ? *NewSystem : *OldSystem;
			FNiagaraEmitterHandle* TargetHandle = FindStandardEmitterHandle(Target);
			const int32 NumModulesBefore = GetStackModules(*TargetHandle, ENiagaraScriptUsage::ParticleUpdateScript).Modules.Num();
			TArray<FText> Errors;
			{
				FDiffApplyContext ApplyContext;
				ApplyContext.OldSystem = OldSystem;
				ApplyContext.NewSystem = NewSystem;
				ApplyContext.bApplyToNew = bApplyToNew;
				const TArray<const FNiagaraDiffEntry*> Moved[] = { *MovedChain };
				ApplyChanges(Moved, ApplyContext, Errors);
			}
			const int32 NumModulesAfter = GetStackModules(*TargetHandle, ENiagaraScriptUsage::ParticleUpdateScript).Modules.Num();
			const TCHAR* TestName = bApplyToNew ? TEXT("PairedByNameMoveRefusedTakingOld") : TEXT("PairedByNameMoveRefusedTakingNew");
			Check(TestName, NumModulesAfter == NumModulesBefore && !Errors.IsEmpty(), FString::Printf(TEXT("%d module(s) before, %d after, %d error(s)"), NumModulesBefore, NumModulesAfter, Errors.Num()));
		}
	}

	/** The new side renames A to B and adds another A; taking only the added A away must delete it, not mistake the renamed one for it by name. */
	void CheckAddedEmitterNamedLikeRenamedOne(const FUnitTestReporter& Check)
	{
		EnsureHeadlessSlate();

		const FSoftObjectPath SystemPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion"));
		UNiagaraSystem* OldSystem = LoadSystemCopy(SystemPath);
		UNiagaraSystem* NewSystem = LoadSystemCopy(SystemPath);
		FNiagaraEmitterHandle* Handle = NewSystem ? FindStandardEmitterHandle(*NewSystem) : nullptr;
		if (OldSystem == nullptr || Handle == nullptr)
		{
			Check(TEXT("AddedEmitterNamedLikeRenamedSetup"), false, TEXT("could not load the system"));
			return;
		}
		const FGuid RenamedId = Handle->GetId();
		const FName OriginalName = Handle->GetName();
		const FNiagaraEmitterHandle Original = *Handle;
		Handle->SetName(FName(OriginalName.ToString() + TEXT("Renamed")), *NewSystem);
		const FGuid AddedId = NewSystem->DuplicateEmitterHandle(Original, OriginalName).GetId();
		FNiagaraEmitterHandle* Added = FindEmitterHandleById(*NewSystem, AddedId);
		if (Added == nullptr || Added->GetName() != OriginalName)
		{
			Check(TEXT("AddedEmitterNamedLikeRenamedSetup"), false, TEXT("the added emitter didn't get the original name"));
			return;
		}

		const TSharedRef<FNiagaraDiffEntry> Root = DiffSystems(*OldSystem, *NewSystem);
		TArray<TArray<const FNiagaraDiffEntry*>> Taken;
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Root->Children)
		{
			if (Child->Category == ENiagaraDiffCategory::Emitter && Child->Kind == ENiagaraDiffKind::Added)
			{
				Taken.Add({ &Child.Get() });
			}
		}
		TArray<FText> Errors;
		{
			FDiffApplyContext ApplyContext;
			ApplyContext.OldSystem = OldSystem;
			ApplyContext.NewSystem = NewSystem;
			ApplyContext.bApplyToNew = true;
			ApplyChanges(Taken, ApplyContext, Errors);
		}
		const bool bAddedRemoved = FindEmitterHandleById(*NewSystem, AddedId) == nullptr;
		const bool bRenamedKept = FindEmitterHandleById(*NewSystem, RenamedId) != nullptr;
		Check(TEXT("AddedEmitterNamedLikeRenamedRemoved"), Taken.Num() == 1 && bAddedRemoved && bRenamedKept && Errors.IsEmpty(), FString::Printf(TEXT("%d taken, added removed %d, renamed kept %d, %d error(s)"), Taken.Num(), bAddedRemoved, bRenamedKept, Errors.Num()));
	}

	/** Two emitters that swapped names can't take either rename while the other still has the name, and mustn't be given a made-up unique one instead. */
	void CheckEmitterNameSwapRefused(const FUnitTestReporter& Check)
	{
		EnsureHeadlessSlate();

		const FSoftObjectPath SystemPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion"));
		UNiagaraSystem* OldSystem = LoadSystemCopy(SystemPath);
		UNiagaraSystem* NewSystem = LoadSystemCopy(SystemPath);
		if (OldSystem == nullptr || NewSystem == nullptr || NewSystem->GetEmitterHandles().Num() < 2)
		{
			Check(TEXT("EmitterNameSwapSetup"), false, TEXT("could not load a system with two emitters"));
			return;
		}
		const FGuid FirstId = NewSystem->GetEmitterHandle(0).GetId();
		const FGuid SecondId = NewSystem->GetEmitterHandle(1).GetId();
		const FName FirstName = NewSystem->GetEmitterHandle(0).GetName();
		const FName SecondName = NewSystem->GetEmitterHandle(1).GetName();
		NewSystem->GetEmitterHandle(0).SetName(FName(TEXT("DiffTestSwapTemp")), *NewSystem);
		NewSystem->GetEmitterHandle(1).SetName(FirstName, *NewSystem);
		NewSystem->GetEmitterHandle(0).SetName(SecondName, *NewSystem);
		if (NewSystem->GetEmitterHandle(0).GetName() != SecondName || NewSystem->GetEmitterHandle(1).GetName() != FirstName)
		{
			Check(TEXT("EmitterNameSwapSetup"), false, TEXT("could not swap the emitter names"));
			return;
		}

		const TSharedRef<FNiagaraDiffEntry> Root = DiffSystems(*OldSystem, *NewSystem);
		TArray<TArray<const FNiagaraDiffEntry*>> Chains;
		TArray<const FNiagaraDiffEntry*> Chain;
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Root->Children)
		{
			GatherLeafChains(*Child, Chain, Chains);
		}
		Chains.RemoveAll([](const TArray<const FNiagaraDiffEntry*>& Candidate) { return Candidate.Last()->Locator.Setting != ENiagaraDiffSetting::EmitterName; });
		TArray<FText> Errors;
		{
			FDiffApplyContext ApplyContext;
			ApplyContext.OldSystem = OldSystem;
			ApplyContext.NewSystem = NewSystem;
			ApplyChanges(Chains, ApplyContext, Errors);
		}
		const FNiagaraEmitterHandle* First = FindEmitterHandleById(*NewSystem, FirstId);
		const FNiagaraEmitterHandle* Second = FindEmitterHandleById(*NewSystem, SecondId);
		const bool bNamesKept = First && Second && First->GetName() == SecondName && Second->GetName() == FirstName;
		Check(TEXT("EmitterNameSwapRefused"), Chains.Num() == 2 && Errors.Num() == 2 && bNamesKept, FString::Printf(TEXT("%d rename(s), %d error(s), names kept %d"), Chains.Num(), Errors.Num(), bNamesKept));
	}

	/** Taking an emitter whose event handler reads from an emitter the target lacks reports it, unless that emitter is taken with it. */
	void CheckMissingEventGeneratorReported(const FUnitTestReporter& Check)
	{
		EnsureHeadlessSlate();

		const FSoftObjectPath SystemPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion"));
		for (const bool bTakeGenerator : { false, true })
		{
			UNiagaraSystem* OldSystem = LoadSystemCopy(SystemPath);
			UNiagaraSystem* NewSystem = LoadSystemCopy(SystemPath);
			FNiagaraEmitterHandle* Handle = NewSystem ? FindStandardEmitterHandle(*NewSystem) : nullptr;
			if (OldSystem == nullptr || Handle == nullptr)
			{
				Check(TEXT("MissingEventGeneratorSetup"), false, TEXT("could not load the system"));
				return;
			}
			const FNiagaraEmitterHandle SourceHandle = *Handle;
			const FName ReceiverName(GetEmitterName(SourceHandle) + TEXT("Receiver"));
			const FName GeneratorName(GetEmitterName(SourceHandle) + TEXT("Generator"));
			const FGuid ReceiverId = NewSystem->DuplicateEmitterHandle(SourceHandle, ReceiverName).GetId();
			const FGuid GeneratorId = NewSystem->DuplicateEmitterHandle(SourceHandle, GeneratorName).GetId();
			FNiagaraEmitterHandle* Receiver = FindEmitterHandleById(*NewSystem, ReceiverId);
			if (Receiver == nullptr)
			{
				Check(TEXT("MissingEventGeneratorSetup"), false, TEXT("could not add the receiver"));
				return;
			}
			AddDiffTestEventHandler(*Receiver, GeneratorId);

			const TSharedRef<FNiagaraDiffEntry> Root = DiffSystems(*OldSystem, *NewSystem);
			TArray<TArray<const FNiagaraDiffEntry*>> Taken;
			for (const TSharedRef<FNiagaraDiffEntry>& Child : Root->Children)
			{
				const FName Label(*Child->Label.ToString());
				if (Child->Category == ENiagaraDiffCategory::Emitter && Child->Kind == ENiagaraDiffKind::Added && (Label == ReceiverName || (bTakeGenerator && Label == GeneratorName)))
				{
					Taken.Add({ &Child.Get() });
				}
			}
			TArray<FText> Errors;
			{
				FDiffApplyContext ApplyContext;
				ApplyContext.OldSystem = OldSystem;
				ApplyContext.NewSystem = NewSystem;
				ApplyContext.bApplyToNew = false;
				ApplyChanges(Taken, ApplyContext, Errors);
			}
			const int32 ExpectedTaken = bTakeGenerator ? 2 : 1;
			const bool bReported = !Errors.IsEmpty();
			const TCHAR* TestName = bTakeGenerator ? TEXT("EventGeneratorTakenWithReceiver") : TEXT("MissingEventGeneratorReported");
			Check(TestName, Taken.Num() == ExpectedTaken && bReported != bTakeGenerator, FString::Printf(TEXT("%d emitter(s) taken, %d error(s)"), Taken.Num(), Errors.Num()));
		}
	}

	/** Takes a selected difference through the system diff window, and where the editor's undo is available, checks undoing it refreshes the window. */
	void CheckTakeInWindow(const FUnitTestReporter& Check)
	{
		EnsureHeadlessSlate();

		const FSoftObjectPath SystemPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion"));
		UNiagaraSystem* SavedSystem = LoadSystemCopy(SystemPath);
		UNiagaraSystem* LoadedCopy = LoadSystemCopy(SystemPath);
		// Outside /Temp, so the window treats it as the asset being edited and takes changes into it.
		UPackage* AssetPackage = CreatePackage(TEXT("/Game/NiagaraDiffTests/TakeInWindow"));
		UNiagaraSystem* EditedSystem = LoadedCopy ? DuplicateObject<UNiagaraSystem>(LoadedCopy, AssetPackage, LoadedCopy->GetFName()) : nullptr;
		if (SavedSystem == nullptr || EditedSystem == nullptr)
		{
			Check(TEXT("TakeInWindowSetup"), false, TEXT("could not load the system"));
			return;
		}
		EditedSystem->ClearFlags(RF_Standalone);
		FMutationContext Context{ *EditedSystem };
		MutateModuleEnabled(Context);

		const TSharedRef<SNiagaraSystemDiff> Window = SNew(SNiagaraSystemDiff).OldSystem(SavedSystem).NewSystem(EditedSystem);
		TArray<TArray<const FNiagaraDiffEntry*>> Chains;
		TArray<const FNiagaraDiffEntry*> Chain;
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Window->GetRoot()->Children)
		{
			GatherLeafChains(*Child, Chain, Chains);
		}
		if (!Context.SkipReason.IsEmpty() || Chains.Num() != 1)
		{
			Check(TEXT("TakeInWindowSetup"), false, FString::Printf(TEXT("expected one difference, got %d (%s)"), Chains.Num(), *Context.SkipReason));
			return;
		}

		Window->SelectChain(Chains[0]);
		const FGuid UndoIdBefore = GetUndoTransactionId();
		Window->TakeSelected();
		const int32 NumAfterTake = Window->GetRoot()->CountDifferences(false);
		Check(TEXT("TakeInWindowTakesSelected"), NumAfterTake == 0, FString::Printf(TEXT("%d difference(s) left after taking"), NumAfterTake));

		if (GEditor != nullptr && GEditor->Trans != nullptr)
		{
			const bool bRecorded = GetUndoTransactionId() != UndoIdBefore;
			Check(TEXT("TakeInWindowRecordsTransaction"), bRecorded, TEXT("the take left nothing to undo"));
			if (bRecorded)
			{
				GEditor->UndoTransaction();
				const int32 NumAfterUndo = Window->GetRoot()->CountDifferences(false);
				Check(TEXT("TakeInWindowUndoRefreshes"), NumAfterUndo == 1, FString::Printf(TEXT("%d difference(s) after undoing, expected 1"), NumAfterUndo));
			}
		}
		// The take dirtied it, and it isn't meant to be saved.
		AssetPackage->SetDirtyFlag(false);
	}

	int32 GetNumEditCopyNodes(UNiagaraScratchPadViewModel& ScratchPads, UNiagaraScript& OriginalScript)
	{
		const TSharedPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModel = ScratchPads.GetViewModelForScript(&OriginalScript);
		UNiagaraScript* EditScript = ScriptViewModel.IsValid() ? ScriptViewModel->GetEditScript().Script.Get() : nullptr;
		const UNiagaraScriptSource* Source = EditScript ? Cast<UNiagaraScriptSource>(EditScript->GetSource(EditScript->GetExposedVersion().VersionGuid)) : nullptr;
		return Source && Source->NodeGraph ? Source->NodeGraph->Nodes.Num() : INDEX_NONE;
	}

	/** Undoing and redoing a scratch pad take with no diff window open rebuilds the open editor's edit copy from the restored script. */
	void CheckScratchPadUndoResetsEditCopy(const FUnitTestReporter& Check)
	{
		if (GEditor == nullptr || GEditor->Trans == nullptr)
		{
			return;
		}

		const FSoftObjectPath SystemPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion"));
		UNiagaraSystem* SourceSystem = LoadSystemCopy(SystemPath);
		UNiagaraSystem* EditedSystem = LoadSystemCopy(SystemPath);
		if (SourceSystem == nullptr || EditedSystem == nullptr)
		{
			Check(TEXT("ScratchPadUndoSetup"), false, TEXT("could not load the system"));
			return;
		}
		PrepareScratchPad(*SourceSystem);
		PrepareScratchPad(*EditedSystem);
		FMutationContext Context{ *SourceSystem };
		MutateScratchPadGraph(Context);
		UNiagaraScript* ScratchPad = FindDiffTestScratchPad(*EditedSystem);
		if (!Context.SkipReason.IsEmpty() || ScratchPad == nullptr)
		{
			Check(TEXT("ScratchPadUndoSetup"), false, FString::Printf(TEXT("could not prepare the scratch pad (%s)"), *Context.SkipReason));
			return;
		}

		const TSharedRef<FNiagaraSystemViewModel> EditorViewModel = CreateDiffSystemViewModel(*EditedSystem, false);
		UNiagaraScratchPadViewModel& ScratchPads = *EditorViewModel->GetScriptScratchPadViewModel();
		const int32 NumNodesBefore = GetNumEditCopyNodes(ScratchPads, *ScratchPad);

		const TSharedRef<FNiagaraDiffEntry> Root = DiffSystems(*SourceSystem, *EditedSystem);
		TArray<TArray<const FNiagaraDiffEntry*>> Chains;
		TArray<const FNiagaraDiffEntry*> Chain;
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Root->Children)
		{
			GatherLeafChains(*Child, Chain, Chains);
		}
		const FGuid UndoIdBefore = GetUndoTransactionId();
		TArray<FText> Errors;
		{
			const FScopedTransaction Transaction(FText::FromString(TEXT("Take scratch pad")));
			FDiffApplyContext ApplyContext;
			ApplyContext.OldSystem = SourceSystem;
			ApplyContext.NewSystem = EditedSystem;
			ApplyChanges(Chains, ApplyContext, Errors);
		}
		const int32 NumNodesTaken = GetNumEditCopyNodes(ScratchPads, *ScratchPad);
		Check(TEXT("ScratchPadTakeResetsEditCopy"), Errors.IsEmpty() && NumNodesBefore != INDEX_NONE && NumNodesTaken == NumNodesBefore + 1, FString::Printf(TEXT("%d error(s), %d node(s) before, %d after taking"), Errors.Num(), NumNodesBefore, NumNodesTaken));

		const bool bRecorded = GetUndoTransactionId() != UndoIdBefore;
		Check(TEXT("ScratchPadTakeRecordsTransaction"), bRecorded, TEXT("the take left nothing to undo"));
		if (bRecorded)
		{
			GEditor->UndoTransaction();
			const int32 NumNodesUndone = GetNumEditCopyNodes(ScratchPads, *ScratchPad);
			Check(TEXT("ScratchPadUndoResetsEditCopy"), NumNodesUndone == NumNodesBefore, FString::Printf(TEXT("%d node(s) after undoing, expected %d"), NumNodesUndone, NumNodesBefore));
			GEditor->RedoTransaction();
			const int32 NumNodesRedone = GetNumEditCopyNodes(ScratchPads, *ScratchPad);
			Check(TEXT("ScratchPadRedoResetsEditCopy"), NumNodesRedone == NumNodesTaken, FString::Printf(TEXT("%d node(s) after redoing, expected %d"), NumNodesRedone, NumNodesTaken));

			// Rebuilding the view model closes its graph tabs, so undo that leaves the script alone mustn't.
			const TSharedPtr<FNiagaraScratchPadScriptViewModel> ViewModelBefore = ScratchPads.GetViewModelForScript(ScratchPad);
			{
				const FScopedTransaction Transaction(FText::FromString(TEXT("Unrelated edit")));
				EditedSystem->Modify();
				EditedSystem->bFixedBounds = !EditedSystem->bFixedBounds;
			}
			GEditor->UndoTransaction();
			Check(TEXT("ScratchPadKeptOnUnrelatedUndo"), ScratchPads.GetViewModelForScript(ScratchPad) == ViewModelBefore, TEXT("undoing a system edit rebuilt the scratch pad's view model"));

			const TSharedPtr<FNiagaraScratchPadScriptViewModel> EditedViewModel = ScratchPads.GetViewModelForScript(ScratchPad);
			UNiagaraScript* EditScript = EditedViewModel.IsValid() ? EditedViewModel->GetEditScript().Script.Get() : nullptr;
			if (EditScript != nullptr)
			{
				AddRerouteNode(GetExposedGraph(*EditScript));
			}
			const bool bHasUnappliedEdits = EditedViewModel.IsValid() && EditedViewModel->HasUnappliedChanges();
			GEditor->UndoTransaction();
			const int32 NumNodesKept = GetNumEditCopyNodes(ScratchPads, *ScratchPad);
			Check(TEXT("ScratchPadUndoKeepsUnappliedEdits"), bHasUnappliedEdits && NumNodesKept == NumNodesTaken + 1, FString::Printf(TEXT("unapplied edits %d, %d node(s) after undoing, expected %d"), bHasUnappliedEdits, NumNodesKept, NumNodesTaken + 1));
		}
		EditorViewModel->Cleanup();
	}

	/** A changed parameter highlights every Map Get pin that reads it, on both sides. */
	void CheckScriptDiffParameterPins(const FUnitTestReporter& Check)
	{
		EnsureHeadlessSlate();

		const FSoftObjectPath ScriptPath(TEXT("/Niagara/Modules/Update/Color/ScaleColor.ScaleColor"));
		UNiagaraScript* OldScript = LoadScriptCopy(ScriptPath);
		UNiagaraScript* NewScript = LoadScriptCopy(ScriptPath);
		UNiagaraGraph* NewGraph = NewScript ? &GetExposedGraph(*NewScript) : nullptr;
		UNiagaraScriptVariable* Variable = NewGraph ? FindModuleInput(*NewGraph, [NewGraph](const UNiagaraScriptVariable& Candidate) { return !FindMapGetPins(*NewGraph, Candidate.Variable.GetName()).IsEmpty(); }) : nullptr;
		if (OldScript == nullptr || Variable == nullptr)
		{
			Check(TEXT("ScriptDiffParameterPinsSetup"), false, TEXT("could not load the script or find a module input read by a Map Get"));
			return;
		}
		const TArray<UEdGraphPin*> ReadingPins = FindMapGetPins(*NewGraph, Variable->Variable.GetName());
		Variable->Metadata.Description = FText::FromString(TEXT("Diff test tooltip"));

		const TSharedRef<SNiagaraScriptDiff> Window = SNew(SNiagaraScriptDiff).OldScript(OldScript).NewScript(NewScript);
		const TArray<FDiffSingleResult>& Results = Window->GetDiffResults();
		const bool bAllPinsOnBothSides = Algo::AllOf(ReadingPins, [&Results](const UEdGraphPin* Pin) { return Results.ContainsByPredicate([Pin](const FDiffSingleResult& Result) { return Result.Pin2 == Pin && Result.Pin1 != nullptr && Result.Pin1->PinName == Pin->PinName; }); });
		Check(TEXT("ScriptDiffParameterPins"), bAllPinsOnBothSides && Results.Num() == ReadingPins.Num(), FString::Printf(TEXT("%d result(s) for %d Map Get pin(s) reading %s"), Results.Num(), ReadingPins.Num(), *Variable->Variable.GetName().ToString()));
	}

	/** Entries that edit the graph; a read-only graph editor must not offer any of them. */
	const FName GraphEditingMenuEntries[] =
	{
		FName("Alignment"), FName("RenameWidget"), FName("RenameDynamicPin"), FName("RemoveDynamicPin"), FName("MoveDynamicPinUp"), FName("MoveDynamicPinDown"),
		FName("MoveOutputPinUp"), FName("MoveOutputPinDown"), FName("ChangeNamespace"), FName("ChangeNamespaceModifier"), FName("PromoteToParameter"), FName("ResetInputToDefault"),
		FName("ConvertNumericSpecific"), FName("ConvertAllNumericSpecific"), FName("ToggleEnabledState"), FName("RefreshNode"),
	};

	/** Calls the schema and node menu hooks with the context the graph editor would pass; the graph editor's own pin actions aren't included. */
	TArray<FName> GatherGraphEditingMenuEntries(const UEdGraphNode& Node, const UEdGraphPin* Pin, bool bIsReadOnly)
	{
		UToolMenu* Menu = NewObject<UToolMenu>();
		UGraphNodeContextMenuContext* Context = NewObject<UGraphNodeContextMenuContext>();
		Context->Init(Node.GetGraph(), &Node, Pin, bIsReadOnly);
		Node.GetSchema()->GetContextMenuActions(Menu, Context);
		Node.GetNodeContextMenuActions(Menu, Context);

		TArray<FName> EditingEntries;
		for (const FToolMenuSection& Section : Menu->Sections)
		{
			for (const FToolMenuEntry& Entry : Section.Blocks)
			{
				if (MakeArrayView(GraphEditingMenuEntries).Contains(Entry.Name))
				{
					EditingEntries.Add(Entry.Name);
				}
			}
		}
		return EditingEntries;
	}

	/** Context menus on Niagara nodes and pins drop their editing actions in a read-only graph editor, such as the diff window's. */
	void CheckReadOnlyContextMenus(const FUnitTestReporter& Check)
	{
		// Some menus build Slate widgets, such as the pin rename box.
		EnsureHeadlessSlate();
		UNiagaraScript* Script = LoadScriptCopy(FSoftObjectPath(TEXT("/Niagara/Modules/Update/Color/ScaleColor.ScaleColor")));
		if (Script == nullptr)
		{
			Check(TEXT("ReadOnlyContextMenusSetup"), false, TEXT("could not load the script"));
			return;
		}

		TArray<TPair<const UEdGraphNode*, const UEdGraphPin*>> Targets;
		for (UEdGraphNode* Node : GetSortedGraphNodes(GetExposedGraph(*Script)))
		{
			Targets.Emplace(Node, nullptr);
			for (const UEdGraphPin* Pin : Node->Pins)
			{
				Targets.Emplace(Node, Pin);
			}
		}

		TSet<FName> EditableEntries;
		TArray<FString> ReadOnlyLeaks;
		for (const TPair<const UEdGraphNode*, const UEdGraphPin*>& Target : Targets)
		{
			EditableEntries.Append(GatherGraphEditingMenuEntries(*Target.Key, Target.Value, false));
			for (const FName Entry : GatherGraphEditingMenuEntries(*Target.Key, Target.Value, true))
			{
				ReadOnlyLeaks.AddUnique(FString::Printf(TEXT("%s on %s"), *Entry.ToString(), *Target.Key->GetNodeTitle(ENodeTitleType::ListView).ToString()));
			}
		}
		// The editable menus show the entries are found at all, so an empty read-only result means they were removed.
		Check(TEXT("ReadOnlyContextMenusEditableBaseline"), EditableEntries.Num() >= 5, FString::Printf(TEXT("only %d editing entries found in editable menus"), EditableEntries.Num()));
		Check(TEXT("ReadOnlyContextMenusHaveNoEditing"), ReadOnlyLeaks.IsEmpty(), FString::Join(ReadOnlyLeaks, TEXT(", ")));
	}

	struct FEmitterMutationContext
	{
		UNiagaraEmitter& Emitter;
		TArray<FString> ExpectedPatterns;
		FString SkipReason;

		/** Replaces DiffEmitters(Old, New) for cases that compare something else, such as two versions. */
		TFunction<TSharedRef<FNiagaraDiffEntry>(UNiagaraEmitter& OldEmitter, UNiagaraEmitter& NewEmitter)> Diff;

		/** Set by cases comparing two versions of the mutated emitter, so the window check shows the same ones; otherwise each copy's exposed version. */
		FGuid WindowOldVersion;
		FGuid WindowNewVersion;

		/** False for changes the window has no stack row for, such as an added version. */
		bool bExpectWindowDifferences = true;
	};

	struct FEmitterMutationCase
	{
		const TCHAR* Name;
		void (*Mutate)(FEmitterMutationContext& Context);

		/** Applied to both copies before Mutate. */
		void (*Prepare)(UNiagaraEmitter& Emitter) = nullptr;
	};

	FNiagaraEmitterHandle GetExposedEmitterHandle(UNiagaraEmitter& Emitter)
	{
		return FNiagaraEmitterHandle(Emitter, Emitter.GetExposedVersion().VersionGuid);
	}

	void PrepareEmitterVersioning(UNiagaraEmitter& Emitter)
	{
		if (!Emitter.IsVersioningEnabled())
		{
			Emitter.EnableVersioning();
		}
	}

	/** AddNewVersion leaves the change description empty, which would otherwise be the one difference from the version it copies. */
	void PrepareEmitterMinorVersion(UNiagaraEmitter& Emitter)
	{
		PrepareEmitterVersioning(Emitter);
		const FGuid PreparedVersion = AddMinorVersion(Emitter);
		Emitter.GetEmitterData(PreparedVersion)->VersionChangeDescription = Emitter.GetEmitterData(FindPreviousVersion(Emitter, PreparedVersion))->VersionChangeDescription;
	}

	void MutateEmitterNothing(FEmitterMutationContext& Context)
	{
	}

	void MutateEmitterAssetProperty(FEmitterMutationContext& Context)
	{
		FVersionedNiagaraEmitterData* EmitterData = GetExposedEmitterHandle(Context.Emitter).GetEmitterData();
		EmitterData->bLocalSpace = !EmitterData->bLocalSpace;
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | %sEmitter Properties > %s"), *GetVersionPrefix(Context.Emitter), *GetPropertyDisplayName(FVersionedNiagaraEmitterData::StaticStruct(), TEXT("bLocalSpace"))));
	}

	void MutateEmitterLocalValue(FEmitterMutationContext& Context)
	{
		const FNiagaraEmitterHandle Handle = GetExposedEmitterHandle(Context.Emitter);
		FStackModules Stack = GetStackModules(Handle, ENiagaraScriptUsage::ParticleUpdateScript);
		for (UNiagaraNodeFunctionCall* Module : Stack.Modules)
		{
			const FString InputName = MutateLocalFloatInput(*Module, *Stack.Script, Handle.GetInstance(), ENiagaraScriptUsage::ParticleUpdateScript);
			if (!InputName.IsEmpty())
			{
				Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | %sParticle Update > %s > %s"), *GetVersionPrefix(Context.Emitter), *GetModuleLabel(*Module), *InputName));
				return;
			}
		}
		Context.SkipReason = TEXT("no local float input in particle update");
	}

	void MutateEmitterRendererAdded(FEmitterMutationContext& Context)
	{
		const FVersionedNiagaraEmitter Emitter = GetExposedEmitterHandle(Context.Emitter).GetInstance();
		const TArray<UNiagaraRendererProperties*>& Renderers = Emitter.GetEmitterData()->GetRenderers();
		if (Renderers.IsEmpty())
		{
			Context.SkipReason = TEXT("no renderers");
			return;
		}
		Context.Emitter.AddRenderer(Renderers[0]->StaticDuplicateWithNewMergeId(&Context.Emitter), Emitter.Version);
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Added | %sRenderers > "), *GetVersionPrefix(Context.Emitter)));
	}

	void MutateEmitterVersionAdded(FEmitterMutationContext& Context)
	{
		int32 LatestMajorVersion = 0;
		for (const FNiagaraAssetVersion& Version : Context.Emitter.GetAllAvailableVersions())
		{
			LatestMajorVersion = FMath::Max(LatestMajorVersion, Version.MajorVersion);
		}
		Context.Emitter.AddNewVersion(LatestMajorVersion + 1, 0);
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Added | Version %d.0"), LatestMajorVersion + 1));
		Context.bExpectWindowDifferences = false;
	}

	void CompareCopiedWithPreparedEmitterVersion(FEmitterMutationContext& Context)
	{
		const FGuid PreparedVersion = FindPreparedMinorVersion(Context.Emitter);
		const FGuid CopiedVersion = FindPreviousVersion(Context.Emitter, PreparedVersion);
		Context.Diff = [CopiedVersion, PreparedVersion](UNiagaraEmitter& OldEmitter, UNiagaraEmitter& NewEmitter) { return DiffEmitterVersions(NewEmitter, CopiedVersion, NewEmitter, PreparedVersion); };
		Context.WindowOldVersion = CopiedVersion;
		Context.WindowNewVersion = PreparedVersion;
	}

	void MutateNothingBetweenEmitterVersions(FEmitterMutationContext& Context)
	{
		CompareCopiedWithPreparedEmitterVersion(Context);
	}

	/** Comparing versions keeps the emitter level the window navigates by. */
	void MutatePreparedEmitterVersion(FEmitterMutationContext& Context)
	{
		FVersionedNiagaraEmitterData* EmitterData = Context.Emitter.GetEmitterData(FindPreparedMinorVersion(Context.Emitter));
		EmitterData->bLocalSpace = !EmitterData->bLocalSpace;
		CompareCopiedWithPreparedEmitterVersion(Context);
		Context.ExpectedPatterns.Add(FString::Printf(TEXT("Changed | * > Emitter Properties > %s"), *GetPropertyDisplayName(FVersionedNiagaraEmitterData::StaticStruct(), TEXT("bLocalSpace"))));
	}

	const FEmitterMutationCase EmitterMutationCases[] =
	{
		{ TEXT("EmitterNoChange"), &MutateEmitterNothing },
		{ TEXT("EmitterProperty"), &MutateEmitterAssetProperty },
		{ TEXT("EmitterLocalValue"), &MutateEmitterLocalValue },
		{ TEXT("EmitterRendererAdded"), &MutateEmitterRendererAdded },
		{ TEXT("EmitterVersionAdded"), &MutateEmitterVersionAdded, &PrepareEmitterVersioning },
		{ TEXT("EmitterVersionsIdentical"), &MutateNothingBetweenEmitterVersions, &PrepareEmitterMinorVersion },
		{ TEXT("EmitterVersionsEdited"), &MutatePreparedEmitterVersion, &PrepareEmitterMinorVersion },
	};

	/** Builds the emitter diff window headless, which builds the system diff window and stack panes on its placeholder systems. */
	void CheckEmitterDiffWindow(const FUnitTestReporter& Check)
	{
		EnsureHeadlessSlate();

		const FSoftObjectPath EmitterPath(TEXT("/Niagara/DefaultAssets/Templates/Emitters/Fountain.Fountain"));
		UNiagaraEmitter* OldEmitter = LoadEmitterCopy(EmitterPath);
		UNiagaraEmitter* NewEmitter = LoadEmitterCopy(EmitterPath);
		if (OldEmitter == nullptr || NewEmitter == nullptr)
		{
			Check(TEXT("EmitterDiffWindowSetup"), false, TEXT("could not load the emitter"));
			return;
		}
		FEmitterMutationContext Context{ *NewEmitter };
		MutateEmitterLocalValue(Context);
		if (!Context.SkipReason.IsEmpty())
		{
			Check(TEXT("EmitterDiffWindowSetup"), false, Context.SkipReason);
			return;
		}

		const TSharedRef<SNiagaraEmitterDiff> Window = SNew(SNiagaraEmitterDiff).OldEmitter(OldEmitter).NewEmitter(NewEmitter);
		const TSharedPtr<FNiagaraDiffEntry> Root = Window->GetSystemDiff()->GetRoot();
		const int32 NumDifferences = Root.IsValid() ? Root->CountDifferences(false) : 0;
		Check(TEXT("EmitterDiffWindowShowsChange"), NumDifferences == 1, FString::Printf(TEXT("expected the one changed input, got %d difference(s)"), NumDifferences));

		// The emitter editor edits a copy duplicated into a placeholder system, which the Diff button compares with the saved file.
		UNiagaraEmitter* SavedEmitter = LoadEmitterCopy(EmitterPath);
		UNiagaraSystem* EditorSystem = MakeEmitterDiffSystem(*OldEmitter, OldEmitter->GetExposedVersion().VersionGuid, FName(*OldEmitter->GetUniqueEmitterName()));
		UNiagaraEmitter* WorkingEmitter = EditorSystem->GetEmitterHandles()[0].GetInstance().Emitter;
		const int32 NumWorkingDifferences = SavedEmitter && WorkingEmitter ? DiffEmitters(*SavedEmitter, *WorkingEmitter)->CountDifferences(false) : INDEX_NONE;
		Check(TEXT("EmitterWorkingCopyMatchesSaved"), NumWorkingDifferences == 0, FString::Printf(TEXT("%d difference(s) between the saved emitter and an unedited working copy"), NumWorkingDifferences));
	}

	/** Builds the system diff window headless and checks selecting a scratch pad change shows its graphs, highlighting the change. */
	void CheckScratchPadDiffWindow(const FUnitTestReporter& Check)
	{
		EnsureHeadlessSlate();

		const FSoftObjectPath SystemPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion"));
		UNiagaraSystem* OldSystem = LoadSystemCopy(SystemPath);
		UNiagaraSystem* NewSystem = LoadSystemCopy(SystemPath);
		if (OldSystem == nullptr || NewSystem == nullptr)
		{
			Check(TEXT("ScratchPadDiffWindowSetup"), false, TEXT("could not load the system"));
			return;
		}
		PrepareScratchPad(*OldSystem);
		PrepareScratchPad(*NewSystem);
		FMutationContext Context{ *NewSystem };
		MutateScratchPadGraph(Context);
		if (!Context.SkipReason.IsEmpty())
		{
			Check(TEXT("ScratchPadDiffWindowSetup"), false, Context.SkipReason);
			return;
		}

		const TSharedRef<SNiagaraSystemDiff> Window = SNew(SNiagaraSystemDiff).OldSystem(OldSystem).NewSystem(NewSystem);
		TArray<TArray<const FNiagaraDiffEntry*>> Chains;
		TArray<const FNiagaraDiffEntry*> Chain;
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Window->GetRoot()->Children)
		{
			GatherLeafChains(*Child, Chain, Chains);
		}
		const TArray<const FNiagaraDiffEntry*>* AddedNodeChain = Chains.FindByPredicate([](const TArray<const FNiagaraDiffEntry*>& Candidate) { return Candidate.Last()->Kind == ENiagaraDiffKind::Added && Candidate.Last()->Category == ENiagaraDiffCategory::GraphNode; });
		if (AddedNodeChain == nullptr)
		{
			Check(TEXT("ScratchPadDiffWindowSetup"), false, TEXT("no added graph node in the diff"));
			return;
		}

		Window->SelectChain(*AddedNodeChain);
		const TSharedPtr<SNiagaraScriptDiffGraphs> Graphs = Window->GetShownScratchPadGraphs();
		const FGuid AddedNodeGuid = AddedNodeChain->Last()->Locator.NewGraphNodeGuid;
		const bool bHighlightsAddedNode = Graphs.IsValid() && Graphs->GetDiffResults().ContainsByPredicate([&AddedNodeGuid](const FDiffSingleResult& Result) { return Result.Category == EDiffType::ADDITION && Result.Node1 == nullptr && Result.Node2 != nullptr && Result.Node2->NodeGuid == AddedNodeGuid; });
		Check(TEXT("ScratchPadDiffWindowShowsGraphs"), Graphs.IsValid(), TEXT("selecting a scratch pad change didn't show its graphs"));
		Check(TEXT("ScratchPadDiffWindowHighlightsChange"), bHighlightsAddedNode, FString::Printf(TEXT("%d result(s)"), Graphs.IsValid() ? Graphs->GetDiffResults().Num() : 0));

		Window->SelectChain(MakeArrayView(AddedNodeChain->GetData(), 1));
		Check(TEXT("ScratchPadDiffWindowReturnsToStacks"), !Window->GetShownScratchPadGraphs().IsValid(), TEXT("selecting the system kept the scratch pad graphs showing"));

		// A scratch pad only the new side has shows its graph with every node added.
		UNiagaraSystem* WithoutScratchPad = LoadSystemCopy(SystemPath);
		UNiagaraSystem* AddedToSystem = LoadSystemCopy(SystemPath);
		if (WithoutScratchPad == nullptr || AddedToSystem == nullptr)
		{
			Check(TEXT("ScratchPadDiffWindowSetup"), false, TEXT("could not load the system"));
			return;
		}
		PrepareScratchPad(*AddedToSystem);
		const TSharedRef<SNiagaraSystemDiff> AddedWindow = SNew(SNiagaraSystemDiff).OldSystem(WithoutScratchPad).NewSystem(AddedToSystem);
		Chains.Reset();
		for (const TSharedRef<FNiagaraDiffEntry>& Child : AddedWindow->GetRoot()->Children)
		{
			GatherLeafChains(*Child, Chain, Chains);
		}
		const TArray<const FNiagaraDiffEntry*>* AddedScratchPadChain = Chains.FindByPredicate([](const TArray<const FNiagaraDiffEntry*>& Candidate) { return Candidate.Last()->Kind == ENiagaraDiffKind::Added && Candidate.Last()->Category == ENiagaraDiffCategory::ScratchPad; });
		if (AddedScratchPadChain != nullptr)
		{
			AddedWindow->SelectChain(*AddedScratchPadChain);
		}
		const TSharedPtr<SNiagaraScriptDiffGraphs> AddedGraphs = AddedWindow->GetShownScratchPadGraphs();
		const bool bAllAdded = AddedGraphs.IsValid() && !AddedGraphs->GetDiffResults().IsEmpty() && Algo::AllOf(AddedGraphs->GetDiffResults(), [](const FDiffSingleResult& Result) { return Result.Category == EDiffType::ADDITION && Result.Node1 == nullptr && Result.Node2 != nullptr; });
		Check(TEXT("ScratchPadDiffWindowShowsAddedGraph"), bAllAdded, FString::Printf(TEXT("added scratch pad entry %s, graphs %s"), AddedScratchPadChain ? TEXT("found") : TEXT("missing"), AddedGraphs.IsValid() ? TEXT("shown") : TEXT("not shown")));
	}

	FString DescribeChain(TConstArrayView<const FNiagaraDiffEntry*> Chain)
	{
		TArray<FString> Labels;
		for (const FNiagaraDiffEntry* Link : Chain)
		{
			Labels.Add(Link->Label.ToString());
		}
		return FString::Printf(TEXT("%s | %s: '%s' -> '%s'"), LexToString(Chain.Last()->Kind), *FString::Join(Labels, TEXT(" > ")), *Chain.Last()->OldValue.ToString(), *Chain.Last()->NewValue.ToString());
	}

	/** Each change by its own label and values; parent labels are left out since some, like a Set Parameters title, are cached and can lag behind an undo. */
	TArray<FString> GatherLeafChanges(const FNiagaraDiffEntry& Root)
	{
		TArray<TArray<const FNiagaraDiffEntry*>> Chains;
		TArray<const FNiagaraDiffEntry*> Chain;
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Root.Children)
		{
			GatherLeafChains(*Child, Chain, Chains);
		}
		TArray<FString> Changes;
		for (const TArray<const FNiagaraDiffEntry*>& LeafChain : Chains)
		{
			const FNiagaraDiffEntry& Leaf = *LeafChain.Last();
			Changes.Add(FString::Printf(TEXT("%s | %s: '%s' -> '%s'"), LexToString(Leaf.Kind), *Leaf.Label.ToString(), *Leaf.OldValue.ToString(), *Leaf.NewValue.ToString()));
		}
		return Changes;
	}

	/** Takes the whole diff as the window's Take All does; returns the errors. */
	TArray<FString> TakeAllChanges(const FNiagaraDiffEntry& Root, FDiffApplyContext& Context)
	{
		TArray<TArray<const FNiagaraDiffEntry*>> Chains;
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Root.Children)
		{
			Chains.Add({ &Child.Get() });
		}
		TArray<FText> Errors;
		ApplyChanges(Chains, Context, Errors);
		TArray<FString> ErrorStrings;
		for (const FText& Error : Errors)
		{
			ErrorStrings.Add(Error.ToString());
		}
		return ErrorStrings;
	}

	/** Calls in the target's graphs to scripts in the source's package, which the target can't be saved with. */
	TArray<FString> FindSourceScriptCalls(const UNiagaraSystem& Target, const UNiagaraSystem& Source)
	{
		TArray<FString> Calls;
		for (TObjectIterator<UNiagaraNodeFunctionCall> NodeIt; NodeIt; ++NodeIt)
		{
			const UEdGraph* Graph = NodeIt->GetGraph();
			const bool bIsInTargetGraph = NodeIt->GetPackage() == Target.GetPackage() && Graph != nullptr && Graph->Nodes.Contains(*NodeIt);
			if (bIsInTargetGraph && NodeIt->FunctionScript != nullptr && NodeIt->FunctionScript->GetPackage() == Source.GetPackage())
			{
				Calls.Add(FString::Printf(TEXT("%s calls %s in the source"), *NodeIt->GetFunctionName(), *NodeIt->FunctionScript->GetName()));
			}
		}
		return Calls;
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

	int32 RunScriptSelfTests(const FString& PackagePath, int32 MaxScripts)
	{
		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		AssetRegistry.SearchAllAssets(true);

		FARFilter Filter;
		Filter.PackagePaths.Add(FName(PackagePath));
		Filter.bRecursivePaths = true;
		Filter.ClassPaths.Add(UNiagaraScript::StaticClass()->GetClassPathName());
		TArray<FAssetData> Assets;
		AssetRegistry.GetAssets(Filter, Assets);
		Assets.Sort([](const FAssetData& A, const FAssetData& B) { return A.PackageName.LexicalLess(B.PackageName); });

		int32 NumTested = 0;
		int32 NumFailed = 0;
		int32 NumCosmeticOnly = 0;
		int32 NumLoadErrors = 0;
		for (const FAssetData& Asset : Assets)
		{
			if (MaxScripts >= 0 && NumTested >= MaxScripts)
			{
				break;
			}

			UNiagaraScript* Original = Cast<UNiagaraScript>(Asset.GetAsset());
			UNiagaraScript* Copy = Original ? LoadScriptCopy(Asset.GetSoftObjectPath()) : nullptr;
			if (Copy == nullptr)
			{
				UE_LOGF(LogNiagaraEditor, Warning, "[LOAD ERROR] %ls", *Asset.GetObjectPathString());
				++NumLoadErrors;
				continue;
			}
			++NumTested;

			const TSharedRef<FNiagaraDiffEntry> Root = DiffScripts(*Copy, *Original);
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

		UE_LOGF(LogNiagaraEditor, Display, "Script self test: %d tested, %d failed, %d cosmetic only, %d load errors", NumTested, NumFailed, NumCosmeticOnly, NumLoadErrors);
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
			bool bPassed = EvaluateCase(Case.Name, Context.ExpectedPatterns, *Root);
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

	int32 RunMergeTests(const FSoftObjectPath& SystemPath)
	{
		using namespace NiagaraDiffTestsPrivate;

		EnsureHeadlessSlate();

		int32 NumFailed = 0;
		int32 NumFullyTaken = 0;
		int32 NumSkipped = 0;
		TMap<FString, int32> UnsupportedReasons;
		TArray<FMutationCase> Cases(MutationCases, UE_ARRAY_COUNT(MutationCases));
		Cases.Append(MergeOnlyCases, UE_ARRAY_COUNT(MergeOnlyCases));
		for (const FMutationCase& Case : Cases)
		{
			for (const bool bApplyToNew : { true, false })
			{
				const TCHAR* Direction = bApplyToNew ? TEXT("take old") : TEXT("take new");
				UNiagaraSystem* OldSystem = LoadSystemCopy(SystemPath);
				UNiagaraSystem* NewSystem = LoadSystemCopy(SystemPath);
				if (OldSystem == nullptr || NewSystem == nullptr)
				{
					UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls (%ls): could not load '%ls'", Case.Name, Direction, *SystemPath.ToString());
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
					++NumSkipped;
					continue;
				}

				const TSharedRef<FNiagaraDiffEntry> Root = DiffSystems(*OldSystem, *NewSystem);
				TArray<FString> BeforePaths = GatherLeafChanges(*Root);
				const FGuid UndoIdBefore = GetUndoTransactionId();
				UPackage* SourcePackage = (bApplyToNew ? OldSystem : NewSystem)->GetPackage();
				SourcePackage->SetDirtyFlag(false);
				TArray<FString> Errors;
				{
					const FScopedTransaction Transaction(FText::FromString(TEXT("Take all changes")));
					FDiffApplyContext ApplyContext;
					ApplyContext.OldSystem = OldSystem;
					ApplyContext.NewSystem = NewSystem;
					ApplyContext.bApplyToNew = bApplyToNew;
					Errors = TakeAllChanges(*Root, ApplyContext);
				}
				const TSharedRef<FNiagaraDiffEntry> After = DiffSystems(*OldSystem, *NewSystem);
				Errors.Append(FindSourceScriptCalls(bApplyToNew ? *NewSystem : *OldSystem, bApplyToNew ? *OldSystem : *NewSystem));
				if (SourcePackage->IsDirty())
				{
					Errors.Add(TEXT("the take modified the source"));
				}

				TArray<FString> NotTaken;
				int32 NumUnsupported = 0;
				TArray<TArray<const FNiagaraDiffEntry*>> Chains;
				TArray<const FNiagaraDiffEntry*> Chain;
				for (const TSharedRef<FNiagaraDiffEntry>& Child : After->Children)
				{
					GatherLeafChains(*Child, Chain, Chains);
				}
				for (const TArray<const FNiagaraDiffEntry*>& Remaining : Chains)
				{
					FText Reason;
					if (FindApplyEntry(Remaining, Reason) == INDEX_NONE)
					{
						++NumUnsupported;
						++UnsupportedReasons.FindOrAdd(Reason.ToString());
					}
					else
					{
						NotTaken.Add(DescribeChain(Remaining));
					}
				}

				// Undoing the one transaction must bring back exactly what was reported before taking; a take that recorded nothing left none to undo, and mustn't have changed anything.
				BeforePaths.Sort();
				if (GetUndoTransactionId() != UndoIdBefore)
				{
					GEditor->UndoTransaction();
					TArray<FString> UndonePaths = GatherLeafChanges(*DiffSystems(*OldSystem, *NewSystem));
					UndonePaths.Sort();
					if (UndonePaths != BeforePaths)
					{
						Errors.Add(FString::Printf(TEXT("undo brought back %d of %d difference(s): '%s', before: '%s'"), UndonePaths.Num(), BeforePaths.Num(), *FString::Join(UndonePaths, TEXT("; ")).Left(400), *FString::Join(BeforePaths, TEXT("; ")).Left(400)));
					}
				}
				else if (GEditor != nullptr && GEditor->Trans != nullptr)
				{
					TArray<FString> AfterPaths = GatherLeafChanges(*After);
					AfterPaths.Sort();
					if (AfterPaths != BeforePaths)
					{
						Errors.Add(TEXT("the take changed the asset without recording an undoable transaction"));
					}
				}

				if (!Errors.IsEmpty() || !NotTaken.IsEmpty())
				{
					++NumFailed;
					UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls (%ls): %d apply error(s), %d supported change(s) still differ", Case.Name, Direction, Errors.Num(), NotTaken.Num());
					for (const FString& Error : Errors)
					{
						UE_LOGF(LogNiagaraEditor, Error, "    error: %ls", *Error);
					}
					for (const FString& Remaining : NotTaken)
					{
						UE_LOGF(LogNiagaraEditor, Error, "    still differs: %ls", *Remaining);
					}
				}
				else if (NumUnsupported > 0)
				{
					UE_LOGF(LogNiagaraEditor, Display, "[PARTIAL] %ls (%ls): %d unsupported change(s) left", Case.Name, Direction, NumUnsupported);
				}
				else
				{
					++NumFullyTaken;
					UE_LOGF(LogNiagaraEditor, Display, "[PASS] %ls (%ls)", Case.Name, Direction);
				}
			}
		}

		for (const TPair<FString, int32>& Reason : UnsupportedReasons)
		{
			UE_LOGF(LogNiagaraEditor, Display, "    unsupported x%d: %ls", Reason.Value, *Reason.Key);
		}
		UE_LOGF(LogNiagaraEditor, Display, "Merge test on %ls: %d failed, %d fully taken, %d skipped, undo %ls", *SystemPath.ToString(), NumFailed, NumFullyTaken, NumSkipped, GEditor && GEditor->Trans ? TEXT("checked") : TEXT("not available"));

		// Cases skip when the system lacks what they mutate, but a system that exercises none of them in either direction proves
		// nothing. NoChange never skips, so its two directions are not counted.
		const int32 NumRunBeyondNoChange = Cases.Num() * 2 - NumSkipped - 2;
		if (NumRunBeyondNoChange <= 0)
		{
			UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: every merge case was skipped", *SystemPath.ToString());
			++NumFailed;
		}
		return NumFailed;
	}

	int32 RunEmitterSelfTests(const FString& PackagePath, int32 MaxEmitters)
	{
		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		AssetRegistry.SearchAllAssets(true);

		FARFilter Filter;
		Filter.PackagePaths.Add(FName(PackagePath));
		Filter.bRecursivePaths = true;
		Filter.ClassPaths.Add(UNiagaraEmitter::StaticClass()->GetClassPathName());
		TArray<FAssetData> Assets;
		AssetRegistry.GetAssets(Filter, Assets);
		Assets.Sort([](const FAssetData& A, const FAssetData& B) { return A.PackageName.LexicalLess(B.PackageName); });

		int32 NumTested = 0;
		int32 NumFailed = 0;
		int32 NumCosmeticOnly = 0;
		int32 NumLoadErrors = 0;
		for (const FAssetData& Asset : Assets)
		{
			if (MaxEmitters >= 0 && NumTested >= MaxEmitters)
			{
				break;
			}

			UNiagaraEmitter* Original = Cast<UNiagaraEmitter>(Asset.GetAsset());
			UNiagaraEmitter* Copy = Original ? LoadEmitterCopy(Asset.GetSoftObjectPath()) : nullptr;
			if (Copy == nullptr)
			{
				UE_LOGF(LogNiagaraEditor, Warning, "[LOAD ERROR] %ls", *Asset.GetObjectPathString());
				++NumLoadErrors;
				continue;
			}
			++NumTested;

			const TSharedRef<FNiagaraDiffEntry> Root = DiffEmitters(*Copy, *Original);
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

		UE_LOGF(LogNiagaraEditor, Display, "Emitter self test: %d tested, %d failed, %d cosmetic only, %d load errors", NumTested, NumFailed, NumCosmeticOnly, NumLoadErrors);
		return NumFailed + NumLoadErrors;
	}

	int32 RunEmitterMutationTests(const FSoftObjectPath& EmitterPath)
	{
		using namespace NiagaraDiffTestsPrivate;

		EnsureHeadlessSlate();

		int32 NumFailed = 0;
		int32 NumSkipped = 0;
		for (const FEmitterMutationCase& Case : EmitterMutationCases)
		{
			UNiagaraEmitter* OldEmitter = LoadEmitterCopy(EmitterPath);
			UNiagaraEmitter* NewEmitter = LoadEmitterCopy(EmitterPath);
			if (OldEmitter == nullptr || NewEmitter == nullptr)
			{
				UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: could not load '%ls'", Case.Name, *EmitterPath.ToString());
				++NumFailed;
				continue;
			}

			if (Case.Prepare != nullptr)
			{
				Case.Prepare(*OldEmitter);
				Case.Prepare(*NewEmitter);
			}

			FEmitterMutationContext Context{ *NewEmitter };
			Case.Mutate(Context);
			if (!Context.SkipReason.IsEmpty())
			{
				UE_LOGF(LogNiagaraEditor, Warning, "[SKIP] %ls: %ls", Case.Name, *Context.SkipReason);
				++NumSkipped;
				continue;
			}

			const TSharedRef<FNiagaraDiffEntry> Root = Context.Diff ? Context.Diff(*OldEmitter, *NewEmitter) : DiffEmitters(*OldEmitter, *NewEmitter);
			bool bPassed = EvaluateCase(Case.Name, Context.ExpectedPatterns, *Root);

			// Build the window's placeholder systems for what the case compared; every difference there has to reach a stack row.
			const bool bComparesVersions = Context.WindowOldVersion.IsValid();
			UNiagaraEmitter& WindowOldEmitter = bComparesVersions ? *NewEmitter : *OldEmitter;
			const FGuid WindowOldVersion = bComparesVersions ? Context.WindowOldVersion : OldEmitter->GetExposedVersion().VersionGuid;
			const FGuid WindowNewVersion = bComparesVersions ? Context.WindowNewVersion : NewEmitter->GetExposedVersion().VersionGuid;
			const FName HandleName(*NewEmitter->GetUniqueEmitterName());
			UNiagaraSystem* OldDiffSystem = MakeEmitterDiffSystem(WindowOldEmitter, WindowOldVersion, HandleName);
			UNiagaraSystem* NewDiffSystem = MakeEmitterDiffSystem(*NewEmitter, WindowNewVersion, HandleName);
			const TSharedRef<FNiagaraDiffEntry> WindowRoot = DiffEmitterDiffSystems(*OldDiffSystem, WindowOldEmitter, *NewDiffSystem, *NewEmitter);
			if (Context.bExpectWindowDifferences && !Context.ExpectedPatterns.IsEmpty() && WindowRoot->CountDifferences(false) == 0)
			{
				UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: the window shows no differences", Case.Name);
				bPassed = false;
			}
			for (const FString& Unresolved : FindUnresolvedFocuses(*OldDiffSystem, *NewDiffSystem, *WindowRoot))
			{
				UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: no stack row for %ls", Case.Name, *Unresolved);
				bPassed = false;
			}
			if (!bPassed)
			{
				++NumFailed;
			}
		}

		UE_LOGF(LogNiagaraEditor, Display, "Emitter mutation test on %ls: %d case(s), %d failed, %d skipped", *EmitterPath.ToString(), int32(UE_ARRAY_COUNT(EmitterMutationCases)), NumFailed, NumSkipped);
		return NumFailed;
	}

	int32 RunTakeAllTests(const FSoftObjectPath& OldPath, const FSoftObjectPath& NewPath)
	{
		using namespace NiagaraDiffTestsPrivate;

		EnsureHeadlessSlate();

		int32 NumFailed = 0;
		for (const bool bApplyToNew : { true, false })
		{
			const TCHAR* Direction = bApplyToNew ? TEXT("take old") : TEXT("take new");
			UNiagaraSystem* OldSystem = LoadSystemCopy(OldPath);
			UNiagaraSystem* NewSystem = LoadSystemCopy(NewPath);
			if (OldSystem == nullptr || NewSystem == nullptr)
			{
				UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: could not load '%ls' and '%ls'", Direction, *OldPath.ToString(), *NewPath.ToString());
				++NumFailed;
				continue;
			}
			const TSharedRef<FNiagaraDiffEntry> Root = DiffSystems(*OldSystem, *NewSystem);
			const TArray<FString> BeforePaths = GatherLeafChanges(*Root);
			TArray<FString> Errors;
			{
				const FScopedTransaction Transaction(FText::FromString(TEXT("Take all changes")));
				FDiffApplyContext ApplyContext;
				ApplyContext.OldSystem = OldSystem;
				ApplyContext.NewSystem = NewSystem;
				ApplyContext.bApplyToNew = bApplyToNew;
				Errors = TakeAllChanges(*Root, ApplyContext);
			}
			Errors.Append(FindSourceScriptCalls(bApplyToNew ? *NewSystem : *OldSystem, bApplyToNew ? *OldSystem : *NewSystem));
			const TArray<FString> AfterPaths = GatherLeafChanges(*DiffSystems(*OldSystem, *NewSystem));
			for (const FString& Error : Errors)
			{
				UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: %ls", Direction, *Error);
			}
			UE_LOGF(LogNiagaraEditor, Display, "Take all (%ls): %d difference(s) before, %d after: '%ls'", Direction, BeforePaths.Num(), AfterPaths.Num(), *FString::Join(AfterPaths, TEXT("; ")));
			if (!Errors.IsEmpty())
			{
				++NumFailed;
			}
		}
		return NumFailed;
	}

	int32 RunScriptMutationTests(const FSoftObjectPath& ScriptPath)
	{
		using namespace NiagaraDiffTestsPrivate;

		int32 NumFailed = 0;
		int32 NumSkipped = 0;
		for (const FScriptMutationCase& Case : ScriptMutationCases)
		{
			UNiagaraScript* OldScript = LoadScriptCopy(ScriptPath);
			UNiagaraScript* NewScript = LoadScriptCopy(ScriptPath);
			if (OldScript == nullptr || NewScript == nullptr)
			{
				UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: could not load '%ls'", Case.Name, *ScriptPath.ToString());
				++NumFailed;
				continue;
			}

			if (Case.Prepare != nullptr)
			{
				Case.Prepare(*OldScript);
				Case.Prepare(*NewScript);
			}

			FScriptMutationContext Context{ *NewScript };
			Case.Mutate(Context);
			if (!Context.SkipReason.IsEmpty())
			{
				UE_LOGF(LogNiagaraEditor, Warning, "[SKIP] %ls: %ls", Case.Name, *Context.SkipReason);
				++NumSkipped;
				continue;
			}

			const TSharedRef<FNiagaraDiffEntry> Root = Context.Diff ? Context.Diff(*OldScript, *NewScript) : DiffScripts(*OldScript, *NewScript);
			bool bPassed = EvaluateCase(Case.Name, Context.ExpectedPatterns, *Root);
			if (Context.bExpectCosmetic && Root->CountDifferences(true) == Root->CountDifferences(false))
			{
				UE_LOGF(LogNiagaraEditor, Error, "[FAIL] %ls: expected a cosmetic difference", Case.Name);
				Root->DumpToLog(true);
				bPassed = false;
			}
			if (!bPassed)
			{
				++NumFailed;
			}
		}

		UE_LOGF(LogNiagaraEditor, Display, "Script mutation test on %ls: %d case(s), %d failed, %d skipped", *ScriptPath.ToString(), int32(UE_ARRAY_COUNT(ScriptMutationCases)), NumFailed, NumSkipped);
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
		if (Original == nullptr)
		{
			Check(TEXT("UnitTestSetup"), false, TEXT("could not load the template"));
			return NumFailed;
		}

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
		Check(TEXT("LibraryNullScript"), UNiagaraDiffLibrary::DiffScripts(nullptr, nullptr).IsEmpty() && UNiagaraDiffLibrary::DiffScriptAgainstSaved(nullptr).IsEmpty() && UNiagaraDiffLibrary::DiffScriptAgainstFile(TEXT("Missing.uasset"), nullptr).IsEmpty(), TEXT("expected empty reports for a null script"));

		CheckChangeColouring(Check);
		CheckScriptDiffHighlights(Check);
		CheckReadOnlyContextMenus(Check);
		CheckEmitterDiffWindow(Check);
		CheckScratchPadDiffWindow(Check);
		CheckPairedByNameMoveRefused(Check);
		CheckMissingEventGeneratorReported(Check);
		CheckAddedEmitterNamedLikeRenamedOne(Check);
		CheckEmitterNameSwapRefused(Check);
		CheckScriptDiffParameterPins(Check);
		CheckTakeInWindow(Check);
		CheckScratchPadUndoResetsEditCopy(Check);
		CheckUnboundBindingNoise(Check);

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
