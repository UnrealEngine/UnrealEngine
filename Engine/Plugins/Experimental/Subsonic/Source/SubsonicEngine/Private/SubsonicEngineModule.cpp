// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreGlobals.h"
#include "Modules/ModuleManager.h"
#include "StandardActions/ActiveSound/SubsonicAction_ActiveSound.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "SubsonicSoundContainer.h"
#include "UObject/UObjectBase.h"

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
			// If UObjects are shut down or the engine is exiting, then the registrations are left alone, since at exit the
			// action types are destroyed before modules shut down, and the registry goes away with this module anyway.
			if (UObjectInitialized() && !IsEngineExitRequested())
			{
				SoundContainer::UnregisterConsumer(*FSubsonicEventAction_ActiveSoundPlay::StaticStruct());
				SoundContainer::UnregisterConsumer(*FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());
			}
		}
	};
} // namespace UE::Subsonic

IMPLEMENT_MODULE(UE::Subsonic::FSubsonicEngineModule, SubsonicEngine)
