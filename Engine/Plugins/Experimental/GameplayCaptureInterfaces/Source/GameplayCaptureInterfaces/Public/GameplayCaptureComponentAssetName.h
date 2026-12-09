// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class UActorComponent;

namespace UE::GameplayCapture
{
/**
 * The name of the asset a component uses: the skeletal or static mesh of a mesh component, the FX system of an FX component, or the sound of an audio component.
 * Shared by recording, which stamps it onto the component binding, and by import, which reads it from the components of a spawnable template.
 *
 * @param InComponent	The component to read.
 * @return The name of the asset, or an empty string for any other component or one without an asset.
 */
GAMEPLAYCAPTUREINTERFACES_API FString GetComponentAssetName(const UActorComponent& InComponent);
}
