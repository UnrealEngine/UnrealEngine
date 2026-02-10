// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicExecutor.h"

#include "Engine/Engine.h"
#include "SubsonicEventCollection.h"
#include "SubsonicHandles.h"
#include "SubsonicSubsystem.h"


namespace UE::Subsonic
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

		CollectionHandle = InOther.CollectionHandle;
		DeviceId = InOther.DeviceId;
		ExecutorId = InOther.ExecutorId;

		InOther.CollectionHandle = { };
		InOther.DeviceId = ExecutorPrivate::InvalidDeviceId;
		InOther.ExecutorId = ExecutorPrivate::InvalidId;
	}

	FSubsonicExecutor::~FSubsonicExecutor()
	{
		Unregister();
	}

	FSubsonicExecutor& FSubsonicExecutor::operator=(FSubsonicExecutor&& InOther)
	{
		Unregister();

		CollectionHandle = InOther.CollectionHandle;
		DeviceId = InOther.DeviceId;
		ExecutorId = InOther.ExecutorId;

		InOther.CollectionHandle = { };
		InOther.DeviceId = ExecutorPrivate::InvalidDeviceId;
		InOther.ExecutorId = ExecutorPrivate::InvalidId;

		return *this;
	}

	FSubsonicExecutor FSubsonicExecutor::Create(Audio::FDeviceId InDeviceId, FCollectionHandle CollectionHandle)
	{
		static uint32 MaxExecutorId = ExecutorPrivate::InvalidId;
		FSubsonicExecutor NewHandle;
		NewHandle.CollectionHandle = MoveTemp(CollectionHandle);
		NewHandle.ExecutorId = ++MaxExecutorId;
		NewHandle.DeviceId = InDeviceId;
		NewHandle.Register();
		return NewHandle;
	}

	FCollectionHandle FSubsonicExecutor::GetCollectionHandle() const
	{
		return CollectionHandle;
	}

	Audio::FDeviceId FSubsonicExecutor::GetDeviceId() const
	{
		return DeviceId;
	}

	uint32 FSubsonicExecutor::GetId() const
	{
		return ExecutorId;
	}

	void FSubsonicExecutor::ExecuteEvent(const FCollectionHandle& InCollection, FName EventName, const FSubsonicEvent& InEvent) const
	{
		const FEventHandle EventHandle
		{
			.Collection = InCollection,
			.EventName = EventName
		};

		if (GEngine)
		{
			if (USubsonicSubsystem* Subsystem = GEngine->GetEngineSubsystem<USubsonicSubsystem>())
			{
				Subsystem->OnEventPreExecute(*this, EventHandle);
			}
		}

		InEvent.Execute(*this, EventHandle);

		if (GEngine)
		{
			if (USubsonicSubsystem* Subsystem = GEngine->GetEngineSubsystem<USubsonicSubsystem>())
			{
				Subsystem->OnEventPostExecute(*this, EventHandle);
			}
		}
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
		if (GEngine)
		{
			if (USubsonicSubsystem* Subsystem = GEngine->GetEngineSubsystem<USubsonicSubsystem>())
			{
				Subsystem->OnExecutorRegistered(*this);
			}
		}
	}

	void FSubsonicExecutor::Unregister()
	{
		if (GEngine && IsValid())
		{
			if (USubsonicSubsystem* Subsystem = GEngine->GetEngineSubsystem<USubsonicSubsystem>())
			{
				Subsystem->OnExecutorUnregistered(*this);
			}
		}

		ExecutorId = ExecutorPrivate::InvalidId;
	}

	FString FSubsonicExecutor::ToString() const
	{
		return FString::Printf(TEXT("Id: %u, DeviceId: %u"), ExecutorId, DeviceId);
	}
} // namespace UE::Subsonic