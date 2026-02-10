// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicSubsystem.h"

#include "Algo/Transform.h"
#include "AudioDefines.h"
#include "Engine/GameInstance.h"
#include "Engine/Engine.h"
#include "GameplayTagsManager.h"
#include "Misc/CoreDefines.h"
#include "Misc/Optional.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventInstanceImpl.h"
#include "SubsonicHandles.h"
#include "UObject/GCObject.h"


namespace UE::Subsonic
{
	namespace SubsystemPrivate
	{
		Audio::FDeviceId GetDeviceIdFromWorldObject(const UObject* WorldContextObject)
		{
			if (GEngine)
			{
				if (UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull))
				{
					return World->GetAudioDevice().GetDeviceID();
				}
			}

			return INDEX_NONE;
		};

		TOptional<Audio::FDeviceId> GetDeviceIdFromSubscriber(const TScriptInterface<ISubsonicEventSubscriberInterface>& Subscriber)
		{
			UObject* SubscriberObject = Subscriber.GetObject();
			if (!SubscriberObject)
			{
				return { };
			}

			if (const UAudioEngineSubsystem* Subsystem = Cast<UAudioEngineSubsystem>(Subscriber.GetObject()))
			{
				return Subsystem->GetAudioDeviceId();
			}

			return GetDeviceIdFromWorldObject(Subscriber.GetObject());

		}

		class FSubsonicSubsystemImpl : public FGCObject
		{
		public:
			void OnCollectionRegistered(const FCollectionHandle& InHandle)
			{
				for (TScriptInterface<ISubsonicEventSubscriberInterface>& EventSubscriber : EventSubscribers)
				{
					if (EventSubscriber.GetObject() != nullptr)
					{
						EventSubscriber->OnCollectionRegistered(InHandle);
					}
				}
			}

			void OnCollectionUnregistered(const FCollectionHandle& InHandle)
			{
				for (TScriptInterface<ISubsonicEventSubscriberInterface>& EventSubscriber : EventSubscribers)
				{
					if (EventSubscriber.GetObject() != nullptr)
					{
						EventSubscriber->OnCollectionUnregistered(InHandle);
					}
				}
			}

			void OnEventPreExecute(const FSubsonicExecutor& Executor, const FEventHandle& InEventHandle)
			{
				for (const TScriptInterface<ISubsonicEventSubscriberInterface>& EventSubscriber : EventSubscribers)
				{
					const TOptional<Audio::FDeviceId> SystemDeviceId = SubsystemPrivate::GetDeviceIdFromSubscriber(EventSubscriber);
					if (SystemDeviceId == Executor.GetDeviceId())
					{
						EventSubscriber->OnEventPreExecute(Executor, InEventHandle);
					}
				}
			}

			void OnEventPostExecute(const FSubsonicExecutor& Executor, const FEventHandle& InEventHandle)
			{
				for (const TScriptInterface<ISubsonicEventSubscriberInterface>& EventSubscriber : EventSubscribers)
				{
					const TOptional<Audio::FDeviceId> SystemDeviceId = SubsystemPrivate::GetDeviceIdFromSubscriber(EventSubscriber);
					if (SystemDeviceId == Executor.GetDeviceId())
					{
						if (EventSubscriber.GetObject())
						{
							EventSubscriber->OnEventPostExecute(Executor, InEventHandle);
						}
					}
				}
			}

			void OnEventSubscriberRegistered(TScriptInterface<ISubsonicEventSubscriberInterface> EventSubscriber)
			{
				EventSubscribers.AddUnique(EventSubscriber);
			}

			void OnEventSubscriberUnregistered(TScriptInterface<ISubsonicEventSubscriberInterface> EventSubscriber)
			{
				EventSubscribers.Remove(EventSubscriber);
			}

			void OnExecutorRegistered(const FSubsonicExecutor& InExecutor)
			{
				for (TScriptInterface<ISubsonicEventSubscriberInterface>& EventSubscriber : EventSubscribers)
				{
					if (const UObject* EventSystemObj = EventSubscriber.GetObject())
					{
						EventSubscriber->OnExecutorRegistered(InExecutor);
					}
				}
			}

			void OnExecutorUnregistered(const FSubsonicExecutor& InExecutor)
			{
				for (TScriptInterface<ISubsonicEventSubscriberInterface>& EventSubscriber : EventSubscribers)
				{
					if (const UObject* EventSystemObj = EventSubscriber.GetObject())
					{
						EventSubscriber->OnExecutorUnregistered(InExecutor);
					}
				}
			}

		private:
			virtual void AddReferencedObjects(FReferenceCollector& Collector) override
			{
				TArray<TObjectPtr<UObject>> Objects;
				Algo::Transform(EventSubscribers, Objects, [](const TScriptInterface<ISubsonicEventSubscriberInterface>& Subscriber)
				{
					return TObjectPtr<UObject>(Subscriber.GetObject());
				});
				Collector.AddReferencedObjects(Objects);
			}

			virtual FString GetReferencerName() const override
			{
				return "FSubsonicSubsystemImpl";
			}

			TArray<TScriptInterface<ISubsonicEventSubscriberInterface>> EventSubscribers;
		};

	} // namespace SubsystemPrivate

	void USubsonicSubsystem::Initialize(FSubsystemCollectionBase& Collection)
	{
		Super::Initialize(Collection);
		Impl = MakePimpl<SubsystemPrivate::FSubsonicSubsystemImpl>();
	}

	void USubsonicSubsystem::Deinitialize()
	{
		Impl.Reset();
		Super::Deinitialize();
	}

	USubsonicEventCollectionExecutor* USubsonicSubsystem::CreateExecutorBP(UObject* WorldContextObject, const USubsonicEventCollection* Collection)
	{
		USubsonicEventCollectionExecutor* NewExecutor = NewObject<USubsonicEventCollectionExecutor>(WorldContextObject);

		if (GEngine && NewExecutor && Collection)
		{
			const Audio::FDeviceId DeviceId = SubsystemPrivate::GetDeviceIdFromWorldObject(WorldContextObject);

			NewExecutor->Collection = Collection;

			FCollectionHandle CollectionHandle = Collection->GetHandle();
			NewExecutor->Executor = FSubsonicExecutor::Create(DeviceId, MoveTemp(CollectionHandle));

			return NewExecutor;
		}

		return nullptr;
	}

	void USubsonicSubsystem::ExecuteEventBP(const USubsonicEventCollectionExecutor* Executor, FGameplayTag EventTag)
	{
		if (Executor)
		{
			const USubsonicEventCollection& EventCollection = Executor->GetCollectionChecked();
			const FSubsonicEventCollectionDefinition& Definition = EventCollection.GetDefinition();
			if (const FSubsonicEvent* Event = Definition.GetEvents().Find(EventTag))
			{
				const FCollectionHandle CollectionHandle = EventCollection.GetHandle();
				Executor->GetExecutor().ExecuteEvent(CollectionHandle, EventTag.GetTagName(), *Event);
			}
		}
	}

	void USubsonicSubsystem::OnEventPreExecute(const FSubsonicExecutor& Executor, const FEventHandle& InEventHandle)
	{
		Impl->OnEventPreExecute(Executor, InEventHandle);
	}

	void USubsonicSubsystem::OnEventPostExecute(const FSubsonicExecutor& Executor, const FEventHandle& InEventHandle)
	{
		Impl->OnEventPostExecute(Executor, InEventHandle);
	}

	void USubsonicSubsystem::OnCollectionRegistered(const FCollectionHandle& InHandle)
	{
		Impl->OnCollectionRegistered(InHandle);
	}

	void USubsonicSubsystem::OnCollectionUnregistered(const FCollectionHandle& InHandle)
	{
		Impl->OnCollectionUnregistered(InHandle);
	}

	void USubsonicSubsystem::OnEventSubscriberRegistered(TScriptInterface<ISubsonicEventSubscriberInterface> EventSubscriber)
	{
		Impl->OnEventSubscriberRegistered(EventSubscriber);
	}

	void USubsonicSubsystem::OnEventSubscriberUnregistered(TScriptInterface<ISubsonicEventSubscriberInterface> EventSubscriber)
	{
		Impl->OnEventSubscriberUnregistered(EventSubscriber);
	}

	void USubsonicSubsystem::OnExecutorRegistered(const FSubsonicExecutor& InExecutor)
	{
		Impl->OnExecutorRegistered(InExecutor);
	}

	void USubsonicSubsystem::OnExecutorUnregistered(const FSubsonicExecutor& InExecutor)
	{
		Impl->OnExecutorUnregistered(InExecutor);
	}
} // namespace UE::Subsonic
