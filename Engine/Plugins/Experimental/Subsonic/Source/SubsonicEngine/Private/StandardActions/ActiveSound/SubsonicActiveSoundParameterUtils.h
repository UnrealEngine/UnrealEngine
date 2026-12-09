// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"


namespace UE::Subsonic
{
	// Forward Declarations
	class FSubsonicActiveSoundInstance;
	struct FGeneratorSourceParameterStore;

	namespace ActiveSoundPrivate
	{
		// Applies a generator-source parameter store to ActiveSound: a built-in entry goes to the native control it drives
		// unless the Sound consumes a float input of its name (see GetConsumedFloatInputNames), and every other entry goes to
		// the Sound. If set to true, bResetParameters clears all other parameters on ActiveSound other than what is valid and
		// provided by the store.
		void ApplyParametersToActiveSound(FSubsonicActiveSoundInstance& ActiveSound, const FGeneratorSourceParameterStore& Store, bool bResetParameters);

		// Sends one built-in value, under its BuiltInParameters name, to the native control on ActiveSound it drives, converted from
		// the unit a GeneratorSource takes it in: Volume in decibels, PitchShift in semitones, a cutoff in hertz, zero or less
		// bypassing its filter. A sound has no release of its own, so ReleaseTime does nothing here.
		void ApplyBuiltInParameter(FSubsonicActiveSoundInstance& ActiveSound, FName Name, float Value);

		// Restores the native controls that built-in Default parameters drive (volume, pitch, LPF/HPF) to their neutral defaults.
		void ResetBuiltInDefaults(FSubsonicActiveSoundInstance& ActiveSound);
	} // namespace ActiveSoundPrivate
} // namespace UE::Subsonic
