// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/SkeletalMeshComponent.h"

#include "DirectMeshControlComponent.generated.h"

#define UE_API DIRECTMESHCONTROL_API

/**
 * 
 */
UCLASS(transient)
class UE_API UDirectMeshControlComponent : public USkeletalMeshComponent
{
	GENERATED_BODY()
 	
	virtual void CreateRenderState_Concurrent(FRegisterComponentContext* Context) override;
	virtual void SendRenderDynamicData_Concurrent() override;
};

#undef UE_API