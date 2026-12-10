// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace UE::HAL::Private
{

/** Fills a buffer from BCryptGenRandom. Thread-safe. Ends the process with a fatal error if it fails. */
void MicrosoftGetSecureRandomBytes(void* Dest, SIZE_T Size);

} // UE::HAL::Private
