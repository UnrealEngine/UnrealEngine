// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Memory/MemoryFwd.h"
#include "CoreMinimal.h"

class FBulkDataBatchRequest;
class FIoBuffer;
class FRHICommandListBase;
class FRHIResourceReplaceBatcher;

class FRayTracingStreamableAsset
{
public:
	virtual uint32 GetRequestSize() const = 0;

	virtual void IssueRequest(FBulkDataBatchRequest& Request, FIoBuffer& RequestBuffer) = 0;
	virtual void InitWithStreamedData(FRHICommandListBase& RHICmdList, FMemoryView StreamedData) = 0;
	virtual void ReleaseForStreaming(FRHIResourceReplaceBatcher& Batcher) = 0;
};
