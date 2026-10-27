// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class FRHICommandListImmediate;

namespace RHIBindlessTests
{
	bool Test_ResourceCollection(FRHICommandListImmediate& RHICmdList);
	bool Test_DescriptorRange_SRV(FRHICommandListImmediate& RHICmdList);
	bool Test_DescriptorRange_UpdateWithOffset(FRHICommandListImmediate& RHICmdList);
	bool Test_DescriptorRange_UAV(FRHICommandListImmediate& RHICmdList);
	bool Test_DescriptorRange_SRV_And_UAV(FRHICommandListImmediate& RHICmdList);
	bool Test_DescriptorRange_MixedResourceTypes(FRHICommandListImmediate& RHICmdList);
	bool Test_DescriptorRange_BufferRename(FRHICommandListImmediate& RHICmdList);
	bool Test_DescriptorRange_ReplaceRenamedResource(FRHICommandListImmediate& RHICmdList);
	bool Test_DescriptorRange_ClearSlot(FRHICommandListImmediate& RHICmdList);
	bool Test_DescriptorRange_UniformBuffer(FRHICommandListImmediate& RHICmdList);
	bool Test_BindlessAccessibleUniformBuffer(FRHICommandListImmediate& RHICmdList);
	bool Test_DescriptorRange_BindlessUniformBuffer(FRHICommandListImmediate& RHICmdList);
}
