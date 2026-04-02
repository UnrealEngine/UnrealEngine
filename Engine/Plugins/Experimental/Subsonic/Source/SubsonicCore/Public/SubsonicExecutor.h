// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDefines.h"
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

#define UE_API SUBSONICCORE_API


UENUM(BlueprintType)
enum class ESubsonicExecutionScope : uint8
{
	Global,
	Collection,
	Event,
	Action
};


namespace UE::Subsonic::Core
{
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

		struct ICollectionAccessor
		{
			virtual ~ICollectionAccessor() = default;

			virtual const FSubsonicEventCollectionDefinition* GetDefinition() const = 0;
			virtual FCollectionHandle GetHandle() const = 0;
		};
		using FCollectionAccessorPtr = TUniquePtr<ICollectionAccessor>;

		UE_API static FSubsonicExecutor Create(Audio::FDeviceId InDeviceId, FCollectionAccessorPtr&& CollectionPtr);

		UE_API bool ExecuteEvent(FName EventName) const;

		UE_API static uint32 GetInvalidId();
		UE_API static FSubsonicExecutor GetInvalid();

		UE_API FCollectionHandle GetCollectionHandle() const;
		UE_API Audio::FDeviceId GetDeviceId() const;
		UE_API uint32 GetId() const;

		UE_API bool IsValid() const;

		UE_API FString ToString() const;

		UE_API void Unregister();

		// Sets trigger-time parameters on this executor. Actions will merge these with their
		// authored parameters when Execute() is called. Cleared on Unregister().
		UE_API void SetParameters(FSubsonicParameterStore InParams);

		// Returns the current trigger-time parameter store.
		UE_API const FSubsonicParameterStore& GetParameters() const;

	private:
		void Register();

		FCollectionAccessorPtr CollectionAccessor;

		Audio::FDeviceId DeviceId;

		uint32 ExecutorId = GetInvalidId();

		// Trigger-time parameters stored here before ExecuteEvent is called.
		FSubsonicParameterStore Parameters;
	};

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
} // namespace UE::Subsonic::Core

#undef UE_API // SUBSONICCORE_API
