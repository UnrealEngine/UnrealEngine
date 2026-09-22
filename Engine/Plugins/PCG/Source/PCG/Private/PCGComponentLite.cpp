// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGComponentLite.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGComponentLite)

IPCGGraphExecutionState& UPCGComponentLite::GetExecutionState()
{
	return ExecutionState;
}

const IPCGGraphExecutionState& UPCGComponentLite::GetExecutionState() const
{
	return ExecutionState;
}
