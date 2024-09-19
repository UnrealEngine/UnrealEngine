// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNextExecuteContext.h"
#include "Graph/RigUnit_AnimNextBase.h"

#include "RigUnit_GetActorTransform.generated.h"

/** Gets the transform of the host of this AnimNext module */
USTRUCT(meta=(DisplayName="Get Host Transform", Category="Animation Graph", NodeColor="0, 1, 1", Keywords="Actor, Transform"))
struct ANIMNEXT_API FRigUnit_GetActorTransform : public FRigUnit_AnimNextBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	void Execute();

	virtual FString GetUnitSubTitle() const { return TEXT("Actor"); };

	// The transform of our host actor
	UPROPERTY(EditAnywhere, Category = "Graph", meta = (Output))
	FTransform Transform;
};
