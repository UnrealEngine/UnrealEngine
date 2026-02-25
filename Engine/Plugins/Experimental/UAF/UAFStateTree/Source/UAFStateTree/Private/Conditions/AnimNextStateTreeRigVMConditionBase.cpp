// Copyright Epic Games, Inc. All Rights Reserved.

#include "Conditions/AnimNextStateTreeRigVMConditionBase.h"
#include "AnimNextExecuteContext.h"
#include "Graph/AnimNextGraphContextData.h"
#include "Graph/AnimNextGraphInstance.h"
#include "StateTreeLinker.h"
#include "StateTreeExecutionContext.h"
#include "StructUtils/PropertyBag.h"
#include "TraitCore/ExecutionContext.h"
#include "AnimNextStateTreeContext.h"
#include "Script/UAFRigVMComponent.h"

#if WITH_EDITOR
#include "AnimNextStateTreeEditorOnlyTypes.h"
#include "RigVMBlueprintGeneratedClass.h"
#include "RigVMFunctions/RigVMFunctionDefines.h"
#include "StateTree.h"
#include "StateTreeEditorData.h"
#include "UncookedOnlyUtils.h"
#endif // WITH_EDITOR

#define LOCTEXT_NAMESPACE "AnimNextStateTreeRigVMConditionBase"


#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNextStateTreeRigVMConditionBase)

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// FAnimNextStateTreeRigVMConditionBase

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
		FAnimNextGraphInstance& GraphInstance = ExecContext.GetGraphInstance();

		// Need const cast as VM execution isn't const.
		if (UUAFRigVMAsset* RigVMInstance = const_cast<UUAFRigVMAsset*>(GraphInstance.GetAsset<UUAFRigVMAsset>()))
		{
#if WITH_EDITOR
			if (!InstanceData->FunctionHandle.IsValidForVM(RigVMInstance->GetRigVM()->GetVMHash()))
#else
			if (!InstanceData->FunctionHandle.IsValid())
#endif
			{
				InstanceData->FunctionHandle = RigVMInstance->GetFunctionHandle(CallFunctionInfo.FunctionEvent);
			}

			if (!ensure(InstanceData->FunctionHandle.IsValid() && ResultIndex != INDEX_NONE))
			{
				return false;
			}

			FUAFRigVMComponent& RigVMComponent = GraphInstance.GetComponent<FUAFRigVMComponent>();
			FRigVMExtendedExecuteContext& ExtendedExecuteContext = RigVMComponent.GetExtendedExecuteContext();
			FAnimNextExecuteContext& AnimNextContext = ExtendedExecuteContext.GetPublicDataSafe<FAnimNextExecuteContext>();

			FAnimNextGraphContextData ContextData(GraphInstance, CallFunctionInfo.FunctionEvent, AnimNextContext.GetDeltaTime<float>());
			UE::UAF::FScopedExecuteContextData ContextDataScope(AnimNextContext, ContextData);

			RigVMInstance->CallFunctionHandle(InstanceData->FunctionHandle, ExtendedExecuteContext, InstanceData->Parameters);

			// Pull the result out of the property bag
			return InstanceData->Parameters.GetValueBool(InstanceData->Parameters.GetPropertyBagStruct()->GetPropertyDescs()[ResultIndex]).GetValue();
		}
	}

	return true;
}

#if WITH_EDITOR
FText FAnimNextStateTreeRigVMConditionBase::GetDescription(const FGuid& ID, FStateTreeDataView InstanceDataView, const IStateTreeBindingLookup& BindingLookup, EStateTreeNodeFormatting Formatting) const
{
	if (CallFunctionInfo.Function.IsValid())
	{
		return FText::Format(LOCTEXT("UAF_StateTreeConditon_Desc", "Function ({0})"), FText::FromName(CallFunctionInfo.Function));
	}
	return LOCTEXT("UAF_StateTreeConditon_FunctionMissingDesc", "Function (NONE)");
}

void FAnimNextStateTreeRigVMConditionBase::PostEditNodeChangeChainProperty(const FPropertyChangedChainEvent& PropertyChangedEvent, FStateTreeDataView InstanceDataView)
{
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(FAnimNextStateTreeRigVMConditionBase, CallFunctionInfo))
	{
		// Function Name selected has changed. Update param struct & result / event names used during execution.
		if (FAnimNextStateTreeRigVMConditionInstanceData* InstanceData = InstanceDataView.GetMutablePtr<FAnimNextStateTreeRigVMConditionInstanceData>())
		{
			RegenerateInstanceDataFunctionParams(InstanceData);
		}
	}
}

void FAnimNextStateTreeRigVMConditionBase::GetProgrammaticFunctionHeaders(FAnimNextStateTreeProgrammaticFunctionHeaderParams& InProgrammaticFunctionHeaderParams, UStateTreeState* State, FStateTreeDataView InstanceDataView, const FStateTreeBindableStructDesc& Desc)
{
	using namespace UE::UAF::UncookedOnly;

	FAnimNextGetFunctionHeaderCompileContext& OutCompileContext = InProgrammaticFunctionHeaderParams.OutCompileContext;

	StateName = State->Name;
	NodeId = Desc.ID;

	// Validate that our cached instance parameters match the latest RigVM signature. Update if needed.
	UStateTree* OwningStateTree = State->GetTypedOuter<UStateTree>();
	if (FAnimNextStateTreeRigVMConditionInstanceData* InstanceData = InstanceDataView.GetMutablePtr<FAnimNextStateTreeRigVMConditionInstanceData>())
	{
		auto IsBindingOutdated = [&]()
		{
			if (!InstanceData->Parameters.IsValid())
			{
				return false;
			}

			TConstArrayView<FPropertyBagPropertyDesc> CachedDescs = InstanceData->Parameters.GetPropertyBagStruct()->GetPropertyDescs();

			// Our function header might be out of date. Get latest
			CallFunctionInfo.FunctionHeader = FRigVMGraphFunctionHeader::FindGraphFunctionHeader(CallFunctionInfo.FunctionHeader.LibraryPointer);
			int32 RigVMFunctionBindableArgumentIndex = 0;

			for (const FRigVMGraphFunctionArgument& Argument : CallFunctionInfo.FunctionHeader.Arguments)
			{
				const bool bIsBindable = Argument.Direction == ERigVMPinDirection::Input || Argument.Direction == ERigVMPinDirection::Output;
				if (bIsBindable && !Argument.bIsInputVariable)
				{
					FString CppTypeString = Argument.CPPType.ToString();
					UObject* CppTypeObject = Argument.CPPTypeObject.Get();
					FPropertyBagPropertyDesc PropertyDesc = FRigVMMemoryStorageStruct::GeneratePropertyBagDescriptor(FRigVMPropertyDescription(Argument.Name, CppTypeString, CppTypeObject, Argument.DefaultValue));

					if (!CachedDescs.IsValidIndex(RigVMFunctionBindableArgumentIndex) || CachedDescs[RigVMFunctionBindableArgumentIndex] != PropertyDesc)
					{
						return true;
					}

					RigVMFunctionBindableArgumentIndex++;
				}
			}

			const int32 NumBindableArguments = RigVMFunctionBindableArgumentIndex;
			if (NumBindableArguments != CachedDescs.Num())
			{
				return true;
			}

			return false;
		};

		if (IsBindingOutdated())
		{
			RegenerateInstanceDataFunctionParams(InstanceData);
		}
	}

	FAnimNextProgrammaticFunctionHeader AnimNextFunctionHeader = {};
	AnimNextFunctionHeader.FunctionHeader = CallFunctionInfo.FunctionHeader;
	OutCompileContext.AddUniqueFunctionHeader(AnimNextFunctionHeader);
}

void FAnimNextStateTreeRigVMConditionBase::RegenerateInstanceDataFunctionParams(TNotNull<FInstanceDataType*> InstanceData)
{
	InstanceData->Parameters.Reset();
	ResultIndex = INDEX_NONE;

	TArray<FPropertyBagPropertyDesc> PropertyDescs;
	PropertyDescs.Reserve(CallFunctionInfo.FunctionHeader.Arguments.Num());
	for (const FRigVMGraphFunctionArgument& Argument : CallFunctionInfo.FunctionHeader.Arguments)
	{
		const bool bIsBindable = Argument.Direction == ERigVMPinDirection::Input || Argument.Direction == ERigVMPinDirection::Output;
		if (bIsBindable && !Argument.bIsInputVariable)
		{
			FString CppTypeString = Argument.CPPType.ToString();
			UObject* CppTypeObject = Argument.CPPTypeObject.Get();
			FPropertyBagPropertyDesc PropertyDesc = FRigVMMemoryStorageStruct::GeneratePropertyBagDescriptor(FRigVMPropertyDescription(Argument.Name, CppTypeString, CppTypeObject, Argument.DefaultValue));
			if (Argument.Direction == ERigVMPinDirection::Output && Argument.CPPType == RigVMTypeUtils::BoolTypeName)
			{
				PropertyDesc.PropertyFlags &= ~CPF_Edit;	// Hide the result from the UI
				ResultIndex = PropertyDescs.Num();
			}

			PropertyDescs.Add(PropertyDesc);
		}
	}

	// @TODO: Constrain functions we can pick to those returning only a bool
	InstanceData->Parameters.AddProperties(PropertyDescs);
}

#endif // WITH_EDITOR

void FAnimNextStateTreeRigVMConditionBase::PostSerialize(const FArchive& Ar)
{
#if WITH_EDITORONLY_DATA
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (Ar.IsLoading())
	{
		if (RigVMFunctionHeader.IsValid() && !ConditionFunctionName.IsNone() && !InternalEventName.IsNone())
		{
			CallFunctionInfo.FunctionHeader = RigVMFunctionHeader;
			CallFunctionInfo.Function = ConditionFunctionName;
			CallFunctionInfo.FunctionEvent = InternalEventName;

			RigVMFunctionHeader = {};
			ConditionFunctionName = {};
			InternalEventName = {};
		}
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif // WITH_EDITORONLY_DATA
}

#undef LOCTEXT_NAMESPACE
