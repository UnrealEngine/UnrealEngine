// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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