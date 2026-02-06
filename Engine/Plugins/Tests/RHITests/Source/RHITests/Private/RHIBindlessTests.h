// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class FRHICommandListImmediate;

namespace RHIBindlessTests
{
	bool Test_ResourceCollection(FRHICommandListImmediate& RHICmdList);
	bool Test_DescriptorRange(FRHICommandListImmediate& RHICmdList);
}
