// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "GameFeatureTypesFwd.h"
#include "HAL/Platform.h"
#include "Templates/Function.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::GameFeatures::Testing
{
	/**
	 * Makes state objects created from now on start from zero-filled memory, so that two objects of the same state compare equal byte
	 * for byte, padding included, when their members hold the same values. Enable it before the state machines under test are created.
	 */
	GAMEFEATURES_API void SetZeroFillStateObjects(bool bZeroFill);

	/**
	 * Calls Callback for every state object held by the state machine of PluginName, with the object's bytes past its common base: the
	 * state's own members, up to the size of its state type. StateBytes is empty for a state that adds no members. Returns whether
	 * PluginName has a state machine.
	 */
	GAMEFEATURES_API bool ForEachStateObject(const FString& PluginName, TFunctionRef<void(EGameFeaturePluginState State, TConstArrayView<uint8> StateBytes)> Callback);
}

#endif // WITH_DEV_AUTOMATION_TESTS
