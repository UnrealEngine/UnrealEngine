// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodes/UAFSubTreeInputNode.h"

#include "BindableValue/UAFPropertyBinding.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescValidationSink.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"
#include "UAFAssetInstance.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFSubTreeInputNode)

#define LOCTEXT_NAMESPACE "UAFSubTreeInputNode"

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFSubTreeInputNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFSubTreeInputNode>(Context, *this);
	}

#if WITH_EDITORONLY_DATA
	void FUAFSubTreeInputNodeDesc::Validate(IUAFAnimNodeDescValidationSink& Sink) const
	{
		if (!Input.HasBinding())
		{
			Sink.AddWarning(LOCTEXT("InputNotBound", "@@ has no binding for Input, so it plays nothing. Bind it to a Parameter variable of type UAF Sub Tree Input."));
		}
	}
#endif

	FUAFSubTreeInputNode::FUAFSubTreeInputNode(FUAFAnimGraphUpdateContext& Context, const FUAFSubTreeInputNodeDesc& InDesc)
		: FUAFAnimNode(Context)
	{
		InitializeAs<FUAFSubTreeInputNode>(Context);

		FUAFAssetInstance* VariablesOwner = Context.GetVariablesOwner();
		InDesc.Input.GetValue(VariablesOwner, InputPose);

		// A pose that the host supplied was authored in the graph that instances the tree declaring the parameter.
		// So that pose resolves its own bindings against that graph's variables, not against the tree's variables.
		// Any other value, such as the asset's own default, was authored in the tree and keeps the tree's variables.
		const FUAFPropertyBinding* Binding = InDesc.Input.GetBinding();
		if (InputPose.IsSuppliedByHost() && Binding != nullptr && Binding->SourceType == EUAFBindingSourceType::Variable)
		{
			const UObject* VariableAsset = Binding->SourceVariable.GetObject();
			for (FUAFAssetInstance* Instance = VariablesOwner; Instance != nullptr; Instance = Instance->GetHost())
			{
				if (Instance->GetAssetObject() == VariableAsset)
				{
					PoseScope = Instance->GetHost();
					break;
				}
			}
		}

		if (InputPose.HasSubTree())
		{
			if (PoseScope != nullptr)
			{
				Context.PushVariablesOwner(PoseScope);
				Context.PushScoped(&ParameterOverrideBarrier);
			}

			AddChild(InputPose.GetSubTree().Get()->CreateInstance(Context));

			if (PoseScope != nullptr)
			{
				Context.PopScoped(&ParameterOverrideBarrier);
				Context.PopVariablesOwner();
			}
		}

		if (GetNumChildren() == 0)
		{
			AddChild(MakeAnimNode<FUAFNullPoseNode>(Context));
		}
	}

	void FUAFSubTreeInputNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFSubTreeInputNode* That = static_cast<FUAFSubTreeInputNode*>(This);
		Collector.AddPropertyReferencesWithStructARO(FUAFSubTreeInput::StaticStruct(), &That->InputPose);
	}

	void FUAFSubTreeInputNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		if (PoseScope != nullptr)
		{
			Context.PushVariablesOwner(PoseScope);
			Context.PushScoped(&ParameterOverrideBarrier);
		}
	}

	void FUAFSubTreeInputNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNode::PostUpdate(Context);

		if (PoseScope != nullptr)
		{
			Context.PopScoped(&ParameterOverrideBarrier);
			Context.PopVariablesOwner();
		}
	}

#if UAF_TRACE_ENABLED
	FString FUAFSubTreeInputNode::GetDebugName() const
	{
		return TEXT("Sub Tree Input");
	}

	UStruct* FUAFSubTreeInputNode::GetDebugStruct() const
	{
		return FUAFSubTreeInputNodeDesc::StaticStruct();
	}
#endif
}

#undef LOCTEXT_NAMESPACE
