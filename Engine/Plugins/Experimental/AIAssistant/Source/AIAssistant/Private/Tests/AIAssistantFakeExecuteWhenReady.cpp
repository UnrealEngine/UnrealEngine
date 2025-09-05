// Copyright Epic Games, Inc. All Rights Reserved.
	

#include "AIAssistantFakeExecuteWhenReady.h"

#include "AIAssistantExecuteWhenReady.h"


UE::AIAssistant::FFakeExecuteWhenReady::FFakeExecuteWhenReady(ETestMode InTestMode) :
	TestMode(InTestMode)
{
}


void UE::AIAssistant::FFakeExecuteWhenReady::SetFakeStateCount(const int32 InFakeStateCount)
{
	FakeStateCount = InFakeStateCount;
}


UE::AIAssistant::FExecuteWhenReady::EReadyState UE::AIAssistant::FFakeExecuteWhenReady::GetReadyState()
{
	if (TestMode == ExecuteWhenStateHitsValue)
	{
		return (FakeStateCount == FakeStateTransitionCount ? EReadyState::Execute : EReadyState::Wait);
	}
	else if (TestMode == RejectWhenStateHitsValue)
	{
		return (FakeStateCount == FakeStateTransitionCount ? EReadyState::Reject : EReadyState::Wait);
	}
	else 
	{
		return EReadyState::Wait;
	}
}
