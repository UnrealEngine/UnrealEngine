// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicActiveSoundModifier_Parameters.h"

#include "Internationalization/Internationalization.h"
#include "StandardActions/ActiveSound/SubsonicActiveSoundParameterUtils.h"
#include "StandardDataStores/SubsonicActiveSoundInstance.h"

namespace UE::Subsonic
{
#if WITH_EDITOR
	FText FSubsonicEventAction_ActiveSoundSetParameters::GetHeaderFormat() const
	{
		return NSLOCTEXT("SubsonicEngine", "ActiveSoundSetParameters_Header", "{Type} on {Handle}");
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_ActiveSoundModifier_SetParameters::Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const
	{
		static const FName SourceParamsName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_SetParameters, SourceParameters);

		const FGeneratorSourceParameterStore Store = ResolveParameter<FGeneratorSourceParameterStore>(InContext, SourceParamsName, StaticStruct());
		ActiveSoundPrivate::ApplyParametersToActiveSound(ActiveSound, Store, bResetParameters);
	}
} // namespace UE::Subsonic
