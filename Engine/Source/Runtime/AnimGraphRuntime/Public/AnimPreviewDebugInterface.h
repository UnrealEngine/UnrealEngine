// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "UObject/Interface.h"
#include "AnimPreviewDebugInterface.generated.h"

#if WITH_EDITORONLY_DATA

UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UAnimPreviewDebugInterface : public UInterface
{
	GENERATED_BODY()
};

/** Implemented by editor debug skeletal mesh components to expose bone selection state to UAnimPreviewInstance */
class IAnimPreviewDebugInterface
{
	GENERATED_BODY()

public:
	/** Bones currently selected for debugging/keying in the hosting editor */
	virtual const TArray<int32>& GetBonesOfInterest() const = 0;
};

#endif // WITH_EDITORONLY_DATA
