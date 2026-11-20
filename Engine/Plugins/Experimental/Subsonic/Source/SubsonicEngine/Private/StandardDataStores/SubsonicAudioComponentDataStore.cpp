// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardDataStores/SubsonicAudioComponentDataStore.h"

#include "Sound/SoundBase.h"
#include "StandardDataStores/SubsonicStandardDataStoreHandles.h"
#include "SubsonicCoreLog.h"
#include "SubsonicDataStoreMap.h"
#include "SubsonicExecutor.h"
#include "UObject/GCObject.h"
#include "UObject/UObjectGlobals.h"


namespace UE::Subsonic
{
	namespace AudioComponentDataStorePrivate
	{
		struct FInstanceAudioComponents : public FGCObject
		{
		private:
			// Currently addressable component via handle
			TObjectPtr<UAudioComponent> ActiveComponent;
			FDelegateHandle OnFinishHandle;

			// Components no longer addressable from actions but actively
			// playing. Continually tracked here to avoid GC while finishing.
			TArray<TObjectPtr<UAudioComponent>> ReleasedComponents;
			TArray<FDelegateHandle> OnReleaseOnFinishHandles;

		public:
			const TObjectPtr<UAudioComponent> GetActiveComponent() const
			{
				return ActiveComponent;
			}

			const TArray<TObjectPtr<UAudioComponent>> GetReleasedComponents() const
			{
				return ReleasedComponents;
			}

			void SetActiveComponent(TObjectPtr<UAudioComponent> Component, FDelegateHandle&& InOnFinishHandle)
			{
				ActiveComponent = Component;
				OnFinishHandle = MoveTemp(InOnFinishHandle);
			}

			virtual void AddReferencedObjects(FReferenceCollector& Collector) override
			{
				Collector.AddReferencedObject(ActiveComponent);
				Collector.AddStableReferenceArray(&ReleasedComponents);
			}

			virtual FString GetReferencerName() const override
			{
				return "UE::Subsonic::InstanceAudioComponents";
			}

			void OnComponentFinished(UAudioComponent* FinishingComponent)
			{
				if (ActiveComponent.Get() == FinishingComponent)
				{
					ActiveComponent.Get()->OnAudioFinishedNative.Remove(OnFinishHandle);
					ActiveComponent = nullptr;
					OnFinishHandle.Reset();
				}

				for (int32 Index = ReleasedComponents.Num() - 1; Index >= 0; --Index)
				{
					if (ReleasedComponents[Index].Get() == FinishingComponent)
					{
						ReleasedComponents[Index]->OnAudioFinishedNative.Remove(OnReleaseOnFinishHandles[Index]);
						ReleasedComponents.RemoveAtSwap(Index);
						OnReleaseOnFinishHandles.RemoveAtSwap(Index);
					}
				}

			}

			bool IsEmpty() const
			{
				return !ActiveComponent.Get() && ReleasedComponents.IsEmpty();
			}

			void ReleaseComponent()
			{
				if (UAudioComponent* Component = ActiveComponent.Get())
				{
					if (Component->IsPlaying())
					{
						ReleasedComponents.Add(ActiveComponent);
						OnReleaseOnFinishHandles.Add(OnFinishHandle);
					}
					else
					{
						// A component attached to a parent is registered and held by its owning
						// actor, so bAutoDestroy never fires for one that was never played and
						// dropping the reference alone would leave it on the actor.
						Component->OnAudioFinishedNative.Remove(OnFinishHandle);
						Component->DestroyComponent();
					}
				}

				OnFinishHandle.Reset();
				ActiveComponent = nullptr;
			}

			// Stops the active component when its sound would go on playing after it stops being
			// addressable. Reports whether one was stopped, leaving the caller to name it as its own scope
			// spells it.
			//
			// The finish delegate is unbound first. Stopping runs the completion path inline whenever the
			// audio thread is not running, and the bound handler erases an emptied instance from the store
			// holding it, which would strand a caller midway through a reference to that instance.
			bool StopActiveIfPlaybackWouldLeak()
			{
				UAudioComponent* Component = ActiveComponent.Get();
				if (!Component || !Component->IsPlaying())
				{
					return false;
				}

				const USoundBase* Sound = Component->GetSound();
				if (!Sound || Sound->IsOneShot())
				{
					return false;
				}

				Component->OnAudioFinishedNative.Remove(OnFinishHandle);
				OnFinishHandle.Reset();
				Component->Stop();

				return true;
			}

			// Stop is a no-op on a component that never played, it returns early on inactive components,
			// meaning bAutoDestroy never fires and dropping the last reference would strand it registered on
			// its parent.
			static void StopOrDestroy(UAudioComponent& Component)
			{
				if (Component.IsPlaying())
				{
					Component.Stop();
				}
				else
				{
					Component.DestroyComponent();
				}
			}

			void StopAll()
			{
				if (UAudioComponent* Component = ActiveComponent.Get())
				{
					Component->OnAudioFinishedNative.Remove(OnFinishHandle);
					StopOrDestroy(*Component);
				}

				for (int32 Index = 0; Index < ReleasedComponents.Num(); ++Index)
				{
					if (UAudioComponent* Component = ReleasedComponents[Index].Get())
					{
						Component->OnAudioFinishedNative.Remove(OnReleaseOnFinishHandles[Index]);
						StopOrDestroy(*Component);
					}
				}

				ActiveComponent = nullptr;
				OnFinishHandle.Reset();

				ReleasedComponents.Reset();
				OnReleaseOnFinishHandles.Reset();

			}
		};

		using FInstanceAudioComponentsPtr = TUniquePtr<FInstanceAudioComponents>;
		using FAudioComponentsCache = TMap<FName, FInstanceAudioComponentsPtr>;

		class FDataStoreImpl : public TSharedFromThis<FDataStoreImpl>
		{
		public:
			Core::TDataStoreMap<FInstanceAudioComponentsPtr> Components;

			static UAudioComponent* CreateComponent(UObject& Parent, Audio::FDeviceId DeviceId, FName Name)
			{
				const FName ComponentName = MakeUniqueObjectName(&Parent, UAudioComponent::StaticClass(), Name);
				UAudioComponent* NewComponent = NewObject<UAudioComponent>(&Parent, ComponentName);

				check(NewComponent);
				NewComponent->AudioDeviceID = DeviceId;

				// Registration must not start playback: the component is configured by
				// subsequent actions and only plays when one of them says so.
				NewComponent->bAutoActivate = false;
				NewComponent->bAutoDestroy = true;
				NewComponent->bIsUISound = true;
				NewComponent->bAllowSpatialization = false;
				NewComponent->bReverb = false;
				NewComponent->bCenterChannelOnly = false;

				return NewComponent;
			}

			template <typename KeyType>
			bool ContainsCacheComponent(const TMap<KeyType, FAudioComponentsCache>& ScopeComponentMap, const KeyType& InKey, FName Name) const
			{
				if (const FAudioComponentsCache* Cache = ScopeComponentMap.Find(InKey))
				{
					if (const FInstanceAudioComponentsPtr* CacheComponentsPtr = Cache->Find(Name))
					{
						return CacheComponentsPtr->IsValid();
					}
				}

				return false;
			}

		public:
			void RemoveAllComponents()
			{
				auto StopAll = [](FName, FInstanceAudioComponentsPtr& InstanceComponents)
				{
					if (InstanceComponents.IsValid())
					{
						InstanceComponents->StopAll();
					}
				};
				Components.Empty(StopAll);
			}

			void Deinitialize()
			{
				RemoveAllComponents();
			}

			UAudioComponent* AddComponent(UObject& Parent, Audio::FDeviceId DeviceId, const Core::FExecutorScopeKey& InKey, FName Name, bool bReleaseExisting)
			{
				// Reference into the store, so nothing below may add to or remove from it.
				FInstanceAudioComponentsPtr& InstanceComponents = Components.FindOrAdd(InKey, Name);
				if (InstanceComponents.IsValid())
				{
					if (bReleaseExisting)
					{
						if (InstanceComponents->StopActiveIfPlaybackWouldLeak())
						{
							UE_LOGF(LogSubsonic, Warning,
								"Stopping released sound with handle '%ls': "
									"Sound is not one shot and continued play would result in leaked playback.",
								*InKey.ToString())
						}

						InstanceComponents->ReleaseComponent();
					}
				}
				else
				{
					InstanceComponents = MakeUnique<FInstanceAudioComponents>();
				}	

				TObjectPtr<UAudioComponent> ActiveComponent = InstanceComponents->GetActiveComponent();
				if (!ActiveComponent)
				{
					ActiveComponent = CreateComponent(Parent, DeviceId, Name);
					FDelegateHandle OnFinishedHandle = ActiveComponent->OnAudioFinishedNative.AddLambda([WeakImpl = AsWeak(), FinishKey = InKey, Name](UAudioComponent* FinishingComponent)
					{
						if (TSharedPtr<FDataStoreImpl> Impl = WeakImpl.Pin())
						{
							if (FInstanceAudioComponentsPtr* ComponentsPtr = Impl->Components.Find(FinishKey, Name))
							{
								(*ComponentsPtr)->OnComponentFinished(FinishingComponent);
								if ((*ComponentsPtr)->IsEmpty())
								{
									Impl->Components.Remove(FinishKey, Name);
								}
							}
						}
					});
					InstanceComponents->SetActiveComponent(ActiveComponent, MoveTemp(OnFinishedHandle));
				}

				return ActiveComponent;
			}

			UAudioComponent* FindComponent(const Core::FExecutorScopeKey& InKey, FName Name) const
			{
				if (const FInstanceAudioComponentsPtr* ComponentsPtr = Components.Find(InKey, Name))
				{
					return (*ComponentsPtr)->GetActiveComponent();
				}

				return nullptr;
			}

			void OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor)
			{
			}

			void OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor)
			{
				const Core::FExecutorScopeKey Key(InExecutor);
				Components.ForEach(Key, [this](FName, FInstanceAudioComponentsPtr& ComponentsPtr)
				{
					check(ComponentsPtr.IsValid());
					ComponentsPtr->StopAll();
				});
				Components.Remove(Key);
			}

			void RemoveComponent(const Core::FExecutorScopeKey& InKey, FName Name)
			{
				if (FInstanceAudioComponentsPtr* ComponentsPtr = Components.Find(InKey, Name))
				{
					check(ComponentsPtr->IsValid());
					(*ComponentsPtr)->StopAll();
					Components.Remove(InKey, Name);
				}
			}
		};
	} // namespace AudioComponentDataStorePrivate

	void USubsonicAudioComponentDataStore::Initialize(FSubsystemCollectionBase& Collection)
	{
		Super::Initialize(Collection);
		Impl = MakeShared<AudioComponentDataStorePrivate::FDataStoreImpl>();
	}

	void USubsonicAudioComponentDataStore::Deinitialize()
	{
		Impl->Deinitialize();
		Super::Deinitialize();
	}

	UAudioComponent* USubsonicAudioComponentDataStore::AddComponent(UObject* Parent, const Core::FExecutorScopeKey& InKey, FName Name, bool bReleaseExisting)
	{
		return Impl->AddComponent(Parent ? *Parent : *this, GetAudioDeviceId(), InKey, Name, bReleaseExisting);
	}

	UAudioComponent* USubsonicAudioComponentDataStore::FindComponent(const Core::FExecutorScopeKey& InKey, FName Name)
	{
		return Impl->FindComponent(InKey, Name);
	}

	void USubsonicAudioComponentDataStore::RemoveComponent(const Core::FExecutorScopeKey& InKey, FName Name)
	{
		return Impl->RemoveComponent(InKey, Name);
	}

	const UScriptStruct* USubsonicAudioComponentDataStore::GetAudioHandleType() const
	{
		return FAudioComponentHandle::StaticStruct();
	}

	void USubsonicAudioComponentDataStore::OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor)
	{
		Impl->OnExecutorRegistered(InExecutor);
	}

	void USubsonicAudioComponentDataStore::OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor)
	{
		Impl->OnExecutorUnregistered(InExecutor);
	}
} // namespace UE::Subsonic
