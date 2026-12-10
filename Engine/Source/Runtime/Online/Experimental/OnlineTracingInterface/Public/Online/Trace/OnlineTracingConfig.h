// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

/**
 * 1 compiles tracing in; 0 compiles the macros, span starts, activations and traceparent injection out, leaving
 * inert types. Set it only as a target-wide definition, so every module of a target agrees.
 */
#ifndef UE_ONLINE_TRACING_ENABLED
	#define UE_ONLINE_TRACING_ENABLED 1
#endif

/**
 * The inline namespace that holds the code whose behavior depends on UE_ONLINE_TRACING_ENABLED, so a translation
 * unit built with the other value gets its own definitions instead of sharing one with different behavior. The scope
 * registration type lives in it too, so a module that defines a scope with another value than the interface was
 * built with fails to link; a module that defines none is not checked.
 */
#if UE_ONLINE_TRACING_ENABLED
	#define UE_ONLINE_TRACE_ENABLED_NAMESPACE CompiledIn
#else
	#define UE_ONLINE_TRACE_ENABLED_NAMESPACE CompiledOut
#endif
