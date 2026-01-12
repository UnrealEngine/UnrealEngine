// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProfilingDebugging/CallstackTrace.h"
#include "CallstackTracePrivate.h"
#include "Containers/StaticArray.h"

#if UE_CALLSTACK_TRACE_ENABLED

// Platform implementations of back tracing
////////////////////////////////////////////////////////////////////////////////
void	CallstackTrace_CreateInternal(FMalloc*);
void	CallstackTrace_InitializeInternal();

////////////////////////////////////////////////////////////////////////////////
UE_TRACE_CHANNEL_DEFINE(CallstackChannel)
UE_TRACE_EVENT_DEFINE(Memory, CallstackSpec)
UE_TRACE_EVENT_DEFINE(Memory, CallstackSpecXORAndRLE)
UE_TRACE_EVENT_DEFINE(Memory, CallstackSpecZigZagAndVLE)

uint32 GCallStackTracingTlsSlotIndex = FPlatformTLS::InvalidTlsSlot;

////////////////////////////////////////////////////////////////////////////////
void CallstackTrace_Create(class FMalloc* InMalloc)
{
	static auto InitOnce = [&]
	{
		CallstackTrace_CreateInternal(InMalloc);
		return true;
	}();
}

////////////////////////////////////////////////////////////////////////////////
void CallstackTrace_Initialize()
{
	GCallStackTracingTlsSlotIndex = FPlatformTLS::AllocTlsSlot();
	//NOTE: we don't bother cleaning up TLS, this is only closed during real shutdown

	static auto InitOnce = [&]
	{
		CallstackTrace_InitializeInternal();
		return true;
	}();
}

#define UE_CALLSTACK_TRACE_TESTS 0
#if UE_CALLSTACK_TRACE_TESTS

#include "Algo/Compare.h"

void Test_Compression()
{
	auto CheckXORAndRLE = [](TConstArrayView<uint64> Input)
	{
		uint8 Compressed[UE_CALLSTACK_TRACE_MAX_FRAMES*sizeof(uint64)];
		const uint32 CompressedSize = FCallstackXORAndRLE::Compress(Input, Compressed);
		const auto CompressedView = MakeArrayView(Compressed, CompressedSize);

		TStaticArray<uint64, UE_CALLSTACK_TRACE_MAX_FRAMES> Uncompressed;
		const uint32 UncompressedCount = FCallstackXORAndRLE::Uncompress(CompressedView, Uncompressed);
		auto UncompressedView = MakeArrayView(Uncompressed.GetData(), UncompressedCount);

		check(Algo::Compare(UncompressedView, Input));
	};
	
	auto CheckZigZagAndVLE = [](TConstArrayView<uint64> Input)
	{
		uint8 Compressed[UE_CALLSTACK_TRACE_MAX_FRAMES*sizeof(uint64)];
		const uint32 CompressedSize = FCallstackZigZagAndVLE::Compress(Input, Compressed);
		const auto CompressedView = MakeArrayView(Compressed, CompressedSize);

		TStaticArray<uint64, UE_CALLSTACK_TRACE_MAX_FRAMES> Uncompressed;
		const uint32 UncompressedCount = FCallstackZigZagAndVLE::Uncompress(CompressedView, Uncompressed);
		auto UncompressedView = MakeArrayView(Uncompressed.GetData(), UncompressedCount);

		check(Algo::Compare(UncompressedView, Input));
	};

	uint64 Frames[] = {
		0x00007ff693ab7b09,
		0x00007ff693ab7cd2,
		0x00007ff693aa9fe1,
		0x00007ff693aaa0c8,
		0x00007ff693abb0d0,
		0x00007ff693abb0d0,
		0x00007ffd61917344,
		0x00007ffd639226b1,
	};
	uint8 FramesExpected[] = { 0x0 };
	CheckXORAndRLE(Frames);
	CheckZigZagAndVLE(Frames);
	
	uint64 Zeroes[] = {
		0x0, 0x0, 0x0, 0x0, 0x0
	};
	uint8 ZeroesExpected[] = {
		64, 64, 64, 64, 64
	};
	CheckXORAndRLE(Zeroes);
    CheckZigZagAndVLE(Zeroes);
	
	uint64 SingleOne[] = {
		0x1,
	};
	uint8 SingleOneExpected [] = {
		63, 0x1
	};
	CheckXORAndRLE(SingleOne);
	CheckZigZagAndVLE(SingleOne);
	
	uint64 SingleNormal[] = {
		0x2d4f763d,
	};
	uint8 SingleNormalExpected [] = {
		34, 0x3d, 0x76, 0x4f, 0x2d
	};
	CheckXORAndRLE(SingleNormal);
	CheckZigZagAndVLE(SingleNormal);
	
	uint64 Mixed[] = {
		0x000000002d4f829c,
		0x00000001ed4f763d,
		0xffffffffffffffff,
		0x0000001800000000,
		0x000000002d4f7680,
		0x00000001ed4f7638,
		0x0,
		0x000000002d4f829c,
	};
	uint8 MixedExpected [] = {
		34, 0x9c, 0x82, 0x4f, 0x2d, 
		31, 0x3d, 0x76, 0x4f, 0xed, 0x01,
		0,  0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
		27, 0x00, 0x00, 0x00, 0x00, 0x18,
		34, 0x80, 0x76, 0x4f, 0x2d,
		31, 0x38, 0x76, 0x4f, 0xed, 0x01,
		64,
		34, 0x9c, 0x82, 0x4f, 0x2d,
	};
	CheckXORAndRLE(Mixed);
	CheckZigZagAndVLE(Mixed);

	uint64 Random[] = {
		0x85EA1249376518D5,
		0x006B579412698957,
		0x7B505F48F7D4B719,		
	};
	uint8 RandomExpected[] = {
		0, 0xd5, 0x18, 0x65, 0x37, 0x49, 0x12, 0xEA, 0x85,
		9, 0x57, 0x89, 0x69, 0x12, 0x94, 0x57, 0x6B,
		1, 0x19, 0xB7, 0xD4, 0xF7, 0x48, 0x5F, 0x50, 0x7B
	};
	CheckXORAndRLE(Random);
	CheckZigZagAndVLE(Random);
}

static bool bCompressionTestsWasRun = []()
{
	Test_Compression();
	return true;
}();

#endif //UE_CALLSTACK_TRACE_TESTS

#endif //UE_CALLSTACK_TRACE_ENABLED