// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/LowLevelMemTracker.h"

/** Root LLM tag of the Cadence plugins. It lives in CadenceInput, the lowest module of the chain, so Cadence and CadenceSceneGraph define their children under it. */
LLM_DECLARE_TAG_API(Cadence, CADENCEINPUT_API);
LLM_DECLARE_TAG_API(Cadence_Input, CADENCEINPUT_API);
