// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "AudioDecompress.h"
#include "CQTest.h"
#include "CoreMinimal.h"
#include "Interfaces/IAudioFormat.h"
#include "Sound/SoundWave.h"
#include "UObject/StrongObjectPtr.h"

// ============================================================================
// Helpers
// ============================================================================

namespace MissingPayloadTestHelpers
{
	// Minimal IStreamedCompressedInfo that records whether the format-specific header parse was
	// reached. Every real codec's ParseHeader dereferences the source buffer, so reaching it with
	// no payload is what has to be prevented.
	class FRecordingStreamedCompressedInfo final : public IStreamedCompressedInfo
	{
	public:
		int32 NumParseHeaderCalls = 0;
		int32 NumCreateDecoderCalls = 0;

		virtual bool ParseHeader(const uint8* InSrcBufferData, uint32 InSrcBufferDataSize, FSoundQualityInfo* QualityInfo) override
		{
			++NumParseHeaderCalls;

			SrcBufferData = InSrcBufferData;
			SrcBufferDataSize = InSrcBufferDataSize;
			SrcBufferOffset = 0;
			AudioDataOffset = 0;
			NumChannels = 1;

			if (QualityInfo)
			{
				QualityInfo->NumChannels = NumChannels;
				QualityInfo->SampleRate = 48000;
				QualityInfo->SampleDataSize = InSrcBufferDataSize;
			}

			return true;
		}

		virtual bool CreateDecoder() override
		{
			++NumCreateDecoderCalls;
			return true;
		}

		virtual FDecodeResult Decode(const uint8* /*CompressedData*/, const int32 /*CompressedDataSize*/, uint8* /*OutPCMData*/, const int32 /*OutputPCMDataSize*/) override
		{
			return FDecodeResult();
		}

		virtual int32 GetFrameSize() override { return 0; }
		virtual uint32 GetMaxFrameSizeSamples() const override { return 1; }
	};
}

// ============================================================================
// A SoundWave whose compressed payload cannot be made resident used to log Fatal
// from USoundWave::InitAudioResource and abort the process. The fix leaves the wave with no
// resource data and flagged errored, and makes the decoder reject an absent payload instead of
// parsing it.
// ============================================================================

TEST_CLASS(SoundWaveMissingPayloadDecoder_Tests, "Audio.SoundWave.MissingCompressedPayload")
{
	using FRecordingStreamedCompressedInfo = MissingPayloadTestHelpers::FRecordingStreamedCompressedInfo;

	TEST_METHOD(NullSourceBuffer_IsRejectedBeforeParsingHeader)
	{
		FRecordingStreamedCompressedInfo Decoder;
		FSoundQualityInfo QualityInfo;

		ASSERT_THAT(IsFalse(Decoder.ReadCompressedInfo(nullptr, 1024, &QualityInfo)));
		ASSERT_THAT(AreEqual(0, Decoder.NumParseHeaderCalls));
		ASSERT_THAT(AreEqual(0, Decoder.NumCreateDecoderCalls));
	}

	// The streaming path hands the zeroth chunk straight to ReadCompressedInfo, and that chunk can
	// be non-null with a zero size when the payload could not be made resident.
	TEST_METHOD(ZeroSizedSourceBuffer_IsRejectedBeforeParsingHeader)
	{
		FRecordingStreamedCompressedInfo Decoder;
		FSoundQualityInfo QualityInfo;
		const uint8 EmptyChunk = 0;

		ASSERT_THAT(IsFalse(Decoder.ReadCompressedInfo(&EmptyChunk, 0, &QualityInfo)));
		ASSERT_THAT(AreEqual(0, Decoder.NumParseHeaderCalls));
		ASSERT_THAT(AreEqual(0, Decoder.NumCreateDecoderCalls));
	}

	// The guard must not reject payloads that are actually present.
	TEST_METHOD(PopulatedSourceBuffer_IsParsedAsNormal)
	{
		FRecordingStreamedCompressedInfo Decoder;
		FSoundQualityInfo QualityInfo;
		const TArray<uint8> SourceBuffer = { 1, 2, 3, 4, 5, 6, 7, 8 };

		ASSERT_THAT(IsTrue(Decoder.ReadCompressedInfo(SourceBuffer.GetData(), SourceBuffer.Num(), &QualityInfo)));
		ASSERT_THAT(AreEqual(1, Decoder.NumParseHeaderCalls));
		ASSERT_THAT(AreEqual(1, Decoder.NumCreateDecoderCalls));
		ASSERT_THAT(AreEqual(static_cast<uint32>(SourceBuffer.Num()), QualityInfo.SampleDataSize));
	}

	// Mirrors the call FMixerBuffer::ReadCompressedInfo makes with the wave's resource data, using a
	// wave left in the state the failed sync load now produces.
	TEST_METHOD(ClearedWaveResourceData_IsRejectedBeforeParsingHeader)
	{
		TStrongObjectPtr<USoundWave> Wave(NewObject<USoundWave>());
		Wave->RemoveAudioResource();

		FRecordingStreamedCompressedInfo Decoder;
		FSoundQualityInfo QualityInfo;

		ASSERT_THAT(IsFalse(Decoder.ReadCompressedInfo(Wave->GetResourceData(), static_cast<uint32>(Wave->GetResourceSize()), &QualityInfo)));
		ASSERT_THAT(AreEqual(0, Decoder.NumParseHeaderCalls));
	}
};

TEST_CLASS(SoundWaveFailedPayloadLoad_Tests, "Audio.SoundWave.FailedPayloadLoad")
{
	// The state InitAudioResource now leaves behind when the compressed payload cannot be made
	// resident: no resource data, and errored so the mixer refuses to build a buffer for it.
	TEST_METHOD(FailedLoad_LeavesNoResourceDataAndFlagsError)
	{
		TStrongObjectPtr<USoundWave> Wave(NewObject<USoundWave>());
		ASSERT_THAT(IsFalse(Wave->HasError()));

		Wave->RemoveAudioResource();
		Wave->SetError(TEXT("InitAudioResource failed to make compressed payload resident"));

		ASSERT_THAT(AreEqual(0, Wave->GetResourceSize()));
		ASSERT_THAT(IsNull(Wave->GetResourceData()));
		ASSERT_THAT(IsTrue(Wave->HasError()));
	}

	TEST_METHOD(ResetError_ClearsTheErrorFlag)
	{
		TStrongObjectPtr<USoundWave> Wave(NewObject<USoundWave>());

		Wave->SetError(TEXT("InitAudioResource failed to make compressed payload resident"));
		ASSERT_THAT(IsTrue(Wave->HasError()));

		Wave->ResetError();
		ASSERT_THAT(IsFalse(Wave->HasError()));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
