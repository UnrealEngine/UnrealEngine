// Copyright Epic Games, Inc. All Rights Reserved.

#include "Instrumentation/Containers.h"

#if PLATFORM_WINDOWS && USING_INSTRUMENTATION

#include "Windows.h"

void* FInstrumentationSafeWinAllocator::Alloc(size_t Size)
{
	return VirtualAlloc(NULL, Size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
}

void FInstrumentationSafeWinAllocator::Free(void* Data)
{
	VirtualFree(Data, 0, MEM_RELEASE);
}

void* FInstrumentationSafeWinAllocator::Realloc(void* Data, size_t Size, size_t PreviousSize)
{
	if (Data == nullptr)
	{
		return Alloc(Size);
	}

	if (Size == 0)
	{
		Free(Data);
		return nullptr;
	}

	uint8* NewMem = (uint8*)Alloc(Size);
	if (NewMem)
	{
		memcpy(NewMem, Data, PreviousSize);
		Free(Data);
	}

	return NewMem;
}

#endif // PLATFORM_WINDOWS && USING_INSTRUMENTATION