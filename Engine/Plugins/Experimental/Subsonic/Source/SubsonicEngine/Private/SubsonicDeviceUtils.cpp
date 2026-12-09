// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicDeviceUtils.h"

#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundNodeAttenuation.h"
#include "StandardDataStores/SubsonicActiveSoundDataStore.h"
#include "StandardDataStores/SubsonicActiveSoundInstance.h"


namespace UE::Subsonic
{
	void CollectSoundAttenuationShapes(const ::Audio::FDeviceId DeviceId, const UWorld* World, TArray<FSubsonicSoundAttenuationShapes>& OutShapes)
	{
		const FAudioDevice* AudioDevice = FindAudioDevice(DeviceId);
		const USubsonicActiveSoundDataStore* ActiveSoundDataStore = AudioDevice ? AudioDevice->GetSubsystem<USubsonicActiveSoundDataStore>() : nullptr;
		if (!ActiveSoundDataStore)
		{
			return;
		}

		ActiveSoundDataStore->ForEachActiveSound([World, &OutShapes](const FSubsonicActiveSoundInstance& ActiveSound)
		{
			// A sound that is not spatialized is heard unattenuated wherever it sits, whatever attenuation it names. A device
			// can be shared, so only the world asked about counts.
			if (!ActiveSound.IsPlaying() || !ActiveSound.IsSpatialized() || ActiveSound.GetWorld() != World)
			{
				return;
			}

			// Collected as UAudioComponent::CollectAttenuationShapesForVisualization collects them: the settings the sound
			// resolves when it starts, the instance's own else the asset's, then those of a Sound Cue's attenuation nodes.
			FSubsonicSoundAttenuationShapes Shape;
			Shape.Transform = ActiveSound.GetTransform();

			const USoundBase* Sound = ActiveSound.GetSound();
			const USoundAttenuation* InstanceAttenuation = ActiveSound.GetAttenuationSettings();
			if (const FSoundAttenuationSettings* AttenuationSettings = InstanceAttenuation ? &InstanceAttenuation->Attenuation : (Sound ? Sound->GetAttenuationSettingsToApply() : nullptr))
			{
				AttenuationSettings->CollectAttenuationShapesForVisualization(Shape.ShapeDetails);
			}

			if (const USoundCue* SoundCue = Cast<USoundCue>(Sound))
			{
				TArray<const USoundNodeAttenuation*> AttenuationNodes;
				SoundCue->RecursiveFindAttenuation(SoundCue->FirstNode, AttenuationNodes);
				for (const USoundNodeAttenuation* AttenuationNode : AttenuationNodes)
				{
					if (const FSoundAttenuationSettings* NodeSettings = AttenuationNode->GetAttenuationSettingsToApply())
					{
						NodeSettings->CollectAttenuationShapesForVisualization(Shape.ShapeDetails);
					}
				}
			}

			if (Shape.ShapeDetails.Num() > 0)
			{
				OutShapes.Add(MoveTemp(Shape));
			}
		});
	}
} // namespace UE::Subsonic
