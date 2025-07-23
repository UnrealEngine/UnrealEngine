// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataLinkProcessor.h"
#include "DataLinkExecutor.h"

FDataLinkProcessorContext::FDataLinkProcessorContext(const FDataLinkExecutor& InExecutor)
	: Executor(InExecutor)
{
}

FStringView FDataLinkProcessorContext::GetContextName() const
{
	return Executor.GetContextName();
}

UObject* FDataLinkProcessorContext::GetContextObject() const
{
	return Executor.GetContextObject();
}

void UDataLinkProcessor::ProcessOutput(FDataLinkProcessorContext& InContext, FConstStructView InOutputDataView)
{
	OnProcessOutput(InContext, InOutputDataView);
}
