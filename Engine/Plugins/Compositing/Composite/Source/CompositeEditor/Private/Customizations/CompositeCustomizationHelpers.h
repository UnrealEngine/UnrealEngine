// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

class IDetailLayoutBuilder;
class IPropertyHandle;

namespace CompositeCustomizationHelpers
{

/**
 * Customize a CameraActor soft object property to show an actor picker filtered to actors with a UCameraComponent.
 * Shows transient actors (e.g. Sequencer spawnables) in the picker.
 */
void CustomizeCameraActorProperty(IDetailLayoutBuilder& DetailLayout, TSharedPtr<IPropertyHandle> CameraActorHandle);

} // namespace CompositeCustomizationHelpers
