// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Tools/ControlRigPoseAdapter.h"
#include "ReferencePose.h"
#include "LODPose.h"

struct FReferenceSkeleton;
class UNodeMappingContainer;
class UControlRig;
class URigHierarchy;

namespace UE::UAF
{
struct FKeyframeState;
}

namespace UE::UAF::ControlRig
{

class FAnimNextControlRigPoseAdapter : public FControlRigPoseAdapter
{
public:
	FAnimNextControlRigPoseAdapter() = default;

	UAFCONTROLRIG_API void CopyLocalBonesFrom(const FLODPoseStack& InPose);
	UAFCONTROLRIG_API void CopyLocalBonesTo(FLODPoseStack& OutPose) const;

	UAFCONTROLRIG_API void UpdateInputOutputMappingIfRequired(const TArray<FName>& NodeNames
		, URigHierarchy* InHierarchy
		, const UE::UAF::FReferencePose& InRefPose
		, const int32 InCurentLOD
		, const TWeakObjectPtr<UNodeMappingContainer>& InNodeMappingContainer
		, bool bInTransferPoseInGlobalSpace
		, bool bInResetInputPoseToInitial);

	UAFCONTROLRIG_API bool AddBoneMapping(URigHierarchy* InHierarchy, const TArray<FName>& NodeNames, TArray<int32>& MappedBoneElementIndices, const FName& BoneName, uint16 Index);

	UAFCONTROLRIG_API static const FReferenceSkeleton* GetReferenceSkeleton(const UE::UAF::FReferencePose& InRefPose);
};

} // end namespace UE::UAF
