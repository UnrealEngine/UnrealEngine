// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Trace/TakesCoreTracing.h"

#if UE_TAKES_TRACE_ENABLED
UE_TRACE_CHANNEL_DEFINE(TakesCoreChannel, "Traces operations in the TakesCore module for virtual production workflows. Used to track base and additional core, \
operations during recordings and take management activities.");
#endif // UE_TAKES_TRACE_ENABLED
