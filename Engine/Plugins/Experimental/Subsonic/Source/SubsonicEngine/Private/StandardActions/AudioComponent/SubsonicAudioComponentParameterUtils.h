// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once


// Forward Declarations
class UAudioComponent;


namespace UE::Subsonic
{
	struct FGeneratorSourceParameterStore;

	namespace AudioComponentPrivate
	{
		// Applies a generator-source parameter store to AudioComponent, routing each entry to the
		// Sound's exposed inputs or to the matching native control. If set to true, bResetParameters
		// clears all other parameters on the AudioComponent other than what is valid and provided by
		// the parameterized store reference.
		void ApplyParametersToComponent(UAudioComponent& AudioComponent, const FGeneratorSourceParameterStore& Store, bool bResetParameters);

		// Restores the native controls that built-in Default parameters drive (volume, pitch, LPF/HPF) to their neutral defaults.
		void ResetBuiltInDefaults(UAudioComponent& AudioComponent);
	} // namespace AudioComponentPrivate
} // namespace UE::Subsonic
