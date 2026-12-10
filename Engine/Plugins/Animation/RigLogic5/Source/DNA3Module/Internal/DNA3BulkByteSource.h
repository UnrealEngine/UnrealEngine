// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Serialization/BulkData.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include "DNA3ByteSource.h"

#include <n2io/Streaming.h>

class FDNA3ImageBulkData;

// A read lies in one range: bytes in memory are copied inside readAsync; a package's payload bytes are batched by the
// next Flush, whose callback only triggers OnFetched, and answered inside the first Advance behind it or the source's
// end. A read not held to its file, or that does not arrive, is Failed and never tried again.
class FDNA3BulkByteSource final : public FDNA3ByteSource
{
public:
	explicit DNA3MODULE_API FDNA3BulkByteSource(const TSharedRef<const FDNA3ImageBulkData>& InBulkData);
	// Cancels, waits for every batch's end and answers the reads not answered.
	virtual DNA3MODULE_API ~FDNA3BulkByteSource() override;
	FDNA3BulkByteSource(const FDNA3BulkByteSource&) = delete;
	FDNA3BulkByteSource& operator=(const FDNA3BulkByteSource&) = delete;

	virtual DNA3MODULE_API std::uint64_t size() const override;

	virtual DNA3MODULE_API void Flush(UE::Tasks::FTaskEvent OnFetched) override;
	virtual DNA3MODULE_API void Cancel() override;
	virtual DNA3MODULE_API void Advance() override;
	// False where no one range holds the bytes whole or the range holding them holds no bytes: IssueRead's Failed.
	virtual DNA3MODULE_API bool HoldsBytes(std::uint64_t Offset, std::uint64_t NumBytes) const override;

#if WITH_DEV_AUTOMATION_TESTS
	// The batches issued and not yet ended. The thread owning the image.
	DNA3MODULE_API int32 GetNumBatches() const;
#endif

protected:
	virtual DNA3MODULE_API void IssueRead(std::uint64_t Offset, char* Destination, std::size_t NumBytes, n2io::ReadCallback Callback, void* UserData, n2io::CancelToken Token) override;

private:
	struct FRead
	{
		FBulkDataBatchReadRequest Handle;
		n2io::ReadCallback Callback = nullptr;
		void* UserData = nullptr;
		char* Destination = nullptr;
		std::size_t NumBytes = 0;
		uint64 PayloadOffset = 0;
		int32 Payload = 0;
	};

	// One Flush's reads, held to the first Advance or Flush that finds them answered and the handle completed.
	struct FBatch
	{
		explicit FBatch(const UE::Tasks::FTaskEvent& InLanded)
			: Landed(InLanded)
		{
		}

		FBulkDataBatchRequest Request;
		TArray<FRead> Reads;
		// Triggered inside the batch's callback: every read's status is set, the batch's own not yet.
		UE::Tasks::FTaskEvent Landed;
		// Written by the thread owning the image.
		bool bAnswered = false;
	};

	// A handle's status is final once the batch's callback runs.
	void AnswerReads(const FBatch& Batch);
	void EndTheAnsweredBatches();

	TSharedRef<const FDNA3ImageBulkData> BulkData;
	TArray<FRead> Queued;
	TArray<TUniquePtr<FBatch>> Batches;
};
