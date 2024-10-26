// Copyright Epic Games, Inc. All Rights Reserved.

#include "Conditions/AnimNextStateTreeRigVMConditionBase.h"
#include "Graph/AnimNextGraphInstance.h"
#include "StateTreeLinker.h"
#include "StateTreeExecutionContext.h"
#include "StructUtils/PropertyBag.h"
#include "TraitCore/ExecutionContext.h"

#if WITH_EDITOR
#include "AnimGraphUncookedOnlyUtils.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "DataInterface/AnimNextDataInterfaceFactory.h"
#include "DataInterface/AnimNextDataInterface.h"
#include "DataInterface/AnimNextDataInterface_EditorData.h"
#include "Factories/Factory.h"
#include "Graph/AnimNextAnimationGraphSchema.h"
#include "Graph/RigUnit_AnimNextGraphRoot.h"
#include "Graph/RigUnit_AnimNextShimRoot.h"
#include "Param/ParamType.h"
#include "RigVMBlueprintGeneratedClass.h"
#include "RigVMFunctions/Execution/RigVMFunction_UserDefinedEvent.h"
#include "RigVMFunctions/RigVMFunctionDefines.h"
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

bool FAnimNextStateTreeRigVMConditionInstanceData::TryPopulateIndexCache(TObjectPtr<UAnimNextDataInterface> InDataInterface, FName InResultName, FName InFunctionName)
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
			if (VariableName == FAnimNextStateTreeRigVMConditionBase::MakeInternalVariableName(Desc.Name, InFunctionName))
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

FName FAnimNextStateTreeRigVMConditionBase::FAnimNextStateTreeRigVMConditionBase::MakeInternalEventName(const FName InName, const FName InFunctionName)
{
	// We need to append the variable name to avoid conflicts with other same named variables used by different functions in the VM (Ex: Result)
	TStringBuilder<512> StringBuilder;
	StringBuilder << InternalEventPrefixName.ToString();
	StringBuilder << TEXT("__");
	StringBuilder << InFunctionName.ToString();
	StringBuilder << TEXT("__");
	StringBuilder << InName.ToString();

	return FName(StringBuilder.ToString());
}

FName FAnimNextStateTreeRigVMConditionBase::FAnimNextStateTreeRigVMConditionBase::MakeInternalVariableName(const FName InName, const FName InFunctionName)
{
	// We need to append the variable name to avoid conflicts with other same named variables used by different functions in the VM (Ex: Result)
	TStringBuilder<512> StringBuilder;
	StringBuilder << InternalVariablePrefixName.ToString();
	StringBuilder << TEXT("__");
	StringBuilder << InFunctionName.ToString();
	StringBuilder << TEXT("__");
	StringBuilder << InName.ToString();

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
			if (!InstanceData->IsIndexCacheInitialized() && !InstanceData->TryPopulateIndexCache(RigVMInstance, InternalResultName, RigVMFunctionHeader.Name))
			{
				return false;
			}

			// Prior to execution, copy over ST binding values to RigVM variables
			TArrayView<const uint8> ArgumentIndexes = InstanceData->GetVMArgumentIndexes();
			TConstArrayView<FPropertyBagPropertyDesc> ArgumentPropertyDescs = InstanceData->ParamData.GetPropertyBagStruct()->GetPropertyDescs();
			TArray<FRigVMExternalVariable> ExternalVariables = RigVMInstance->GetExternalVariables();
			FStructView StateTreeParamData = InstanceData->ParamData.GetMutableValue();

			for (int32 Index = 0; Index < ArgumentIndexes.Num(); Index++)
			{
				const FPropertyBagPropertyDesc& ArgumentDesc = ArgumentPropertyDescs[Index];
				uint8 RigVMExternalVariableIndex = ArgumentIndexes[Index];
				void* SourceAddress = ArgumentDesc.CachedProperty->ContainerPtrToValuePtr<void*>(StateTreeParamData.GetMemory());
				void* TargetAddress = ExternalVariables[RigVMExternalVariableIndex].Memory;

				ArgumentDesc.CachedProperty->CopyCompleteValue(TargetAddress, SourceAddress);
			}

			RigVMInstance->GetVM()->ExecuteVM(RigVMInstance->GetRigVMExtendedExecuteContext(), InternalEventName);
			bool Result = ExternalVariables[InstanceData->GetVMResultIndex()].GetValue<bool>();

			return Result;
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
					ensure(Argument.CPPType == RigVMTypeUtils::BoolTypeName);
					ResultName = Argument.Name;
					InternalResultName = FAnimNextStateTreeRigVMConditionBase::MakeInternalVariableName(ResultName, RigVMFunctionHeader.Name);
				}
			}
		
			InstanceData->ParamData.AddProperties(RigVMPropertyDescriptions);
			InternalEventName = FAnimNextStateTreeRigVMConditionBase::MakeInternalEventName(RigVMFunctionHeader.Name, RigVMFunctionHeader.Name);
		}
	}
}

void FAnimNextStateTreeRigVMConditionBase::GetProgrammaticGraphs(UAnimNextDataInterface_EditorData* EditorData, FRigVMClient& RigVMClient, TArray<URigVMGraph*>& OutGraphs) const
{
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
			FName InternalVariableName = FAnimNextStateTreeRigVMConditionBase::MakeInternalVariableName(Argument.Name, RigVMFunctionHeader.Name);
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
			return;
		}
		URigVMPin* EventNamePin = EventNode->FindPin(GET_MEMBER_NAME_STRING_CHECKED(FRigVMFunction_UserDefinedEvent, EventName));
		if (EventNamePin == nullptr)
		{
			return;
		}
		FString EventNameString = InternalEventName.ToString();
		Controller->SetPinDefaultValue(EventNamePin->GetPinPath(), EventNameString);

		// Add function node
		URigVMLibraryNode* LibraryNode = Cast<URigVMLibraryNode>(RigVMFunctionHeader.LibraryPointer.GetNodeSoftPath().ResolveObject());
		if (!LibraryNode)
		{
			return;
		}
		URigVMFunctionReferenceNode* FunctionNode = Controller->AddFunctionReferenceNode(LibraryNode, FVector2D::ZeroVector, FunctionNodeString, bSetupUndoRedo);
		if (!FunctionNode)
		{
			return;
		}

		// Generate & link input arguments, also generate result variable node but link later
		URigVMVariableNode* ResultNode = nullptr;
		for (const FRigVMGraphFunctionArgument& Argument : RigVMFunctionHeader.Arguments)
		{
			bool bIsGetter = Argument.Name != ResultName;
			FName InternalVariableName = FAnimNextStateTreeRigVMConditionBase::MakeInternalVariableName(Argument.Name, RigVMFunctionHeader.Name);
			URigVMVariableNode* FunctionArgumentVariableNode = Controller->AddVariableNode(InternalVariableName, Argument.CPPType.ToString(), Argument.CPPTypeObject.Get(), bIsGetter, Argument.DefaultValue, FVector2D::ZeroVector, InternalVariableName.ToString(), bSetupUndoRedo);
			if (!FunctionArgumentVariableNode)
			{
				return;
			}

			if (bIsGetter)
			{
				URigVMPin* ArgumentValuePin = FunctionArgumentVariableNode->GetValuePin();
				URigVMPin* FunctionArgumentSTring = FunctionNode->FindPin(Argument.Name.ToString());

				if (!Controller->AddLink(ArgumentValuePin, FunctionArgumentSTring, bSetupUndoRedo))
				{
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
			return;
		}

		// Link Execute pins
		URigVMPin* ExecuteOutputPin = EventNode->FindPin(FRigVMStruct::ExecuteContextName.ToString());
		URigVMPin* ExecuteInputPin = ResultNode->FindPin(FRigVMStruct::ExecuteContextName.ToString());
		if (!Controller->AddLink(ExecuteOutputPin, ExecuteInputPin, bSetupUndoRedo))
		{
			return;
		}

		// Link Result pins
		FString ResultNodeString = ResultName.ToString();
		URigVMPin* FunctionResultPin = FunctionNode->FindPin(ResultNodeString);
		URigVMPin* ResultValuePin = ResultNode->GetValuePin();
		if (!Controller->AddLink(FunctionResultPin, ResultValuePin, bSetupUndoRedo))
		{
			return;
		}

		OutGraphs.Add(Graph);
	}
}

#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
