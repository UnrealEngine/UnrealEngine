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

	enum class ESaveToDiskSortOrder : uint8
	{
		/**
		 * Shaders of a cooked shader library are sorted by the order in which they are
		 * discovered during cook. This is better for performance when the library is loaded at runtime, since
		 * runtime load order is correlated with cooker load order. But the correlation is not perfect, and cooker
		 * load order is non-deterministic. This sort order is not beneficial at all if IoStore is used, because
		 * the libraries are sorted into a different sort order when IoStore puts them into containers.
		 */
		PackageLoad,
		/**
		 * Shaders of a cooked shader library are sorted by their hash values. This is useful for cook determinism:
		 * the bytes of the shader library in two different cooks are identical if shader inputs are unchanged between
		 * the cooks.
		 */
		ShaderHash,
	};
} // namespace ShaderCodeArchive
