// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StandardDataStores/SubsonicActiveSoundDataStore.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Sound/SoundBase.h"
#include "StandardDataStores/SubsonicActiveSoundCompletionQueue.h"
#include "StandardDataStores/SubsonicActiveSoundInstance.h"
#include "StandardDataStores/SubsonicStandardDataStoreHandles.h"
#include "SubsonicDataStoreMap.h"
#include "SubsonicExecutor.h"
#include "SubsonicMemory.h"
#include "UObject/GCObject.h"


namespace UE::Subsonic
{
	namespace ActiveSoundDataStorePrivate
	{
		// Shared rather than unique so settling can keep an instance alive through its own OnFinished broadcast,
		// whatever a listener does to the store in the meantime.
		using FActiveSoundInstancePtr = TSharedPtr<FSubsonicActiveSoundInstance>;

		// The sounds under one name: the one actions still address, plus the ones a release handed over to the device,
		// which are only tracked until it reports them finished.
		struct FInstanceActiveSounds
		{
			FActiveSoundInstancePtr ActiveInstance;

			// In the order they were released, which is the order they started, so Steal finds the oldest first.
			TArray<FActiveSoundInstancePtr> ReleasedInstances;

			// The instance, addressable or released, the id belongs to.
			FActiveSoundInstancePtr FindInstance(const uint64 AudioComponentID) const
			{
				if (ActiveInstance && ActiveInstance->GetAudioComponentID() == AudioComponentID)
				{
					return ActiveInstance;
				}

				for (const FActiveSoundInstancePtr& Instance : ReleasedInstances)
				{
					if (Instance->GetAudioComponentID() == AudioComponentID)
					{
						return Instance;
					}
				}

				return nullptr;
			}

			// Drops the given instance, addressable or released, and reports whether it was held here.
			bool RemoveInstance(const FSubsonicActiveSoundInstance& Instance)
			{
				if (ActiveInstance.Get() == &Instance)
				{
					ActiveInstance = nullptr;
					return true;
				}

				// Not RemoveAllSwap, which would put the newest in its place and lose the order.
				return ReleasedInstances.RemoveAll([&Instance](const FActiveSoundInstancePtr& Released)
				{
					return Released.Get() == &Instance;
				}) > 0;
			}

			bool IsEmpty() const
			{
				return !ActiveInstance && ReleasedInstances.IsEmpty();
			}

			// Hands the addressable instance over to the device, keeping it tracked while the device still owes it a
			// completion, stopped ones included, so its OnFinished is still raised. One that never started, or whose last
			// completion has settled, has nothing left to finish, so it goes away here. Either way it never starts again,
			// including a start in progress when the release came from inside it.
			void ReleaseInstance()
			{
				if (ActiveInstance)
				{
					ActiveInstance->MarkReleased();
					if (ActiveInstance->IsAwaitingCompletion())
					{
						ReleasedInstances.Add(MoveTemp(ActiveInstance));
					}
				}
				ActiveInstance = nullptr;
			}

			// Stops the addressable instance when the next play replaces it: one that loops never ends, so it cannot be left to
			// play out. See FSubsonicActiveSoundInstance::IsReplacedByNextPlay.
			void StopActiveReplacedByNextPlay()
			{
				if (ActiveInstance && ActiveInstance->IsPlaying() && ActiveInstance->IsReplacedByNextPlay())
				{
					ActiveInstance->Stop();
				}
			}

			// Whether the instance plays to an end of its own, which Max Count counts. One the next play replaces is left out,
			// since that play stops it. So is one the device reported finished, though Completions has not settled it yet, as
			// Play Source releases its finished sounds before it counts.
			static bool IsCounted(const FSubsonicActiveSoundInstance& Instance, const FActiveSoundCompletionQueue& Completions)
			{
				return Instance.IsPlaying() && !Instance.IsReplacedByNextPlay() && !Instance.IsFinishedAfter(Completions.Num(Instance.GetAudioComponentID()));
			}

			// The instances, addressable or released, that IsCounted counts.
			int32 CountPlaying(const FActiveSoundCompletionQueue& Completions) const
			{
				int32 NumPlaying = 0;
				ForEachInstance([&NumPlaying, &Completions](const FSubsonicActiveSoundInstance& Instance)
				{
					if (IsCounted(Instance, Completions))
					{
						++NumPlaying;
					}
				});
				return NumPlaying;
			}

			// Stops the Count oldest of the instances IsCounted counts, as Steal does to make room for a new sound: released
			// ones in the order they started, then the addressable one, which started last. A stopped instance stays tracked
			// until its completion settles, but no longer counts.
			void StopOldest(int32 Count, const FActiveSoundCompletionQueue& Completions) const
			{
				for (const FActiveSoundInstancePtr& Instance : ReleasedInstances)
				{
					if (Count <= 0)
					{
						return;
					}

					if (IsCounted(*Instance, Completions))
					{
						Instance->Stop();
						--Count;
					}
				}

				if (Count > 0 && ActiveInstance && IsCounted(*ActiveInstance, Completions))
				{
					ActiveInstance->Stop();
				}
			}

			// Stops every instance and drops it. Stopped here rather than by dropping the last reference, which a caller still
			// using a sound may hold.
			void StopAll()
			{
				ForEachInstance([](FSubsonicActiveSoundInstance& Instance)
				{
					Instance.MarkReleased();
					Instance.Stop();
				});
				ActiveInstance = nullptr;
				ReleasedInstances.Reset();
			}

			void ForEachInstance(TFunctionRef<void(FSubsonicActiveSoundInstance&)> Visitor) const
			{
				if (ActiveInstance)
				{
					Visitor(*ActiveInstance);
				}

				for (const FActiveSoundInstancePtr& Instance : ReleasedInstances)
				{
					Visitor(*Instance);
				}
			}
		};

		using FInstanceActiveSoundsPtr = TUniquePtr<FInstanceActiveSounds>;

		class FDataStoreImpl : public TSharedFromThis<FDataStoreImpl>, public FGCObject
		{
		public:
			void Deinitialize()
			{
				RemoveAllInstances();
			}

			FActiveSoundInstancePtr AddInstance(const ::Audio::FDeviceId DeviceId, const Core::FExecutorScopeKey& InKey, const FName Name
				, UWorld* World, USceneComponent* TransformSource, AActor* Owner, const bool bReleaseExisting)
			{
				// Reference into the store, so nothing below may add to or remove from it.
				FInstanceActiveSoundsPtr& Instances = Sounds.FindOrAdd(InKey, Name);
				if (!Instances.IsValid())
				{
					Instances = MakeUnique<FInstanceActiveSounds>();
				}
				else if (bReleaseExisting)
				{
					Instances->StopActiveReplacedByNextPlay();
					Instances->ReleaseInstance();
				}

				if (!Instances->ActiveInstance)
				{
					// The instance registers this under its own id and holds the registration for as long as it lives.
					Instances->ActiveInstance = MakeShared<FSubsonicActiveSoundInstance>(DeviceId, Name, World, TransformSource, Owner
						, ::Audio::FOnActiveSoundComplete::CreateSP(this, &FDataStoreImpl::QueueCompletion));
				}

				return Instances->ActiveInstance;
			}

			FActiveSoundInstancePtr FindInstance(const Core::FExecutorScopeKey& InKey, const FName Name) const
			{
				const FInstanceActiveSoundsPtr* Instances = Sounds.Find(InKey, Name);
				return Instances && Instances->IsValid() ? (*Instances)->ActiveInstance : nullptr;
			}

			void RemoveInstance(const Core::FExecutorScopeKey& InKey, const FName Name)
			{
				if (FInstanceActiveSoundsPtr* Instances = Sounds.Find(InKey, Name))
				{
					check(Instances->IsValid());
					(*Instances)->StopAll();
					Sounds.Remove(InKey, Name);
				}
			}

			int32 CountPlaying(const Core::FExecutorScopeKey& InKey, const FName Name) const
			{
				const FInstanceActiveSoundsPtr* Instances = Sounds.Find(InKey, Name);
				return Instances && Instances->IsValid() ? (*Instances)->CountPlaying(Completions) : 0;
			}

			void StopOldest(const Core::FExecutorScopeKey& InKey, const FName Name, const int32 Count) const
			{
				const FInstanceActiveSoundsPtr* Instances = Count > 0 ? Sounds.Find(InKey, Name) : nullptr;
				if (Instances && Instances->IsValid())
				{
					(*Instances)->StopOldest(Count, Completions);
				}
			}

			void RemoveAllInstances()
			{
				Sounds.Empty([](FName, FInstanceActiveSoundsPtr& Instances)
				{
					if (Instances.IsValid())
					{
						Instances->StopAll();
					}
				});

				// Nothing is left to claim them.
				Completions.Reset();
			}

			void OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor)
			{
				const Core::FExecutorScopeKey Key(InExecutor);
				Sounds.ForEach(Key, [](FName, FInstanceActiveSoundsPtr& Instances)
				{
					check(Instances.IsValid());
					Instances->StopAll();
				});
				Sounds.Remove(Key);
			}

			// The delegate every instance registers under its own id. Only records the report, since it can arrive inside
			// the action that caused it: settling it is SettleCompletions' job, at the top of the next tick.
			void QueueCompletion(const uint64 AudioComponentID, const bool bFailedToStart)
			{
				check(IsInGameThread());
				Completions.Record(AudioComponentID, bFailedToStart);
			}

			// Settles every completion recorded since the last tick.
			void SettleCompletions()
			{
				Completions.SettleAll([this](const uint64 AudioComponentID, const bool bFailedToStart)
				{
					SettleCompletion(AudioComponentID, bFailedToStart);
				});
			}

			// Stops each sound whose owner is gone, and moves each one with a transform source to where its source is now.
			void TickInstances()
			{
				ForEachInstance([](FSubsonicActiveSoundInstance& Instance)
				{
					Instance.StopIfOwnerGone();
					Instance.SyncTransform();
				});
			}

			void ForEachInstance(TFunctionRef<void(FSubsonicActiveSoundInstance&)> Visitor) const
			{
				Sounds.ForEach([&Visitor](const Core::FExecutorScopeKey&, const FName&, const FInstanceActiveSoundsPtr& Instances)
				{
					if (Instances.IsValid())
					{
						Instances->ForEachInstance(Visitor);
					}
				});
			}

			void ForEachInstance(const Core::FExecutorScopeKey& InKey, const FName Name, TFunctionRef<void(FSubsonicActiveSoundInstance&)> Visitor) const
			{
				const FInstanceActiveSoundsPtr* Instances = Sounds.Find(InKey, Name);
				if (Instances && Instances->IsValid())
				{
					(*Instances)->ForEachInstance(Visitor);
				}
			}

			void ForEachInstance(const Core::FExecutorScopeKey& InKey, TFunctionRef<void(FSubsonicActiveSoundInstance&)> Visitor)
			{
				Sounds.ForEach(InKey, [&Visitor](FName, FInstanceActiveSoundsPtr& Instances)
				{
					if (Instances.IsValid())
					{
						Instances->ForEachInstance(Visitor);
					}
				});
			}

			//~ Begin FGCObject interface
			virtual void AddReferencedObjects(FReferenceCollector& Collector) override
			{
				ForEachInstance([&Collector](FSubsonicActiveSoundInstance& Instance)
				{
					Instance.AddReferencedObjects(Collector);
				});

				for (const FActiveSoundInstancePtr& Instance : SettlingInstances)
				{
					Instance->AddReferencedObjects(Collector);
				}
			}

			virtual FString GetReferencerName() const override
			{
				return TEXT("UE::Subsonic::ActiveSoundDataStore");
			}
			//~ End FGCObject interface

		private:
			// The instance the id belongs to, and where its entry lives. Finds only, running nothing: what settling runs
			// may add to or remove from the store, so none of it may happen while the store is being walked.
			FActiveSoundInstancePtr FindInstanceByID(const uint64 AudioComponentID, Core::FExecutorScopeKey& OutKey, FName& OutName) const
			{
				FActiveSoundInstancePtr Found;
				Sounds.ForEach([AudioComponentID, &Found, &OutKey, &OutName](const Core::FExecutorScopeKey& Key, const FName& Name, const FInstanceActiveSoundsPtr& Instances)
				{
					if (!Found && Instances.IsValid())
					{
						Found = Instances->FindInstance(AudioComponentID);
						if (Found)
						{
							OutKey = Key;
							OutName = Name;
						}
					}
				});
				return Found;
			}

			// Settles one recorded completion on the instance its id belongs to. The id names at most one instance on this device.
			void SettleCompletion(const uint64 AudioComponentID, const bool bFailedToStart)
			{
				Core::FExecutorScopeKey Key;
				FName Name;
				const FActiveSoundInstancePtr Instance = FindInstanceByID(AudioComponentID, Key, Name);
				if (!Instance || !Instance->SettlePlaybackCompleted())
				{
					return;
				}

				// Out of the store before anyone hears about it, so a listener that plays this name again gets a new sound
				// rather than this one, and nothing authored for this one carries over. Instance keeps it alive until the
				// broadcast is over, and SettlingInstances keeps what it references reported to the garbage collector.
				FInstanceActiveSoundsPtr* Instances = Sounds.Find(Key, Name);
				if (Instances && Instances->IsValid() && (*Instances)->RemoveInstance(*Instance) && (*Instances)->IsEmpty())
				{
					Sounds.Remove(Key, Name);
				}

				Instance->MarkReleased();
				SettlingInstances.Add(Instance);
				Instance->BroadcastFinished(bFailedToStart);
				SettlingInstances.RemoveSingleSwap(Instance);
			}

			Core::TDataStoreMap<FInstanceActiveSoundsPtr> Sounds;

			// Instances that have left the store and are raising OnFinished.
			TArray<FActiveSoundInstancePtr> SettlingInstances;
			FActiveSoundCompletionQueue Completions;
		};
	} // namespace ActiveSoundDataStorePrivate

	USubsonicActiveSoundDataStore::USubsonicActiveSoundDataStore()
		: FTickableGameObject(ETickableTickType::Never)
	{
	}

	void USubsonicActiveSoundDataStore::Initialize(FSubsystemCollectionBase& Collection)
	{
		Super::Initialize(Collection);
		Impl = MakeShared<ActiveSoundDataStorePrivate::FDataStoreImpl>();
		SetTickableTickType(ETickableTickType::Always);
	}

	void USubsonicActiveSoundDataStore::Deinitialize()
	{
		SetTickableTickType(ETickableTickType::Never);
		Impl->Deinitialize();
		Super::Deinitialize();
	}

	TSharedPtr<FSubsonicActiveSoundInstance> USubsonicActiveSoundDataStore::AddActiveSound(const Core::FExecutorScopeKey& InKey, const FName Name, UWorld* World
		, USceneComponent* TransformSource, AActor* Owner, const bool bReleaseExisting)
	{
		return Impl->AddInstance(GetAudioDeviceId(), InKey, Name, World, TransformSource, Owner, bReleaseExisting);
	}

	TSharedPtr<FSubsonicActiveSoundInstance> USubsonicActiveSoundDataStore::FindActiveSound(const Core::FExecutorScopeKey& InKey, const FName Name)
	{
		return Impl->FindInstance(InKey, Name);
	}

	int32 USubsonicActiveSoundDataStore::CountPlayingSounds(const Core::FExecutorScopeKey& InKey, const FName Name) const
	{
		return Impl->CountPlaying(InKey, Name);
	}

	void USubsonicActiveSoundDataStore::StopOldestSounds(const Core::FExecutorScopeKey& InKey, const FName Name, const int32 Count)
	{
		Impl->StopOldest(InKey, Name, Count);
	}

	void USubsonicActiveSoundDataStore::RemoveActiveSound(const Core::FExecutorScopeKey& InKey, const FName Name)
	{
		Impl->RemoveInstance(InKey, Name);
	}

	void USubsonicActiveSoundDataStore::ForEachActiveSound(TFunctionRef<void(const FSubsonicActiveSoundInstance&)> Visitor) const
	{
		Impl->ForEachInstance([&Visitor](const FSubsonicActiveSoundInstance& Instance)
		{
			Visitor(Instance);
		});
	}

	void USubsonicActiveSoundDataStore::ForEachActiveSound(const Core::FExecutorScopeKey& InKey, TFunctionRef<void(const FSubsonicActiveSoundInstance&)> Visitor) const
	{
		Impl->ForEachInstance(InKey, [&Visitor](const FSubsonicActiveSoundInstance& Instance)
		{
			Visitor(Instance);
		});
	}

	void USubsonicActiveSoundDataStore::ForEachActiveSound(const Core::FExecutorScopeKey& InKey, const FName Name, TFunctionRef<void(FSubsonicActiveSoundInstance&)> Visitor)
	{
		Impl->ForEachInstance(InKey, Name, Visitor);
	}

	const UScriptStruct* USubsonicActiveSoundDataStore::GetAudioHandleType() const
	{
		return FActiveSoundHandle::StaticStruct();
	}

	void USubsonicActiveSoundDataStore::OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor)
	{
	}

	void USubsonicActiveSoundDataStore::OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor)
	{
		Impl->OnExecutorUnregistered(InExecutor);
	}

	void USubsonicActiveSoundDataStore::Tick(const float DeltaTime)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(USubsonicActiveSoundDataStore::Tick);
		LLM_SCOPE_BYTAG(Audio_Subsonic);

		// Completions recorded since the last tick are settled before anything else, so a sound an OnFinished listener
		// starts is ticked with the rest below.
		Impl->SettleCompletions();
		Impl->TickInstances();
	}

	TStatId USubsonicActiveSoundDataStore::GetStatId() const
	{
		RETURN_QUICK_DECLARE_CYCLE_STAT(USubsonicActiveSoundDataStore, STATGROUP_Tickables);
	}
} // namespace UE::Subsonic
