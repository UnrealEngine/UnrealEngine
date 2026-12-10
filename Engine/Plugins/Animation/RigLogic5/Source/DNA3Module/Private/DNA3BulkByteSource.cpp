// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DNA3BulkByteSource.h"

#include "DNA3ImageBulkData.h"

#include "IO/IoBuffer.h"

namespace UE::DNA3Module::Private
{
	static void Answer(n2io::ReadCallback Callback, void* UserData, n2io::ReadResult::Status Status, std::size_t NumBytes)
	{
		if (Callback != nullptr)
		{
			Callback(UserData, n2io::ReadResult(Status, NumBytes));
		}
	}

	static bool HoldsWhole(const TOptional<FDNA3FoundRange>& Found, uint64 NumBytes)
	{
		return Found.IsSet() && NumBytes <= Found->Size && Found->Range->Payload != FDNA3StoredRange::NoBytes;
	}
}

bool FDNA3BulkByteSource::HoldsBytes(std::uint64_t Offset, std::uint64_t NumBytes) const
{
	return NumBytes == 0u || UE::DNA3Module::Private::HoldsWhole(BulkData->FindRange(static_cast<uint64>(Offset)), static_cast<uint64>(NumBytes));
}

FDNA3BulkByteSource::FDNA3BulkByteSource(const TSharedRef<const FDNA3ImageBulkData>& InBulkData)
	: BulkData(InBulkData)
{
}

FDNA3BulkByteSource::~FDNA3BulkByteSource()
{
	Cancel();
	for (const TUniquePtr<FBatch>& Batch : Batches)
	{
		Batch->Request.Wait();
		if (!Batch->bAnswered)
		{
			Batch->bAnswered = true;
			AnswerReads(*Batch);
		}
	}
}

void FDNA3BulkByteSource::IssueRead(std::uint64_t Offset, char* Destination, std::size_t NumBytes, n2io::ReadCallback Callback, void* UserData, n2io::CancelToken)
{
	using namespace UE::DNA3Module::Private;
	using EStatus = n2io::ReadResult::Status;

	if (NumBytes == 0)
	{
		Answer(Callback, UserData, EStatus::Done, 0);
		return;
	}
	const TOptional<FDNA3FoundRange> Found = BulkData->FindRange(Offset);
	if (Destination == nullptr || !HoldsWhole(Found, static_cast<uint64>(NumBytes)))
	{
		Answer(Callback, UserData, EStatus::Failed, 0);
		return;
	}
	const FDNA3StoredRange* Range = Found->Range;
	// The load of the image's bulk data validated its ranges: each lies inside its payload.
	const uint64 PayloadOffset = Range->PayloadOffset + (Offset - Range->ImageOffset);
	if (Range->Payload == INDEX_NONE)
	{
		FMemory::Memcpy(Destination, BulkData->GetInlineData().GetData() + PayloadOffset, NumBytes);
		ForTestRecord([NumBytes](FDNA3ReadCount& Record) { Record.NumBytesCopied += NumBytes; });
		Answer(Callback, UserData, EStatus::Done, NumBytes);
		return;
	}
	const FByteBulkData& Payload = BulkData->GetPayload(Range->Payload);
	if (Payload.IsBulkDataLoaded())
	{
		const uint8* Data = static_cast<const uint8*>(Payload.LockReadOnly());
		const bool bRead = Data != nullptr;
		if (bRead)
		{
			FMemory::Memcpy(Destination, Data + PayloadOffset, NumBytes);
			ForTestRecord([NumBytes](FDNA3ReadCount& Record) { Record.NumBytesCopied += NumBytes; });
		}
		Payload.Unlock();
		Answer(Callback, UserData, bRead ? EStatus::Done : EStatus::Failed, bRead ? NumBytes : 0);
		return;
	}
	if (!Payload.CanLoadFromDisk() || !BulkData->IsHeldToItsFile(Range->Payload))
	{
		Answer(Callback, UserData, EStatus::Failed, 0);
		return;
	}
	FRead& Read = Queued.AddDefaulted_GetRef();
	Read.Callback = Callback;
	Read.UserData = UserData;
	Read.Destination = Destination;
	Read.NumBytes = NumBytes;
	Read.PayloadOffset = PayloadOffset;
	Read.Payload = Range->Payload;
}

std::uint64_t FDNA3BulkByteSource::size() const
{
	return static_cast<std::uint64_t>(BulkData->GetImageSize());
}

void FDNA3BulkByteSource::Flush(UE::Tasks::FTaskEvent OnFetched)
{
	EndTheAnsweredBatches();
	if (Queued.IsEmpty())
	{
		OnFetched.Trigger();
		return;
	}
	TUniquePtr<FBatch> Batch = MakeUnique<FBatch>(OnFetched);
	Batch->Reads = MoveTemp(Queued);
	Queued.Reset();

	FBulkDataBatchRequest::FBatchBuilder Builder = FBulkDataBatchRequest::NewBatch(Batch->Reads.Num());
	for (FRead& Read : Batch->Reads)
	{
		// The read lands in the reader's own buffer.
		FIoBuffer Destination(FIoBuffer::Wrap, Read.Destination, static_cast<uint64>(Read.NumBytes));
		Builder.Read(BulkData->GetPayload(Read.Payload), Read.PayloadOffset, static_cast<uint64>(Read.NumBytes), FBulkDataRequest::DefaultPriority, Destination, Read.Handle);
	}
	// On the dispatcher's thread, or inside Issue: the event alone, which the batch's handle outlives - its destructor
	// waits for the callback's return.
	Builder.Issue([Landed = MoveTemp(OnFetched)](UE::UnifiedError::FResult&&) mutable { Landed.Trigger(); }, Batch->Request);
	Batches.Add(MoveTemp(Batch));
}

void FDNA3BulkByteSource::AnswerReads(const FBatch& Batch)
{
	using namespace UE::DNA3Module::Private;

	for (const FRead& Read : Batch.Reads)
	{
		switch (Read.Handle.GetStatus())
		{
		case FBulkDataRequest::EStatus::Ok:
			ForTestRecord([&Read](FDNA3ReadCount& Record) { Record.NumBytesRead += Read.NumBytes; });
			Answer(Read.Callback, Read.UserData, n2io::ReadResult::Status::Done, Read.NumBytes);
			break;
		case FBulkDataRequest::EStatus::Cancelled:
			Answer(Read.Callback, Read.UserData, n2io::ReadResult::Status::Cancelled, 0);
			break;
		default:
			Answer(Read.Callback, Read.UserData, n2io::ReadResult::Status::Failed, 0);
			break;
		}
	}
}

void FDNA3BulkByteSource::Advance()
{
	// The answers wait for nothing: each read's status is final ahead of the batch's callback, and this may run inside that
	// callback - a task the event unlocks run inline on the dispatcher's thread.
	for (const TUniquePtr<FBatch>& Batch : Batches)
	{
		if (!Batch->bAnswered && Batch->Landed.IsCompleted())
		{
			// Marked ahead of its answers: a batch answers once.
			Batch->bAnswered = true;
			AnswerReads(*Batch);
		}
	}
	EndTheAnsweredBatches();
}

void FDNA3BulkByteSource::EndTheAnsweredBatches()
{
	// A handle's end waits for its batch's completion, whose status the engine sets behind the callback's return and ahead
	// of the one notify that end waits for: a handle completed ends with no wait for the callback, and none ends on its own
	// callback's stack.
	Batches.RemoveAll([](const TUniquePtr<FBatch>& Each) { return Each->bAnswered && Each->Request.IsCompleted(); });
}

#if WITH_DEV_AUTOMATION_TESTS
int32 FDNA3BulkByteSource::GetNumBatches() const
{
	return Batches.Num();
}
#endif

void FDNA3BulkByteSource::Cancel()
{
	using namespace UE::DNA3Module::Private;

	for (const FRead& Read : Queued)
	{
		Answer(Read.Callback, Read.UserData, n2io::ReadResult::Status::Cancelled, 0);
	}
	Queued.Reset();
	for (const TUniquePtr<FBatch>& Batch : Batches)
	{
		if (!Batch->bAnswered && !Batch->Request.IsCompleted())
		{
			Batch->Request.Cancel();
		}
	}
}
