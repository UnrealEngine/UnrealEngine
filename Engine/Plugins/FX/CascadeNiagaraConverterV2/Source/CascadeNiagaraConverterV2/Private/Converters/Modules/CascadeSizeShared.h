// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

struct FFXModuleConverterArgs;
class UParticleModule;

namespace CascadeConvSize
{
	/**
	 * The later module that makes Args.CascadeModule (a Size By Life, Size Scale or Size Scale By Speed) have no effect in
	 * Cascade, or nullptr. CPU emitters: Size Scale and Size Scale By Speed set Size = BaseSize * scale every update, so they
	 * replace every earlier size module (Size Scale By Speed is not converted on ribbons, so it does not count there).
	 * GPU emitters: Size By Life and Size Scale each replace the compiled size curve and Initial Size resets it, so the last
	 * of them wins, while Size Scale By Speed is a separate factor that only a later Size Scale By Speed replaces.
	 */
	const UParticleModule* FindOverridingSizeModule(const FFXModuleConverterArgs& Args);

	/** Logs that Args.CascadeModule is skipped when FindOverridingSizeModule finds a module. Returns true when skipped. */
	bool SkipIfSizeOverridden(const FFXModuleConverterArgs& Args);
}
