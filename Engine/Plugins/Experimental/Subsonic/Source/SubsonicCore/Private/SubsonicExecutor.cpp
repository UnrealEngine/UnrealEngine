// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicExecutor.h"

#include "ISubsonicEventRegistry.h"
#include "SubsonicCoreLog.h"
#include "SubsonicEventCollection.h"
#include "SubsonicHandles.h"


namespace UE::Subsonic::Core
{
	namespace ExecutorPrivate
	{
		constexpr uint32 InvalidId = static_cast<uint32>(INDEX_NONE);
		Audio::FDeviceId InvalidDeviceId = static_cast<Audio::FDeviceId>(INDEX_NONE);
	} // namespace ExecutorPrivate

	FSubsonicExecutor::FSubsonicExecutor()
		: DeviceId(ExecutorPrivate::InvalidDeviceId)
	{
	}

	FSubsonicExecutor::FSubsonicExecutor(FSubsonicExecutor&& InOther)
	{
		Unregister();

		CollectionAccessor = MoveTemp(InOther.CollectionAccessor);
		Parameters = MoveTemp(InOther.Parameters);

		DeviceId = InOther.DeviceId;
		InOther.DeviceId = ExecutorPrivate::InvalidDeviceId;

		ExecutorId = InOther.ExecutorId;
		InOther.ExecutorId = ExecutorPrivate::InvalidId;
	}

	FSubsonicExecutor::~FSubsonicExecutor()
	{
		Unregister();
	}

	FSubsonicExecutor& FSubsonicExecutor::operator=(FSubsonicExecutor&& InOther)
	{
		if (&InOther != this)
		{
			Unregister();

			CollectionAccessor = MoveTemp(InOther.CollectionAccessor);
			Parameters = MoveTemp(InOther.Parameters);

			DeviceId = InOther.DeviceId;
			InOther.DeviceId = ExecutorPrivate::InvalidDeviceId;

			ExecutorId = InOther.ExecutorId;
			InOther.ExecutorId = ExecutorPrivate::InvalidId;
		}

		return *this;
	}

	FSubsonicExecutor FSubsonicExecutor::Create(Audio::FDeviceId InDeviceId, FSubsonicExecutor::FCollectionAccessorPtr&& CollectionPtr)
	{
		static uint32 MaxExecutorId = ExecutorPrivate::InvalidId;
		FSubsonicExecutor NewHandle;
		NewHandle.CollectionAccessor = MoveTemp(CollectionPtr);
		NewHandle.ExecutorId = ++MaxExecutorId;
		NewHandle.DeviceId = InDeviceId;
		NewHandle.Register();
		return NewHandle;
	}

	FCollectionHandle FSubsonicExecutor::GetCollectionHandle() const
	{
		if (CollectionAccessor.IsValid())
		{
			return CollectionAccessor->GetHandle();
		}

		return FCollectionHandle();
	}

	Audio::FDeviceId FSubsonicExecutor::GetDeviceId() const
	{
		return DeviceId;
	}

	uint32 FSubsonicExecutor::GetId() const
	{
		return ExecutorId;
	}

	bool FSubsonicExecutor::ExecuteEvent(FName EventName) const
	{
		if (CollectionAccessor.IsValid())
		{
			if (const FSubsonicEventCollectionDefinition* Definition = CollectionAccessor->GetDefinition())
			{
				if (const FSubsonicEvent* Event = Definition->FindEvent(EventName))
				{
					if (Event->GetIsPublic())
					{
						const FCollectionHandle& CollectionHandle = CollectionAccessor->GetHandle();
						const FEventHandle EventHandle{ .Collection = CollectionHandle, .EventName = EventName };

						ISubsonicEventRegistry& Registry = ISubsonicEventRegistry::GetChecked();
						Registry.OnEventPreExecute(*this, EventHandle);
						Event->Execute(*this, EventHandle);
						Registry.OnEventPostExecute(*this, EventHandle);
						return true;
					}
				}

#if !NO_LOGGING
				const FString CollectionString =
#if WITH_EDITORONLY_DATA
					FString::Printf(TEXT(" in collection '%s'"), *CollectionAccessor->GetHandle().CollectionName.ToString());
#else // !WITH_EDITORONLY_DATA
					TEXT("");
#endif // !WITH_EDITORONLY_DATA

				UE_LOG(LogSubsonic, Warning, TEXT("Failed to execute event '%s'%s: Event not found or accessible (not public)."), *EventName.ToString(), *CollectionString);
#endif // !NO_LOGGING
			}
		}

		return false;
	}

	uint32 FSubsonicExecutor::GetInvalidId()
	{
		return ExecutorPrivate::InvalidId;
	}

	FSubsonicExecutor FSubsonicExecutor::GetInvalid()
	{
		return { };
	}

	bool FSubsonicExecutor::IsValid() const
	{
		return ExecutorId != ExecutorPrivate::InvalidId;
	}

	void FSubsonicExecutor::Register()
	{
		ISubsonicEventRegistry::GetChecked().OnExecutorRegistered(*this);
	}

	void FSubsonicExecutor::Unregister()
	{
		if (IsValid())
		{
			ISubsonicEventRegistry::GetChecked().OnExecutorUnregistered(*this);
		}

		CollectionAccessor.Reset();
		Parameters.Reset();
		ExecutorId = ExecutorPrivate::InvalidId;
	}

	void FSubsonicExecutor::SetParameters(FSubsonicParameterStore InParams)
	{
		Parameters = MoveTemp(InParams);
	}

	const FSubsonicParameterStore& FSubsonicExecutor::GetParameters() const
	{
		return Parameters;
	}

	FString FSubsonicExecutor::ToString() const
	{
		return FString::Printf(TEXT("Id: %u, DeviceId: %u"), ExecutorId, DeviceId);
	}
} // namespace UE::Subsonic::Core
