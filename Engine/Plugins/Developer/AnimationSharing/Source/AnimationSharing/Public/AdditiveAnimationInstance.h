// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "HAL/Platform.h"

class UClass;
class USkeletalMeshComponent;

class UAnimSharingAdditiveInstance;
class UAnimSequence;

struct ANIMATIONSHARING_API FAdditiveAnimationInstance
{
public:
	FAdditiveAnimationInstance();

	void Initialise(USkeletalMeshComponent* InSkeletalMeshComponent, UClass* InAnimationBP);
	void Setup(USkeletalMeshComponent* InBaseComponent, UAnimSequence* InAnimSequence);
	void UpdateBaseComponent(USkeletalMeshComponent* InBaseComponent);
	void Stop();
	void Start();

	USkeletalMeshComponent* GetComponent() const;
	USkeletalMeshComponent* GetBaseComponent() const;	

protected:
	USkeletalMeshComponent * SkeletalMeshComponent;
	UAnimSharingAdditiveInstance* AdditiveInstance;
	UAnimSequence* AdditiveAnimationSequence;
	USkeletalMeshComponent* BaseComponent;
	bool bLoopingState;
};
