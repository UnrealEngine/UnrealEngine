// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/DynamicMeshComponent.h"
#include "MetaHumanSMPLX.h"

#include "MetaHumanSMPLXComponent.generated.h"



UCLASS()
class UMetaHumanSMPLXComponent : public UDynamicMeshComponent
{
public:

	GENERATED_BODY()

	bool Init();

	bool SetShape(const TArray<float>& InShapeData);
	bool SetPose(const TArray<float>& InPoseData);

	void Update();

private:

	FMetaHumanSMPLX Model;
};
