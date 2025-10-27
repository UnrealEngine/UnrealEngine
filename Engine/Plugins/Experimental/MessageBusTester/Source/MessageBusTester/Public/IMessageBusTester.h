// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "MessageBusTesterCommon.h"

class FDiscoveredTester;

#define UE_API MESSAGEBUSTESTER_API 
/**
 * Interface for the MessageBusTester */
class IMessageBusTester
{
public:

	UE_API virtual ~IMessageBusTester() {}
	
	/**
	 * Returns true if tester is active
	 */
	UE_API virtual bool IsActive() const = 0;

	UE_API virtual TConstArrayView<TSharedPtr<FDiscoveredTester, ESPMode::ThreadSafe>> GetDiscoveredTesters() const = 0;

	/** Clear any lost testers and return true if any were removed. */
	UE_API virtual bool ClearLostTesters() = 0;
	
	UE_API virtual const FMessageBusTestPlan& GetTestPlan() const = 0;
	UE_API virtual bool StartTest() = 0;
	UE_API virtual bool StopTest() = 0;
	UE_API virtual void AddTestPlanItem(FTestPlanItem NewItem) = 0;
	UE_API virtual void RemoveTestPlanItem(int32 Index) = 0;
	UE_API virtual EMessageBusTesterState GetState() const = 0;

	DECLARE_MULTICAST_DELEGATE(FOnDiscoveredTesterListChanged);
	UE_API virtual FOnDiscoveredTesterListChanged& OnDiscoveredTesterListChanged() = 0;

	DECLARE_MULTICAST_DELEGATE(FOnTestPlanChanged);
	UE_API virtual FOnTestPlanChanged& OnTestPlanChanged() = 0;
};

#undef UE_API
