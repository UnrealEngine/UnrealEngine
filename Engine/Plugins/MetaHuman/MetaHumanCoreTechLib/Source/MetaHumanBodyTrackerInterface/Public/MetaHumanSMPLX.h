// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"

#include "MetaHumanSMPLX.generated.h"

#define UE_API METAHUMANBODYTRACKERINTERFACE_API



UCLASS(MinimalAPI, DisplayName = "MetaHuman SMPLX Data")
class UMetaHumanSMPLXData : public UDataAsset
{
public:

	GENERATED_BODY()

	UPROPERTY()
	int32 Version = 0;

	UPROPERTY()
	TArray<float> Verts;

	UPROPERTY()
	TArray<uint32> Faces;

	UPROPERTY()
	TArray<float> JointReg;

	UPROPERTY()
	TArray<float> Weights;

	UPROPERTY()
	TArray<float> BlendShapes;
};

class FMetaHumanSMPLX
{

public:

	UE_API FMetaHumanSMPLX();
	UE_API ~FMetaHumanSMPLX();

	UE_API bool Init(UMetaHumanSMPLXData* InData = nullptr);

	// Set the Shape (Beta) and Pose (Theta) parameters of the SMPLX model - see https://github.com/vchoutas/smplx for more detail
	UE_API bool SetShape(const TArray<float>& InShapeData);
	UE_API bool SetPose(const TArray<float>& InPoseData);

	UE_API TArray<FVector> GetSkinnedVertices();
	UE_API const TArray<TTuple<uint32, uint32, uint32>>& GetFaces() const;

private:

	TUniquePtr<class FMetaHumanSMPLXImpl> Impl;
};

#undef UE_API
