// Copyright Epic Games, Inc. All Rights Reserved.
// w161: the generic mutex and condition variable event (no futex syscall in Emscripten).

#pragma once

#include "GenericPlatform/GenericPlatformManualResetEvent.h"

namespace UE { using FPlatformManualResetEvent = UE::HAL::Private::FGenericPlatformManualResetEvent; }
