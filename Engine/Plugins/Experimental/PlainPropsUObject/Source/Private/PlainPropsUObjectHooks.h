// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if __has_include("Serialization/SerializationHooksInternal.h")
#	include "Serialization/SerializationHooksInternal.h"
#	if defined(USE_SERIALIZE_HOOKS)
#		define PP_WITH_ENGINE_HOOKS 1
#	else
#		define PP_WITH_ENGINE_HOOKS 0
#	endif
#endif

#if !defined(PP_WITH_ENGINE_HOOKS)
#	define PP_WITH_ENGINE_HOOKS 0
#endif
