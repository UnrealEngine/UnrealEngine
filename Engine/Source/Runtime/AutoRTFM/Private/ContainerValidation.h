// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if UE_AUTORTFM

namespace AutoRTFM
{

// Enumerator used to control validity assertions for containers
// (bounds checking, etc).
enum class EContainerValidation
{
	Enabled,
	Disabled
};

}

#endif  // UE_AUTORTFM
