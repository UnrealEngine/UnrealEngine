// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "AsyncGameplayMessageSystem.h"
#include "AsyncMessageSystemTests.generated.h"

USTRUCT()
struct FTest_Payload_A
{
	GENERATED_BODY()

	UPROPERTY()
	int32 IncrementAmount = 78;

	UPROPERTY()
	FString SomeName = TEXT("Test string");

	UPROPERTY()
	float Bar = 123.0f;
};

struct FAsyncMessage;

UCLASS(NotBlueprintable)
class UTestAsyncObject : public UObject
{
	GENERATED_BODY()

public:
	
	void CallbackFunction(const FAsyncMessage& Message);

	UPROPERTY()
	int32 TestValue = 5;
	
};

namespace UE::AsyncMessageSystem
{
	// Test message system interface impl
	class FTestMessageSystem : public FAsyncMessageSystemBase
	{
	protected:
		virtual void Startup_Impl() override
		{
			bHasStarted = true;
		}

		virtual void Shutdown_Impl() override
		{
			bHasShutdown = true;
		}

		virtual void PostQueueMessage(const FAsyncMessageId MessageId, const TSet<FAsyncMessageBindingOptions>& OptionsBoundTo) override
		{
			// Dont do anything by default here in this simple test message system
		}
		
		bool bHasStarted = false;
		bool bHasShutdown = false;	

	public:
		const bool HasStarted() const { return bHasStarted; }
		const bool HasShutdown() const { return bHasShutdown && bIsShuttingDown; }
		
		/**
		 * Returns true if the handle currently has any listeners bound to it in the message map
		 */
		bool IsHandleBound(const FAsyncMessageHandle& Handle) const;

		uint32 GetNumberOfListeners() const;
		
		void RunOnce()
		{
			ProcessMessageQueueForBinding(FAsyncMessageBindingOptions{});
		}

		void Test_Shutdown()
		{
			Shutdown();
		}

		FAsyncMessageHandle GenerateTestHandle();
	};
}

USTRUCT()
struct FNested_Payload
{
	GENERATED_BODY()
	TWeakPtr<UE::AsyncMessageSystem::FTestMessageSystem> MessageSystem = nullptr;
};