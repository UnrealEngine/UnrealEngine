// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodes/UAFAssetParameterOverrideNode.h"

#include "AnimNextRigVMAsset.h"
#include "Templates/Function.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#if WITH_EDITORONLY_DATA
#include "UAF/AnimNodes/IUAFAnimNodeDescValidationSink.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFAssetParameterOverrideNode)

#define LOCTEXT_NAMESPACE "UAFAssetParameterOverrideNode"

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFAssetParameterOverrideNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFAssetParameterOverrideNode>(Context, *this);
	}

	void* FUAFAssetParameterOverrideNodeDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack)
	{
		if (Id == IAnimNodeDescHasParameterBindings::InterfaceId)
		{
			return static_cast<IAnimNodeDescHasParameterBindings*>(this);
		}

		return FUAFModifierAnimNodeDesc::GetInterface(Id, VisitorStack);
	}

#if WITH_EDITORONLY_DATA
	void FUAFAssetParameterOverrideNodeDesc::Validate(IUAFAnimNodeDescValidationSink& Sink) const
	{
		if (Signature == nullptr)
		{
			Sink.AddWarning(LOCTEXT("NoSignature", "@@ has no Signature, so it overrides nothing."));
		}

#if WITH_EDITOR
		// A sub tree input is a pin named after its parameter, and the child pin of this node already has the name.
		const FName ChildPinName = GET_MEMBER_NAME_CHECKED(FUAFAssetParameterOverrideNodeDesc, Input);
		if (Parameters.IsSubTreeInput(ChildPinName))
		{
			Sink.AddError(FText::Format(
				LOCTEXT("SubTreeInputNameClash", "@@ cannot override the sub tree input '{0}' of '{1}', because its own input pin has that name. Rename the parameter."),
				FText::FromName(ChildPinName), FText::FromString(GetNameSafe(Signature))));
		}
#endif
	}
#endif

#if WITH_EDITOR
	const UUAFRigVMAsset* FUAFAssetParameterOverrideNodeDesc::GetParameterBindingsAsset() const
	{
		return Signature;
	}

	bool FUAFAssetParameterOverrideNodeDesc::RefreshParameterBindings(TArray<FName>* OutDroppedBindings)
	{
		return Parameters.Refresh(Signature, OutDroppedBindings);
	}
#endif

	FUAFAssetParameterOverrideNode::FUAFAssetParameterOverrideNode(FUAFAnimGraphUpdateContext& Context, const FUAFAssetParameterOverrideNodeDesc& InDesc, const FUAFAnimNodePtr& Child)
		: FUAFModifierAnimNode(Context)
	{
		InitializeAs<FUAFAssetParameterOverrideNode>(Context);

		SetBindings(Context, InDesc.Parameters);
		if (Scope.IsBarrier())
		{
			InitializeModifier(Context, InDesc, Child);
			return;
		}

		TUAFScopedTypeGuard<FAssetParameterOverrideScope> ScopeGuard(Context, &Scope);
		InitializeModifier(Context, InDesc, Child);
	}

	FUAFAssetParameterOverrideNode::FUAFAssetParameterOverrideNode(FUAFAnimGraphUpdateContext& Context, const FUAFAssetParameterBindings& InBindings,
		TFunctionRef<FUAFAnimNodePtr(FUAFAnimGraphUpdateContext&)> InBuildChild)
		: FUAFModifierAnimNode(Context)
	{
		InitializeAs<FUAFAssetParameterOverrideNode>(Context);

		SetBindings(Context, InBindings);
		if (Scope.IsBarrier())
		{
			InitializeModifier(Context, InBuildChild(Context));
			return;
		}

		TUAFScopedTypeGuard<FAssetParameterOverrideScope> ScopeGuard(Context, &Scope);
		InitializeModifier(Context, InBuildChild(Context));
	}

	void FUAFAssetParameterOverrideNode::SetBindings(FUAFAnimGraphUpdateContext& Context, const FUAFAssetParameterBindings& InBindings)
	{
		// The bag of an override with no Signature is empty, and a barrier would hide an override further out.
		if (InBindings.Bindings.GetNumPropertiesInBag() > 0)
		{
			Scope.Bindings = &InBindings;
			Scope.SourceVariablesOwner = Context.GetVariablesOwner();
		}
	}

	void FUAFAssetParameterOverrideNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		if (Scope.IsBarrier())
		{
			return;
		}

		// An asset rebuilt below this node during the update resolves the override bindings against the current variables owner.
		Scope.SourceVariablesOwner = Context.GetVariablesOwner();
		Context.PushScoped(&Scope);
	}

	void FUAFAssetParameterOverrideNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		if (!Scope.IsBarrier())
		{
			Context.PopScoped(&Scope);
		}
	}

#if UAF_TRACE_ENABLED
	FString FUAFAssetParameterOverrideNode::GetDebugName() const
	{
		static FString Name(TEXT("Asset Parameter Override"));
		return Name;
	}

	UStruct* FUAFAssetParameterOverrideNode::GetDebugStruct() const
	{
		return FUAFAssetParameterOverrideNodeDesc::StaticStruct();
	}
#endif
}

#undef LOCTEXT_NAMESPACE
