// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicAudioComponentModifier_Parameters.h"

#include "Components/AudioComponent.h"
#include "StandardActions/AudioComponent/SubsonicAudioComponentParameterUtils.h"

namespace UE::Subsonic
{
	void FSubsonicEventAction_AudioComponentModifier_SetParameters::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		static const FName SourceParamsName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_SetParameters, SourceParameters);

		const FGeneratorSourceParameterStore Store = ResolveParameter<FGeneratorSourceParameterStore>(InContext, SourceParamsName, StaticStruct());
		AudioComponentPrivate::ApplyParametersToComponent(AudioComponent, Store, bResetParameters);
	}
} // namespace UE::Subsonic
