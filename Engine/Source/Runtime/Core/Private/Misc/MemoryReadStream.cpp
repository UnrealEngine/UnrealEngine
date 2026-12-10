// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/MemoryReadStream.h"

#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"

class FMemoryReadStreamBuffer : public IMemoryReadStream
{
public:
	FMemoryReadStreamBuffer(void* InMemory, int64 InSize, bool InOwnsPointer) : Memory(InMemory), Size(InSize), OwnsPointer(InOwnsPointer) {}

	virtual const void* Read(int64& OutSize, int64 InOffset, int64 InSize) override
	{
		if (!ensureMsgf(InOffset >= 0, TEXT("Read offset %" INT64_FMT " is negative"), InOffset))
		{
			OutSize = 0;
			return nullptr;
		}

		const int64 Offset = FMath::Min(InOffset, Size);
		OutSize = FMath::Min(InSize, Size - Offset);
		return (int8*)Memory + Offset;
	}

	virtual int64 GetSize() override
	{
		return Size;
	}

	virtual ~FMemoryReadStreamBuffer()
	{
		if (OwnsPointer)
		{
			FMemory::Free(Memory);
		}
	}

	void* Memory;
	int64 Size;
	bool OwnsPointer;
};

bool IMemoryReadStream::CopyTo(void* Buffer, int64 InOffset, int64 InSize)
{
	int64 ChunkSize = 0;
	int64 ChunkOffset = 0;
	while (ChunkOffset < InSize)
	{
		const void* ChunkMemory = Read(ChunkSize, InOffset + ChunkOffset, InSize - ChunkOffset);
		if (ChunkMemory == nullptr || ChunkSize <= 0)
		{
			// A zero sized chunk never advances ChunkOffset, so bailing out here also avoids spinning forever.
			FMemory::Memzero((uint8*)Buffer + ChunkOffset, InSize - ChunkOffset);
			return false;
		}

		FMemory::Memcpy((uint8*)Buffer + ChunkOffset, ChunkMemory, ChunkSize);
		ChunkOffset += ChunkSize;
	}

	return true;
}

IMemoryReadStreamRef IMemoryReadStream::CreateFromCopy(const void* InMemory, int64 InSize)
{
	void* Memory = FMemory::Malloc(InSize);
	FMemory::Memcpy(Memory, InMemory, InSize);
	return new FMemoryReadStreamBuffer(Memory, InSize, true);
}

TRefCountPtr<IMemoryReadStream> IMemoryReadStream::CreateFromCopy(IMemoryReadStream* InStream)
{
	if (InStream)
	{
		const int64 Size = InStream->GetSize();
		void* Memory = FMemory::Malloc(Size);
		if (!InStream->CopyTo(Memory, 0u, Size))
		{
			FMemory::Free(Memory);
			return nullptr;
		}
		return new FMemoryReadStreamBuffer(Memory, Size, true);
	}
	return nullptr;
}

TRefCountPtr<IMemoryReadStream> IMemoryReadStream::CreateFromBuffer(void* InMemory, int64 InSize, bool bOwnPointer)
{
	return new FMemoryReadStreamBuffer(InMemory, InSize, bOwnPointer);
}
