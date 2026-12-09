// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ToolsetRegistry/ToolCallContext.h"

class UAsyncFunctionResult;

namespace UE::ToolsetRegistry::Private
{
	void InstallToolCallContext(UAsyncFunctionResult& Result, TOptional<FToolCallContext> Context);
	TOptional<FToolCallContext> CopyToolCallContext(const UAsyncFunctionResult* Result);
}
