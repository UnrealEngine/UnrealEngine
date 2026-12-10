// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimGraphNode_RL5.h"

#include "DNA3AssetUserData.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Templates/Casts.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimGraphNode_RL5)

#define LOCTEXT_NAMESPACE "AnimGraphNode_RL5"

FText UAnimGraphNode_RL5::GetTooltipText() const
{
	return LOCTEXT("Tooltip", "Evaluates the RigLogic 5 rig of the DNA3 asset attached to the skeletal mesh: raw controls and mesh region masks in from curves, joints, morph target curves and animated map curves out.");
}

FText UAnimGraphNode_RL5::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("Title", "RigLogic 5");
}

FString UAnimGraphNode_RL5::GetNodeCategory() const
{
	return TEXT("RigLogic 5");
}

void UAnimGraphNode_RL5::ValidateAnimNodeDuringCompilation(USkeleton* ForSkeleton, FCompilerResultsLog& MessageLog)
{
	Super::ValidateAnimNodeDuringCompilation(ForSkeleton, MessageLog);

	const UAnimBlueprint* AnimBlueprint = Cast<UAnimBlueprint>(GetBlueprint());
	USkeletalMesh* Mesh = AnimBlueprint != nullptr ? AnimBlueprint->GetPreviewMesh() : nullptr;
	if (Mesh == nullptr && ForSkeleton != nullptr)
	{
		Mesh = ForSkeleton->GetPreviewMesh();
	}
	const UDNA3AssetUserData* UserData = Mesh != nullptr ? Mesh->GetAssetUserData<UDNA3AssetUserData>() : nullptr;
	if (Mesh != nullptr && (UserData == nullptr || UserData->DNA3Asset == nullptr))
	{
		MessageLog.Warning(*LOCTEXT("NoDNA3Asset", "@@ drives the rig of the DNA3 asset its mesh carries, and the preview mesh @@ carries none: on it the node passes the pose through. Attach a DNA3 asset to the mesh as its DNA3 Data.").ToString(), this, Mesh);
	}
}

#undef LOCTEXT_NAMESPACE
