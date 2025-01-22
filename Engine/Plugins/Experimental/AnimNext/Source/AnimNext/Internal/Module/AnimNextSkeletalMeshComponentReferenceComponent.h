// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Module/AnimNextActorComponentReferenceComponent.h"

#include "AnimNextSkeletalMeshComponentReferenceComponent.generated.h"

// Module instance component used to fetch data about the current actor's skeletal mesh component
USTRUCT()
struct ANIMNEXT_API FAnimNextSkeletalMeshComponentReferenceComponent : public FAnimNextActorComponentReferenceComponent
{
	GENERATED_BODY()

	FAnimNextSkeletalMeshComponentReferenceComponent();
	USkeletalMeshComponent* GetComponent() const;

private:
	// FAnimNextModuleInstanceComponent interface
	virtual void OnInitialize() override;
};
