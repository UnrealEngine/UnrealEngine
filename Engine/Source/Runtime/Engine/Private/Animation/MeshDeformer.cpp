// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/MeshDeformer.h"

#include "Components/MeshComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshDeformer)

UMeshDeformerInstanceSettings* UMeshDeformer::CreateSettingsInstanceOnObject(UObject* InHost)
{
	// Only mesh components can reach the component entry point, other hosts need a deformer that overrides this one.
	if (UMeshComponent* MeshComponent = Cast<UMeshComponent>(InHost))
	{
		return CreateSettingsInstance(MeshComponent);
	}
	return nullptr;
}

UMeshDeformerInstance* UMeshDeformer::CreateInstanceOnObject(UObject* InHost, UMeshDeformerInstanceSettings* InSettings)
{
	if (UMeshComponent* MeshComponent = Cast<UMeshComponent>(InHost))
	{
		return CreateInstance(MeshComponent, InSettings);
	}
	return nullptr;
}
