// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFControlRigNode.h"

#include "UAFControlRigUtils.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFAssetTraceInfo.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"

#if WITH_EDITORONLY_DATA
#include "UAFControlRigDescRefresh.h"
#endif

#if WITH_EDITOR
#include "ControlRigBlueprintLegacy.h" // to get the preview skeleton
#endif

namespace UE::UAF
{
	FUAFControlRig::FUAFControlRig(FUAFAnimGraphUpdateContext& Context, const FUAFControlRigDesc& InNodeDesc)
		: FUAFAnimNode(Context)
		, NodeDesc(InNodeDesc)
	{
		InitializeAs<FUAFControlRig>(Context);

		if (const FUAFAnimNodeDesc* InputDesc = InNodeDesc.Input.Get().GetPtr())
		{
			AddChild(InputDesc->CreateInstance(Context));
		}
		else
		{
			AddChild(MakeAnimNode<FUAFNullPoseNode>(Context));
		}

		if (FUAFAnimOp* AnimOp = Core.Create(Context, NodeDesc.GetDescView()))
		{
			SetPostAnimOp(AnimOp);
		}
	}

	void FUAFControlRig::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		// Trace the asset on the node so asset-based nodes consistently surface their "Asset" row in the
		// rewind debugger, and list it in the asset info track.
		UAF_TRACE_ANIM_VALUE(Context.GetDebugContext(), GetDebugInstanceId(), "Asset", FConstStructView::Make(FUAFAssetTraceInfo(NodeDesc.GetAsset())));
		UAF_TRACE_ASSETINFO(Context, GetDebugInstanceId(), NodeDesc.GetAsset(), Context.GetTotalWeight(), "Asset");

		Core.Update(Context, NodeDesc.GetDescView());
	}

	void FUAFControlRig::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFControlRig* That = static_cast<FUAFControlRig*>(This);
		That->Core.AddReferencedObjects(Collector);
	}

#if UAF_TRACE_ENABLED
	FString FUAFControlRig::GetDebugName() const
	{
		return "ControlRig";
	}

	UStruct* FUAFControlRig::GetDebugStruct() const
	{
		return FUAFControlRigDesc::StaticStruct();
	}
#endif

	FUAFAnimNodePtr FUAFControlRigDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFControlRig>(Context, *this);
	}

	void* FUAFControlRigDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack)
	{
		if (Id == IUAFAnimNodeDescHasAsset::InterfaceId)
		{
			return static_cast<IUAFAnimNodeDescHasAsset*>(this);
		}

		// This node wraps Input, so a search continues with the node Input generated
		Input.AddToVisitorStack(VisitorStack);

		return nullptr;
	}

	UObject* FUAFControlRigDesc::GetAsset() const
	{
		return ControlRigReference.GetBlueprintClass();
	}

	FName FUAFControlRigDesc::GetAssetPropertyName() const
	{
		// this is meant to hide this property (the asset is shown separately in the UI),
		// but doesn't work because this node has its own details customization, so this property is shown anyway.
		return GET_MEMBER_NAME_CHECKED(FUAFControlRigDesc, ControlRigReference);
	}

#if WITH_EDITOR
	USkeleton* FUAFControlRigDesc::GetPreviewSkeleton() const
	{
		USkeleton* PreviewSkeleton = Skeleton;

		if (PreviewSkeleton == nullptr && ControlRigReference.IsValid())
		{
			// If the user has not provided an explicit skeleton to use,
			// as AnimNext does not have a preview skeleton, I get the one that was used to generate the rig
			// (note that this might to be valid for some constructions and the user might have to provide the skeleton)
			if (TScriptInterface<const IControlRigEditorAssetInterface> RigVMBlueprint = ControlRigReference.GetEditorAsset())
			{
				if (USkeletalMesh* SkeletalMesh = RigVMBlueprint->GetPreviewMesh())
				{
					PreviewSkeleton = SkeletalMesh->GetSkeleton();
				}
			}
		}

		return PreviewSkeleton;
	}
#endif

#if WITH_EDITORONLY_DATA
	void FUAFControlRigDesc::Refresh()
	{
		// Request a deferred refresh if we are unable to do so now
		if (!TryRefreshNow())
		{
			DeferredRefresh.Request();
		}
	}

	bool FUAFControlRigDesc::TryRefreshNow()
	{
		if (!ControlRig::Utils::CanRefresh(ControlRigReference))
		{
			return false;
		}

		DeferredRefresh.Cancel();

		const ControlRig::FDescRefreshTarget Target
		{
			ControlRigReference,
			GetPreviewSkeleton(),
			ExposedPropertyVariableNames,
			ExposedPropertyControlNames,
			ExposedPropertyControlTypes,
			InputBindings,
			InputDefaults,
		};
		ControlRig::RefreshDescBindings(Target);

		return true;
	}

	void FUAFControlRigDesc::ConditionalRefresh()
	{
		check(IsInGameThread());

		if (DeferredRefresh.IsPending())
		{
			Refresh();
		}
	}

	void FUAFControlRigDesc::PostSerialize(const FArchive& Ar)
	{
		if (Ar.IsLoading())
		{
			Refresh();
		}
	}

	bool FUAFControlRigDesc::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
	{
		// We provide a custom import text in order to be able to refresh our cached data.
		// We disable custom native overrides and call into the default impl.
		const bool bAllowNativeOverride = false;
		const TCHAR* Result = StaticStruct()->ImportText(Buffer, this, Parent, PortFlags, ErrorText, StaticStruct()->GetName(), bAllowNativeOverride);

		Refresh();

		return Result != nullptr;
	}
#endif
}
