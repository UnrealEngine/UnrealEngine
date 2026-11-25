// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "StandardActions/ActiveSound/SubsonicAction_ActiveSound.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "SubsonicSoundContainer.h"

namespace UE::Subsonic
{
	class FSubsonicEngineModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override
		{
			// The actions that play from a sound container, so the editor's card can host theirs.
			SoundContainer::RegisterConsumer(*FSubsonicEventAction_GeneratorSourcePlay::StaticStruct(), FSubsonicEventAction_GeneratorSourcePlay::GetSoundContainerConsumer());
			SoundContainer::RegisterConsumer(*FSubsonicEventAction_ActiveSoundPlay::StaticStruct(), FSubsonicEventAction_ActiveSoundPlay::GetSoundContainerConsumer());
		}

		virtual void ShutdownModule() override
		{
			SoundContainer::UnregisterConsumer(*FSubsonicEventAction_ActiveSoundPlay::StaticStruct());
			SoundContainer::UnregisterConsumer(*FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());
		}
	};
} // namespace UE::Subsonic

IMPLEMENT_MODULE(UE::Subsonic::FSubsonicEngineModule, SubsonicEngine)
