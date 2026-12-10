// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

class FEditPropertyChain;
struct FPropertyChangedEvent;

namespace UE::UMG::Editor
{

/** Broadcasts FieldNotify changes caused by editing an object in a preview details panel. */
UMGEDITOR_API void BroadcastPreviewFieldValueChanged(
	const FPropertyChangedEvent& PropertyChangedEvent,
	const FEditPropertyChain* PropertyThatChanged);

} // namespace UE::UMG::Editor
