// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/Texture.h"

#include "RenderCookerTestTexture.generated.h"

#if WITH_TESTS

// A texture the tests can create in a process without Engine, where every texture class is.
UCLASS(Transient, NotBlueprintable, NotBlueprintType, hidedropdown)
class URenderCookerTestTexture : public UTexture
{
	GENERATED_BODY()

public:
	virtual ETextureClass GetTextureClass() const override { return ETextureClass::TwoD; }
	virtual FTextureResource* CreateResource() override { return nullptr; }
	virtual EMaterialValueType GetMaterialType() const override { return MCT_Texture2D; }
	virtual float GetSurfaceWidth() const override { return 0; }
	virtual float GetSurfaceHeight() const override { return 0; }
	virtual float GetSurfaceDepth() const override { return 0; }
	virtual uint32 GetSurfaceArraySize() const override { return 0; }
};

#endif // WITH_TESTS
