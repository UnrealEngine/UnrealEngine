// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/MeshDeformer.h"
#include "Animation/MeshDeformerInstance.h"
#include "UObject/ObjectPtr.h"

#include "MeshDeformerTestTypes.generated.h"

// Settings created by UMeshDeformerTestLegacyDeformer, so the tests can tell that the component entry point ran.
UCLASS(NotBlueprintable, HideDropdown, Transient)
class UMeshDeformerTestSettings : public UMeshDeformerInstanceSettings
{
	GENERATED_BODY()
};

/**
 * Deformer that overrides only the component entry points, like an out-of-tree deformer written before the object-host entry points existed.
 * It records the component it was called with.
 */
UCLASS(NotBlueprintable, HideDropdown, Transient)
class UMeshDeformerTestLegacyDeformer : public UMeshDeformer
{
	GENERATED_BODY()

public:
	virtual UMeshDeformerInstanceSettings* CreateSettingsInstance(UMeshComponent* InMeshComponent) override
	{
		++NumCreateSettingsInstanceCalls;
		LastMeshComponent = InMeshComponent;
		return NewObject<UMeshDeformerTestSettings>(this);
	}

	virtual UMeshDeformerInstance* CreateInstance(UMeshComponent* InMeshComponent, UMeshDeformerInstanceSettings* InSettings) override
	{
		++NumCreateInstanceCalls;
		LastMeshComponent = InMeshComponent;
		LastSettings = InSettings;
		// No instance type exists in Engine to return. The call itself is what the tests check.
		return nullptr;
	}

	int32 NumCreateSettingsInstanceCalls = 0;
	int32 NumCreateInstanceCalls = 0;

	UPROPERTY()
	TObjectPtr<UMeshComponent> LastMeshComponent;

	UPROPERTY()
	TObjectPtr<UMeshDeformerInstanceSettings> LastSettings;
};
