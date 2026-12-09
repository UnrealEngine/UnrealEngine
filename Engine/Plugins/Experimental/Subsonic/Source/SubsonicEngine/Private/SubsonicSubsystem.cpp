// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicSubsystem.h"

#include "Algo/Transform.h"
#include "AudioDefines.h"
#include "Engine/Engine.h"
#include "ISubsonicEventRegistry.h"
#include "Misc/Optional.h"
#include "SubsonicDataStoreInterface.h"
#include "SubsonicEventCollectionObjects.h"
#include "Subsystems/AudioEngineSubsystem.h"
#include "UObject/GCObject.h"


namespace UE::Subsonic
{
	namespace SubsystemPrivate
	{
		bool TryGetDeviceIdFromWorldObject(const UObject* WorldContextObject, Audio::FDeviceId& OutDeviceId)
		{
			OutDeviceId = INDEX_NONE;
			if (WorldContextObject)
			{
				if (GEngine)
				{
					if (UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull))
					{
						OutDeviceId = World->GetAudioDevice().GetDeviceID();
						return true;
					}
				}
			}
			else
			{
				if (FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get())
				{
					OutDeviceId = DeviceManager->GetActiveAudioDevice().GetDeviceID();
					return true;
				}
			}

			// Either engine isn't loaded, or context object has no parent world
			return false;
		};

		class FSubsonicEventRegistry : public FGCObject, public Core::ISubsonicEventRegistry
		{
		public:
			FSubsonicEventRegistry() = default;

			virtual ~FSubsonicEventRegistry() = default;

		private:
			void IterateDataStoresMatchingDevice(Audio::FDeviceId DeviceId, TFunctionRef<void(TScriptInterface<Core::ISubsonicDataStoreInterface>&)> Func)
			{
				for (TScriptInterface<Core::ISubsonicDataStoreInterface>& DataStore : DataStores)
				{
					if (UObject* DataStoreObject = DataStore.GetObject())
					{
						if (const UAudioEngineSubsystem* Subsystem = Cast<UAudioEngineSubsystem>(DataStoreObject))
						{
							if (DeviceId == Subsystem->GetAudioDeviceId())
							{
								Func(DataStore);
							}
						}
						else
						{
							Audio::FDeviceId WorldDeviceId = INDEX_NONE;
							if (TryGetDeviceIdFromWorldObject(DataStore.GetObject(), WorldDeviceId))
							{
								if (WorldDeviceId == DeviceId)
								{
									Func(DataStore);
								}
							}
						}
					}
				}
			}

		public:
			virtual void OnCollectionRegistered(const Core::FCollectionHandle& InHandle, Audio::FDeviceId DeviceId) override
			{
				IterateDataStoresMatchingDevice(DeviceId, [&InHandle](TScriptInterface<Core::ISubsonicDataStoreInterface>& DataStore)
				{
					DataStore->OnCollectionRegistered(InHandle);
				});
			}

			virtual void OnCollectionUnregistered(const Core::FCollectionHandle& InHandle, Audio::FDeviceId DeviceId) override
			{
				IterateDataStoresMatchingDevice(DeviceId, [&InHandle](TScriptInterface<Core::ISubsonicDataStoreInterface>& DataStore)
				{
					DataStore->OnCollectionUnregistered(InHandle);
				});
			}

			virtual void OnEventPreExecute(const Core::FSubsonicExecutor& InExecutor, const Core::FEventHandle& InEventHandle) override
			{
				IterateDataStoresMatchingDevice(InExecutor.GetDeviceId(), [&InExecutor, &InEventHandle](TScriptInterface<Core::ISubsonicDataStoreInterface>& DataStore)
				{
					DataStore->OnEventPreExecute(InExecutor, InEventHandle);
				});
			}

			virtual void OnEventPostExecute(const Core::FSubsonicExecutor& InExecutor, const Core::FEventHandle& InEventHandle) override
			{
				IterateDataStoresMatchingDevice(InExecutor.GetDeviceId(), [&InExecutor, &InEventHandle](TScriptInterface<Core::ISubsonicDataStoreInterface>& DataStore)
				{
					DataStore->OnEventPostExecute(InExecutor, InEventHandle);
				});
			}

			virtual void OnDataStoreRegistered(Core::ISubsonicDataStoreInterface& DataStore) override
			{
				TScriptInterface<Core::ISubsonicDataStoreInterface> ScriptInterface;
				ScriptInterface.SetObject(Cast<UObject>(&DataStore));
				ScriptInterface.SetInterface(&DataStore);
				DataStores.AddUnique(ScriptInterface);
			}

			virtual void OnDataStoreUnregistered(Core::ISubsonicDataStoreInterface& DataStore) override
			{
				TScriptInterface<Core::ISubsonicDataStoreInterface> ScriptInterface;
				ScriptInterface.SetObject(Cast<UObject>(&DataStore));
				ScriptInterface.SetInterface(&DataStore);
				DataStores.Remove(ScriptInterface);
			}

			virtual void OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor) override
			{
				IterateDataStoresMatchingDevice(InExecutor.GetDeviceId(), [&](TScriptInterface<Core::ISubsonicDataStoreInterface>& DataStore)
				{
					DataStore->OnExecutorRegistered(InExecutor);
				});
			}

			virtual void OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor) override
			{
				IterateDataStoresMatchingDevice(InExecutor.GetDeviceId(), [&](TScriptInterface<Core::ISubsonicDataStoreInterface>& DataStore)
				{
					DataStore->OnExecutorUnregistered(InExecutor);
				});
			}

		private:
			virtual void AddReferencedObjects(FReferenceCollector& Collector) override
			{
				TArray<TObjectPtr<UObject>> Objects;
				Algo::Transform(DataStores, Objects, [](const TScriptInterface<Core::ISubsonicDataStoreInterface>& DataStore)
				{
					return TObjectPtr<UObject>(DataStore.GetObject());
				});
				Collector.AddReferencedObjects(Objects);
			}

			virtual FString GetReferencerName() const override
			{
				return "FSubsonicEventRegistry";
			}

			TArray<TScriptInterface<Core::ISubsonicDataStoreInterface>> DataStores;
		};

	} // namespace SubsystemPrivate

	void USubsonicSubsystem::Initialize(FSubsystemCollectionBase& Collection)
	{
		Super::Initialize(Collection);

		Core::ISubsonicEventRegistry::Initialize(TUniquePtr<Core::ISubsonicEventRegistry>(new SubsystemPrivate::FSubsonicEventRegistry()));
	}

	void USubsonicSubsystem::Deinitialize()
	{
		Super::Deinitialize();
		Core::ISubsonicEventRegistry::Deinitialize();
	}

	USubsonicEventCollectionExecutor* USubsonicSubsystem::CreateExecutorBP(UObject* WorldContextObject, FName Name, const USubsonicEventCollection* InCollection)
	{
		if (InCollection && WorldContextObject)
		{
			Audio::FDeviceId DeviceId = INDEX_NONE;
			if (SubsystemPrivate::TryGetDeviceIdFromWorldObject(WorldContextObject, DeviceId))
			{
				return USubsonicEventCollectionExecutor::Create(*WorldContextObject, Name, *InCollection, DeviceId);
			}
		}

		return nullptr;
	}

	USubsonicEventCollectionExecutor* USubsonicSubsystemBlueprintLibrary::CreateExecutor(UObject* WorldContextObject, FName Name, const USubsonicEventCollection* Collection)
	{
		if (USubsonicSubsystem* Subsystem = GEngine ? GEngine->GetEngineSubsystem<USubsonicSubsystem>() : nullptr)
		{
			return Subsystem->CreateExecutorBP(WorldContextObject, Name, Collection);
		}

		return nullptr;
	}
} // namespace UE::Subsonic
