// Copyright Epic Games, Inc. All Rights Reserved.

#include "Conditions/AnimNextStateTreeRigVMConditionBase.h"
#include "AnimNextExecuteContext.h"
#include "Graph/AnimNextGraphContextData.h"
#include "Graph/AnimNextGraphInstance.h"
#include "StateTreeLinker.h"
#include "StateTreeExecutionContext.h"
#include "StructUtils/PropertyBag.h"
#include "TraitCore/ExecutionContext.h"

#if WITH_EDITOR
#include "AnimGraphUncookedOnlyUtils.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "AnimNextStateTreeEditorOnlyTypes.h"
#include "DataInterface/AnimNextDataInterfaceFactory.h"
#include "DataInterface/AnimNextDataInterface.h"
#include "DataInterface/AnimNextDataInterface_EditorData.h"
#include "Factories/Factory.h"
#include "Graph/AnimNextAnimationGraphSchema.h"
#include "Graph/RigUnit_AnimNextGraphRoot.h"
#include "Graph/RigUnit_AnimNextShimRoot.h"
#include "Param/ParamType.h"
#include "RigVMBlueprintGeneratedClass.h"
#include "RigVMCompiler/RigVMCompiler.h"
#include "RigVMFunctions/Execution/RigVMFunction_UserDefinedEvent.h"
#include "RigVMFunctions/RigVMFunctionDefines.h"
#include "RigVMModel/RigVMClient.h"
#include "RigVMModel/Nodes/RigVMFunctionReferenceNode.h"
#include "RigVMModel/Nodes/RigVMLibraryNode.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "RigVMModel/Nodes/RigVMVariableNode.h"
#include "RigVMModel/RigVMFunctionLibrary.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMTypeUtils.h"
#include "StateTree.h"
#include "StateTreeEditorData.h"
#include "UncookedOnlyUtils.h"
#endif // WITH_EDITOR

#define LOCTEXT_NAMESPACE "AnimNextStateTreeRigVMConditionBase"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNextStateTreeRigVMConditionBase)

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// FAnimNextStateTreeRigVMConditionInstanceData

bool FAnimNextStateTreeRigVMConditionInstanceData::IsIndexCacheInitialized() const
{
	return VariableIndexCache.bInitialized;
}

bool FAnimNextStateTreeRigVMConditionInstanceData::TryPopulateIndexCache(const FAnimNextStateTreeRigVMConditionBase& OwningCondition, TObjectPtr<UAnimNextDataInterface> InDataInterface, FName InResultName, FName InFunctionName)
{
	if (VariableIndexCache.bInitialized)
	{
		return true;
	}

	VariableIndexCache.ArgumentIndexes.Reserve(ParamData.Num());
	TArray<FRigVMExternalVariable> ExternalVariables = InDataInterface->GetExternalVariables();
	for (const FPropertyBagPropertyDesc& Desc : ParamData.GetPropertyBagStruct()->GetPropertyDescs())
	{
		for (int32 Index = 0; Index < ExternalVariables.Num(); Index++)
		{
			FName VariableName = ExternalVariables[Index].Name;
			if (VariableName == OwningCondition.MakeInternalVariableName(Desc.Name))
			{
				VariableIndexCache.ArgumentIndexes.Add(Index);
				break;
			}
		}
	}

	// Search all variables for result, it won't be part of the arg param data
	bool bResultFound = false;
	for (int32 Index = 0; Index < ExternalVariables.Num(); Index++)
	{
		FName VariableName = ExternalVariables[Index].Name;
		if (VariableName == InResultName)
		{
			VariableIndexCache.ResultIndex = Index;
			bResultFound = true;
			break;
		}
	}

	bool bAllArgsFound = ensure(VariableIndexCache.ArgumentIndexes.Num() == ParamData.Num());
	if (bAllArgsFound && ensure(bResultFound))
	{
		VariableIndexCache.bInitialized = true;
	}

	return VariableIndexCache.bInitialized;
}

TArrayView<const uint8> FAnimNextStateTreeRigVMConditionInstanceData::GetVMArgumentIndexes() const
{
	return MakeArrayView(VariableIndexCache.ArgumentIndexes);
}

uint8 FAnimNextStateTreeRigVMConditionInstanceData::GetVMResultIndex() const
{
	return VariableIndexCache.ResultIndex;
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// FAnimNextStateTreeRigVMConditionBase

const FName FAnimNextStateTreeRigVMConditionBase::InternalEventPrefixName("__Internal__Event__");
const FName FAnimNextStateTreeRigVMConditionBase::InternalVariablePrefixName("__Internal__Variable__");

FName FAnimNextStateTreeRigVMConditionBase::MakeInternalEventName(const FName InName) const
{
	ensure(!StateName.IsNone());
	ensure(!RigVMFunctionHeader.Name.IsNone());
	ensure(NodeId.IsValid());

	// We need to append the variable name to avoid conflicts with other same named variables used by different functions in the VM (Ex: Result)
	TStringBuilder<512> StringBuilder;
	StringBuilder << InternalEventPrefixName.ToString();
	StringBuilder << StateName.ToString();
	StringBuilder << TEXT("__");
	StringBuilder << RigVMFunctionHeader.Name.ToString();
	StringBuilder << TEXT("__");
	StringBuilder << InName.ToString();
	StringBuilder << TEXT("__");
	StringBuilder << NodeId.ToString();

	return FName(StringBuilder.ToString());
}

FName FAnimNextStateTreeRigVMConditionBase::MakeInternalVariableName(const FName InName) const
{
	ensure(!StateName.IsNone());
	ensure(!RigVMFunctionHeader.Name.IsNone());
	ensure(NodeId.IsValid());

	// We need to append the variable name to avoid conflicts with other same named variables used by different functions in the VM (Ex: Result)
	TStringBuilder<512> StringBuilder;
	StringBuilder << InternalVariablePrefixName.ToString();
	StringBuilder << StateName.ToString();
	StringBuilder << TEXT("__");
	StringBuilder << RigVMFunctionHeader.Name.ToString();
	StringBuilder << TEXT("__");
	StringBuilder << InName.ToString();
	StringBuilder << TEXT("__");
	StringBuilder << NodeId.ToString();

	return FName(StringBuilder.ToString());
}

bool FAnimNextStateTreeRigVMConditionBase::Link(FStateTreeLinker& Linker)
{
	Linker.LinkExternalData(TraitContextHandle);
	return true;
}

bool FAnimNextStateTreeRigVMConditionBase::TestCondition(FStateTreeExecutionContext& Context) const
{
	if (FAnimNextStateTreeRigVMConditionInstanceData* InstanceData = Context.GetInstanceDataPtr<FAnimNextStateTreeRigVMConditionInstanceData>(*this))
	{
		FAnimNextStateTreeTraitContext& ExecContext = Context.GetExternalData(TraitContextHandle);
		const UE::AnimNext::FExecutionContext* AnimExecContext = ExecContext.GetAnimExecuteContext();

		// Need const cast as VM execution isn't const.
		if (TObjectPtr<UAnimNextDataInterface> RigVMInstance = const_cast<UAnimNextDataInterface*>(AnimExecContext->GetRootGraphInstance().GetDataInterface()))
		{
			// Cache RigVM variable indexes, which can vary as they are parent derived
			if (!InstanceData->IsIndexCacheInitialized() && !InstanceData->TryPopulateIndexCache(*this, RigVMInstance, InternalResultName, RigVMFunctionHeader.Name))
			{
				return false;
			}

			// Prior to execution, copy over ST binding values to RigVM variables
			FAnimNextGraphInstance& GraphInstance = AnimExecContext->GetRootGraphInstance();
			TArrayView<const uint8> ArgumentIndexes = InstanceData->GetVMArgumentIndexes();
			TConstArrayView<FPropertyBagPropertyDesc> StateTreePropertyDescs = InstanceData->ParamData.GetPropertyBagStruct()->GetPropertyDescs();
			TConstArrayView<FPropertyBagPropertyDesc> AnimNextGraphPropertyDescs = GraphInstance.GetVariables().GetPropertyBagStruct()->GetPropertyDescs();
			FStructView StateTreeParamData = InstanceData->ParamData.GetMutableValue();

			for (int32 Index = 0; Index < ArgumentIndexes.Num(); Index++)
			{
				uint8 RigVMExternalVariableIndex = ArgumentIndexes[Index];

				const FPropertyBagPropertyDesc& StateTreePropertyDesc = StateTreePropertyDescs[Index];
				void* SourceAddress = StateTreePropertyDesc.CachedProperty->ContainerPtrToValuePtr<void*>(StateTreeParamData.GetMemory());

				const FPropertyBagPropertyDesc& AnimNextGraphDesc = AnimNextGraphPropertyDescs[RigVMExternalVariableIndex];
				GraphInstance.GetMutableVariables().SetValue(AnimNextGraphDesc.Name, StateTreePropertyDesc.CachedProperty, StateTreeParamData.GetMemory());
			}

			FRigVMExtendedExecuteContext& ExtendedExecuteContext = GraphInstance.GetExtendedExecuteContext();
			FAnimNextExecuteContext& AnimNextContext = GraphInstance.GetExtendedExecuteContext().GetPublicDataSafe<FAnimNextExecuteContext>();

			FAnimNextGraphContextData ContextData(GraphInstance.GetModuleInstance(), &GraphInstance);
			UE::AnimNext::FScopedExecuteContextData ContextDataScope(AnimNextContext, ContextData);

			bool bResult = false;
			RigVMInstance->GetVM()->ExecuteVM(ExtendedExecuteContext, InternalEventName);
			GraphInstance.GetVariable(InternalResultName, bResult);

			return bResult;
		}
	}

	return true;
}

#if WITH_EDITOR
FText FAnimNextStateTreeRigVMConditionBase::GetDescription(const FGuid& ID, FStateTreeDataView InstanceDataView, const IStateTreeBindingLookup& BindingLookup, EStateTreeNodeFormatting Formatting) const
{
	return LOCTEXT("AnimNextStateTreeConditon_Desc", "RigVM function driven condition");
}

void FAnimNextStateTreeRigVMConditionBase::PostEditNodeChangeChainProperty(const FPropertyChangedChainEvent& PropertyChangedEvent, FStateTreeDataView InstanceDataView)
{
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(FAnimNextStateTreeRigVMConditionBase, ConditionFunctionName))
	{
		// Function Name selected has changed. Update param struct & result / event names used during execution.
		if (FAnimNextStateTreeRigVMConditionInstanceData* InstanceData = InstanceDataView.GetMutablePtr<FAnimNextStateTreeRigVMConditionInstanceData>())
		{
			// @TODO: This relies on the function name being unique (Ex: In a workspace). For now that's okay. Later on however we will want to use a more robust function picker
			auto GetRigVMFunctionHeader = [](FName InName)
			{
				FRigVMGraphFunctionHeader Result = FRigVMGraphFunctionHeader();

				TMap<FAssetData, FRigVMGraphFunctionHeaderArray> FunctionExports;
				UE::AnimNext::UncookedOnly::FUtils::GetExportedFunctionsFromAssetRegistry(UE::AnimNext::AnimNextPublicGraphFunctionsExportsRegistryTag, FunctionExports);
				UE::AnimNext::UncookedOnly::FUtils::GetExportedFunctionsFromAssetRegistry(UE::AnimNext::ControlRigAssetPublicGraphFunctionsExportsRegistryTag, FunctionExports);

				for (const auto& Export : FunctionExports.Array())
				{
					for (const FRigVMGraphFunctionHeader& FunctionHeader : Export.Value.Headers)
					{
						if (InName == FunctionHeader.Name)
						{
							Result = FunctionHeader;
							return Result;
						}
					}
				}

				return Result;
			};

			RigVMFunctionHeader = GetRigVMFunctionHeader(ConditionFunctionName);
			InstanceData->ParamData = FRigVMMemoryStorageStruct();

			TArray<FRigVMPropertyDescription> RigVMPropertyDescriptions;
			for (const FRigVMGraphFunctionArgument& Argument : RigVMFunctionHeader.Arguments)
			{
				if (Argument.Direction == ERigVMPinDirection::Input)
				{
					FString CppTypeString = Argument.CPPType.ToString();
					UObject* CppTypeObject = Argument.CPPTypeObject.Get();
					FRigVMPropertyDescription RigVMPropertyDescription = FRigVMPropertyDescription(Argument.Name, CppTypeString, CppTypeObject, Argument.DefaultValue);
					RigVMPropertyDescriptions.Add(RigVMPropertyDescription);
				}
				else if (Argument.Direction == ERigVMPinDirection::Output)
				{
					ensure(Argument.CPPType == RigVMTypeUtils::TypeName::Bool);
					ResultName = Argument.Name;
				}
			}
		
			InstanceData->ParamData.AddProperties(RigVMPropertyDescriptions);
		}
	}
}

void FAnimNextStateTreeRigVMConditionBase::GetProgrammaticGraphs(FAnimNextStateTreeProgrammaticGraphParams& InProgrammaticGraphParams, const UStateTreeState* State, const FStateTreeBindableStructDesc& Desc)
{
	UAnimNextDataInterface_EditorData* EditorData = InProgrammaticGraphParams.EditorData;
	const FRigVMCompileSettings& Settings = InProgrammaticGraphParams.Settings;
	FRigVMClient& RigVMClient = InProgrammaticGraphParams.RigVMClient;
	TArray<URigVMGraph*>& OutGraphs = InProgrammaticGraphParams.OutGraphs;
	
	StateName = State->Name;
	NodeId = Desc.ID;
	InternalResultName = MakeInternalVariableName(ResultName);
	InternalEventName = MakeInternalEventName(RigVMFunctionHeader.Name);

	URigVMGraph* Graph = NewObject<URigVMGraph>(EditorData, RigVMFunctionHeader.Name, RF_Transient);
	Graph->SetSchemaClass(UAnimNextAnimationGraphSchema::StaticClass());

	URigVMController* Controller = RigVMClient.GetOrCreateController(Graph);
	Controller->RemoveNodes(Controller->GetGraph()->GetNodes());
	
	// @TODO: Would like to make these variables / procedurally generated ones hidden in AnimNext editor
	// @TODO: Also need to auto delete these as conditions are removed
	// Create input variables & result variable
	{
		for (const FRigVMGraphFunctionArgument& Argument : RigVMFunctionHeader.Arguments)
		{
			FName InternalVariableName = MakeInternalVariableName(Argument.Name);
			if (Argument.Direction == ERigVMPinDirection::Input)
			{
				FRigVMTemplateArgumentType TemplateArgument(Argument.CPPType, Argument.CPPTypeObject.Get());
				if (!EditorData->FindEntry(InternalVariableName))
				{
					EditorData->AddVariable(InternalVariableName, FAnimNextParamType::FromRigVMTemplateArgument(TemplateArgument), Argument.DefaultValue);
				}
			}
			else if (Argument.Direction == ERigVMPinDirection::Output)
			{
				FRigVMTemplateArgumentType TemplateArgument(Argument.CPPType, Argument.CPPTypeObject.Get());
				if (!EditorData->FindEntry(InternalVariableName))
				{
					EditorData->AddVariable(InternalVariableName, FAnimNextParamType::FromRigVMTemplateArgument(TemplateArgument), Argument.DefaultValue);
				}
			}
		}
	}

	// Create RigVM graph for function
	{
		FString FunctionNodeString = RigVMFunctionHeader.Name.ToString();
		bool bSetupUndoRedo = false;

		// Add event entry node, so VM can call our event
		URigVMUnitNode* EventNode = Controller->AddUnitNode(FRigVMFunction_UserDefinedEvent::StaticStruct(), TEXT("Execute"), FVector2D::ZeroVector, FunctionNodeString, bSetupUndoRedo);
		if (!EventNode)
		{
			Settings.ReportError(FString::Printf(TEXT("Failed to add Event Node to VM Condition: %s"), *RigVMFunctionHeader.Name.ToString()));
			return;
		}
		URigVMPin* EventNamePin = EventNode->FindPin(GET_MEMBER_NAME_STRING_CHECKED(FRigVMFunction_UserDefinedEvent, EventName));
		if (EventNamePin == nullptr)
		{
			Settings.ReportError(FString::Printf(TEXT("Failed to add Event Name Pin to VM Condition: %s"), *RigVMFunctionHeader.Name.ToString()));
			return;
		}
		FString EventNameString = InternalEventName.ToString();
		Controller->SetPinDefaultValue(EventNamePin->GetPinPath(), EventNameString);

		// Add function node
		URigVMLibraryNode* LibraryNode = Cast<URigVMLibraryNode>(RigVMFunctionHeader.LibraryPointer.GetNodeSoftPath().ResolveObject());
		if (!LibraryNode)
		{
			Settings.ReportError(FString::Printf(TEXT("Failed to get Library Node for VM Condition: %s"), *RigVMFunctionHeader.Name.ToString()));
			return;
		}
		URigVMFunctionReferenceNode* FunctionNode = Controller->AddFunctionReferenceNode(LibraryNode, FVector2D::ZeroVector, FunctionNodeString, bSetupUndoRedo);
		if (!FunctionNode)
		{
			Settings.ReportError(FString::Printf(TEXT("Failed to add Library Node to VM Condition: %s"), *RigVMFunctionHeader.Name.ToString()));
			return;
		}

		auto GetNameSafe = [](const UObject* InObject)
		{
			if (InObject)
			{
				return InObject->GetFName().ToString();
			}

			return FString("Null Obj");
		};

		// Generate & link input arguments, also generate result variable node but link later
		URigVMVariableNode* ResultNode = nullptr;
		for (const FRigVMGraphFunctionArgument& Argument : RigVMFunctionHeader.Arguments)
		{
			bool bIsGetter = Argument.Name != ResultName;
			FName InternalVariableName = MakeInternalVariableName(Argument.Name);
			URigVMVariableNode* FunctionArgumentVariableNode = Controller->AddVariableNode(InternalVariableName, Argument.CPPType.ToString(), Argument.CPPTypeObject.Get(), bIsGetter, Argument.DefaultValue, FVector2D::ZeroVector, InternalVariableName.ToString(), bSetupUndoRedo);
			if (!FunctionArgumentVariableNode)
			{
				Settings.ReportError(FString::Printf(TEXT("Failed to add internal variable node for VM Condition: %s, var: %s"), *RigVMFunctionHeader.Name.ToString(), *InternalVariableName.ToString()));
				return;
			}

			if (bIsGetter)
			{
				URigVMPin* ArgumentValuePin = FunctionArgumentVariableNode->GetValuePin();
				URigVMPin* FunctionArgumentPin = FunctionNode->FindPin(Argument.Name.ToString());

				if (!Controller->AddLink(ArgumentValuePin, FunctionArgumentPin, bSetupUndoRedo))
				{
					Settings.ReportError(FString::Printf(TEXT("Failed to link pins for VM Condition: %s -> %s"), *GetNameSafe(ArgumentValuePin), *GetNameSafe(FunctionArgumentPin)));
					return;
				}
			}
			else
			{
				ResultNode = FunctionArgumentVariableNode;
			}
		}
		if (!ResultNode)
		{
			Settings.ReportError(FString::Printf(TEXT("Failed to add internal result node for VM Condition: %s, result: %s"), *RigVMFunctionHeader.Name.ToString(), *InternalResultName.ToString()));
			return;
		}

		// Link Execute pins
		URigVMPin* ExecuteOutputPin = EventNode->FindPin(FRigVMStruct::ExecuteContextName.ToString());
		URigVMPin* ExecuteInputPin = ResultNode->FindPin(FRigVMStruct::ExecuteContextName.ToString());
		if (!Controller->AddLink(ExecuteOutputPin, ExecuteInputPin, bSetupUndoRedo))
		{
			Settings.ReportError(FString::Printf(TEXT("Failed to link execute pins for VM Condition: %s -> %s"), *GetNameSafe(ExecuteOutputPin), *GetNameSafe(ExecuteInputPin)));
			return;
		}

		// Link Result pins
		FString ResultNodeString = ResultName.ToString();
		URigVMPin* FunctionResultPin = FunctionNode->FindPin(ResultNodeString);
		URigVMPin* ResultValuePin = ResultNode->GetValuePin();
		if (!Controller->AddLink(FunctionResultPin, ResultValuePin, bSetupUndoRedo))
		{
			Settings.ReportError(FString::Printf(TEXT("Failed to link result pins for VM Condition: %s -> %s"), *GetNameSafe(FunctionResultPin), *GetNameSafe(ResultValuePin)));
			return;
		}

		OutGraphs.Add(Graph);
	}
}

#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
