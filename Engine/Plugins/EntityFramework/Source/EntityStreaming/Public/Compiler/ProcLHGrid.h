// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GraphCompiler.h"

#if WITH_EDITOR
class FProcLHGrid : public FGraphCompiler::IProcessor
{
public:
	FProcLHGrid();

	virtual bool Execute(const FGraphCompiler& InCompiler, FGraphCompiler::FIntermediateGraphTree& InOutIGT) override;
};
#endif // WITH_EDITOR