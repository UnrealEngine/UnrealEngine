// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	ShaderCompilerPrivate.h:
	To be included by ShaderCompiler*.cpp files that share various variables and functions.
=============================================================================*/

#pragma once

#include "ShaderCompiler.h"
#include "ShaderCompiler/ShaderCompilerInternal.h"
#include "DerivedDataCache.h"
#include "ProfilingDebugging/CookStats.h"

#include <atomic>

extern FShaderCompilingManager* GShaderCompilingManager;
