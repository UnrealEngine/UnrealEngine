// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDefines.h"
#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "Templates/SharedPointer.h"
#include "Templates/SharedPointerInternals.h"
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
	Executor
};


namespace UE::Subsonic::Core
{
	/**
	 * Execution object that tracks explicit execution context for any caller of events related to a
	 * given collection. RAII: Create registers with the Subsonic Event Registry and by extension
	 * every subscriber on the matching audio device, and Unregister (also called by the destructor)
	 * fans the unregistration that makes those subscribers release the state they keyed to this
	 * executor. That teardown is the only reliable release point -- dropping the executor without
	 * it leaks audio components and generator sources for the process lifetime.
	 *
	 * The collection is reached through an ICollectionAccessor indirection rather than a raw
	 * pointer, so a UObject-backed asset and a transient native definition present the same
	 * interface.
	 *
	 * ExecuteEvent resolves across the effective set in the editor and against local storage in
	 * cooked builds (where inheritance was already flattened), gates on the event being Public, and
	 * brackets dispatch with the registry's pre/post callbacks.
	 *
	 * Parent is a weak pointer used only where the actor-based audio component path needs an outer,
	 * such as attenuation and component attachment. Actions should not otherwise reach for it.
	 */
	struct FSubsonicExecutor final : public TSharedFromThis<FSubsonicExecutor>
	{
	private:
		template <typename ObjectType, ESPMode Mode>
		friend class SharedPointerInternals::TIntrusiveReferenceController;

		FSubsonicExecutor();
		FSubsonicExecutor(const FSubsonicExecutor&) = delete;
		FSubsonicExecutor(FSubsonicExecutor&&) = delete;
		FSubsonicExecutor& operator=(const FSubsonicExecutor& InOther) = delete;
		FSubsonicExecutor& operator=(FSubsonicExecutor&& InOther) = delete;

	public:
		~FSubsonicExecutor();

		struct ICollectionAccessor
		{
			virtual ~ICollectionAccessor() = default;

			virtual const FSubsonicEventCollectionDefinition* GetDefinition() const = 0;
			virtual FCollectionHandle GetHandle() const = 0;
		};
		using FCollectionAccessorPtr = TUniquePtr<ICollectionAccessor>;

		UE_API static TSharedRef<FSubsonicExecutor> Create(::Audio::FDeviceId InDeviceId, FCollectionAccessorPtr&& CollectionPtr, UObject* Parent);

		UE_API bool ExecuteEvent(FName EventName, const FSubsonicParameterStore& InParameters) const;

		UE_INTERNAL UE_API UObject* GetParent() const;

		UE_API static uint32 GetInvalidId();

		UE_API const FSubsonicEventCollectionDefinition* GetCollection() const;
		UE_API FCollectionHandle GetCollectionHandle() const;
		UE_API ::Audio::FDeviceId GetDeviceId() const;
		UE_API uint32 GetId() const;

		UE_API bool IsValid() const;

		UE_API FString ToString() const;

		UE_API void Unregister();

		UE_API void SetParameters(FSubsonicParameterStore NewParameters, ESubsonicParameterSetMode Mode = ESubsonicParameterSetMode::Merge);

		// Empties the executor parameter store.
		UE_API void ClearParameters();

		// Removes one parameter from the executor parameter store. SanitizedBagName must already be in
		// FInstancedPropertyBag's sanitized form.
		UE_API void ClearParameter(FName SanitizedBagName);

		// Returns the top-level executor parameter store.
		UE_API const FSubsonicParameterStore& GetParameters() const;

	private:
		void Register();

		FCollectionAccessorPtr CollectionAccessor;

		::Audio::FDeviceId DeviceId;

		uint32 ExecutorId = GetInvalidId();

		FSubsonicParameterStore Parameters;

		TWeakObjectPtr<UObject> Parent;
	};

	/**
	 * Per-dispatch carrier assembled by FSubsonicEvent::Execute and threaded to every action in the
	 * event. Holds the ordered parameter stores an action resolves against, plus the UScriptStruct
	 * of the action currently being dispatched, which GetParameter needs for its reflection
	 * fallback.
	 */
	struct FExecutorContext
	{
		// Ordered parameter store pointers, most-specific-first. 8 inline slots avoid a per-dispatch
		// allocation: 4 fixed scopes plus typical ancestor depth.
		TArray<const FSubsonicParameterStore*, TInlineAllocator<8>> ParameterStores;

		// UScriptStruct of the action currently being dispatched, updated per action.
		const UScriptStruct* ActionScriptStruct = nullptr;
	};

	// Key consisting of executor ID and Audio DeviceId (holds CollectionHandle in builds with logging
	// enabled for debugging). Provides easily readable, hashable key while not providing direct executor 
	// access, enabling subscribers to organize data based in hashed executor scope related to execution context.
	struct FExecutorScopeKey
	{
		uint32 ExecutorId = FSubsonicExecutor::GetInvalidId();
		::Audio::FDeviceId DeviceId = INDEX_NONE;

#if !NO_LOGGING
		FCollectionHandle CollectionHandle;
#endif // !NO_LOGGING

		FExecutorScopeKey() = default;
		FExecutorScopeKey(const FSubsonicExecutor& InExecutor)
			: ExecutorId(InExecutor.GetId())
			, DeviceId(InExecutor.GetDeviceId())
#if !NO_LOGGING
			, CollectionHandle(InExecutor.GetCollectionHandle())
#endif // !NO_LOGGING
		{
		}

		friend uint32 GetTypeHash(const FExecutorScopeKey& Key)
		{
			return HashCombineFast(Key.ExecutorId, GetTypeHash(Key.DeviceId));
		}

		friend bool operator==(const FExecutorScopeKey& A, const FExecutorScopeKey& B)
		{
			return A.ExecutorId == B.ExecutorId && A.DeviceId == B.DeviceId;
		}

		FString ToString() const
		{
#if NO_LOGGING
			return FString::Printf(TEXT("ExecId: %u, AudioDevice Id: %u"), ExecutorId, DeviceId);
#else // !NO_LOGGING
			return FString::Printf(TEXT("%s [ExecId: %u, AudioDevice Id: %u]"), *CollectionHandle.ToString(), ExecutorId, DeviceId);
#endif // !NO_LOGGING
		}
	};
} // namespace UE::Subsonic::Core

#undef UE_API // SUBSONICCORE_API
