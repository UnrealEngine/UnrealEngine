// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicAudioComponentModifier_Parameters.h"

#include "Components/AudioComponent.h"
#include "StandardActions/AudioComponent/SubsonicAudioComponentParameterUtils.h"
#include "SubsonicBindingUtils.h"

namespace UE::Subsonic
{
	void FSubsonicEventAction_AudioComponentModifier_SetParameters::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		using namespace UE::Subsonic::Core;

		static const FName SourceParamsName = BindingUtils::MakePathName(
		{
			GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_SetParameters, Context),
			GET_MEMBER_NAME_CHECKED(FGeneratorSourceContext, SourceParameters)
		});

		if (Context.Sound && AudioComponent.GetSound() != Context.Sound)
		{
			AudioComponent.SetSound(Context.Sound);
		}

		const FGeneratorSourceParameterStore Store = ResolveParameter<FGeneratorSourceParameterStore>(InContext, SourceParamsName, StaticStruct());
		AudioComponentPrivate::ApplyParametersToComponent(AudioComponent, Store, bResetParameters);
	}
} // namespace UE::Subsonic
