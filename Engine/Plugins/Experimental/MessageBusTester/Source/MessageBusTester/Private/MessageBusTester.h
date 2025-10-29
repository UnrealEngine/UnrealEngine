// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IMessageBusTester.h"

#include "Containers/Ticker.h"

#include "DiscoveredTester.h"
#include "IMessageContext.h"
#include "UObject/ObjectMacros.h"

#include <atomic>
#include "Async/Future.h"

class FMessageEndpoint;

/**
 * Implementation of the MessageBus Tester
 */
class FMessageBusTester : public IMessageBusTester
{
public:

	FMessageBusTester() = default;
	FMessageBusTester(const FMessageBusTester&) = delete;
	FMessageBusTester& operator=(const FMessageBusTester&) = delete;
	virtual ~FMessageBusTester();

	//~Begin IMessageBusTester interface
	virtual bool IsActive() const override { return State == EMessageBusTesterState::Active; }
	virtual FOnDiscoveredTesterListChanged& OnDiscoveredTesterListChanged() override { return DiscoveredTesterListChangedDelegate; }
	virtual FOnTestPlanChanged& OnTestPlanChanged() override { return TestPlanChangedDelegate; }
	virtual TConstArrayView<TSharedPtr<FDiscoveredTester, ESPMode::ThreadSafe>> GetDiscoveredTesters() const override
	{
		return MakeArrayView(DiscoveredTesters);
	}

	virtual bool IsRunning() const override
	{
		return TesterEndpoint.IsValid();		
	}
	virtual bool StartSystem() override
	{
		Start();
		return true;
	}
	virtual bool StopSystem() override
	{
		Stop();
		return true;
	}
		
	virtual bool ClearLostTesters() override;		
	virtual const FMessageBusTestPlan& GetTestPlan() const override { return TestPlan; }
	virtual void AddTestPlanItem(FTestPlanItem NewItem) override;
	virtual void RemoveTestPlanItem(int32 Index) override;

	virtual bool StartTest() override;
	virtual bool StopTest() override;
	virtual EMessageBusTesterState GetState() const override { return State; }
	//~End IMessageBusTester


	void Initialize();
	void Start();
	void Stop();

private:

	/** Sends a message using messagebus to connected providers */
	bool SendMessageInternal(FTesterBaseMessage* Payload, UScriptStruct* Type, const TArray<FMessageAddress>& Addresses, EMessageBusTesterMessageFlags InFlags) const;

	void HandleDiscoveryMessage(const FTesterDiscoveryMessage& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleDiscoveredTester(const FGuid& Identifier, const FTesterInstanceDescriptor& Descriptor,
	                            const FMessageAddress& Address);
	bool AddTester(const FGuid& Identifier, const FTesterInstanceDescriptor& Descriptor,
	               const FMessageAddress& Address);
	void FillTesterDescription(const FGuid& Identifier, const FTesterInstanceDescriptor& NewDescriptor,
	                           const FMessageAddress& NewAddress, TSharedPtr<FDiscoveredTester, ESPMode::ThreadSafe>& OutEntry) const;
	void HandleKeepAlive(const FTesterKeepAliveMessage& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleStartTest(const FTesterStartTestMessage& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleStopTest(const FTesterStopTestMessage& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandlePayloadMessage(const FTestPayloadMessage& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandlePayloadReceptionMessage(const FTestPayloadReceptionMessage& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	
	/**  */
	bool Tick(float DeltaTime);

	/** Updates each provider's state based on last communication timestamp */
	void UpdateDiscoveredTester();

	/** Broadcasts a discovery message to find new providers and also keep communication active with all providers */
	void SendDiscoveryMessage();

	/** Shutdowns monitor before everything has exited. Let know providers that we're out */
	void OnPreExit();

	void UpdateTestSequence();

	/** Generic send message to support constructor parameters directly and temp object created */
	template<typename MessageType>
	bool SendMessage(MessageType* Payload, EMessageBusTesterMessageFlags Flags)
	{
		static_assert(TIsDerivedFrom<MessageType, FTesterBaseMessage>::IsDerived, "MessageType must be a FTesterBaseMessage derived UStruct.");

		FScopeLock Lock(&DiscoveredTesterCriticalSection);

		TArray<FMessageAddress> TestersAddress;
		TestersAddress.Reserve(DiscoveredTesters.Num());
		for (const TSharedPtr<FDiscoveredTester, ESPMode::ThreadSafe>& Tester : DiscoveredTesters)
		{
			if (Tester->ConnectionState == EDiscoveredTesterConnectionState::Connected)
			{
				TestersAddress.Add(Tester->Address);
			}
		}
		return SendMessageInternal(Payload, MessageType::StaticStruct(), TestersAddress, Flags);
	}
	
	/** Generic send message to support constructor parameters directly and temp object created */
	template<typename MessageType>
	bool SendMessage(MessageType* Payload, const TArray<FMessageAddress>& Addresses, EMessageBusTesterMessageFlags Flags)
	{
		static_assert(TIsDerivedFrom<MessageType, FTesterBaseMessage>::IsDerived, "MessageType must be a FTesterBaseMessage derived UStruct.");
		return SendMessageInternal(Payload, MessageType::StaticStruct(), Addresses, Flags);
	}

	void KeepAliveTask();

	void SetupTestPlan();

private:

	/** Endpoint used to communicate with other testers */
	TSharedPtr<FMessageEndpoint, ESPMode::ThreadSafe> TesterEndpoint;

	TArray<TSharedPtr<FDiscoveredTester, ESPMode::ThreadSafe>> DiscoveredTesters;

	/** List of providers we received discovery response from that were not usable (wrong version, session id...) */
	TArray<FGuid> InvalidTesters;

	/** Timestamp when we last sent a discovery message */
	double LastSentDiscoveryMessage = 0.0;

	/** Handle to our ticking delegate. */
	FTSTicker::FDelegateHandle TickerHandle;

	/** This tester identifier */
	FGuid Identifier;

	/** DiscoveryMessage built once and broadcasted periodically */
	FTesterDiscoveryMessage CachedDiscoveryMessage;

	EMessageBusTesterState State = EMessageBusTesterState::Idle;

	FCriticalSection DiscoveredTesterCriticalSection;

	std::atomic<bool> bShouldSendKeepAlive = false;
		
	TFuture<void> KeepAliveTaskFuture;
	FEvent* KeepAliveEvent = nullptr;

	FOnDiscoveredTesterListChanged DiscoveredTesterListChangedDelegate;
	FOnTestPlanChanged TestPlanChangedDelegate;

	FMessageBusTestPlan TestPlan;

	struct FTestPlanItemTracker
	{
		FTestPlanItem ItemDescription;
		TMap<FGuid, int32> SentPayloadIds;
		double LastPayloadSentTimestamp = 0.0;
	};
	TArray<FTestPlanItemTracker> TestPlanItemTrackers;
};
