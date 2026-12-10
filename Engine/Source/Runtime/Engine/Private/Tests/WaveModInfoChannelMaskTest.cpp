// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Audio.h"

namespace WaveModInfoChannelMaskTest
{
	static constexpr int32 SampleRate = 48000;
	static constexpr int32 NumFrames = 16;

	// WAVEFORMATEXTENSIBLE dwChannelMask values.
	static constexpr uint32 MaskMono = 0x4;			// FC
	static constexpr uint32 MaskStereo = 0x3;			// FL FR
	static constexpr uint32 Mask5Point1Back = 0x3F;	// FL FR FC LFE BL BR
	static constexpr uint32 Mask5Point1Side = 0x60F;	// FL FR FC LFE SL SR
	static constexpr uint32 Mask7Point1 = 0x63F;		// FL FR FC LFE BL BR SL SR

	// KSDATAFORMAT_SUBTYPE_PCM
	static constexpr uint8 PcmSubformat[16] = { 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 };

	struct FWaveDesc
	{
		int32 NumChannels = 2;
		bool bExtensible = true;
		uint32 ChannelMask = MaskStereo;
		// Size of the 'fmt ' chunk: 40 for a full WAVE_FORMAT_EXTENSIBLE header, 16 for a plain PCM one.
		uint32 FmtChunkSize = 40;
		uint16 ValidBitsPerSample = 16;
		const uint8* Subformat = PcmSubformat;
		bool bWithDataChunk = true;
	};

	static void AppendBytes(TArray<uint8>& Out, const void* Data, int32 NumBytes)
	{
		Out.Append(static_cast<const uint8*>(Data), NumBytes);
	}

	// RIFF fields are little-endian whatever the host is.
	template<typename T>
	static void Append(TArray<uint8>& Out, T Value)
	{
		static_assert(sizeof(T) == 2 || sizeof(T) == 4, "Only 16- and 32-bit RIFF fields are written.");
		if constexpr (sizeof(T) == 2)
		{
			Value = INTEL_ORDER16(Value);
		}
		else
		{
			Value = INTEL_ORDER32(Value);
		}
		AppendBytes(Out, &Value, sizeof(T));
	}

	// Writes the 'fmt ' chunk out to Desc.FmtChunkSize bytes, truncating the extensible fields if it's short.
	static TArray<uint8> MakeWave(const FWaveDesc& Desc)
	{
		const uint32 DataSize = NumFrames * Desc.NumChannels * sizeof(int16);
		const uint16 BlockAlign = static_cast<uint16>(Desc.NumChannels * sizeof(int16));

		TArray<uint8> Fmt;
		Append<uint16>(Fmt, Desc.bExtensible ? 0xFFFE : 0x0001);
		Append<uint16>(Fmt, static_cast<uint16>(Desc.NumChannels));
		Append<uint32>(Fmt, SampleRate);
		Append<uint32>(Fmt, SampleRate * BlockAlign);
		Append<uint16>(Fmt, BlockAlign);
		Append<uint16>(Fmt, 16);
		Append<uint16>(Fmt, Desc.bExtensible ? 22 : 0);
		Append<uint16>(Fmt, Desc.ValidBitsPerSample);
		Append<uint32>(Fmt, Desc.ChannelMask);
		AppendBytes(Fmt, Desc.Subformat, 16);
		check(Desc.FmtChunkSize <= static_cast<uint32>(Fmt.Num()));
		Fmt.SetNum(Desc.FmtChunkSize);

		TArray<uint8> Wave;
		AppendBytes(Wave, "RIFF", 4);
		Append<uint32>(Wave, 4 + (8 + Desc.FmtChunkSize) + (Desc.bWithDataChunk ? 8 + DataSize : 0));
		AppendBytes(Wave, "WAVE", 4);

		AppendBytes(Wave, "fmt ", 4);
		Append<uint32>(Wave, Desc.FmtChunkSize);
		Wave.Append(Fmt);

		if (Desc.bWithDataChunk)
		{
			AppendBytes(Wave, "data", 4);
			Append<uint32>(Wave, DataSize);
			Wave.AddZeroed(DataSize);
		}
		return Wave;
	}

	static bool Read(FWaveModInfo& Info, const TArray<uint8>& Wave)
	{
		return Info.ReadWaveInfo(Wave.GetData(), Wave.Num());
	}

	static void ExpectMask(FAutomationTestBase& Test, const TCHAR* Name, int32 NumChannels, uint32 Mask)
	{
		// Info points into the wave, so it has to outlive the checks.
		const TArray<uint8> Wave = MakeWave({ .NumChannels = NumChannels, .ChannelMask = Mask });
		FWaveModInfo Info;
		if (!Test.TestTrue(*FString::Printf(TEXT("%s: parsed"), Name), Read(Info, Wave)))
		{
			return;
		}
		Test.TestEqual(*FString::Printf(TEXT("%s: channel count"), Name), static_cast<int32>(*Info.pChannels), NumChannels);
		if (Test.TestTrue(*FString::Printf(TEXT("%s: mask is set"), Name), Info.ChannelMask.IsSet()))
		{
			Test.TestEqual(*FString::Printf(TEXT("%s: mask"), Name), Info.ChannelMask.GetValue(), Mask);
		}
	}

	// Pass bExpectParsed when ReadWaveInfo's result is the same on every platform.
	static void ExpectUnset(FAutomationTestBase& Test, const TCHAR* Name, const TArray<uint8>& Wave, TOptional<bool> bExpectParsed)
	{
		FWaveModInfo Info;
		const bool bParsed = Read(Info, Wave);
		if (bExpectParsed.IsSet())
		{
			Test.TestEqual(*FString::Printf(TEXT("%s: parsed"), Name), bParsed, *bExpectParsed);
		}
		Test.TestFalse(*FString::Printf(TEXT("%s: mask is unset"), Name), Info.ChannelMask.IsSet());
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaveModInfoChannelMaskTest,
	"Audio.Engine.WaveModInfo.ChannelMask",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FWaveModInfoChannelMaskTest::RunTest(const FString& Parameters)
{
	using namespace WaveModInfoChannelMaskTest;

	ExpectMask(*this, TEXT("Mono"), 1, MaskMono);
	ExpectMask(*this, TEXT("Stereo"), 2, MaskStereo);
	ExpectMask(*this, TEXT("5.1 (back)"), 6, Mask5Point1Back);
	ExpectMask(*this, TEXT("5.1 (side)"), 6, Mask5Point1Side);
	ExpectMask(*this, TEXT("7.1"), 8, Mask7Point1);

	// The mask is stored as the file has it, even when its bit count doesn't match the channel count.
	ExpectMask(*this, TEXT("Fewer mask bits than channels"), 6, MaskStereo);
	ExpectMask(*this, TEXT("More mask bits than channels"), 2, Mask7Point1);

	// A zero mask means the file doesn't say which speakers its channels are for.
	ExpectUnset(*this, TEXT("Zero mask"), MakeWave({ .NumChannels = 6, .ChannelMask = 0 }), true);

	// Plain PCM headers have no mask at all, whether or not they carry the cbSize field.
	ExpectUnset(*this, TEXT("Non-extensible"), MakeWave({ .bExtensible = false, .FmtChunkSize = 16 }), true);
	ExpectUnset(*this, TEXT("Non-extensible with cbSize"), MakeWave({ .bExtensible = false, .FmtChunkSize = 18 }), true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaveModInfoChannelMaskMalformedTest,
	"Audio.Engine.WaveModInfo.ChannelMaskMalformed",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FWaveModInfoChannelMaskMalformedTest::RunTest(const FString& Parameters)
{
	using namespace WaveModInfoChannelMaskTest;

	// Every buffer below is complete as far as its chunk sizes say: the parser trusts chunk sizes, so a buffer cut
	// off inside a chunk would be read past its end, and that is outside this change.

	// The extensible tag with a 'fmt ' chunk too short to hold the extension. Whether the file is then rejected
	// depends on the platform's WAV support, but the mask must never be read.
	ExpectUnset(*this, TEXT("Extensible tag, 18-byte fmt"), MakeWave({ .ChannelMask = Mask7Point1, .FmtChunkSize = 18 }), {});
	ExpectUnset(*this, TEXT("Extensible tag, 24-byte fmt"), MakeWave({ .NumChannels = 8, .ChannelMask = Mask7Point1, .FmtChunkSize = 24 }), {});

	// Extensible headers the parser rejects.
	static constexpr uint8 UnknownSubformat[16] = { 0x01, 0x00, 0x00, 0x00, 0xDE, 0xAD, 0xBE, 0xEF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
	ExpectUnset(*this, TEXT("Unknown subformat"), MakeWave({ .NumChannels = 8, .ChannelMask = Mask7Point1, .Subformat = UnknownSubformat }), false);
	ExpectUnset(*this, TEXT("Valid bits don't match the container"), MakeWave({ .NumChannels = 8, .ChannelMask = Mask7Point1, .ValidBitsPerSample = 12 }), false);
	ExpectUnset(*this, TEXT("No data chunk"), MakeWave({ .NumChannels = 8, .ChannelMask = Mask7Point1, .bWithDataChunk = false }), false);

	// Not a wave at all.
	TArray<uint8> NotWave = MakeWave({ .NumChannels = 8, .ChannelMask = Mask7Point1 });
	FMemory::Memcpy(NotWave.GetData() + 8, "AVI ", 4);
	ExpectUnset(*this, TEXT("Not a WAVE"), NotWave, false);

	{
		FWaveModInfo Info;
		const uint8 Byte = 0;
		TestFalse(TEXT("Empty buffer: parsed"), Info.ReadWaveInfo(&Byte, 0));
		TestFalse(TEXT("Empty buffer: mask is unset"), Info.ChannelMask.IsSet());
	}

	// Reading another file with the same FWaveModInfo mustn't keep the last file's mask.
	{
		FWaveModInfo Info;
		TestTrue(TEXT("Reuse: parsed 7.1"), Read(Info, MakeWave({ .NumChannels = 8, .ChannelMask = Mask7Point1 })));
		TestTrue(TEXT("Reuse: 7.1 mask is set"), Info.ChannelMask.IsSet());

		TestTrue(TEXT("Reuse: parsed non-extensible"), Read(Info, MakeWave({ .bExtensible = false, .FmtChunkSize = 16 })));
		TestFalse(TEXT("Reuse: non-extensible mask is unset"), Info.ChannelMask.IsSet());

		TestTrue(TEXT("Reuse: parsed 7.1 again"), Read(Info, MakeWave({ .NumChannels = 8, .ChannelMask = Mask7Point1 })));
		TestFalse(TEXT("Reuse: rejected file"), Read(Info, MakeWave({ .NumChannels = 8, .ChannelMask = Mask7Point1, .bWithDataChunk = false })));
		TestFalse(TEXT("Reuse: rejected file's mask is unset"), Info.ChannelMask.IsSet());
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
