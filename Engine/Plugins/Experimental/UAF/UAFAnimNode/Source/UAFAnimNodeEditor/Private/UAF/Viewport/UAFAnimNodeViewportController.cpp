// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Viewport/UAFAnimNodeViewportController.h"

#include "EngineLogs.h"
#include "UAFAnimNodeDescFactory.h"
#include "Component/AnimNextComponent.h"
#include "UAF/Viewport/UAFAnimNodePreviewAssetData.h"
#include "UAF/UAFAssetData.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"

namespace UE::UAF::AnimNodeEditor
{

bool FUAFAnimNodeViewportController::CanRunAsset(const UObject* InAsset) const
{
	return FUAFAnimNodeDataFactory::IsAssetRegistered(InAsset->GetClass()) || Editor::FUAFViewportControllerBase::CanRunAsset(InAsset);
}

bool FUAFAnimNodeViewportController::ApplyAsset(UUAFComponent* InComponent, UObject* InAsset) const
{
	if (!FUAFAnimNodeDataFactory::IsAssetRegistered(InAsset->GetClass()))
	{
		return Editor::FUAFViewportControllerBase::ApplyAsset(InComponent, InAsset);
	}

	// The asset becomes the base of the preview node, which gives it no input pose, so a modifier cannot run there
	FUAFAnimNodeDataFactory::FAssetFilterContext BaseSlot;
	BaseSlot.bAllowModifiers = false;

	const FUAFAnimNodeDescEx AnimNode = FUAFAnimNodeDescEx::Make(FUAFAnimNodeDataFactory::CreateUAFAnimNodeDataFromObjectForSlot(InAsset, BaseSlot), {});
	if (!AnimNode.IsValid())
	{
		UE_LOGF(LogAnimation, Warning, "Workspace Preview: Failed to build an anim node to run %ls", *GetNameSafe(InAsset));
		return false;
	}

	FSystemAssetHandle SystemAssetHandle;
	SystemAssetHandle.InitializeAs<FUAFSystemFactoryAsset_AnimNodePreview>(AnimNode);
	InComponent->SetAsset(MoveTemp(SystemAssetHandle));

	return true;
}

}
