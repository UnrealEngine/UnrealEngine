// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	ShaderCodeArchiveTypes.h: Shared types for the shader code library
=============================================================================*/

#pragma once

#include "CoreTypes.h"

namespace ShaderCodeArchive
{
	enum class ESaveToDiskTarget : uint8
	{
		Staging = 0,
		CookCache,
	};
} // namespace ShaderCodeArchive
