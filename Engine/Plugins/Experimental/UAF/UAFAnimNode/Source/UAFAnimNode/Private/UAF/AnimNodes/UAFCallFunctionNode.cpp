// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFCallFunctionNode.h"

#include "AnimNextAnimGraphStats.h"
#include "EngineLogs.h"
#include "Script/UAFScriptComponent.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAFAssetInstance.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFCallFunctionNode)

namespace UE::UAF
{
	namespace Private
	{
		// Returns the nearest script component that can dispatch the call, or nullptr when none is reachable.
		// A referenced graph pushes its own variables owner, and that owner need not host a script component,
		// so walk up the host chain. The nearest host wins: it keeps the dispatch in the closest variable
		// scope. The last link of the chain is the root module instance.
		static FUAFScriptComponent* FindCallFunctionScriptComponent(FUAFAssetInstance* VariablesOwner)
		{
			for (FUAFAssetInstance* Instance = VariablesOwner; Instance != nullptr; Instance = Instance->GetHost())
			{
				if (FUAFScriptComponent* ScriptComponent = Instance->TryGetComponent<FUAFScriptComponent>())
				{
					return ScriptComponent;
				}
			}

			return nullptr;
		}
		
		static bool CallFunction(FUAFAnimGraphUpdateContext& Context, const FAnimNextFunctionReference& FunctionReference, bool bEnableWarnings)
		{
			SCOPE_CYCLE_COUNTER(STAT_AnimNext_CallFunction);

			FUAFScriptComponent* ScriptComponent = Private::FindCallFunctionScriptComponent(Context.GetVariablesOwner());
			if (ScriptComponent == nullptr)
			{
				// PreUpdate and PostUpdate run every frame, so warn once rather than once per frame
				if (bEnableWarnings)
				{
					UE_LOGF(LogAnimation, Warning, "FUAFCallFunctionNode: no script component is reachable to dispatch '%ls'.", *FunctionReference.GetDebugName());
				}
				return false;
			}

			// Fire and forget: no input args, no return value consumption
			ScriptComponent->CallFunction(FFunctionCall::VoidFunctionCall(FunctionReference));
			return true;
		}
	}

	FUAFCallFunctionNode::FUAFCallFunctionNode(FUAFAnimGraphUpdateContext& Context, const FUAFCallFunctionNodeDesc& InDesc, const FUAFAnimNodePtr& Child)
		: FUAFModifierAnimNode(Context)
		, Desc(InDesc)
	{
		InitializeAs<FUAFCallFunctionNode>(Context);
		InitializeModifier(Context, InDesc, Child);
	}

	void FUAFCallFunctionNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{

		CallFunctionForMatchingSite(Context, EUAFCallFunctionSite::PreUpdate);
	}

	void FUAFCallFunctionNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		CallFunctionForMatchingSite(Context, EUAFCallFunctionSite::PostUpdate);
	}

	void FUAFCallFunctionNode::CallFunctionForMatchingSite(FUAFAnimGraphUpdateContext& Context, EUAFCallFunctionSite InCallSite)
	{
		if (Desc.CallSite != InCallSite || Desc.FunctionReference.IsNone())
		{
			return;
		}
		
		bool bSuccess = Private::CallFunction(Context, Desc.FunctionReference, !bHasWarnedMissingScriptComponent);
		
		// disable warnings in following calls once we've fail once.
		bHasWarnedMissingScriptComponent = !bSuccess;
	}



#if UAF_TRACE_ENABLED

	FString FUAFCallFunctionNode::GetDebugName() const
	{
		static const FString Name(TEXT("Call RigVM Function"));
		return Name;
	}

	UStruct* FUAFCallFunctionNode::GetDebugStruct() const
	{
		return FUAFCallFunctionNodeDesc::StaticStruct();
	}
#endif

	FUAFAnimNodePtr FUAFCallFunctionNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		if (CallSite == EUAFCallFunctionSite::OnCreate)
		{
			if (!FunctionReference.IsNone())
			{
				Private::CallFunction(Context, FunctionReference, true);
			}

			// The call is already done, so the branch collapses onto its input rather than keeping
			// a pass-through node alive to be updated every frame
			return Input.IsValid() ? Input->CreateInstance(Context) : MakeAnimNode<FUAFNullPoseNode>(Context);
		}

		return MakeAnimNode<FUAFCallFunctionNode>(Context, *this);
	}
}
