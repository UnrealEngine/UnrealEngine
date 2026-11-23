// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once


namespace UE::Subsonic
{
	// Forward Declarations
	class FSubsonicActiveSoundInstance;
	struct FGeneratorSourceParameterStore;

	namespace ActiveSoundPrivate
	{
		// Applies a generator-source parameter store to ActiveSound, routing each entry to the Sound's exposed inputs or to
		// the matching native control. If set to true, bResetParameters clears all other parameters on ActiveSound other
		// than what is valid and provided by the store.
		void ApplyParametersToActiveSound(FSubsonicActiveSoundInstance& ActiveSound, const FGeneratorSourceParameterStore& Store, bool bResetParameters);

		// Restores the native controls that built-in Default parameters drive (volume, pitch, LPF/HPF) to their neutral defaults.
		void ResetBuiltInDefaults(FSubsonicActiveSoundInstance& ActiveSound);
	} // namespace ActiveSoundPrivate
} // namespace UE::Subsonic
