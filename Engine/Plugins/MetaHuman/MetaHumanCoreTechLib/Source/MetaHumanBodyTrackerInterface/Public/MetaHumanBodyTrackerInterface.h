// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/IModularFeature.h"
#include "Pipeline/Pipeline.h"
#include "GameFramework/Actor.h"

#include "MetaHumanBodyTrackerInterface.generated.h"

#define UE_API METAHUMANBODYTRACKERINTERFACE_API



UENUM()
enum class EMetaHumanBodyTrackerMode : uint8
{
	None = 0,
	Realtime,
	Offline,
	Dummy, // TO BE REMOVED 
};

UCLASS()
class UE_API AMetaHumanBodyDriverActorInterface : public AActor
{
	GENERATED_BODY()

public:

	virtual void Update(const FFrameAnimationData& InAnimationData) { }
};

class IMetaHumanBodyTrackerInterface : public IModularFeature
{
public:

	virtual ~IMetaHumanBodyTrackerInterface() = default;

	static FName GetModularFeatureName()
	{
		static const FName ModularFeatureName = FName(TEXT("MetaHumanBodyTrackerInterface"));
		return ModularFeatureName;
	}

	virtual bool ExtendPipeline(EMetaHumanBodyTrackerMode InMode, int32 InPipelineStage, UE::MetaHuman::Pipeline::FPipeline& InOutPipeline, TSharedPtr<UE::MetaHuman::Pipeline::FNode> InImageSrcNode, TSharedPtr<UE::MetaHuman::Pipeline::FNode> InAnimSrcNode, TSharedPtr<UE::MetaHuman::Pipeline::FNode>& InOutBodyTrackerNode, FString& OutAnimationPinName) const = 0;
	virtual AMetaHumanBodyDriverActorInterface* MakeBodyDriverActor() const = 0;
};

#undef UE_API
