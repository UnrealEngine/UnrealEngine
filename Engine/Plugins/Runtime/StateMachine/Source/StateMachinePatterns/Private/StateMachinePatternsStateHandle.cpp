// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateMachinePatternsStateHandle.h"

#include "StateMachine.state_handle.gen.ipp"
#include "StateMachinePatterns.gen.ipp"

namespace verse::StateMachine
{
	void MakeStateHandle(verse::state_handle& Handle)
	{
		static int64 NextId = 0;
		++NextId;
		Handle.Id = NextId;
	}
}
