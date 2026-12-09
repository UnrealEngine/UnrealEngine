// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CompositeMediaProfileSource.h"

#include "CompositeActor.h"
#include "CompositeMediaProfileConsumer.h"
#include "CompositeSkySphereActor.h"
#include "CompositeWorldSubsystem.h"
#include "Components/CompositeDepthMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "IMediaProfileModule.h"
#include "Layers/CompositeLayerBase.h"
#include "Layers/CompositeLayerPlate.h"
#include "MediaTexture.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "Passes/CompositePassBase.h"
#include "Profile/IMediaProfileManager.h"
#include "Profile/MediaProfile.h"
#include "Profile/MediaProfilePlaybackManager.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"

namespace UE::Composite::MediaProfileSource
{
	namespace Private
	{
		static FDelegateHandle MediaProfileChangedHandle;
		static FDelegateHandle EngineLoopInitCompleteHandle;

		/**
		 * The Media Profile manager, or null when the MediaProfile module is not loaded — which
		 * IMediaProfileManager::Get() asserts on instead. Composite cannot assume it is: this module
		 * loads at PostConfigInit and MediaProfile at Default, so a consumer's lifecycle hook can run in
		 * between, and the UObject purge on exit runs BeginDestroy on every consumer whether the phase
		 * was reached or not.
		 */
		static IMediaProfileManager* GetMediaProfileManager()
		{
			static const FName MediaProfileModuleName(TEXT("MediaProfile"));

			// Resolved per call: a module handle is exactly the thing that does not stay valid across a phase change.
			IMediaProfileModule* MediaProfileModule = FModuleManager::GetModulePtr<IMediaProfileModule>(MediaProfileModuleName);
			return MediaProfileModule ? &MediaProfileModule->GetProfileManager() : nullptr;
		}

		static UMediaProfile* GetActiveMediaProfile()
		{
			IMediaProfileManager* ProfileManager = GetMediaProfileManager();
			return ProfileManager ? ProfileManager->GetCurrentMediaProfile() : nullptr;
		}

		static void TryOpenOnProfile(UMediaProfile* InProfile, UTexture* InTexture, UObject* InConsumer)
		{
			if (!InProfile)
			{
				return;
			}

			UMediaTexture* MediaTexture = Cast<UMediaTexture>(InTexture);
			if (!MediaTexture)
			{
				return;
			}

			UMediaProfilePlaybackManager* PlaybackManager = InProfile->GetPlaybackManager();
			if (!PlaybackManager)
			{
				return;
			}

			int32 MediaSourceIndex = INDEX_NONE;
			if (PlaybackManager->IsValidSourceMediaTexture(MediaTexture, MediaSourceIndex))
			{
				PlaybackManager->OpenSourceFromIndex(MediaSourceIndex, InConsumer);
			}
		}

		static void TryCloseOnProfile(UMediaProfile* InProfile, UObject* InConsumer)
		{
			if (!InProfile)
			{
				return;
			}

			if (UMediaProfilePlaybackManager* PlaybackManager = InProfile->GetPlaybackManager())
			{
				UMediaProfilePlaybackManager::FCloseSourceArgs Args;
				Args.Consumer = InConsumer;

				PlaybackManager->CloseSourcesForConsumer(Args);
			}
		}

		static bool IsActorInVisibleActiveLevel(const AActor* InActor)
		{
			if (!IsValid(InActor) || InActor->IsActorBeingDestroyed())
			{
				return false;
			}

			const ULevel* Level = InActor->GetLevel();
			return !Level || (Level->bIsVisible && !Level->bIsBeingRemoved);
		}

		/**
		 * Collects live ICompositeMediaProfileConsumer objects from active, initialized worlds without
		 * maintaining a parallel global registry:
		 *  - Registered ACompositeActors (via UCompositeWorldSubsystem) and their attached layers & passes
		 *  - Registered UCompositeDepthMeshComponents (via UCompositeWorldSubsystem) and their DepthPasses
		 *  - Active ACompositeSkySphereActors
		 */
		static void CollectLiveWorldConsumers(TArray<UObject*>& OutConsumers)
		{
			auto AddIfConsumer = [&OutConsumers](UObject* Candidate)
			{
				if (IsValid(Candidate) && !Candidate->IsTemplate() && Candidate->Implements<UCompositeMediaProfileConsumer>())
				{
					OutConsumers.AddUnique(Candidate);
				}
			};

			for (TObjectIterator<UWorld> WorldIt; WorldIt; ++WorldIt)
			{
				UWorld* World = *WorldIt;
				if (!IsValid(World) || !World->IsInitialized() || World->bIsTearingDown)
				{
					continue;
				}

				if (UCompositeWorldSubsystem* Subsystem = UWorld::GetSubsystem<UCompositeWorldSubsystem>(World))
				{
					for (const TWeakObjectPtr<ACompositeActor>& WeakActor : Subsystem->GetActors())
					{
						ACompositeActor* CompositeActor = WeakActor.Get();
						if (!IsActorInVisibleActiveLevel(CompositeActor))
						{
							continue;
						}

						for (UCompositeLayerBase* Layer : CompositeActor->GetCompositeLayers())
						{
							if (!IsValid(Layer))
							{
								continue;
							}

							AddIfConsumer(Layer);

							for (UCompositePassBase* Pass : Layer->LayerPasses)
							{
								AddIfConsumer(Pass);
							}

							if (UCompositeLayerPlate* Plate = Cast<UCompositeLayerPlate>(Layer))
							{
								for (UCompositePassBase* Pass : Plate->MediaPasses)
								{
									AddIfConsumer(Pass);
								}
								for (UCompositePassBase* Pass : Plate->ScenePasses)
								{
									AddIfConsumer(Pass);
								}
							}
						}
					}

					for (const TWeakObjectPtr<UCompositeDepthMeshComponent>& WeakDepthMesh : Subsystem->GetDepthMeshes())
					{
						UCompositeDepthMeshComponent* DepthMesh = WeakDepthMesh.Get();
						if (!IsValid(DepthMesh) || !DepthMesh->IsRegistered() || !IsActorInVisibleActiveLevel(DepthMesh->GetOwner()))
						{
							continue;
						}

						AddIfConsumer(DepthMesh);
						for (UCompositePassBase* Pass : DepthMesh->DepthPasses)
						{
							AddIfConsumer(Pass);
						}
					}
				}

				for (TActorIterator<ACompositeSkySphereActor> SkyIt(World); SkyIt; ++SkyIt)
				{
					ACompositeSkySphereActor* SkySphere = *SkyIt;
					if (IsActorInVisibleActiveLevel(SkySphere))
					{
						AddIfConsumer(SkySphere);
					}
				}
			}
		}

		static void OpenLiveConsumersOnProfile(UMediaProfile* InProfile)
		{
			if (!InProfile || !UObjectInitialized() || IsEngineExitRequested())
			{
				return;
			}

			TArray<UObject*> LiveConsumers;
			CollectLiveWorldConsumers(LiveConsumers);

			TArray<UTexture*> ActiveTextures;
			for (UObject* ConsumerObject : LiveConsumers)
			{
				const ICompositeMediaProfileConsumer* Consumer = Cast<ICompositeMediaProfileConsumer>(ConsumerObject);
				if (!Consumer)
				{
					continue;
				}

				ActiveTextures.Reset();
				Consumer->GetActiveMediaProfileTextures(ActiveTextures);

				for (UTexture* ActiveTexture : ActiveTextures)
				{
					TryOpenOnProfile(InProfile, ActiveTexture, ConsumerObject);
				}
			}
		}

		/**
		 * Closes all Composite consumer objects (including detached, hidden, or pending-GC instances) on
		 * InProfile so neither profile switches nor module unload can leave stale consumer registrations.
		 */
		static void CloseAllConsumersOnProfile(UMediaProfile* InProfile)
		{
			if (!InProfile || !UObjectInitialized())
			{
				return;
			}

			const UClass* ConsumerInterface = UCompositeMediaProfileConsumer::StaticClass();
			TArray<const UClass*> ConsumerClasses;
			for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
			{
				if (const UClass* Class = *ClassIt; Class && Class->ImplementsInterface(ConsumerInterface))
				{
					ConsumerClasses.Add(Class);
				}
			}

			TArray<UObject*> ConsumersToClose;
			ForEachObjectOfClasses(ConsumerClasses, [&ConsumersToClose](UObject* Object)
			{
				ConsumersToClose.Add(Object);
			}, RF_ClassDefaultObject, EInternalObjectFlags::None);

			for (UObject* ConsumerObject : ConsumersToClose)
			{
				TryCloseOnProfile(InProfile, ConsumerObject);
			}
		}

		static void OnMediaProfileChanged(UMediaProfile* InPreviousProfile, UMediaProfile* InNewProfile)
		{
			if (!UObjectInitialized())
			{
				return;
			}

			// Close all Composite consumers on the previous profile first so any hardware/device channels
			// owned by it are released before the new profile opens sources on the same hardware.
			CloseAllConsumersOnProfile(InPreviousProfile);

			OpenLiveConsumersOnProfile(InNewProfile);
		}

		static void OnEngineLoopInitComplete()
		{
			// If a Media Profile was already selected before GIsRunning became true (e.g. from BeginPlay
			// during startup map load), PlaybackManager::GetSourceMediaTextureFromIndex returned null and
			// OpenSourceFromIndex silently no-oped. Now that GIsRunning is true, open all live consumers.
			OpenLiveConsumersOnProfile(GetActiveMediaProfile());
		}
	}

	void RegisterProfileChangeListener()
	{
		if (!Private::MediaProfileChangedHandle.IsValid())
		{
			if (IMediaProfileManager* ProfileManager = Private::GetMediaProfileManager())
			{
				Private::MediaProfileChangedHandle = ProfileManager->OnMediaProfileChanged().AddStatic(&Private::OnMediaProfileChanged);
			}
		}

		if (!Private::EngineLoopInitCompleteHandle.IsValid())
		{
			Private::EngineLoopInitCompleteHandle = FCoreDelegates::OnFEngineLoopInitComplete.AddStatic(&Private::OnEngineLoopInitComplete);
		}
	}

	void UnregisterProfileChangeListener()
	{
		if (Private::MediaProfileChangedHandle.IsValid())
		{
			if (IMediaProfileManager* ProfileManager = Private::GetMediaProfileManager())
			{
				ProfileManager->OnMediaProfileChanged().Remove(Private::MediaProfileChangedHandle);
			}
			Private::MediaProfileChangedHandle.Reset();
		}

		if (Private::EngineLoopInitCompleteHandle.IsValid())
		{
			FCoreDelegates::OnFEngineLoopInitComplete.Remove(Private::EngineLoopInitCompleteHandle);
			Private::EngineLoopInitCompleteHandle.Reset();
		}

		if (UObjectInitialized())
		{
			Private::CloseAllConsumersOnProfile(Private::GetActiveMediaProfile());
		}
	}

	void TryOpen(UTexture* InTexture, UObject* InConsumer)
	{
		Private::TryOpenOnProfile(Private::GetActiveMediaProfile(), InTexture, InConsumer);
	}

	void TryClose(UObject* InConsumer)
	{
		Private::TryCloseOnProfile(Private::GetActiveMediaProfile(), InConsumer);
	}

	void RefreshOpenSources(UObject* InConsumer)
	{
		// The CDO and archetype templates must never open playback; only live instances do.
		if (!InConsumer || InConsumer->IsTemplate())
		{
			return;
		}

		const ICompositeMediaProfileConsumer* Consumer = Cast<ICompositeMediaProfileConsumer>(InConsumer);
		if (!Consumer)
		{
			return;
		}

		// Close this consumer's sources first, then open the currently-active set: this both starts
		// newly active sources and releases any it no longer reports (mode switch, cleared texture).
		// TryClose is keyed to InConsumer, so other objects' sources (and shared ones) are safe.
		TryClose(InConsumer);

		TArray<UTexture*> ActiveTextures;
		Consumer->GetActiveMediaProfileTextures(ActiveTextures);

		for (UTexture* ActiveTexture : ActiveTextures)
		{
			TryOpen(ActiveTexture, InConsumer);
		}
	}
}
