// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace UE::HAL::Private
{

/** Fills a buffer from BCryptGenRandom. Thread-safe. Ends the process with a fatal error if it fails. */
void MicrosoftGetSecureRandomBytes(void* Dest, SIZE_T Size);

} // UE::HAL::Private
