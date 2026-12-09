// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArchiveMemoryStream.h"

#include "Math/NumericLimits.h"
#include "Serialization/Archive.h"

FArchiveMemoryStream::FArchiveMemoryStream(FArchive* Archive) :
	Archive{Archive},
	Origin{}
{
	check(Archive != nullptr);
	Origin = Archive->Tell();
}

trio::Result FArchiveMemoryStream::seek(std::uint64_t Position)
{
	ensure(Position <= static_cast<std::uint64_t>(TNumericLimits<int64>::Max()));
	Archive->Seek(Origin + static_cast<int64>(Position));
	return trio::Result{Archive->IsError() ? trio::Status::SeekFailed : trio::Status::Ok, 0ul};
}

std::uint64_t FArchiveMemoryStream::tell()
{
	const int64 RelPosition = (Archive->Tell() - Origin);
	ensure(RelPosition >= 0);
	return static_cast<std::uint64_t>(RelPosition);
}

trio::Result FArchiveMemoryStream::open()
{
	return trio::Result{};
}

trio::Result FArchiveMemoryStream::close()
{
	return trio::Result{};
}

// An archive reports a failed Serialize through its error flag alone, never how far it got, so a failed piece
// counts no bytes.
trio::Result FArchiveMemoryStream::read(char* ReadToBuffer, size_t Size)
{
	if (ReadToBuffer == nullptr)
	{
		return trio::Result{trio::Status::NullArgument, 0ul};
	}
	Archive->Serialize(ReadToBuffer, Size);
	if (Archive->IsError())
	{
		return trio::Result{trio::Status::ReadFailed, 0ul};
	}
	return trio::Result{trio::Status::Ok, Size};
}

trio::Result FArchiveMemoryStream::read(Writable* Destination, size_t Size)
{
	if ((Destination == nullptr) || (Destination == static_cast<Writable*>(this)))
	{
		return trio::Result{trio::Status::NullArgument, 0ul};
	}
	constexpr size_t BufferSize = 4096ul;
	char Buffer[BufferSize];
	size_t SizeRead = 0ul;
	while (SizeRead != Size) {
		const size_t PieceSize = FMath::Min(Size - SizeRead, BufferSize);
		Archive->Serialize(Buffer, PieceSize);
		if (Archive->IsError())
		{
			return trio::Result{trio::Status::ReadFailed, SizeRead};
		}
		const trio::Result Accepted = Destination->write(Buffer, PieceSize);
		// Not trusted beyond what it was handed
		const size_t Taken = FMath::Min(Accepted.bytes, PieceSize);
		SizeRead += Taken;
		if ((Taken != PieceSize) || (Accepted.status != trio::Status::Ok))
		{
			return trio::Result{trio::Status::CounterpartStalled, SizeRead};
		}
	}
	return trio::Result{trio::Status::Ok, SizeRead};
}

trio::Result FArchiveMemoryStream::write(const char* WriteFromBuffer, size_t Size)
{
	if (WriteFromBuffer == nullptr)
	{
		return trio::Result{trio::Status::NullArgument, 0ul};
	}
	Archive->Serialize(const_cast<char*>(WriteFromBuffer), Size);
	if (Archive->IsError())
	{
		return trio::Result{trio::Status::WriteFailed, 0ul};
	}
	return trio::Result{trio::Status::Ok, Size};
}

trio::Result FArchiveMemoryStream::write(Readable* Source, size_t Size)
{
	if ((Source == nullptr) || (Source == static_cast<Readable*>(this)))
	{
		return trio::Result{trio::Status::NullArgument, 0ul};
	}
	constexpr size_t BufferSize = 4096ul;
	char Buffer[BufferSize];
	size_t SizeWritten = 0ul;
	while (SizeWritten != Size) {
		const size_t PieceSize = FMath::Min(Size - SizeWritten, BufferSize);
		const trio::Result Produced = Source->read(Buffer, PieceSize);
		// Not trusted beyond what it was handed
		const size_t Delivered = FMath::Min(Produced.bytes, PieceSize);
		Archive->Serialize(Buffer, Delivered);
		if (Archive->IsError())
		{
			return trio::Result{trio::Status::WriteFailed, SizeWritten};
		}
		SizeWritten += Delivered;
		if ((Delivered == 0ul) || (Produced.status != trio::Status::Ok))
		{
			return trio::Result{trio::Status::CounterpartStalled, SizeWritten};
		}
	}
	return trio::Result{trio::Status::Ok, SizeWritten};
}

std::uint64_t FArchiveMemoryStream::size()
{
	const int64 TotalSize = Archive->GetArchiveState().TotalSize();
	ensure(TotalSize >= 0);
	const int64 StreamSize = TotalSize - Origin;
	ensure(StreamSize >= 0);
	return static_cast<std::uint64_t>(StreamSize);
}
