// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RigLogicMemoryStream.h"

#include "Math/NumericLimits.h"

FRigLogicMemoryStream::FRigLogicMemoryStream(TArray<uint8>* Buffer)
{
	BitStreamBuffer = Buffer; //don't allocate new memory, just point to the existing one
}

trio::Result FRigLogicMemoryStream::seek(std::uint64_t Position)
{
	if (Position > size())
	{
		return trio::Result{trio::Status::OutOfBounds, 0ul};
	}
	PositionInBuffer = static_cast<size_t>(Position);
	return trio::Result{};
}

std::uint64_t FRigLogicMemoryStream::tell()
{
	return PositionInBuffer;
}

trio::Result FRigLogicMemoryStream::open()
{
	PositionInBuffer = 0;
	return trio::Result{};
}

// A read stops at the end of the buffer: fewer bytes than requested with Ok is the end of the stream.
trio::Result FRigLogicMemoryStream::read(char* ReadToBuffer, size_t Size)
{
	if (ReadToBuffer == nullptr)
	{
		return trio::Result{trio::Status::NullArgument, 0ul};
	}
	const size_t SizeToRead = FMath::Min(Size, Available());
	FMemory::Memcpy(ReadToBuffer, BitStreamBuffer->GetData() + PositionInBuffer, SizeToRead);
	PositionInBuffer = PositionInBuffer + SizeToRead;
	return trio::Result{trio::Status::Ok, SizeToRead};
}

trio::Result FRigLogicMemoryStream::read(Writable* Destination, size_t Size)
{
	if ((Destination == nullptr) || (Destination == static_cast<Writable*>(this)))
	{
		return trio::Result{trio::Status::NullArgument, 0ul};
	}
	const size_t SizeToRead = FMath::Min(Size, Available());
	const trio::Result Accepted = Destination->write(reinterpret_cast<char*>(BitStreamBuffer->GetData() + PositionInBuffer), SizeToRead);
	// Not trusted beyond what it was handed
	const size_t Taken = FMath::Min(Accepted.bytes, SizeToRead);
	PositionInBuffer = PositionInBuffer + Taken;
	if ((Taken != SizeToRead) || (Accepted.status != trio::Status::Ok))
	{
		return trio::Result{trio::Status::CounterpartStalled, Taken};
	}
	return trio::Result{trio::Status::Ok, Taken};
}

trio::Result FRigLogicMemoryStream::write(const char* WriteFromBuffer, size_t Size)
{
	if (WriteFromBuffer == nullptr)
	{
		return trio::Result{trio::Status::NullArgument, 0ul};
	}
	Grow(PositionInBuffer + Size);
	FMemory::Memcpy(BitStreamBuffer->GetData() + PositionInBuffer, WriteFromBuffer, Size);
	PositionInBuffer = PositionInBuffer + Size;
	return trio::Result{trio::Status::Ok, Size};
}

trio::Result FRigLogicMemoryStream::write(Readable* Source, size_t Size)
{
	if ((Source == nullptr) || (Source == static_cast<Readable*>(this)))
	{
		return trio::Result{trio::Status::NullArgument, 0ul};
	}
	const int32 PreviousCount = BitStreamBuffer->Num();
	Grow(PositionInBuffer + Size);
	const trio::Result Produced = Source->read(reinterpret_cast<char*>(BitStreamBuffer->GetData() + PositionInBuffer), Size);
	// Not trusted beyond what it was handed
	const size_t Delivered = FMath::Min(Produced.bytes, Size);
	PositionInBuffer = PositionInBuffer + Delivered;
	// The tail the source left unfilled is given back, never below what the buffer held on entry
	BitStreamBuffer->SetNum(FMath::Max(PreviousCount, static_cast<int32>(PositionInBuffer)), EAllowShrinking::No);
	if ((Delivered != Size) || (Produced.status != trio::Status::Ok))
	{
		return trio::Result{trio::Status::CounterpartStalled, Delivered};
	}
	return trio::Result{trio::Status::Ok, Delivered};
}

std::uint64_t FRigLogicMemoryStream::size()
{
	const int32 Count = BitStreamBuffer->Num();
	ensure(Count >= 0);
	return static_cast<std::uint64_t>(Count);
}

size_t FRigLogicMemoryStream::Available() const
{
	const size_t Count = static_cast<size_t>(BitStreamBuffer->Num());
	return (PositionInBuffer < Count) ? (Count - PositionInBuffer) : 0ul;
}

void FRigLogicMemoryStream::Grow(size_t NewSize)
{
	const int32 BufferSize = BitStreamBuffer->Num();
	ensure(BufferSize >= 0);
	if (NewSize > static_cast<size_t>(BufferSize))
	{
		const int32 Difference = NewSize - BufferSize;
		BitStreamBuffer->AddUninitialized(Difference);
	}
}
