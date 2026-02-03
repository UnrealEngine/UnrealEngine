// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDeviceManager.h"
#include "AudioDevice.h"
#include "HAL/Platform.h"
#include "Misc/CoreDefines.h"
#include "Templates/TypeHash.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "SubsonicHandles.generated.h"

#define UE_API SUBSONIC_API


UENUM(BlueprintType)
enum class ESubsonicExecutionScope : uint8
{
	Global,
	Collection,
	Event,
	Action
};


namespace UE::Subsonic
{
	struct FCollectionHandle
	{
#if WITH_EDITORONLY_DATA
		// Owning Collection definition's name (for logging/debugging)
		FName CollectionName;
#endif // WITH_EDITORONLY_DATA

		// Owning Collection's instance id
		uint32 CollectionId = static_cast<uint32>(INDEX_NONE);

		// DeviceId corresponding to which audio device to execute event on.
		Audio::FDeviceId DeviceId = static_cast<Audio::FDeviceId>(INDEX_NONE);

		// Id of calling context executor. May be unset if handle context does not require it.
		uint32 ExecutorId = static_cast<uint32>(INDEX_NONE);

		template <typename SubsystemType>
		SubsystemType* FindDeviceSubsystem() const
		{
			if (FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get())
			{
				FAudioDevice* AudioDevice = nullptr;
				if (DeviceId == INDEX_NONE)
				{
					AudioDevice = DeviceManager->GetMainAudioDeviceRaw();
				}
				else
				{
					AudioDevice = DeviceManager->GetAudioDeviceRaw(DeviceId);
				}

				if (AudioDevice)
				{
					return AudioDevice->GetSubsystem<SubsystemType>();
				}
			}

			return nullptr;
		}

		friend uint32 GetTypeHash(const FCollectionHandle& Handle)
		{
			const uint32 Hash1 = HashCombineFast(GetTypeHash(Handle.CollectionId), GetTypeHash(Handle.ExecutorId));
			return HashCombineFast(Hash1, GetTypeHash(Handle.DeviceId));
		}

		friend bool operator==(const FCollectionHandle& A, const FCollectionHandle& B)
		{
			return A.ExecutorId == B.ExecutorId
				&& A.CollectionId == B.CollectionId
				&& A.DeviceId == B.DeviceId;
		}

		FString ToString() const
		{
#if WITH_EDITORONLY_DATA
			return FString::Printf(TEXT("%s(%u, Exec: %u)"), *CollectionName.ToString(), CollectionId, ExecutorId);
#else // !WITH_EDITORONLY_DATA
			return FString::Printf(TEXT("%u, Exec: %u"), CollectionId, ExecutorId);
#endif // !WITH_EDITORONLY_DATA
		}
	};

	struct FEventHandle
	{
		FCollectionHandle Collection;

		// Owning event name
		FName EventName;

		friend uint32 GetTypeHash(const FEventHandle& Handle)
		{
			return HashCombineFast(GetTypeHash(Handle.Collection), GetTypeHash(Handle.EventName));
		}

		friend bool operator==(const FEventHandle& A, const FEventHandle& B)
		{
			return A.Collection == B.Collection && A.EventName == B.EventName;
		}

		FString ToString() const
		{
			return FString::Printf(TEXT("%s/%s"), *Collection.ToString(), *EventName.ToString());
		}
	};

	struct FActionHandle
	{
		FEventHandle Event;

		// Owning action's index within a given event
		int32 Index = INDEX_NONE;

		friend uint32 GetTypeHash(const FActionHandle& Handle)
		{
			return HashCombineFast(GetTypeHash(Handle.Event), GetTypeHash(Handle.Index));
		}

		friend bool operator==(const FActionHandle& A, const FActionHandle& B)
		{
			return A.Event == B.Event && A.Index == B.Index;
		}

		FString ToString() const
		{
			return FString::Printf(TEXT("%s[%i]"), *Event.ToString(), Index);
		}
	};
} // namespace UE::Subsonic

#undef UE_API
