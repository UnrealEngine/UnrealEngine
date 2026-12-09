// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetOperations/NiagaraScriptAssetOperations.h"

#include "AssetOperations/NiagaraDataInterfaceAssetOperations.h"
#include "AssetOperations/NiagaraScriptAssetOperationsInternal.h"
#include "AssetOperations/NiagaraVersionAssetOperations.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_Niagara.h"
#include "NiagaraCommon.h"
#include "NiagaraConstants.h"
#include "NiagaraDataInterface.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeCustomHlsl.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraParameterDefinitions.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraScript.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemEditorData.h"
#include "NiagaraTrace.h"
#include "NiagaraVariableMetaData.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ScopedTransaction.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/SharedStruct.h"
#include "StructUtils/StructView.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace ScriptAssetOperationsPrivate
{
	/** An emitter edited as an asset has no owning system; its view updates the system it previews. */
	void CompleteObjectInputChange(UNiagaraSystem* OwningSystem, UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input)
	{
		if (OwningSystem != nullptr)
		{
			UE::Niagara::AssetOperations::PropagateObjectInputChange(*OwningSystem, FunctionCall, Input);
			FNiagaraSystemUpdateContext UpdateContext(OwningSystem, true);
		}
	}

	/** Whether the call is a module, not a dynamic input, in an emitter stack the parent emitter's merges into. */
	bool IsInheritedModule(UNiagaraNodeFunctionCall& FunctionCall, const FVersionedNiagaraEmitter& Emitter, UNiagaraNodeOutput* Output)
	{
		const FVersionedNiagaraEmitterData* EmitterData = Emitter.Emitter != nullptr ? Emitter.GetEmitterData() : nullptr;
		if (EmitterData == nullptr || Output == nullptr || EmitterData->GetParent().Emitter == nullptr || !FNiagaraScriptMergeManager::Get()->IsMergeableScriptUsage(Output->GetUsage()))
		{
			return false;
		}
		TArray<UNiagaraNodeFunctionCall*> Modules;
		FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Output, Modules);
		return Modules.Contains(&FunctionCall);
	}
}

namespace UE::Niagara::AssetOperations
{
	FOnDataInterfacesRemoved& OnDataInterfacesRemoved()
	{
		static FOnDataInterfacesRemoved Delegate;
		return Delegate;
	}

	FOnInputValueChanged& OnInputValueChanged()
	{
		static FOnInputValueChanged Delegate;
		return Delegate;
	}

	namespace Private
	{
		TOptional<FNiagaraVariableMetaData> GetInputMetaData(const UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input);
		bool SetObjectInputValue(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, UObject* Object, bool bShouldTransact, UNiagaraSystem* HandleSystem);
		bool CanResetInput(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input);
		bool ResetInputToBase(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, bool bShouldTransact, UNiagaraSystem* HandleSystem);

		FNiagaraScriptCallInputHandle MakeInputHandle(const FNiagaraScriptCallHandle& ScriptCall, const FNiagaraVariableBase& Variable)
		{
			return FHandleAccess::MakeInput(ScriptCall, Variable);
		}

		void BroadcastInputValueChanged(UNiagaraSystem* HandleSystem, UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(UE::Niagara::AssetOperations::OnInputValueChanged, NiagaraChannel);

			// The node does not lead to this system: an emitter edited as an asset sits in a system that only refers to it.
			const FNiagaraScriptCallHandle ScriptCall = HandleSystem != nullptr ? MakeScriptCallHandle(*HandleSystem, FunctionCall) : FNiagaraScriptCallHandle();
			if (ScriptCall.IsValid())
			{
				OnInputValueChanged().Broadcast(*HandleSystem, MakeInputHandle(ScriptCall, Input));
			}
		}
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

		/** Whether the called script has Input, by name and type, as a module input, one a static switch currently hides included. */
		bool IsModuleInput(const UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, const FCompileConstantResolver& ConstantResolver)
		{
			TArray<FNiagaraVariable> ModuleInputs;
			FNiagaraStackGraphUtilities::GetStackFunctionInputs(FunctionCall, ModuleInputs, ConstantResolver, FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly);
			return ModuleInputs.ContainsByPredicate([&Input](const FNiagaraVariable& ModuleInput)
			{
				return ModuleInput.GetName() == Input.GetName() && ModuleInput.GetType() == Input.GetType();
			});
		}

		FText MakeInputTransactionText(const FText& Action, const UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input)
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
			return FText::Format(NSLOCTEXT("Niagara", "InputTransactionFormat", "{0}: {1}"), Action, FText::Join(NSLOCTEXT("Niagara", "TransactionPathSeparator", " / "), PathSegments));
		}

		enum class EInputValueMode : uint8
		{
			None,
			Local,
			Linked,
			DataInterface,
			Object,
			Expression,
			Dynamic,
			/** A script default that calls a function. */
			DefaultFunction,
			/** A script default the stack cannot show as one of the others. */
			UnsupportedDefault,
			/** An override the stack cannot show as one of the others. It never equals a default, so it can always be reset. */
			InvalidOverride
		};

		/** A value as a script default or an override holds it. The pointers belong to the graphs that were read. */
		struct FInputValue
		{
			EInputValueMode Mode = EInputValueMode::None;
			FInstancedStruct LocalValue;
			FNiagaraVariableBase LinkedParameter;
			const UNiagaraDataInterface* DataInterface = nullptr;
			UObject* Object = nullptr;
		};

		/** The stack a function call sits in and, once an input is resolved, how that input is addressed in it. */
		struct FInputSite
		{
			/** Null for a call in a standalone emitter. */
			UNiagaraSystem* System = nullptr;

			/** Empty for a call in one of the system's own stacks. */
			FVersionedNiagaraEmitter Emitter;
			UNiagaraNodeOutput* Output = nullptr;
			UNiagaraGraph* CalledGraph = nullptr;
			FNiagaraParameterHandle AliasedHandle;
			bool bStatic = false;

			FCompileConstantResolver MakeConstantResolver() const
			{
				return Emitter.Emitter != nullptr ? FCompileConstantResolver(Emitter, Output->GetUsage()) : FCompileConstantResolver(System, Output->GetUsage());
			}

			FString GetUniqueEmitterName() const
			{
				return Emitter.Emitter != nullptr ? Emitter.Emitter->GetUniqueEmitterName() : FString();
			}
		};

		bool FindCallSite(UNiagaraNodeFunctionCall& FunctionCall, FInputSite& OutSite)
		{
			UNiagaraGraph* Graph = FunctionCall.GetNiagaraGraph();
			if (Graph == nullptr)
			{
				return false;
			}

			OutSite.System = FunctionCall.GetTypedOuter<UNiagaraSystem>();
			OutSite.Emitter = Graph->GetOwningEmitter();
			OutSite.Output = FNiagaraStackGraphUtilities::GetEmitterOutputNodeForStackNode(FunctionCall);
			OutSite.CalledGraph = FunctionCall.GetCalledGraph();
			return (OutSite.System != nullptr || OutSite.Emitter.Emitter != nullptr) && OutSite.Output != nullptr && OutSite.CalledGraph != nullptr;
		}

		bool FindInputSite(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, FInputSite& OutSite)
		{
			if (!FindCallSite(FunctionCall, OutSite))
			{
				return false;
			}

			const FNiagaraParameterHandle Handle(Input.GetName());
			OutSite.bStatic = OutSite.CalledGraph->IsStaticSwitch(Input).Get(false);
			if (OutSite.bStatic ? FunctionCall.FindStaticSwitchInputPin(Handle.GetName()) == nullptr : !IsModuleInput(FunctionCall, Input, OutSite.MakeConstantResolver()))
			{
				return false;
			}

			OutSite.AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(Handle, &FunctionCall);
			return true;
		}

		/** A default wired to a parameter read is a link. Reads can chain, each the fallback of the one before, and may end in a function call. */
		void ReadLinkedDefault(const UEdGraphPin& DefaultPin, FInputValue& OutDefault)
		{
			// Which link of a chain applies depends on what the stack makes available, so the first one stands for the chain.
			if (DefaultPin.LinkedTo.Num() != 1 || DefaultPin.LinkedTo[0] == nullptr)
			{
				return;
			}

			const UEdGraphPin* LinkedPin = DefaultPin.LinkedTo[0];
			const UEdGraphNode* LinkedNode = LinkedPin->GetOwningNodeUnchecked();
			if (LinkedNode != nullptr && LinkedNode->IsA<UNiagaraNodeParameterMapGet>())
			{
				OutDefault.Mode = EInputValueMode::Linked;
				OutDefault.LinkedParameter = UEdGraphSchema_Niagara::PinToNiagaraVariable(LinkedPin);
			}
			else if (LinkedNode != nullptr && LinkedNode->IsA<UNiagaraNodeFunctionCall>())
			{
				OutDefault.Mode = EInputValueMode::DefaultFunction;
			}
		}

		/** The value the called script gives the input when the stack sets none. Changes nothing. */
		FInputValue ReadInputDefault(const UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, const FInputSite& Site)
		{
			FInputValue Default;
			const FNiagaraTypeDefinition& Type = Input.GetType();
			if (Site.bStatic)
			{
				const TOptional<int32> SwitchDefault = Site.CalledGraph->GetStaticSwitchDefaultValue(Input);
				const FSharedStruct SwitchValue = SwitchDefault.IsSet() ? FNiagaraEditorUtilities::StaticSwitchDefaultIntToStruct(*SwitchDefault, Type) : FSharedStruct();
				if (SwitchValue.IsValid())
				{
					Default.Mode = EInputValueMode::Local;
					Default.LocalValue.InitializeAs(SwitchValue.GetScriptStruct(), SwitchValue.GetMemory());
				}

				return Default;
			}

			FNiagaraScriptVariableBinding DefaultBinding;
			const TOptional<ENiagaraDefaultMode> DefaultMode = Site.CalledGraph->GetDefaultMode(Input, &DefaultBinding);
			if (DefaultMode.IsSet() && *DefaultMode == ENiagaraDefaultMode::Binding && DefaultBinding.IsValid())
			{
				Default.Mode = EInputValueMode::Linked;
				Default.LinkedParameter = FNiagaraVariableBase(Type, DefaultBinding.GetName());
				return Default;
			}

			const UEdGraphPin* DefaultPin = FunctionCall.FindParameterMapDefaultValuePin(Input.GetName(), Site.Output->GetUsage(), Site.MakeConstantResolver());
			if (DefaultPin == nullptr)
			{
				return Default;
			}

			const UNiagaraNodeInput* DefaultInputNode = DefaultPin->LinkedTo.Num() == 1 && DefaultPin->LinkedTo[0] != nullptr ? Cast<UNiagaraNodeInput>(DefaultPin->LinkedTo[0]->GetOwningNodeUnchecked()) : nullptr;
			if (Type.IsDataInterface())
			{
				if (DefaultInputNode == nullptr)
				{
					ReadLinkedDefault(*DefaultPin, Default);
				}

				if (Default.Mode == EInputValueMode::None)
				{
					Default.Mode = EInputValueMode::DataInterface;
					Default.DataInterface = DefaultInputNode != nullptr ? DefaultInputNode->GetDataInterface() : Cast<UNiagaraDataInterface>(Type.GetClass()->GetDefaultObject());
				}
			}
			else if (Type.IsUObject())
			{
				Default.Mode = EInputValueMode::Object;
				Default.Object = DefaultInputNode != nullptr ? DefaultInputNode->GetObjectAsset().Get() : nullptr;
			}
			else if (!DefaultPin->LinkedTo.IsEmpty())
			{
				ReadLinkedDefault(*DefaultPin, Default);
				if (Default.Mode == EInputValueMode::None)
				{
					Default.Mode = EInputValueMode::UnsupportedDefault;
				}
			}
			else if (const UScriptStruct* Struct = Type.GetScriptStruct())
			{
				FNiagaraVariable LocalVariable = UEdGraphSchema_Niagara::PinToNiagaraVariable(DefaultPin);
				if (!LocalVariable.IsDataAllocated())
				{
					FNiagaraEditorUtilities::ResetVariableToDefaultValue(LocalVariable);
				}

				if (!LocalVariable.IsDataAllocated())
				{
					LocalVariable.AllocateData();
				}

				Default.Mode = EInputValueMode::Local;
				Default.LocalValue.InitializeAs(Struct, LocalVariable.GetData());
			}
			else
			{
				Default.Mode = EInputValueMode::UnsupportedDefault;
			}

			return Default;
		}

		FInputValue ReadInputOverride(const UEdGraphPin& OverridePin, const FNiagaraTypeDefinition& Type)
		{
			FInputValue Value;
			Value.Mode = EInputValueMode::InvalidOverride;
			if (OverridePin.LinkedTo.IsEmpty())
			{
				// An unlinked override can only hold a value in its default string, which objects have none of.
				const FNiagaraVariable PinVariable = UEdGraphSchema_Niagara::PinToNiagaraVariable(&OverridePin, false);
				const UScriptStruct* Struct = Type.GetScriptStruct();
				if (!Type.IsUObject() && Struct != nullptr && PinVariable.IsDataAllocated())
				{
					Value.Mode = EInputValueMode::Local;
					Value.LocalValue.InitializeAs(Struct, PinVariable.GetData());
				}

				return Value;
			}

			const UEdGraphNode* LinkedNode = OverridePin.LinkedTo.Num() == 1 && OverridePin.LinkedTo[0] != nullptr ? OverridePin.LinkedTo[0]->GetOwningNodeUnchecked() : nullptr;
			if (const UNiagaraNodeInput* InputNode = Cast<UNiagaraNodeInput>(LinkedNode))
			{
				if (InputNode->GetDataInterface() != nullptr)
				{
					Value.Mode = EInputValueMode::DataInterface;
					Value.DataInterface = InputNode->GetDataInterface();
				}
				else
				{
					Value.Mode = EInputValueMode::Object;
					Value.Object = InputNode->GetObjectAsset().Get();
				}
			}
			else if (LinkedNode != nullptr && LinkedNode->IsA<UNiagaraNodeParameterMapGet>())
			{
				Value.Mode = EInputValueMode::Linked;
				Value.LinkedParameter = UEdGraphSchema_Niagara::PinToNiagaraVariable(OverridePin.LinkedTo[0]);
			}
			else if (LinkedNode != nullptr && LinkedNode->IsA<UNiagaraNodeCustomHlsl>())
			{
				Value.Mode = EInputValueMode::Expression;
			}
			else if (LinkedNode != nullptr && LinkedNode->IsA<UNiagaraNodeFunctionCall>())
			{
				Value.Mode = EInputValueMode::Dynamic;
			}

			return Value;
		}

		/** The compiler reads such an input from the stack scripts' rapid iteration parameters unless an override replaces it. */
		bool IsRapidIterationInput(const FNiagaraVariableBase& Input, const FInputSite& Site, const FInputValue& Default)
		{
			return !Site.bStatic && FNiagaraStackGraphUtilities::IsRapidIterationType(Input.GetType()) && Default.Mode == EInputValueMode::Local;
		}

		FNiagaraVariable MakeRapidIterationParameter(const FNiagaraVariableBase& Input, const FInputSite& Site)
		{
			return FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Site.GetUniqueEmitterName(), Site.Output->GetUsage(), Site.AliasedHandle.GetParameterHandleString(), Input.GetType());
		}

		/** The value the input has now: its override, else its rapid iteration parameter, else its default. Changes nothing. */
		FInputValue ReadInputValue(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, const FInputSite& Site, const FInputValue& Default)
		{
			if (const UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(FunctionCall, Site.AliasedHandle))
			{
				return ReadInputOverride(*OverridePin, Input.GetType());
			}

			FInputValue Value = Default;
			if (IsRapidIterationInput(Input, Site, Default))
			{
				TArray<TWeakObjectPtr<UNiagaraScript>> AffectedScripts;
				FNiagaraStackGraphUtilities::FindAffectedScripts(Site.System, Site.Emitter, FunctionCall, AffectedScripts);
				for (const TWeakObjectPtr<UNiagaraScript>& AffectedScript : AffectedScripts)
				{
					UNiagaraScript* Script = AffectedScript.Get();
					if (Script != nullptr && Script->IsEquivalentUsage(Site.Output->GetUsage()) && Script->GetUsageId() == Site.Output->GetUsageId())
					{
						Script->RapidIterationParameters.CopyParameterData(MakeRapidIterationParameter(Input, Site), Value.LocalValue.GetMutableMemory());
						break;
					}
				}
			}

			return Value;
		}

		bool DiffersFromDefault(const FInputValue& Value, const FInputValue& Default)
		{
			if (Default.Mode == EInputValueMode::None)
			{
				return false;
			}

			if (Value.Mode != Default.Mode)
			{
				return true;
			}

			switch (Value.Mode)
			{
			case EInputValueMode::Local:
				return Value.LocalValue.IsValid() && Default.LocalValue.IsValid() && !FNiagaraEditorUtilities::DataMatches(FConstStructView(Value.LocalValue.GetScriptStruct(), Value.LocalValue.GetMemory()), FConstStructView(Default.LocalValue.GetScriptStruct(), Default.LocalValue.GetMemory()));
			case EInputValueMode::Linked:
				return Value.LinkedParameter != Default.LinkedParameter;
			case EInputValueMode::DataInterface:
				return Value.DataInterface != Default.DataInterface && (Value.DataInterface == nullptr || !Value.DataInterface->Equals(Default.DataInterface));
			case EInputValueMode::Object:
				return Value.Object != Default.Object;
			default:
				return false;
			}
		}

		void RemoveInputOverride(UNiagaraNodeFunctionCall& FunctionCall, const FInputSite& Site)
		{
			UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(FunctionCall, Site.AliasedHandle);
			if (OverridePin == nullptr)
			{
				return;
			}

			FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*OverridePin);
			UNiagaraNode* OverrideNode = CastChecked<UNiagaraNode>(OverridePin->GetOwningNode());
			OverrideNode->Modify();
			OverrideNode->RemovePin(OverridePin);
		}

		void SetObjectOverride(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, const FInputSite& Site, UObject* Object)
		{
			UClass* ObjectClass = Input.GetType().GetClass();
			UEdGraphPin& OverridePin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(FunctionCall, Site.AliasedHandle, FNiagaraTypeDefinition(ObjectClass), FGuid(), FGuid());
			FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(OverridePin);
			FNiagaraStackGraphUtilities::SetObjectAssetValueForFunctionInput(OverridePin, ObjectClass, Site.AliasedHandle.GetParameterHandleString().ToString(), Object);
		}

		void SetDataInterfaceOverride(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, const FInputSite& Site, const UNiagaraDataInterface& Source)
		{
			UClass* DataInterfaceClass = Input.GetType().GetClass();
			const FGuid VariableId = Site.CalledGraph->GetScriptVariableGuid(Input).Get(FGuid());
			UEdGraphPin& OverridePin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(FunctionCall, Site.AliasedHandle, FNiagaraTypeDefinition(DataInterfaceClass), VariableId, FGuid());
			FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(OverridePin);
			UNiagaraDataInterface* OverrideDataInterface = nullptr;
			FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(OverridePin, DataInterfaceClass, Site.AliasedHandle.GetParameterHandleString().ToString(), OverrideDataInterface);
			if (OverrideDataInterface != nullptr)
			{
				Source.CopyTo(OverrideDataInterface);
			}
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

		bool GetInputStorage(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, FConstStructView Value, FInputStorage& Storage)
		{
			FInputSite Site;
			if (!Value.IsValid() || Value.GetScriptStruct() != Input.GetType().GetScriptStruct() || !FindInputSite(FunctionCall, Input, Site))
			{
				return false;
			}

			UNiagaraSystem* System = Site.System;
			const FVersionedNiagaraEmitter& Emitter = Site.Emitter;
			Storage.bStatic = Site.bStatic;
			Storage.VariableId = Site.CalledGraph->GetScriptVariableGuid(Input).Get(FGuid());
			Storage.bRapidIteration = IsRapidIterationInput(Input, Site, ReadInputDefault(FunctionCall, Input, Site));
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

				Storage.RapidParameter = MakeRapidIterationParameter(Input, Site);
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

	TOptional<FNiagaraVariableMetaData> Private::GetInputMetaData(const UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input)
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

	bool Private::SetLocalInputValue(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, FConstStructView Value, bool bShouldTransact, UNiagaraSystem* HandleSystem)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(UE::Niagara::AssetOperations::SetLocalInputValue, NiagaraChannel);

		Private::FInputStorage Storage;
		if (!Private::GetInputStorage(FunctionCall, Input, Value, Storage))
		{
			return false;
		}

		const FScopedTransaction Transaction(Private::MakeInputTransactionText(NSLOCTEXT("Niagara", "UpdateInputLocalValue", "Update input local value"), FunctionCall, Input), bShouldTransact);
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

		Private::BroadcastInputValueChanged(HandleSystem, FunctionCall, Input);
		return true;
	}

	bool Private::SetObjectInputValue(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, UObject* Object, bool bShouldTransact, UNiagaraSystem* HandleSystem)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(UE::Niagara::AssetOperations::SetObjectInputValue, NiagaraChannel);

		const FNiagaraTypeDefinition& Type = Input.GetType();
		const UClass* ObjectClass = Type.GetClass();
		Private::FInputSite Site;
		if (!Type.IsUObject() || Type.IsDataInterface() || ObjectClass == nullptr || (Object != nullptr && !Object->IsA(ObjectClass)) || !Private::FindInputSite(FunctionCall, Input, Site))
		{
			return false;
		}

		const FScopedTransaction Transaction(Private::MakeInputTransactionText(NSLOCTEXT("Niagara", "SetInputObject", "Set input object"), FunctionCall, Input), bShouldTransact);
		const UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(FunctionCall, Site.AliasedHandle);
		UEdGraphNode* LinkedNode = OverridePin != nullptr && OverridePin->LinkedTo.Num() == 1 && OverridePin->LinkedTo[0] != nullptr ? OverridePin->LinkedTo[0]->GetOwningNodeUnchecked() : nullptr;
		UNiagaraNodeInput* InputNode = Cast<UNiagaraNodeInput>(LinkedNode);
		if (InputNode != nullptr && InputNode->GetDataInterface() == nullptr)
		{
			// The node is kept, so an open view holding it stays valid.
			InputNode->Modify();
			InputNode->SetObjectAsset(Object);
		}
		else
		{
			Private::SetObjectOverride(FunctionCall, Input, Site, Object);
			FNiagaraStackGraphUtilities::RelayoutGraph(*FunctionCall.GetNiagaraGraph());
		}

		ScriptAssetOperationsPrivate::CompleteObjectInputChange(Site.System, FunctionCall, Input);
		Private::BroadcastInputValueChanged(HandleSystem, FunctionCall, Input);
		return true;
	}

	bool Private::CanResetInput(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(UE::Niagara::AssetOperations::CanResetInput, NiagaraChannel);

		Private::FInputSite Site;
		if (!Private::FindInputSite(FunctionCall, Input, Site))
		{
			return false;
		}

		const Private::FInputValue Default = Private::ReadInputDefault(FunctionCall, Input, Site);
		return Private::DiffersFromDefault(Private::ReadInputValue(FunctionCall, Input, Site, Default), Default);
	}

	bool Private::ResetInput(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, bool bShouldTransact, UNiagaraSystem* HandleSystem)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(UE::Niagara::AssetOperations::ResetInput, NiagaraChannel);

		Private::FInputSite Site;
		if (!Private::FindInputSite(FunctionCall, Input, Site))
		{
			return false;
		}

		const Private::FInputValue Default = Private::ReadInputDefault(FunctionCall, Input, Site);
		if (!Private::DiffersFromDefault(Private::ReadInputValue(FunctionCall, Input, Site, Default), Default))
		{
			return false;
		}

		const FScopedTransaction Transaction(Private::MakeInputTransactionText(NSLOCTEXT("Niagara", "ResetInputToDefault", "Reset input to default"), FunctionCall, Input), bShouldTransact);
		if (Default.Mode == Private::EInputValueMode::Local)
		{
			return SetLocalInputValue(FunctionCall, Input, FConstStructView(Default.LocalValue.GetScriptStruct(), Default.LocalValue.GetMemory()), false, HandleSystem);
		}

		if (Default.Mode == Private::EInputValueMode::Object)
		{
			Private::SetObjectOverride(FunctionCall, Input, Site, Default.Object);
		}
		else
		{
			Private::RemoveInputOverride(FunctionCall, Site);
		}

		FNiagaraStackGraphUtilities::RelayoutGraph(*FunctionCall.GetNiagaraGraph());
		// An object input reset to a binding still drops the object its instances were built with.
		if (Input.GetType().IsUObject() && !Input.GetType().IsDataInterface())
		{
			ScriptAssetOperationsPrivate::CompleteObjectInputChange(Site.System, FunctionCall, Input);
		}
		Private::BroadcastInputValueChanged(HandleSystem, FunctionCall, Input);
		return true;
	}

	bool Private::CanResetInputToBase(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(UE::Niagara::AssetOperations::CanResetInputToBase, NiagaraChannel);

		Private::FInputSite Site;
		if (!Private::FindCallSite(FunctionCall, Site) || !ScriptAssetOperationsPrivate::IsInheritedModule(FunctionCall, Site.Emitter, Site.Output))
		{
			return false;
		}
		const FNiagaraParameterHandle Handle(Input.GetName());
		return FNiagaraScriptMergeManager::Get()->IsModuleInputDifferentFromBase(Site.Emitter, Site.Emitter.GetEmitterData()->GetParent(), Site.Output->GetUsage(), Site.Output->GetUsageId(),
			FunctionCall.NodeGuid, FNiagaraVariableBase(Input.GetType(), Handle.GetName()));
	}

	bool Private::ResetInputToBase(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, bool bShouldTransact, UNiagaraSystem* HandleSystem)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(UE::Niagara::AssetOperations::ResetInputToBase, NiagaraChannel);

		Private::FInputSite Site;
		if (!CanResetInputToBase(FunctionCall, Input) || !Private::FindCallSite(FunctionCall, Site) || !ScriptAssetOperationsPrivate::IsInheritedModule(FunctionCall, Site.Emitter, Site.Output))
		{
			return false;
		}
		UNiagaraScript* OwningScript = Site.Emitter.GetEmitterData()->GetScript(Site.Output->GetUsage(), Site.Output->GetUsageId());
		if (OwningScript == nullptr)
		{
			return false;
		}

		const FScopedTransaction Transaction(Private::MakeInputTransactionText(NSLOCTEXT("Niagara", "ResetInputToBase", "Reset input to the parent emitter"), FunctionCall, Input), bShouldTransact);
		TArray<FNiagaraVariable> OriginalParameters;
		OwningScript->RapidIterationParameters.GetParameters(OriginalParameters);
		const FNiagaraParameterHandle Handle(Input.GetName());
		const FNiagaraScriptMergeManager::FApplyDiffResults Results = FNiagaraScriptMergeManager::Get()->ResetModuleInputToBase(Site.Emitter, Site.Emitter.GetEmitterData()->GetParent(),
			Site.Output->GetUsage(), Site.Output->GetUsageId(), FunctionCall.NodeGuid, Handle.GetName().ToString());
		if (!Results.bSucceeded)
		{
			return false;
		}

		// The merge rewrites the owning script's rapid iteration parameters only, so the other scripts compiled from the stack take its result.
		TArray<FNiagaraVariable> Parameters;
		OwningScript->RapidIterationParameters.GetParameters(Parameters);
		TArray<FNiagaraVariable> RemovedParameters = OriginalParameters.FilterByPredicate([&Parameters](const FNiagaraVariable& Parameter) { return !Parameters.Contains(Parameter); });
		if (!Parameters.IsEmpty() || !RemovedParameters.IsEmpty())
		{
			const auto IsStatic = [](const FNiagaraVariable& Parameter) { return Parameter.GetType().IsStatic(); };
			const bool bNeedsRecompile = Parameters.ContainsByPredicate(IsStatic) || RemovedParameters.ContainsByPredicate(IsStatic);
			TArray<TWeakObjectPtr<UNiagaraScript>> AffectedScripts;
			FNiagaraStackGraphUtilities::FindAffectedScripts(Site.System, Site.Emitter, FunctionCall, AffectedScripts);
			for (const TWeakObjectPtr<UNiagaraScript>& AffectedScript : AffectedScripts)
			{
				UNiagaraScript* Script = AffectedScript.Get();
				if (Script == nullptr)
				{
					continue;
				}
				if (Script != OwningScript)
				{
					Script->Modify();
					for (const FNiagaraVariable& Parameter : Parameters)
					{
						Script->RapidIterationParameters.SetParameterData(OwningScript->RapidIterationParameters.GetParameterData(Parameter), Parameter, true);
					}
					for (const FNiagaraVariable& Parameter : RemovedParameters)
					{
						Script->RapidIterationParameters.RemoveParameter(Parameter);
					}
				}
				UNiagaraScriptSource* Source = bNeedsRecompile ? Cast<UNiagaraScriptSource>(Script->GetLatestSource()) : nullptr;
				if (Source != nullptr && Source->NodeGraph != nullptr)
				{
					Source->NodeGraph->NotifyGraphNeedsRecompile();
				}
			}
		}

		Private::BroadcastInputValueChanged(HandleSystem, FunctionCall, Input);
		return true;
	}

	TOptional<FNiagaraVariableMetaData> GetInputMetaData(UNiagaraSystem& System, const FNiagaraScriptCallInputHandle& Input)
	{
		const UNiagaraNodeFunctionCall* FunctionCall = Private::FindScriptCall(System, Input.GetScriptCall());
		return FunctionCall != nullptr ? Private::GetInputMetaData(*FunctionCall, Input.GetVariable()) : TOptional<FNiagaraVariableMetaData>();
	}

	bool SetLocalInputValue(UNiagaraSystem& System, const FNiagaraScriptCallInputHandle& Input, FConstStructView Value, bool bShouldTransact)
	{
		UNiagaraNodeFunctionCall* FunctionCall = Private::FindScriptCall(System, Input.GetScriptCall());
		return FunctionCall != nullptr && Private::SetLocalInputValue(*FunctionCall, Input.GetVariable(), Value, bShouldTransact, &System);
	}

	bool SetObjectInputValue(UNiagaraSystem& System, const FNiagaraScriptCallInputHandle& Input, UObject* Object, bool bShouldTransact)
	{
		UNiagaraNodeFunctionCall* FunctionCall = Private::FindScriptCall(System, Input.GetScriptCall());
		return FunctionCall != nullptr && Private::SetObjectInputValue(*FunctionCall, Input.GetVariable(), Object, bShouldTransact, &System);
	}

	bool CanResetInput(UNiagaraSystem& System, const FNiagaraScriptCallInputHandle& Input)
	{
		UNiagaraNodeFunctionCall* FunctionCall = Private::FindScriptCall(System, Input.GetScriptCall());
		return FunctionCall != nullptr && Private::CanResetInput(*FunctionCall, Input.GetVariable());
	}

	bool ResetInput(UNiagaraSystem& System, const FNiagaraScriptCallInputHandle& Input, bool bShouldTransact)
	{
		UNiagaraNodeFunctionCall* FunctionCall = Private::FindScriptCall(System, Input.GetScriptCall());
		return FunctionCall != nullptr && Private::ResetInput(*FunctionCall, Input.GetVariable(), bShouldTransact, &System);
	}

	bool CanResetInputToBase(UNiagaraSystem& System, const FNiagaraScriptCallInputHandle& Input)
	{
		UNiagaraNodeFunctionCall* FunctionCall = Private::FindScriptCall(System, Input.GetScriptCall());
		return FunctionCall != nullptr && Private::CanResetInputToBase(*FunctionCall, Input.GetVariable());
	}

	bool ResetInputToBase(UNiagaraSystem& System, const FNiagaraScriptCallInputHandle& Input, bool bShouldTransact)
	{
		UNiagaraNodeFunctionCall* FunctionCall = Private::FindScriptCall(System, Input.GetScriptCall());
		return FunctionCall != nullptr && Private::ResetInputToBase(*FunctionCall, Input.GetVariable(), bShouldTransact, &System);
	}

	namespace Private
	{
		void ApplyInputDefault(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input)
		{
			FInputSite Site;
			if (!FindInputSite(FunctionCall, Input, Site))
			{
				return;
			}

			const FInputValue Default = ReadInputDefault(FunctionCall, Input, Site);
			const bool bHasOverride = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(FunctionCall, Site.AliasedHandle) != nullptr;
			if (Default.Mode == EInputValueMode::Object && !bHasOverride)
			{
				// An object input is edited through its override's input node, so it needs one from the start.
				SetObjectOverride(FunctionCall, Input, Site, Default.Object);
				return;
			}

			const UNiagaraDataInterface* ClassDefault = Default.Mode == EInputValueMode::DataInterface ? Cast<UNiagaraDataInterface>(Input.GetType().GetClass()->GetDefaultObject()) : nullptr;
			if (ClassDefault != nullptr && Default.DataInterface != nullptr && !bHasOverride && !Default.DataInterface->Equals(ClassDefault))
			{
				// A default the script authored is copied to the call, so editing it in the stack never reaches the script's own.
				SetDataInterfaceOverride(FunctionCall, Input, Site, *Default.DataInterface);
				return;
			}

			ResetInput(FunctionCall, Input, false, nullptr);
		}

		/** The inputs the called script declares, its static switches and the inputs they currently hide included. */
		TArray<FNiagaraVariable> ListInputs(UNiagaraNodeFunctionCall& FunctionCall)
		{
			TArray<FNiagaraVariable> Inputs;
			FInputSite Site;
			if (!FindCallSite(FunctionCall, Site))
			{
				return Inputs;
			}

			FCompileConstantResolver ConstantResolver = Site.MakeConstantResolver();
			TSet<FNiagaraVariable> HiddenInputs;
			FNiagaraStackGraphUtilities::GetStackFunctionInputs(FunctionCall, Inputs, HiddenInputs, ConstantResolver, FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly);

			TArray<UEdGraphPin*> SwitchPins;
			TSet<UEdGraphPin*> HiddenSwitchPins;
			FNiagaraStackGraphUtilities::GetStackFunctionStaticSwitchPins(FunctionCall, SwitchPins, HiddenSwitchPins, ConstantResolver);
			for (const UEdGraphPin* SwitchPin : SwitchPins)
			{
				Inputs.AddUnique(UEdGraphSchema_Niagara::PinToNiagaraVariable(SwitchPin));
			}

			Inputs.RemoveAll([](const FNiagaraVariable& Input)
			{
				return !Input.GetType().IsValid();
			});
			return Inputs;
		}

		void ApplyInputDefaults(UNiagaraNodeFunctionCall& FunctionCall)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(UE::Niagara::AssetOperations::ApplyInputDefaults, NiagaraChannel);

			for (const FNiagaraVariable& Input : ListInputs(FunctionCall))
			{
				ApplyInputDefault(FunctionCall, Input);
			}
		}
	}

	TArray<FNiagaraScriptCallInputHandle> GetInputs(UNiagaraSystem& System, const FNiagaraScriptCallHandle& ScriptCall)
	{
		TArray<FNiagaraScriptCallInputHandle> Inputs;
		if (UNiagaraNodeFunctionCall* FunctionCall = Private::FindScriptCall(System, ScriptCall))
		{
			for (const FNiagaraVariable& Input : Private::ListInputs(*FunctionCall))
			{
				Inputs.Add(Private::MakeInputHandle(ScriptCall, Input));
			}
		}

		return Inputs;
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
