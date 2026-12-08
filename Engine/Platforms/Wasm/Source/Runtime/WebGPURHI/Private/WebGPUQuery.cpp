// Copyright Epic Games, Inc. All Rights Reserved.

#include "WebGPURHI.h"
#include "RHIUtilities.h"

FWebGPURenderQuery::FWebGPURenderQuery(int Index, wgpu::Buffer InResultsBuffer)
	: QueryIndex(Index)
	, ResultsBuffer(InResultsBuffer)
{
	printf("Creating Query: %d\n", QueryIndex);
}

FWebGPURenderQuery::~FWebGPURenderQuery()
{
	
}

FRenderQueryRHIRef FWebGPURHI::RHICreateRenderQuery(ERenderQueryType QueryType)
{
	return new FWebGPURenderQuery(0, QueryResultsBuffer);
}

void FWebGPURHI::RHIBeginRenderQuery(FRHIRenderQuery* RenderQueryRHI)
{
	check(QueryResultsBuffer.Get() != nullptr);
	
	FWebGPURenderQuery* Query = ResourceCast(RenderQueryRHI);
	Query->QueryIndex = NextQueryIndex++;
	Query->ResultsBuffer = QueryResultsBuffer;
	Pass.BeginOcclusionQuery(Query->QueryIndex);
	
}
void FWebGPURHI::RHIEndRenderQuery(FRHIRenderQuery* RenderQueryRHI)
{
	//FWebGPURenderQuery* Query = ResourceCast(RenderQueryRHI);
	Pass.EndOcclusionQuery();
}

bool FWebGPURHI::RHIGetRenderQueryResult(FRHIRenderQuery* RenderQueryRHI, uint64& OutResult, bool bWait, uint32 GPUIndex)
{
	FWebGPURenderQuery* Query = ResourceCast(RenderQueryRHI);

//	check(Query->ResultsBuffer.GetMapState() != wgpu::BufferMapState::Unmapped);
	if (Query->ResultsBuffer.GetMapState() != wgpu::BufferMapState::Mapped)
	{
		if (bWait)
		{
//			printf("Sleeping for query...\n");
			// BE BETTER
//			while (Query->ResultsBuffer.GetMapState() == wgpu::BufferMapState::Pending)
//			{
//				FPlatformProcess::Sleep(1);
//			}
//			printf("   Done!\n");
			OutResult = 1;
			return true;
		}
		else
		{
			return false;
		}
	}
	else
	{
		printf("OMG IT WAS DONE\n");
	}
	
	OutResult = ((uint64*)Query->ResultsBuffer.GetMappedRange())[Query->QueryIndex];
	return true;
}
