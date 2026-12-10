// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::CharacterEditTools::Shaders::Private
{
	/**
	 * True if the current RHI can run the tattoo builder's global shaders: initialised, not the null RHI, able to render and SM5.
	 * The per-pass availability queries add their own shader map and format checks on top.
	 */
	bool CanRunTattooShaders();
}
