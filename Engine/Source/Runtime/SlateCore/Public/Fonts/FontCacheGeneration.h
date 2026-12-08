// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace UE::Slate
{
	/**
	 * A number that changes when any FSlateFontCache drops cached character data or atlas textures. Never 0. Can be read from any thread.
	 * Code that keeps data copied from FCharacterEntry or from a font atlas texture must drop that data when the number changes.
	 */
	SLATECORE_API uint32 GetFontCacheGeneration();
}
