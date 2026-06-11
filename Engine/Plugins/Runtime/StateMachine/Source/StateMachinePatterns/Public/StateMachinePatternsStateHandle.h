// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateMachine.state_handle.gen.h"

namespace verse
{
	struct state_handle
	{
		STATE_HANDLE_BODY();
		int64 Id = 0;
	};
}
