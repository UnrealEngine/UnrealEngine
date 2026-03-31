// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDefines.h"
#include "AudioDevice.h"
#include "HAL/Platform.h"
#include "Misc/CoreDefines.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "Templates/TypeHash.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

#include "SubsonicExecutor.generated.h"


// Forward Declarations
struct FSubsonicEvent;
struct FSubsonicEventCollectionDefinition;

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
	// Forward Declarations
	class USubsonicSubsystem;

	// Execution object that tracks explicit execution context for any caller of events related to a given collection.
	// RAII design that automatically registers and unregisters with the Subsonic Subsystem, and by extension,
	// any implemented and active subscribers.  This enables subscribers to track and manage data related to
	// event requests from a given executor instance in a data-oriented fashion.
	struct FSubsonicExecutor final
	{
	private:
		FSubsonicExecutor();
		FSubsonicExecutor(const FSubsonicExecutor&) = delete;

	public:
		FSubsonicExecutor(FSubsonicExecutor&&);
		FSubsonicExecutor& operator=(const FSubsonicExecutor& InOther) = delete;
		UE_API ~FSubsonicExecutor();

		UE_API FSubsonicExecutor& operator=(FSubsonicExecutor&& InOther);

		// Interface for providing a collection definition. Abstracted to enable
		// supporting either UObject reflection ownership or as a generic native implementation
		// of Executor.
		struct ICollectionAccessor
		{
			virtual ~ICollectionAccessor() = default;

			virtual const FSubsonicEventCollectionDefinition* GetDefinition() const = 0;
			virtual FCollectionHandle GetHandle() const = 0;
		};
		using FCollectionAccessorPtr = TUniquePtr<ICollectionAccessor>;

		UE_API static FSubsonicExecutor Create(Audio::FDeviceId InDeviceId, FCollectionAccessorPtr&& CollectionPtr);

		UE_API void ExecuteEvent(FName EventName) const;

		UE_API static uint32 GetInvalidId();
		UE_API static FSubsonicExecutor GetInvalid();

		UE_API FCollectionHandle GetCollectionHandle() const;
		UE_API Audio::FDeviceId GetDeviceId() const;
		UE_API uint32 GetId() const;

		UE_API bool IsValid() const;

		UE_API FString ToString() const;

		// Unregisters Executor from the SubsonicSubsystem (and by extension all subscribers), reporting
		// to and releasing all subscriber data keyed off the given executor. Id is cleared, leaving
		// local executor in invalid state.
		UE_API void Unregister();

		// Sets trigger-time parameters on this executor. Actions will merge these with their
		// authored parameters when Execute() is called. Cleared on Unregister().
		UE_API void SetParameters(FSubsonicParameterStore InParams);

		// Returns the current trigger-time parameter store.
		UE_API const FSubsonicParameterStore& GetParameters() const;

	private:
		// Registers Executor with the SubsonicSubsystem (and by extension all subscribers).
		void Register();

		// Pointer to associated collection accessor.
		FCollectionAccessorPtr CollectionAccessor;

		// DeviceId corresponding to which audio device to execute event on.
		Audio::FDeviceId DeviceId;

		// Id of calling context executor.
		uint32 ExecutorId = GetInvalidId();

		// Trigger-time parameters stored here before ExecuteEvent is called.
		FSubsonicParameterStore Parameters;
	};

	// Key consisting of executor and scoped handle (ex. CollectionHandle, EventHandle, ActionHandle).
	// Essentially a pair of both values that is easily readable, hashable, and provided as convenience
	// functionality for subscribers to organize data based in hashed collection related to execution context.
	template <typename ScopeHandleType>
	struct TScopeKey
	{
		uint32 ExecutorId = FSubsonicExecutor::GetInvalidId();
		Audio::FDeviceId DeviceId = INDEX_NONE;
		ScopeHandleType ScopeHandle;

		TScopeKey() = default;
		TScopeKey(const FSubsonicExecutor& InExecutor, ScopeHandleType InScopeHandle)
			: ExecutorId(InExecutor.GetId())
			, DeviceId(InExecutor.GetDeviceId())
			, ScopeHandle(MoveTemp(InScopeHandle))
		{
		}

		template <typename SubsystemType>
		SubsystemType* FindDeviceSubsystem() const
		{
			const FAudioDevice* AudioDevice = nullptr;
			if (const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get())
			{
				if (DeviceId == INDEX_NONE)
				{
					AudioDevice = DeviceManager->GetMainAudioDeviceRaw();
				}
				else
				{
					AudioDevice = DeviceManager->GetAudioDeviceRaw(DeviceId);
				}
			}

			if (AudioDevice)
			{
				return AudioDevice->GetSubsystem<SubsystemType>();
			}

			return nullptr;
		}

		friend uint32 GetTypeHash(const TScopeKey<ScopeHandleType>& Key)
		{
			const uint32 Hash1 = HashCombineFast(Key.ExecutorId, GetTypeHash(Key.DeviceId));
			return HashCombineFast(Hash1, GetTypeHash(Key.ScopeHandle));
		}

		friend bool operator==(const TScopeKey<ScopeHandleType>& A, const TScopeKey<ScopeHandleType>& B)
		{
			return A.ExecutorId == B.ExecutorId && A.ScopeHandle == B.ScopeHandle && A.DeviceId == B.DeviceId;
		}

		FString ToString() const
		{
			return FString::Printf(TEXT("%s [ExecId: %u, AudioDevice Id: %u]"), *ScopeHandle.ToString(), ExecutorId, DeviceId);
		}
	};

	using FCollectionScopeKey = TScopeKey<FCollectionHandle>;
	using FEventScopeKey = TScopeKey<FEventHandle>;
	using FActionScopeKey = TScopeKey<FActionHandle>;
} // namespace UE::Subsonic

#undef UE_API
