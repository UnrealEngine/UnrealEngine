// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if __has_include("Serialization/SerializationHooksInternal.h")
#	include "Serialization/SerializationHooksInternal.h"
#	define PP_WITH_ENGINE_HOOKS 1
#else
#	define PP_WITH_ENGINE_HOOKS 0
#endif
