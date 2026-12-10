// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	OpenGLUniformBuffer.cpp: OpenGL Uniform buffer RHI implementation.
=============================================================================*/

#include "CoreMinimal.h"
#include "Stats/Stats.h"
#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "RHI.h"
#include "OpenGLDrv.h"
#include "OpenGLDrvPrivate.h"
#include "Misc/ScopeLock.h"
#include "ShaderParameterStruct.h"
#include <atomic>

#define NUM_POOL_BUCKETS 45

#define NUM_SAFE_FRAMES 3

static const uint32 UniformBufferSizeBuckets[NUM_POOL_BUCKETS] = {
	16,32,48,64,80,96,112,128,	// 16-byte increments
	160,192,224,256,			// 32-byte increments
	320,384,448,512,			// 64-byte increments
	640,768,896,1024,			// 128-byte increments
	1280,1536,1792,2048,		// 256-byte increments
	2560,3072,3584,4096,		// 512-byte increments
	5120,6144,7168,8192,		// 1024-byte increments
	10240,12288,14336,16384,	// 2048-byte increments
	20480,24576,28672,32768,	// 4096-byte increments
	40960,49152,57344,65536,	// 8192-byte increments

	// 65536 is current max uniform buffer size for Mac OS X.

	0xFFFF0000 // Not max uint32 to allow rounding
};

static FCriticalSection GGLUniformBufferPoolCS;

static uint32 GetPoolBucketIndex(uint32 NumBytes)
{
	unsigned long lower = 0;
	unsigned long upper = NUM_POOL_BUCKETS;
	unsigned long middle;

	do
	{
		middle = ( upper + lower ) >> 1;
		if( NumBytes <= UniformBufferSizeBuckets[middle-1] )
		{
			upper = middle;
		}
		else
		{
			lower = middle;
		}
	}
	while( upper - lower > 1 );

	check( NumBytes <= UniformBufferSizeBuckets[lower] );
	check( (lower == 0 ) || ( NumBytes > UniformBufferSizeBuckets[lower-1] ) );

	return lower;
}

// Describes a uniform buffer in the free pool.
struct FPooledGLUniformBuffer
{
	FOpenGLEUniformBufferDataRef Data;
	uint32 CreatedSize;
	uint32 FrameFreed;
};

// Pool of free uniform buffers, indexed by bucket for constant size search time.
static TArray<FPooledGLUniformBuffer> GLUniformBufferPool[NUM_POOL_BUCKETS][2];

// Uniform buffers that have been freed more recently than NumSafeFrames ago.
static TArray<FPooledGLUniformBuffer> SafeGLUniformBufferPools[NUM_SAFE_FRAMES][NUM_POOL_BUCKETS][2];

// Does per-frame global updating for the uniform buffer pool.
void BeginFrame_UniformBufferPoolCleanup()
{
	FScopeLock Lock(&GGLUniformBufferPoolCS);

	int32 NumToCleanThisFrame = 10;

	SCOPE_CYCLE_COUNTER(STAT_OpenGLUniformBufferCleanupTime);

	// Clean a limited number of old entries to reduce hitching when leaving a large level
	for( int32 StreamedIndex = 0; StreamedIndex < 2; ++StreamedIndex)
	{
		for (int32 BucketIndex = 0; BucketIndex < NUM_POOL_BUCKETS; BucketIndex++)
		{
			for (int32 EntryIndex = GLUniformBufferPool[BucketIndex][StreamedIndex].Num() - 1; EntryIndex >= 0; EntryIndex--)
			{
				FPooledGLUniformBuffer& PoolEntry = GLUniformBufferPool[BucketIndex][StreamedIndex][EntryIndex];

				// Clean entries that are unlikely to be reused
				if (GFrameNumberRenderThread - PoolEntry.FrameFreed > 30)
				{
					DEC_DWORD_STAT(STAT_OpenGLNumFreeUniformBuffers);
					DEC_MEMORY_STAT_BY(STAT_OpenGLFreeUniformBufferMemory, PoolEntry.CreatedSize);
					GLUniformBufferPool[BucketIndex][StreamedIndex].RemoveAtSwap(EntryIndex);

					--NumToCleanThisFrame;
					if (NumToCleanThisFrame == 0)
					{
						break;
					}
				}
			}

			if (NumToCleanThisFrame == 0)
			{
				break;
			}
		}

		if (NumToCleanThisFrame == 0)
		{
			break;
		}
	}

	// Index of the bucket that is now old enough to be reused
	const int32 SafeFrameIndex = GFrameNumberRenderThread % NUM_SAFE_FRAMES;

	// Merge the bucket into the free pool array
	for( int32 StreamedIndex = 0; StreamedIndex < 2; ++StreamedIndex)
	{
		for (int32 BucketIndex = 0; BucketIndex < NUM_POOL_BUCKETS; BucketIndex++)
		{
			GLUniformBufferPool[BucketIndex][StreamedIndex].Append(SafeGLUniformBufferPools[SafeFrameIndex][BucketIndex][StreamedIndex]);
			SafeGLUniformBufferPools[SafeFrameIndex][BucketIndex][StreamedIndex].Reset();
		}
	}
}

static bool IsPoolingEnabled()
{
	static const auto CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.UniformBufferPooling"));
	return CVar->GetValueOnAnyThread() != 0;
};

static uint32 UniqueUniformBufferID()
{
	// Uniform buffers can be created on any thread. A duplicate ID would make CommitPackedUniformBuffers skip an upload.
	static std::atomic<uint32> GUniqueUniformBufferID = 0;
	return ++GUniqueUniformBufferID;
}

FOpenGLUniformBuffer::FOpenGLUniformBuffer(const FRHIUniformBufferLayout* InLayout, FOpenGLEUniformBufferDataRef InEmulatedBufferData, uint32 InAllocatedSize, bool bInStreamDraw)
	: FRHIUniformBuffer(InLayout)
	, UniqueID(UniqueUniformBufferID())
	, EmulatedBufferData(MoveTemp(InEmulatedBufferData))
	, AllocatedSize(InAllocatedSize)
	, bStreamDraw(bInStreamDraw)
{
	LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelAlloc(ELLMTracker::Default, ((uint8*)this)+1, InAllocatedSize)); //+1 because ptr must be unique for LLM
}

FOpenGLUniformBuffer::~FOpenGLUniformBuffer()
{
	if (IsPoolingEnabled())
	{
		FPooledGLUniformBuffer NewEntry;
		NewEntry.Data = MoveTemp(EmulatedBufferData);
		NewEntry.CreatedSize = AllocatedSize;
		NewEntry.FrameFreed = GFrameNumberRenderThread;

		int StreamedIndex = bStreamDraw ? 1 : 0;

		// Add to this frame's array of free uniform buffers
		const int32 SafeFrameIndex = GFrameNumberRenderThread % NUM_SAFE_FRAMES;
		const uint32 BucketIndex = GetPoolBucketIndex(AllocatedSize);

		check(AllocatedSize == UniformBufferSizeBuckets[BucketIndex]);

		FScopeLock Lock(&GGLUniformBufferPoolCS);
		SafeGLUniformBufferPools[SafeFrameIndex][BucketIndex][StreamedIndex].Add(MoveTemp(NewEntry));
		INC_DWORD_STAT(STAT_OpenGLNumFreeUniformBuffers);
		INC_MEMORY_STAT_BY(STAT_OpenGLFreeUniformBufferMemory, AllocatedSize);
	}

	LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelFree(ELLMTracker::Default, ((uint8*)this)+1)); //+1 because ptr must be unique for LLM
}

void FOpenGLUniformBuffer::SetLayoutTable(const void* Contents, EUniformBufferValidation Validation)
{
	if (GetLayout().Resources.Num())
	{
		int32 NumResources = GetLayout().Resources.Num();
		ResourceTable.Empty(NumResources);
		ResourceTable.AddZeroed(NumResources);

		if (Contents)
		{
			for (int32 Index = 0; Index < NumResources; ++Index)
			{
				ResourceTable[Index] = GetShaderParameterResourceRHI(Contents, GetLayout().Resources[Index].MemberOffset, GetLayout().Resources[Index].MemberType);
			}
		}
	}
}

FUniformBufferRHIRef FOpenGLDynamicRHI::RHICreateUniformBuffer(const void* Contents, const FRHIUniformBufferLayout* Layout, EUniformBufferUsage Usage, EUniformBufferValidation Validation)
{
	// Explicitly check that the size is nonzero before allowing CreateBuffer to opaquely fail.
	check(Layout->Resources.Num() > 0 || Layout->ConstantBufferSize > 0);

	if (Contents && Validation == EUniformBufferValidation::ValidateResources)
	{
		ValidateShaderParameterResourcesRHI(Contents, *Layout);
	}

	const bool bStreamDraw = (Usage == UniformBuffer_SingleDraw || Usage == UniformBuffer_SingleFrame);
	const uint32 BucketIndex = GetPoolBucketIndex(Layout->ConstantBufferSize);
	const uint32 AllocatedSize = UniformBufferSizeBuckets[BucketIndex];

	FOpenGLEUniformBufferDataRef EmulatedBufferData;

	if (Layout->ConstantBufferSize > 0 && IsPoolingEnabled())
	{
		FScopeLock Lock(&GGLUniformBufferPoolCS);

		TArray<FPooledGLUniformBuffer>& PoolBucket = GLUniformBufferPool[BucketIndex][bStreamDraw ? 1 : 0];
		if (PoolBucket.Num() > 0)
		{
			// Reuse the last entry in this size bucket
			EmulatedBufferData = PoolBucket.Pop().Data;

			DEC_DWORD_STAT(STAT_OpenGLNumFreeUniformBuffers);
			DEC_MEMORY_STAT_BY(STAT_OpenGLFreeUniformBufferMemory, AllocatedSize);
		}
	}

	if (!IsValidRef(EmulatedBufferData))
	{
		EmulatedBufferData = new FOpenGLEUniformBufferData(AllocatedSize);
	}

	FOpenGLUniformBuffer* NewUniformBuffer = new FOpenGLUniformBuffer(Layout, MoveTemp(EmulatedBufferData), AllocatedSize, bStreamDraw);

	if (Contents)
	{
		FMemory::Memcpy(NewUniformBuffer->EmulatedBufferData->Data.GetData(), Contents, Layout->ConstantBufferSize);
	}

	// Initialize the resource table for this uniform buffer.
	NewUniformBuffer->SetLayoutTable(Contents, Validation);

	return NewUniformBuffer;
}

static void UpdateUniformBufferContents(FOpenGLUniformBuffer* UniformBuffer, const void* Contents, uint32 ConstantBufferSize)
{
	if (ConstantBufferSize > 0)
	{
		FMemory::Memcpy(UniformBuffer->EmulatedBufferData->Data.GetData(), Contents, ConstantBufferSize);
	}
}

void FOpenGLDynamicRHI::RHIUpdateUniformBuffer(FRHICommandListBase& RHICmdList, FRHIUniformBuffer* UniformBufferRHI, const void* Contents)
{
	FOpenGLUniformBuffer* UniformBuffer = ResourceCast(UniformBufferRHI);

	const FRHIUniformBufferLayout& Layout = UniformBufferRHI->GetLayout();
	ValidateShaderParameterResourcesRHI(Contents, Layout);

	const int32 ConstantBufferSize = Layout.ConstantBufferSize;
	const int32 NumResources = Layout.Resources.Num();

	check(UniformBuffer->GetResourceTable().Num() == NumResources);

	uint32 NextUniqueID = UniqueUniformBufferID();

	if (RHICmdList.Bypass())
	{
		UpdateUniformBufferContents(UniformBuffer, Contents, ConstantBufferSize);

		for (int32 Index = 0; Index < NumResources; ++Index)
		{
			UniformBuffer->GetResourceTable()[Index] = GetShaderParameterResourceRHI(Contents, Layout.Resources[Index].MemberOffset, Layout.Resources[Index].MemberType);
		}
		
		UniformBuffer->UniqueID = NextUniqueID;
	}
	else
	{
		FRHIResource** CmdListResources = nullptr;
		void* CmdListConstantBufferData = nullptr;

		if (NumResources > 0)
		{
			CmdListResources = (FRHIResource**)RHICmdList.Alloc(sizeof(FRHIResource*) * NumResources, alignof(FRHIResource*));

			for (int32 Index = 0; Index < NumResources; ++Index)
			{
				const auto Parameter = Layout.Resources[Index];
				CmdListResources[Index] = GetShaderParameterResourceRHI(Contents, Parameter.MemberOffset, Parameter.MemberType);
			}
		}

		if (ConstantBufferSize > 0)
		{
			CmdListConstantBufferData = (void*)RHICmdList.Alloc(ConstantBufferSize, 16);
			FMemory::Memcpy(CmdListConstantBufferData, Contents, ConstantBufferSize);
		}

		RHICmdList.EnqueueLambda([UniformBuffer, CmdListResources, NumResources, CmdListConstantBufferData, ConstantBufferSize, NextUniqueID](FRHICommandListBase&)
		{
			UpdateUniformBufferContents(UniformBuffer, CmdListConstantBufferData, ConstantBufferSize);

			// Update resource table.
			for (int32 ResourceIndex = 0; ResourceIndex < NumResources; ++ResourceIndex)
			{
				UniformBuffer->GetResourceTable()[ResourceIndex] = CmdListResources[ResourceIndex];
			}
			UniformBuffer->UniqueID = NextUniqueID;
		});
		RHICmdList.RHIThreadFence(true);
	}
}
