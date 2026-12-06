// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/ToolCallContext.h"

class UAsyncFunctionResult;

namespace UE::ToolsetRegistry::Private
{
	void InstallToolCallContext(UAsyncFunctionResult& Result, TOptional<FToolCallContext> Context);
	TOptional<FToolCallContext> CopyToolCallContext(const UAsyncFunctionResult* Result);
}
