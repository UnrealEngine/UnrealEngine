// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraScriptAssetOperations.h"

#include "AssetOperations/NiagaraScriptAssetOperationsInternal.h"
#include "AssetOperations/NiagaraVersionAssetOperations.h"
#include "EdGraphSchema_Niagara.h"
#include "NiagaraConstants.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraParameterDefinitions.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemEditorData.h"
#include "NiagaraVariableMetaData.h"
#include "ScopedTransaction.h"
#include "StructUtils/StructView.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace UE::Niagara::AssetOperations
{
	FOnDataInterfacesRemoved& OnDataInterfacesRemoved()
	{
		static FOnDataInterfacesRemoved Delegate;
		return Delegate;
	}

	namespace Private
	{
		/** The system or emitter whose subscribed parameter definitions apply to the stack the call sits in. */
		const INiagaraParameterDefinitionsSubscriber* FindDefinitionsSubscriber(const UNiagaraNodeFunctionCall& FunctionCall)
		{
			const UNiagaraSystem* System = FunctionCall.GetTypedOuter<UNiagaraSystem>();
			const UNiagaraSystemEditorData* SystemEditorData = System != nullptr ? Cast<UNiagaraSystemEditorData>(System->GetEditorData()) : nullptr;
			if (System != nullptr && (SystemEditorData == nullptr || !SystemEditorData->GetOwningSystemIsPlaceholder()))
			{
				return System;
			}

			// An emitter asset is edited inside a placeholder system, and the emitter is what subscribes.
			const UNiagaraGraph* Graph = FunctionCall.GetNiagaraGraph();
			const UNiagaraEmitter* Emitter = Graph != nullptr ? Graph->GetOwningEmitter().Emitter.Get() : nullptr;
			return Emitter;
		}

		FText MakeInputTransactionText(const UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input)
		{
			TArray<FText> PathSegments;
			const FVersionedNiagaraEmitter Emitter = FunctionCall.GetNiagaraGraph()->GetOwningEmitter();
			if (Emitter.Emitter != nullptr)
			{
				UNiagaraSystem* System = FunctionCall.GetTypedOuter<UNiagaraSystem>();
				const FNiagaraEmitterHandle* EmitterHandle = System != nullptr ? FNiagaraEditorUtilities::GetEmitterHandleForEmitter(*System, Emitter) : nullptr;
				PathSegments.Add(EmitterHandle != nullptr ? FText::FromName(EmitterHandle->GetName()) : FText::FromString(Emitter.Emitter->GetUniqueEmitterName()));
			}
			else
			{
				PathSegments.Add(NSLOCTEXT("Niagara", "TransactionPathSystem", "System"));
			}

			PathSegments.Add(FunctionCall.GetNodeTitle(ENodeTitleType::ListView));
			PathSegments.Add(FText::FromName(FNiagaraParameterHandle(Input.GetName()).GetName()));
			return FText::Format(NSLOCTEXT("Niagara", "InputTransactionFormat", "{0}: {1}"), NSLOCTEXT("Niagara", "UpdateInputLocalValue", "Update input local value"), FText::Join(NSLOCTEXT("Niagara", "TransactionPathSeparator", " / "), PathSegments));
		}

		struct FInputStorage
		{
			TArray<UNiagaraScript*> Scripts;
			FNiagaraVariable RapidParameter;
			FString PinDefault;
			FGuid VariableId;
			TOptional<FGuid> RapidParameterGuid;
			bool bRapidIteration = false;
			bool bStatic = false;
		};

		/** Whether the called script has Input, by name and type, as a module input under the call's current static switches. */
		bool IsModuleInput(const UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, const FCompileConstantResolver& ConstantResolver)
		{
			TArray<FNiagaraVariable> ModuleInputs;
			FNiagaraStackGraphUtilities::GetStackFunctionInputs(FunctionCall, ModuleInputs, ConstantResolver, FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly);
			return ModuleInputs.ContainsByPredicate([&Input](const FNiagaraVariable& ModuleInput)
			{
				return ModuleInput.GetName() == Input.GetName() && ModuleInput.GetType() == Input.GetType();
			});
		}

		bool GetInputStorage(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, FConstStructView Value, FInputStorage& Storage)
		{
			if (!Value.IsValid() || Value.GetScriptStruct() != Input.GetType().GetScriptStruct())
			{
				return false;
			}

			UNiagaraGraph* Graph = FunctionCall.GetNiagaraGraph();
			if (Graph == nullptr)
			{
				return false;
			}

			UNiagaraSystem* System = FunctionCall.GetTypedOuter<UNiagaraSystem>();
			const FVersionedNiagaraEmitter Emitter = Graph->GetOwningEmitter();
			if (System == nullptr && Emitter.Emitter == nullptr)
			{
				return false;
			}

			UNiagaraNodeOutput* Output = FNiagaraStackGraphUtilities::GetEmitterOutputNodeForStackNode(FunctionCall);
			UNiagaraScriptSource* FunctionSource = FunctionCall.GetFunctionScriptSource();
			if (Output == nullptr || FunctionSource == nullptr || FunctionSource->NodeGraph == nullptr)
			{
				return false;
			}

			const FNiagaraParameterHandle Handle(Input.GetName());
			FCompileConstantResolver Resolver = Emitter.Emitter ? FCompileConstantResolver(Emitter, Output->GetUsage()) : FCompileConstantResolver(System, Output->GetUsage());
			Storage.bStatic = FunctionSource->NodeGraph->IsStaticSwitch(Input).Get(false);
			if (Storage.bStatic ? FunctionCall.FindStaticSwitchInputPin(Handle.GetName()) == nullptr : !IsModuleInput(FunctionCall, Input, Resolver))
			{
				return false;
			}

			Storage.VariableId = FunctionSource->NodeGraph->GetScriptVariableGuid(Input).Get(FGuid());
			UEdGraphPin* DefaultPin = FunctionCall.FindParameterMapDefaultValuePin(Input.GetName(), Output->GetUsage(), Resolver);
			FNiagaraScriptVariableBinding DefaultBinding;
			const TOptional<ENiagaraDefaultMode> DefaultMode = FunctionSource->NodeGraph->GetDefaultMode(Input, &DefaultBinding);
			Storage.bRapidIteration = !Storage.bStatic && FNiagaraStackGraphUtilities::IsRapidIterationType(Input.GetType()) && DefaultPin != nullptr && DefaultPin->LinkedTo.IsEmpty() && !(DefaultMode.IsSet() && *DefaultMode == ENiagaraDefaultMode::Binding && DefaultBinding.IsValid());
			if (Storage.bRapidIteration)
			{
				if (TOptional<FNiagaraVariableMetaData> MetaData = GetInputMetaData(FunctionCall, Input))
				{
					Storage.RapidParameterGuid = MetaData->GetVariableGuid();
				}

				TArray<TWeakObjectPtr<UNiagaraScript>> AffectedScripts;
				FNiagaraStackGraphUtilities::FindAffectedScripts(System, Emitter, FunctionCall, AffectedScripts);
				for (TWeakObjectPtr<UNiagaraScript> Script : AffectedScripts)
				{
					Storage.Scripts.Add(Script.Get());
				}

				const FNiagaraParameterHandle Aliased = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(Handle, &FunctionCall);
				Storage.RapidParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Emitter.Emitter ? Emitter.Emitter->GetUniqueEmitterName() : FString(), Output->GetUsage(), Aliased.GetParameterHandleString(), Input.GetType());
				return !Storage.Scripts.IsEmpty();
			}

			FNiagaraVariable LocalValue(Input);
			LocalValue.SetData(Value.GetMemory());
			return GetDefault<UEdGraphSchema_Niagara>()->TryGetPinDefaultValueFromNiagaraVariable(LocalValue, Storage.PinDefault);
		}

		bool ValidateInputLocalValue(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, FConstStructView Value)
		{
			FInputStorage Storage;
			return GetInputStorage(FunctionCall, Input, Value, Storage);
		}
	}

	TOptional<FNiagaraVariableMetaData> GetInputMetaData(const UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input)
	{
		if (FunctionCall.IsA<UNiagaraNodeAssignment>())
		{
			const FNiagaraVariableBase AssignmentTarget(Input.GetType(), FNiagaraParameterHandle(Input.GetName()).GetName());
			if (FNiagaraConstants::IsNiagaraConstant(AssignmentTarget))
			{
				const FNiagaraVariableMetaData* MetaData = FNiagaraConstants::GetConstantMetaData(AssignmentTarget);
				return MetaData != nullptr ? TOptional<FNiagaraVariableMetaData>(*MetaData) : TOptional<FNiagaraVariableMetaData>();
			}

			const INiagaraParameterDefinitionsSubscriber* DefinitionsSubscriber = Private::FindDefinitionsSubscriber(FunctionCall);
			const TArray<UNiagaraParameterDefinitions*> SubscribedDefinitions = DefinitionsSubscriber != nullptr ? FNiagaraEditorUtilities::DowncastParameterDefinitionsBaseArray(DefinitionsSubscriber->GetSubscribedParameterDefinitions()) : TArray<UNiagaraParameterDefinitions*>();
			for (const UNiagaraParameterDefinitions* Definitions : SubscribedDefinitions)
			{
				for (const UNiagaraScriptVariable* Variable : Definitions->GetParametersConst())
				{
					if (Variable->Variable.GetName() == AssignmentTarget.GetName() && Variable->Variable.GetType() == AssignmentTarget.GetType())
					{
						return Variable->Metadata;
					}
				}
			}

			return TOptional<FNiagaraVariableMetaData>();
		}

		const UNiagaraScriptSource* FunctionSource = FunctionCall.FunctionScript != nullptr ? FunctionCall.GetFunctionScriptSource() : nullptr;
		if (FunctionSource != nullptr && FunctionSource->NodeGraph != nullptr)
		{
			return FunctionSource->NodeGraph->GetMetaData(Input);
		}

		return TOptional<FNiagaraVariableMetaData>();
	}

	bool SetLocalInputValue(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, FConstStructView Value, bool bShouldTransact)
	{
		Private::FInputStorage Storage;
		if (!Private::GetInputStorage(FunctionCall, Input, Value, Storage))
		{
			return false;
		}

		const FScopedTransaction Transaction(Private::MakeInputTransactionText(FunctionCall, Input), bShouldTransact);
		const FNiagaraParameterHandle Aliased = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), &FunctionCall);
		UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(FunctionCall, Aliased);
		bool bGraphNeedsRelayout = false;
		if (OverridePin != nullptr && !OverridePin->LinkedTo.IsEmpty())
		{
			UEdGraphPin* ReadPin = FNiagaraStackGraphUtilities::GetLinkedValueHandleForFunctionInput(*OverridePin);
			UNiagaraNodeParameterMapGet* MapGet = ReadPin ? Cast<UNiagaraNodeParameterMapGet>(ReadPin->GetOwningNode()) : nullptr;
			if (MapGet != nullptr)
			{
				OverridePin->GetOwningNode()->Modify();
				OverridePin->BreakAllPinLinks(true);
				if (ReadPin->LinkedTo.IsEmpty())
				{
					MapGet->RemovePin(ReadPin);
					MapGet->MarkNodeRequiresSynchronization(TEXT("Input parameter read removed"), true);
					TArray<UEdGraphPin*> Outputs;
					MapGet->GetOutputPins(Outputs);
					if (Outputs.Num() == 1 && MapGet->IsAddPin(Outputs[0]))
					{
						MapGet->GetNiagaraGraph()->RemoveNode(MapGet);
					}
				}
			}
			else
			{
				FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*OverridePin);
			}

			bGraphNeedsRelayout = true;
		}

		if (Storage.bRapidIteration)
		{
			if (OverridePin != nullptr)
			{
				UNiagaraNode* OverrideNode = CastChecked<UNiagaraNode>(OverridePin->GetOwningNode());
				OverrideNode->Modify();
				OverrideNode->RemovePin(OverridePin);
				OverrideNode->MarkNodeRequiresSynchronization(TEXT("Input override removed"), true);
				bGraphNeedsRelayout = true;
			}

			for (UNiagaraScript* Script : Storage.Scripts)
			{
				Script->Modify();
				Script->RapidIterationParameters.SetParameterData(Value.GetMemory(), Storage.RapidParameter, true);
				if (Storage.RapidParameterGuid.IsSet())
				{
					Script->RapidIterationParameters.ParameterGuidMapping.Add(Storage.RapidParameter, Storage.RapidParameterGuid.GetValue());
				}

				if (Input.GetType().IsStatic())
				{
					CastChecked<UNiagaraScriptSource>(Script->GetLatestSource())->NodeGraph->NotifyGraphNeedsRecompile();
				}
			}
		}
		else
		{
			if (OverridePin == nullptr && !Storage.bStatic)
			{
				OverridePin = &FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(FunctionCall, Aliased, Input.GetType(), Storage.VariableId, FGuid());
				bGraphNeedsRelayout = true;
			}

			if (OverridePin == nullptr)
			{
				return false;
			}

			OverridePin->Modify();
			OverridePin->DefaultValue = Storage.PinDefault;
			CastChecked<UNiagaraNode>(OverridePin->GetOwningNode())->MarkNodeRequiresSynchronization(TEXT("OverridePin Default Value Changed"), true);
		}

		if (bGraphNeedsRelayout)
		{
			FNiagaraStackGraphUtilities::RelayoutGraph(*FunctionCall.GetNiagaraGraph());
		}

		return true;
	}

	bool CanEnableScriptVersioning(const UNiagaraScript& Script, FText& OutReason)
	{
		return VersionAssetOperationsPrivate::CanEnableVersioning(Script, Script, OutReason);
	}

	bool EnableScriptVersioning(UNiagaraScript& Script, FText* OutReason, bool bShouldTransact)
	{
		return VersionAssetOperationsPrivate::EnableVersioning(Script, Script, OutReason, bShouldTransact);
	}

	bool CanAddScriptVersion(const UNiagaraScript& Script, int32 Major, int32 Minor, FText& OutReason)
	{
		return VersionAssetOperationsPrivate::CanAddVersion(Script, Script, Major, Minor, OutReason);
	}

	FGuid AddScriptVersion(UNiagaraScript& Script, int32 Major, int32 Minor, FText* OutReason, bool bShouldTransact)
	{
		return VersionAssetOperationsPrivate::AddVersion(Script, Script, Major, Minor, OutReason, bShouldTransact);
	}

	bool CanExposeScriptVersion(const UNiagaraScript& Script, const FGuid& Version, FText& OutReason)
	{
		return VersionAssetOperationsPrivate::CanExposeVersion(Script, Script, Version, OutReason);
	}

	bool ExposeScriptVersion(UNiagaraScript& Script, const FGuid& Version, FText* OutReason, bool bShouldTransact)
	{
		return VersionAssetOperationsPrivate::ExposeVersion(Script, Script, Version, OutReason, bShouldTransact);
	}

	bool CanDeleteScriptVersion(const UNiagaraScript& Script, const FGuid& Version, FText& OutReason)
	{
		return VersionAssetOperationsPrivate::CanDeleteVersion(Script, Script, Version, OutReason);
	}

	bool DeleteScriptVersion(UNiagaraScript& Script, const FGuid& Version, FText* OutReason, bool bShouldTransact)
	{
		return VersionAssetOperationsPrivate::DeleteVersion(Script, Script, Version, OutReason, bShouldTransact);
	}
}
