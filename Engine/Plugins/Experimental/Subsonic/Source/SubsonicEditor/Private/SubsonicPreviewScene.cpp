// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicPreviewScene.h"

#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioModulation.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "Sound/SoundSubmix.h"
#include "StandardActions/SubsonicAction_ControlBusMix.h"
#include "SubsonicCoreLog.h"


namespace UE::Subsonic::Editor
{
	namespace PreviewScenePrivate
	{
		bool HasForeignWorld(const FAudioDeviceManager& DeviceManager, ::Audio::FDeviceId DeviceId, const UWorld& PreviewWorld)
		{
			for (const UWorld* RegisteredWorld : DeviceManager.GetWorldsUsingAudioDevice(DeviceId))
			{
				if (RegisteredWorld != &PreviewWorld)
				{
					return true;
				}
			}

			return false;
		}
	} // namespace PreviewScenePrivate

	FSubsonicPreviewScene::FSubsonicPreviewScene()
		: FAdvancedPreviewScene(FPreviewScene::ConstructionValues()
			.AllowAudioPlayback(true)
			.SetCreatePhysicsScene(false)
			.ShouldSimulatePhysics(false))
	{
		UWorld* World = GetWorld();
		check(World);

		AcquireAudioDevice();

		FActorSpawnParameters SpawnParameters;
		SpawnParameters.ObjectFlags |= RF_Transient;
		EmitterActor = World->SpawnActor<AActor>(SpawnParameters);
		check(EmitterActor);

		USceneComponent* EmitterRoot = NewObject<USceneComponent>(EmitterActor, TEXT("EmitterRoot"));
		EmitterActor->SetRootComponent(EmitterRoot);
		EmitterRoot->RegisterComponent();
	}

	FSubsonicPreviewScene::~FSubsonicPreviewScene()
	{
		// Output volume is per-device state rather than per-scene, so it is put back before the handle
		// is released: the device outlives this scene whenever anything else still holds it.
		SetMuted(false);
		ResetAudioState();
	}

	bool FSubsonicPreviewScene::AcquireAudioDevice()
	{
		UWorld* World = GetWorld();
		FAudioDeviceManager* DeviceManager = GEngine ? GEngine->GetAudioDeviceManager() : nullptr;
		if (!World || !DeviceManager)
		{
			return false;
		}

		FAudioDeviceParams DeviceParams = DeviceManager->GetDefaultParamsForNewWorld();
		DeviceParams.AssociatedWorld = World;
		DeviceParams.Scope = EAudioDeviceScope::Unique;

		// Requested before the previous handle is dropped, because the world holds one of its own that is
		// only released by the assignment below. Both devices are alive across those two lines.
		const FAudioDeviceHandle NewAudioDevice = DeviceManager->RequestAudioDevice(DeviceParams);
		if (!NewAudioDevice.IsValid())
		{
			return false;
		}

		AudioDevice = NewAudioDevice;
		World->SetAudioDevice(AudioDevice);

		FWorldContext& WorldContext = GEngine->GetWorldContextFromWorldChecked(World);
		WorldContext.AudioDeviceID = AudioDevice.GetDeviceID();

		if (OwnsAudioDevice())
		{
			if (const AWorldSettings* WorldSettings = World->GetWorldSettings())
			{
				AudioDevice.GetAudioDevice()->SetDefaultBaseSoundMix(WorldSettings->DefaultBaseSoundMix);
			}
		}
		else
		{
			UE_LOGF(LogSubsonic, Warning,
				"Subsonic preview scene is sharing audio device %u. Audition will be heard through the same device "
				"as other editor audio, and will neither be reset after PIE nor silenced on focus loss.",
				AudioDevice.GetDeviceID());
		}

		return true;
	}

	void FSubsonicPreviewScene::AddReferencedObjects(FReferenceCollector& Collector)
	{
		FAdvancedPreviewScene::AddReferencedObjects(Collector);
		Collector.AddReferencedObject(EmitterActor);
	}

	FString FSubsonicPreviewScene::GetReferencerName() const
	{
		return TEXT("UE::Subsonic::Editor::FSubsonicPreviewScene");
	}

	FAudioDevice* FSubsonicPreviewScene::GetAudioDevice() const
	{
		return AudioDevice.IsValid() ? AudioDevice.GetAudioDevice() : nullptr;
	}

	::Audio::FDeviceId FSubsonicPreviewScene::GetAudioDeviceId() const
	{
		return AudioDevice.IsValid() ? AudioDevice.GetDeviceID() : INDEX_NONE;
	}

	AActor* FSubsonicPreviewScene::GetEmitterActor() const
	{
		return EmitterActor;
	}

	bool FSubsonicPreviewScene::IsAuditioning() const
	{
		return bIsAuditioning;
	}

	bool FSubsonicPreviewScene::OwnsAudioDevice() const
	{
		if (!AudioDevice.IsValid())
		{
			return false;
		}

		const FAudioDeviceManager* DeviceManager = GEngine ? GEngine->GetAudioDeviceManager() : nullptr;
		const UWorld* World = GetWorld();
		if (!DeviceManager || !World)
		{
			return false;
		}

		return AudioDevice.GetDeviceID() != DeviceManager->GetMainAudioDeviceID()
			&& !PreviewScenePrivate::HasForeignWorld(*DeviceManager, AudioDevice.GetDeviceID(), *World);
	}

	bool FSubsonicPreviewScene::RecreateAudioDevice()
	{
		// Tracked rather than carried: the replacement device starts at its own default output volume, so
		// the flag has to describe that before anything re-applies a silence this scene had asked for.
		const bool bWasMuted = bIsMuted;
		bIsMuted = false;

		if (!AcquireAudioDevice())
		{
			return false;
		}

		if (bWasMuted)
		{
			SetMuted(true);
		}

		return true;
	}

	void FSubsonicPreviewScene::ResetAudioState()
	{
		if (!OwnsAudioDevice())
		{
			return;
		}

		if (FAudioDevice* Device = GetAudioDevice())
		{
			Device->StopAllSounds(true /* bShouldStopUISounds */);
			Device->Flush(GetWorld());
		}

		// Stopping sounds leaves Control Bus Mixes active, so an untimed one would carry into the next audition.
		AudioModulation::FAudioModulationManager* Modulation = ControlBusMixAction::FindModulationManager(GetAudioDeviceId());
		if (Modulation)
		{
			ControlBusMixAction::DeactivateInstancedMixes(GetAudioDeviceId());
			Modulation->DeactivateAllBusMixes();
		}
	}

	void FSubsonicPreviewScene::SetAuditioning(bool bInIsAuditioning)
	{
		bIsAuditioning = bInIsAuditioning;
	}

	void FSubsonicPreviewScene::SetListenerTransform(const FTransform& InListenerTransform)
	{
		if (!OwnsAudioDevice())
		{
			return;
		}

		UWorld* World = GetWorld();
		FAudioDevice* Device = GetAudioDevice();
		if (!World || !Device)
		{
			return;
		}

		// Index zero because a preview scene is heard from one camera. On a device of its own that is the
		// only listener there is, so there is nothing further along to displace.
		Device->SetListener(World, 0, InListenerTransform, 0.0f);
	}

	void FSubsonicPreviewScene::SetMuted(bool bInMuted)
	{
		if (bIsMuted == bInMuted)
		{
			return;
		}

		if (bInMuted && !OwnsAudioDevice())
		{
			return;
		}

		FAudioDevice* Device = GetAudioDevice();
		if (!Device)
		{
			return;
		}

		// A device with no main submix of its own answers with the class default. Routing the volume
		// there would silence nothing, and recording the state anyway would make the paired unmute -- on
		// regaining focus, and in the destructor -- early-out against a scene that is still audible.
		USoundSubmix& MainSubmix = Device->GetMainSubmixObject();
		if (&MainSubmix == USoundSubmix::StaticClass()->GetDefaultObject<USoundSubmix>())
		{
			return;
		}

		Device->SetSubmixOutputVolume(&MainSubmix, bInMuted ? 0.0f : 1.0f);
		bIsMuted = bInMuted;
	}
} // namespace UE::Subsonic::Editor
