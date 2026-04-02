// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardEventSubscribers/AudioComponentEventSubscriber.h"

#include "Algo/Transform.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "Engine/Engine.h"
#include "SubsonicCoreLog.h"
#include "SubsonicExecutor.h"
#include "SubsonicHandles.h"
#include "SubsonicSubsystem.h"
#include "UObject/GCObject.h"
#include "UObject/UObjectGlobals.h"

#define SUBSONIC_ASSERT_ON_STALE_COLLECTION_EXECUTORS (1 && DO_CHECK)

namespace UE::Subsonic
{
	namespace AudioComponentEventSubscriberPrivate
	{
		struct FInstanceAudioComponents : public FGCObject
		{
			// Currently addressable component via handle
			TObjectPtr<UAudioComponent> ActiveComponent;

			// Components no longer addressable from actions but actively
			// playing. Continually tracked here to avoid GC while finishing.
			TArray<TObjectPtr<UAudioComponent>> ReleasedComponents;

			virtual void AddReferencedObjects(FReferenceCollector& Collector) override
			{
				Collector.AddReferencedObject(ActiveComponent);
				Collector.AddStableReferenceArray(&ReleasedComponents);
			}

			virtual FString GetReferencerName() const override
			{
				return "UE::Subsonic::InstanceAudioComponents";
			}

			bool IsEmpty() const
			{
				return !ActiveComponent.Get() && ReleasedComponents.IsEmpty();
			}

			void ReleaseComponent()
			{
				if (ActiveComponent.Get() && ActiveComponent->IsPlaying())
				{
					ReleasedComponents.Add(ActiveComponent);
				}
				ActiveComponent = nullptr;
			}

			void StopAll() const
			{
				if (UAudioComponent* Component = ActiveComponent.Get())
				{
					Component->Stop();
				}

				for (const TObjectPtr<UAudioComponent>& ReleasedComponent : ReleasedComponents)
				{
					if (UAudioComponent* Component = ReleasedComponent.Get())
					{
						Component->Stop();
					}
				}
			}
		};

		using FInstanceAudioComponentsPtr = TUniquePtr<FInstanceAudioComponents>;
		using FAudioComponentsCache = TMap<FName, FInstanceAudioComponentsPtr>;

		class FSubscriberImpl : public TSharedFromThis<FSubscriberImpl>
		{
			FAudioComponentsCache GlobalComponents;

			TMap<Core::FCollectionHandle, FAudioComponentsCache> CollectionComponents;
			TMap<Core::FEventHandle, FAudioComponentsCache> EventComponents;
			TMap<Core::FActionHandle, FAudioComponentsCache> ActionComponents;

			TMap<uint32, Core::FCollectionHandle> CollectionExecutors;

			static UAudioComponent* CreateComponent(UObject& Parent, Audio::FDeviceId DeviceId, FName Name)
			{
				const FName ComponentName = MakeUniqueObjectName(&Parent, UAudioComponent::StaticClass(), Name);
				UAudioComponent* NewComponent = NewObject<UAudioComponent>(&Parent, ComponentName);

				check(NewComponent);
				NewComponent->AudioDeviceID = DeviceId;
				NewComponent->bAutoDestroy = true;
				NewComponent->bIsUISound = true;
				NewComponent->bAllowSpatialization = false;
				NewComponent->bReverb = false;
				NewComponent->bCenterChannelOnly = false;

				return NewComponent;
			}

			static UAudioComponent* AddCachedComponent(
				UObject& Parent,
				Audio::FDeviceId DeviceId,
				const FInstanceAudioComponentsPtr& InstanceComponents,
				FName Name,
				bool bReleaseExisting,
				bool& bOutStoppedComponent)
			{
				bOutStoppedComponent = false;

				if (bReleaseExisting)
				{
					if (UAudioComponent* Component = InstanceComponents->ActiveComponent.Get(); Component && Component->IsPlaying())
					{
						if (USoundBase* Sound = Component->GetSound(); Sound && !Sound->IsOneShot())
						{
							bOutStoppedComponent = true;
							Component->Stop();
						}
					}

					InstanceComponents->ReleaseComponent();
				}

				TObjectPtr<UAudioComponent>& ComponentRef = InstanceComponents->ActiveComponent;
				if (!ComponentRef)
				{
					ComponentRef = CreateComponent(Parent, DeviceId, Name);
				}

				return ComponentRef.Get();
			}

			template <typename HandleType>
			UAudioComponent* AddCachedComponent(
				UObject& Parent,
				Audio::FDeviceId DeviceId,
				const HandleType& InHandle,
				TMap<HandleType, FAudioComponentsCache>& OutScopeComponentMap,
				FName Name,
				bool bReleaseExisting)
			{
				UAudioComponent* CacheComponent = nullptr;

				FAudioComponentsCache& Cache = OutScopeComponentMap.FindOrAdd(InHandle);
				FInstanceAudioComponentsPtr& InstanceComponents = Cache.FindOrAdd(Name);
				if (!InstanceComponents.IsValid())
				{
					InstanceComponents = MakeUnique<FInstanceAudioComponents>();
				}

				bool bStoppedComponent = false;
				CacheComponent = AddCachedComponent(Parent, DeviceId, InstanceComponents, Name, bReleaseExisting, bStoppedComponent);
				if (bStoppedComponent)
				{
					UE_LOG(LogSubsonic, Warning,
						TEXT("Stopping released sound with handle '%s': "
							"Sound is not one shot and continued play would result in leaked playback."),
						*InHandle.ToString())
				}
				auto RemoveComponentLambda = [FinishHandle = InHandle, &OutScopeComponentMap, Name](UAudioComponent* FinishingComponent)
				{
					if (FAudioComponentsCache* Cache = OutScopeComponentMap.Find(FinishHandle))
					{
						if (FInstanceAudioComponentsPtr* CacheComponentsPtr = Cache->Find(Name); CacheComponentsPtr && CacheComponentsPtr->IsValid())
						{
							FInstanceAudioComponentsPtr& CacheComponents = *CacheComponentsPtr;
							if (CacheComponents->ActiveComponent.Get() == FinishingComponent)
							{
								CacheComponents->ActiveComponent = nullptr;
							}

							CacheComponents->ReleasedComponents.RemoveAllSwap([&FinishingComponent](const TObjectPtr<UAudioComponent>& Released)
							{
								return Released.Get() == FinishingComponent;
							});

							if (CacheComponents->IsEmpty())
							{
								Cache->Remove(Name);
							}
						}
						if (Cache->IsEmpty())
						{
							OutScopeComponentMap.Remove(FinishHandle);
						}
					}
				};

				CacheComponent->OnAudioFinishedNative.AddSPLambda(this, RemoveComponentLambda);
				return CacheComponent;
			}

			template <typename HandleType>
			UAudioComponent* FindCacheComponent(const TMap<HandleType, FAudioComponentsCache>& ScopeComponentMap, const HandleType& InHandle, FName Name) const
			{
				if (const FAudioComponentsCache* Cache = ScopeComponentMap.Find(InHandle))
				{
					if (const FInstanceAudioComponentsPtr* CacheComponentsPtr = Cache->Find(Name); CacheComponentsPtr && CacheComponentsPtr->IsValid())
					{
						return (*CacheComponentsPtr)->ActiveComponent.Get();
					}
				}

				return nullptr;
			}

			template <typename HandleType>
			bool ContainsCacheComponent(const TMap<HandleType, FAudioComponentsCache>& ScopeComponentMap, const HandleType& InHandle, FName Name) const
			{
				if (const FAudioComponentsCache* Cache = ScopeComponentMap.Find(InHandle))
				{
					if (const FInstanceAudioComponentsPtr* CacheComponentsPtr = Cache->Find(Name))
					{
						return CacheComponentsPtr->IsValid();
					}
				}

				return false;
			}

			template <typename HandleType>
			void RemoveCacheComponent(TMap<HandleType, FAudioComponentsCache>& ScopeComponentMap, const HandleType& InHandle, FName Name)
			{
				if (FAudioComponentsCache* Cache = ScopeComponentMap.Find(InHandle))
				{
					FInstanceAudioComponentsPtr* InstanceComponents = Cache->Find(Name);
					if (InstanceComponents && InstanceComponents->IsValid())
					{
						(*InstanceComponents)->StopAll();
					}

					Cache->Remove(Name);
					if (Cache->IsEmpty())
					{
						ScopeComponentMap.Remove(InHandle);
					}
				}
			}

			template <typename THandleType>
			void ResetScopeComponents(TMap<THandleType, FAudioComponentsCache>& ScopeComponentMap)
			{
				for (const TPair<THandleType, FAudioComponentsCache>& HandleCachePair : ScopeComponentMap)
				{
					for (const TPair<FName, FInstanceAudioComponentsPtr>& Pair : HandleCachePair.Value)
					{
						const FInstanceAudioComponentsPtr& InstanceComponents = Pair.Value;
						check(InstanceComponents.IsValid());
						InstanceComponents->StopAll();
					}
				}
				ScopeComponentMap.Reset();
			};

		public:
			void Deinitialize()
			{
				for (const TPair<FName, FInstanceAudioComponentsPtr>& Pair : GlobalComponents)
				{
					const FInstanceAudioComponentsPtr& InstanceComponents = Pair.Value;
					check(InstanceComponents.IsValid());
					InstanceComponents->StopAll();
				}
				GlobalComponents.Empty();

				ResetScopeComponents(CollectionComponents);
				ResetScopeComponents(EventComponents);
				ResetScopeComponents(ActionComponents);
			}

			UAudioComponent* AddComponent(UObject& Parent, Audio::FDeviceId DeviceId, FName Name, bool bReleaseExisting)
			{
				FInstanceAudioComponentsPtr& InstanceComponents = GlobalComponents.FindOrAdd(Name);
				if (!InstanceComponents.IsValid())
				{
					InstanceComponents = MakeUnique<FInstanceAudioComponents>();
				}

				bool bStoppedComponent = false;
				if (UAudioComponent* CacheComponent = AddCachedComponent(Parent, DeviceId, InstanceComponents, Name, bReleaseExisting, bStoppedComponent))
				{
					if (bStoppedComponent)
					{
						UE_LOG(LogSubsonic, Warning,
							TEXT("Stopping released global sound '%s': "
								"Sound is not one shot and continued play would result in leaked playback."),
							*Name.ToString())
					}

					auto RemoveComponentLambda = [this, Name](UAudioComponent* FinishingComponent)
					{
						if (FInstanceAudioComponentsPtr* Components = GlobalComponents.Find(Name); Components && Components->IsValid())
						{
							FInstanceAudioComponents& ComponentsRef = (*Components->Get());
							if (ComponentsRef.ActiveComponent.Get() == FinishingComponent)
							{
								ComponentsRef.ActiveComponent = nullptr;
							}

							ComponentsRef.ReleasedComponents.RemoveAllSwap([&FinishingComponent](const TObjectPtr<UAudioComponent>& Released)
							{
								return Released.Get() == FinishingComponent;
							});

							if (ComponentsRef.IsEmpty())
							{
								GlobalComponents.Remove(Name);
							}
						}
					};
					CacheComponent->OnAudioFinishedNative.AddSPLambda(this, RemoveComponentLambda);
					return CacheComponent;
				}

				return nullptr;
			}

			UAudioComponent* AddComponent(UObject& Parent, Audio::FDeviceId DeviceId, const Core::FCollectionHandle& InHandle, FName Name, bool bReleaseExisting)
			{
				return AddCachedComponent(Parent, DeviceId, InHandle, CollectionComponents, Name, bReleaseExisting);
			}

			UAudioComponent* AddComponent(UObject& Parent, Audio::FDeviceId DeviceId, const Core::FEventHandle& InHandle, FName Name, bool bReleaseExisting)
			{
				return AddCachedComponent(Parent, DeviceId, InHandle, EventComponents, Name, bReleaseExisting);
			}

			UAudioComponent* AddComponent(UObject& Parent, Audio::FDeviceId DeviceId, const Core::FActionHandle& InHandle, FName Name, bool bReleaseExisting)
			{
				return AddCachedComponent(Parent, DeviceId, InHandle, ActionComponents, Name, bReleaseExisting);
			}

			bool ContainsComponent(FName Name) const
			{
				return GlobalComponents.Contains(Name);
			}

			bool ContainsComponent(const Core::FCollectionHandle& InHandle, FName Name) const
			{
				return ContainsCacheComponent(CollectionComponents, InHandle, Name);
			}

			bool ContainsComponent(const Core::FEventHandle& InHandle, FName Name) const
			{
				return ContainsCacheComponent(EventComponents, InHandle, Name);
			}

			bool ContainsComponent(const Core::FActionHandle& InHandle, FName Name) const
			{
				return ContainsCacheComponent(ActionComponents, InHandle, Name);
			}

			UAudioComponent* FindComponent(FName Name) const
			{
				const FInstanceAudioComponentsPtr* InstanceComponents = GlobalComponents.Find(Name);
				if (InstanceComponents && InstanceComponents->IsValid())
				{
					return (*InstanceComponents)->ActiveComponent.Get();
				}

				return nullptr;
			}

			UAudioComponent* FindComponent(const Core::FCollectionHandle& InHandle, FName Name) const
			{
				return FindCacheComponent(CollectionComponents, InHandle, Name);
			}

			UAudioComponent* FindComponent(const Core::FEventHandle& InHandle, FName Name) const
			{
				return FindCacheComponent(EventComponents, InHandle, Name);
			}

			UAudioComponent* FindComponent(const Core::FActionHandle& InHandle, FName Name) const
			{
				return FindCacheComponent(ActionComponents, InHandle, Name);
			}

			void OnCollectionUnregistered(const Core::FCollectionHandle& InHandle)
			{
				if (FAudioComponentsCache* Cache = CollectionComponents.Find(InHandle))
				{
					for (TPair<FName, FInstanceAudioComponentsPtr>& Pair : *Cache)
					{
						FInstanceAudioComponentsPtr& InstanceComponents = Pair.Value;
						check(InstanceComponents.IsValid());
						if (UAudioComponent* Component = InstanceComponents->ActiveComponent.Get())
						{
							Component->Stop();
						}

						for (const TObjectPtr<UAudioComponent>& ReleasedComponent : InstanceComponents->ReleasedComponents)
						{
							if (UAudioComponent* Component = ReleasedComponent.Get())
							{
								Component->Stop();
							}
						}
					}

					CollectionComponents.Remove(InHandle);

	#if SUBSONIC_ASSERT_ON_STALE_COLLECTION_EXECUTORS
					for (TPair<uint32, Core::FCollectionHandle>& Pair : CollectionExecutors)
					{
						checkf(Pair.Value.CollectionId != InHandle.CollectionId, TEXT("Executor for Collection '%s' still exists beyond lifetime of collection."), *InHandle.ToString());
					}
	#endif // SUBSONIC_ASSERT_ON_STALE_COLLECTION_EXECUTORS
				}
			}

			void OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor)
			{
				CollectionExecutors.Add(InExecutor.GetId(), InExecutor.GetCollectionHandle());
			}

			void OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor)
			{
				if (const Core::FCollectionHandle* CollectionHandle = CollectionExecutors.Find(InExecutor.GetId()))
				{
					if (const FAudioComponentsCache* ScopeComponentMap = CollectionComponents.Find(*CollectionHandle))
					{
						for (const TPair<FName, FInstanceAudioComponentsPtr>& Pair : *ScopeComponentMap)
						{
							if (FInstanceAudioComponents* Components = Pair.Value.Get())
							{
								Components->StopAll();
							}
						}
					}
					CollectionExecutors.Remove(InExecutor.GetId());
					CollectionComponents.Remove(*CollectionHandle);
				}
			}

			void RemoveComponent(FName Name)
			{
				FInstanceAudioComponentsPtr* InstanceComponents = GlobalComponents.Find(Name);
				if (InstanceComponents && InstanceComponents->IsValid())
				{
					(*InstanceComponents)->StopAll();
					GlobalComponents.Remove(Name);
				}
			}

			void RemoveComponent(const Core::FCollectionHandle& InHandle, FName Name)
			{
				return RemoveCacheComponent(CollectionComponents, InHandle, Name);
			}

			void RemoveComponent(const Core::FEventHandle& InHandle, FName Name)
			{
				return RemoveCacheComponent(EventComponents, InHandle, Name);
			}

			void RemoveComponent(const Core::FActionHandle& InHandle, FName Name)
			{
				return RemoveCacheComponent(ActionComponents, InHandle, Name);
			}
		};
	} // namespace AudioComponentEventSubscriberPrivate

	void USubsonicAudioComponentSubscriber::Initialize(FSubsystemCollectionBase& Collection)
	{
		Super::Initialize(Collection);
		Impl = MakeShared<AudioComponentEventSubscriberPrivate::FSubscriberImpl>();
	}

	void USubsonicAudioComponentSubscriber::Deinitialize()
	{
		Impl->Deinitialize();
		Super::Deinitialize();
	}

	UAudioComponent* USubsonicAudioComponentSubscriber::AddComponent(FName Name, bool bReleaseExisting)
	{
		return Impl->AddComponent(*this, GetAudioDeviceId(), Name, bReleaseExisting);
	}

	UAudioComponent* USubsonicAudioComponentSubscriber::AddComponent(const Core::FCollectionHandle& InHandle, FName Name, bool bReleaseExisting)
	{
		return Impl->AddComponent(*this, GetAudioDeviceId(), InHandle, Name, bReleaseExisting);
	}

	UAudioComponent* USubsonicAudioComponentSubscriber::AddComponent(const Core::FEventHandle& InHandle, FName Name, bool bReleaseExisting)
	{
		return Impl->AddComponent(*this, GetAudioDeviceId(), InHandle, Name, bReleaseExisting);
	}

	UAudioComponent* USubsonicAudioComponentSubscriber::AddComponent(const Core::FActionHandle& InHandle, FName Name, bool bReleaseExisting)
	{
		return Impl->AddComponent(*this, GetAudioDeviceId(), InHandle, Name, bReleaseExisting);
	}

	bool USubsonicAudioComponentSubscriber::ContainsComponent(FName Name) const
	{
		return Impl->ContainsComponent(Name);
	}

	bool USubsonicAudioComponentSubscriber::ContainsComponent(const Core::FCollectionHandle& InHandle, FName Name) const
	{
		return Impl->ContainsComponent(InHandle, Name);
	}

	bool USubsonicAudioComponentSubscriber::ContainsComponent(const Core::FEventHandle& InHandle, FName Name) const
	{
		return Impl->ContainsComponent(InHandle, Name);
	}

	bool USubsonicAudioComponentSubscriber::ContainsComponent(const Core::FActionHandle& InHandle, FName Name) const
	{
		return Impl->ContainsComponent(InHandle, Name);
	}

	UAudioComponent* USubsonicAudioComponentSubscriber::FindComponent(FName Name)
	{
		return Impl->FindComponent(Name);
	}

	UAudioComponent* USubsonicAudioComponentSubscriber::FindComponent(const Core::FCollectionHandle& InHandle, FName Name)
	{
		return Impl->FindComponent(InHandle, Name);
	}

	UAudioComponent* USubsonicAudioComponentSubscriber::FindComponent(const Core::FEventHandle& InHandle, FName Name)
	{
		return Impl->FindComponent(InHandle, Name);
	}

	UAudioComponent* USubsonicAudioComponentSubscriber::FindComponent(const Core::FActionHandle& InHandle, FName Name)
	{
		return Impl->FindComponent(InHandle, Name);
	}

	void USubsonicAudioComponentSubscriber::RemoveComponent(FName Name)
	{
		return Impl->RemoveComponent(Name);
	}

	void USubsonicAudioComponentSubscriber::RemoveComponent(const Core::FCollectionHandle& InHandle, FName Name)
	{
		return Impl->RemoveComponent(InHandle, Name);
	}

	void USubsonicAudioComponentSubscriber::RemoveComponent(const Core::FEventHandle& InHandle, FName Name)
	{
		return Impl->RemoveComponent(InHandle, Name);
	}

	void USubsonicAudioComponentSubscriber::OnCollectionUnregistered(const Core::FCollectionHandle& InHandle)
	{
		Impl->OnCollectionUnregistered(InHandle);
	}

	void USubsonicAudioComponentSubscriber::OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor)
	{
		Impl->OnExecutorRegistered(InExecutor);
	}

	void USubsonicAudioComponentSubscriber::OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor)
	{
		Impl->OnExecutorUnregistered(InExecutor);
	}
} // namespace UE::Subsonic
#undef SUBSONIC_ASSERT_ON_STALE_COLLECTION_EXECUTORS
