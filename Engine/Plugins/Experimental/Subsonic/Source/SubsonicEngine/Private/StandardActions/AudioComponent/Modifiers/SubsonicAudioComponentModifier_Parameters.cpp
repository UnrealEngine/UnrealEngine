// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicAudioComponentModifier_Parameters.h"

#include "Components/AudioComponent.h"
#include "Internationalization/Internationalization.h"
#include "StandardActions/AudioComponent/SubsonicAudioComponentParameterUtils.h"

namespace UE::Subsonic
{
#if WITH_EDITOR
	FText FSubsonicEventAction_AudioComponentSetParameters::GetHeaderFormat() const
	{
		return NSLOCTEXT("SubsonicEngine", "AudioComponentSetParameters_Header", "{Type} on {Handle}");
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_AudioComponentModifier_SetParameters::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		static const FName SourceParamsName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_SetParameters, SourceParameters);

		const FGeneratorSourceParameterStore Store = ResolveParameter<FGeneratorSourceParameterStore>(InContext, SourceParamsName, StaticStruct());
		AudioComponentPrivate::ApplyParametersToComponent(AudioComponent, Store, bResetParameters);
	}
} // namespace UE::Subsonic
