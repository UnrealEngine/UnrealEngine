// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GraphCompiler.h"

#if WITH_EDITOR
class FProcDumpHText : public FGraphCompiler::IProcessor
{
public:
	FProcDumpHText(const TCHAR* InTaskName);

	virtual bool Execute(const FGraphCompiler& InCompiler, FGraphCompiler::FIntermediateGraphTree& InIGT) override;

protected:
	const FString TaskName;
};
#endif // WITH_EDITOR