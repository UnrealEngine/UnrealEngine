// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "Engine/World.h"

#include "AsyncMessageWorldSubsystem.generated.h"

class FAsyncMessageSystemBase;

/**
 * A world subsystem which will create a unique message system per-world
 * and allow for easy access to the message system interface for gameplay code.
 *
 * An example of using the message system like this is:
 *
 * if (TSharedPtr<IAsyncMessageSystem> Sys = UAsyncMessageWorldSubsystem::GetSharedMessageSystem(GetWorld()))
 * {
 *		Sys->QueueMessageForBroadcast(MessageId, YourPayloadData);
 * }
 */
UCLASS()
class ASYNCMESSAGESYSTEM_API UAsyncMessageWorldSubsystem :
	public UWorldSubsystem
{

GENERATED_BODY()

public:

	template<class TMessageSystemType = FAsyncMessageSystemBase>
	static TSharedPtr<TMessageSystemType> GetSharedMessageSystem(const UWorld* InWorld)
	{
		static_assert(std::is_base_of<FAsyncMessageSystemBase, TMessageSystemType>::value, "TMessageSystemType not derived from FAsyncMessageSystemBase");

		if (InWorld)
		{
			if (const UAsyncMessageWorldSubsystem* Sys = InWorld->GetSubsystem<UAsyncMessageWorldSubsystem>())
			{
				return Sys->GetSharedMessageSystem<TMessageSystemType>();	
			}
		}
	
		return nullptr;
	}

	template<class TMessageSystemType = FAsyncMessageSystemBase>
	TSharedPtr<TMessageSystemType> GetSharedMessageSystem() const
	{
		static_assert(std::is_base_of<FAsyncMessageSystemBase, TMessageSystemType>::value, "TMessageSystemType not derived from FAsyncMessageSystemBase");

		return StaticCastSharedPtr<TMessageSystemType>(MessageSystem);
	}
	
protected:

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	void InitMessageSystem();
	void ShutdownMessageSystem();

	/**
	 * Instance of the message system for this world subsystem. This shares the lifetime of this subsystem
	 * and will be released in ShutdownMessageSystem, upon Deinitialize of this subsystem.
	 */
	TSharedPtr<FAsyncMessageSystemBase, ESPMode::ThreadSafe> MessageSystem = nullptr;
};
