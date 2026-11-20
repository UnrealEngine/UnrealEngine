// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicActiveSoundModifier_Parameters.h"

#include "Components/AudioComponent.h"
#include "Internationalization/Internationalization.h"
#include "StandardActions/ActiveSound/SubsonicActiveSoundParameterUtils.h"

namespace UE::Subsonic
{
#if WITH_EDITOR
	FText FSubsonicEventAction_ActiveSoundSetParameters::GetHeaderFormat() const
	{
		return NSLOCTEXT("SubsonicEngine", "ActiveSoundSetParameters_Header", "{Type} on {Handle}");
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_ActiveSoundModifier_SetParameters::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FActiveSoundModifierContext& InContext) const
	{
		static const FName SourceParamsName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_SetParameters, SourceParameters);

		const FGeneratorSourceParameterStore Store = ResolveParameter<FGeneratorSourceParameterStore>(InContext, SourceParamsName, StaticStruct());
		ActiveSoundPrivate::ApplyParametersToComponent(AudioComponent, Store, bResetParameters);
	}
} // namespace UE::Subsonic
