// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"

#include "ContextualAnimTypes.h"

#include "ContextualAnimOverrideInterface.generated.h"

class UAnimSequenceBase;


USTRUCT(BlueprintType)
struct FContextualAnimationOverrideData
{
	GENERATED_BODY()

	FContextualAnimationOverrideData()
	{

	}

	FContextualAnimationOverrideData(const FContextualAnimTrack& InAnimTrack)
	{
		AnimSequence = InAnimTrack.Animation;
		MeshToScene = InAnimTrack.MeshToScene;
	}
	
	UPROPERTY(EditAnywhere, Category = Overrides)
	TObjectPtr<UAnimSequenceBase> AnimSequence = nullptr;

	UPROPERTY(EditAnywhere, Category = Overrides)
	FTransform MeshToScene = FTransform::Identity;

	/** Container for alignment tracks */
	UPROPERTY()
	FContextualAnimAlignmentTrackContainer AlignmentData;

	/** Container for auto generate IK Target Tracks */
	UPROPERTY()
	FContextualAnimAlignmentTrackContainer IKTargetData;
};

UINTERFACE(BlueprintType)
class UContextualAnimOverrideInterface : public UInterface
{
	GENERATED_BODY()
};

class IContextualAnimOverrideInterface : public IInterface
{
	GENERATED_BODY()

public:
	virtual bool GetCASAnimationDataOverride(const FContextualAnimSceneBinding& InBinding, const FContextualAnimSceneBindings& InBindings, const FContextualAnimTrack& InAnimTrack, FContextualAnimationOverrideData& OutData) = 0;

};
