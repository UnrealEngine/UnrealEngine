// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundGenerator.h"
#include "MetasoundStandardNodesNames.h"
#include "NodeTestGraphBuilder.h"

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

//////////////////////////////////////////////////////////////////////////
// The wave writer node is a debugging tool that is relied on widely, so the property worth pinning is not what
// the samples are but that there are always exactly as many of them as the file's header promises: once the file
// is open its channel count is fixed, and a block that comes up short slides the rest of the recording out of
// time rather than failing loudly.
//
// These read the .wav back off disk and check the data chunk length, which is the only place that invariant is
// observable from outside the node.
//////////////////////////////////////////////////////////////////////////

namespace Metasound::Test::Nodes::WaveWriter
{
	namespace Private
	{
		// Just enough RIFF walking to avoid depending on the exact size of FSimpleWaveWriter's header struct.
		struct FParsedWave
		{
			int32 NumChannels = 0;
			int32 SampleRate = 0;
			int32 BitsPerSample = 0;
			int32 DataChunkBytes = -1;
		};

		bool ParseWave(const TArray<uint8>& InBytes, FParsedWave& OutWave)
		{
			auto ReadTag = [&InBytes](int32 InOffset, const char* InTag)
			{
				return InBytes.Num() >= InOffset + 4 && FMemory::Memcmp(InBytes.GetData() + InOffset, InTag, 4) == 0;
			};
			auto ReadU32 = [&InBytes](int32 InOffset)
			{
				uint32 Value = 0;
				FMemory::Memcpy(&Value, InBytes.GetData() + InOffset, sizeof(Value));
				return Value;
			};
			auto ReadU16 = [&InBytes](int32 InOffset)
			{
				uint16 Value = 0;
				FMemory::Memcpy(&Value, InBytes.GetData() + InOffset, sizeof(Value));
				return Value;
			};

			if (!ReadTag(0, "RIFF") || !ReadTag(8, "WAVE"))
			{
				return false;
			}

			int32 Offset = 12;
			while (Offset + 8 <= InBytes.Num())
			{
				const int32 ChunkBytes = static_cast<int32>(ReadU32(Offset + 4));

				if (ReadTag(Offset, "fmt ") && Offset + 8 + 16 <= InBytes.Num())
				{
					OutWave.NumChannels = ReadU16(Offset + 8 + 2);
					OutWave.SampleRate = static_cast<int32>(ReadU32(Offset + 8 + 4));
					OutWave.BitsPerSample = ReadU16(Offset + 8 + 14);
				}
				else if (ReadTag(Offset, "data"))
				{
					OutWave.DataChunkBytes = ChunkBytes;
					return true;
				}

				// Chunks are word aligned.
				Offset += 8 + ChunkBytes + (ChunkBytes & 1);
			}

			return false;
		}

		// The node writes into FPaths::AudioCaptureDir() through a numbered-name cache, so the test picks a prefix
		// nothing else can collide with and finds whatever it produced rather than predicting the number.
		FString MakeUniquePrefix()
		{
			return FString::Printf(TEXT("MetasoundWaveWriterTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
		}

		bool FindWrittenFile(const FString& InPrefix, FString& OutFullPath)
		{
			const FString Dir = FPaths::AudioCaptureDir();
			TArray<FString> Found;
			IFileManager::Get().FindFiles(Found, *(Dir / InPrefix + TEXT("*.wav")), true, false);

			if (Found.Num() != 1)
			{
				return false;
			}

			OutFullPath = Dir / Found[0];
			return true;
		}

		// Renders InNumBlocks blocks of the graph and returns the data chunk length of the file it produced.
		// The generator is destroyed first: that releases the operator, and with it the writer's file handle.
		bool RenderAndMeasure(FAutomationTestBase& InTest, TUniquePtr<FMetasoundGenerator>&& InGenerator,
			const FString& InPrefix, int32 InNumBlocks, int32 InNumGeneratorChannels, FParsedWave& OutWave)
		{
			const int32 BlockSize = InGenerator->OperatorSettings.GetNumFramesPerBlock();

			TArray<float> ScratchOutput;
			ScratchOutput.SetNumZeroed(BlockSize * FMath::Max(InNumGeneratorChannels, 1));

			for (int32 BlockIndex = 0; BlockIndex < InNumBlocks; ++BlockIndex)
			{
				InGenerator->OnGenerateAudio(ScratchOutput.GetData(), ScratchOutput.Num());
			}

			InGenerator.Reset();

			FString FullPath;
			if (!InTest.TestTrue(TEXT("Wave writer produced exactly one file"), FindWrittenFile(InPrefix, FullPath)))
			{
				return false;
			}

			TArray<uint8> Bytes;
			const bool bLoaded = FFileHelper::LoadFileToArray(Bytes, *FullPath);
			IFileManager::Get().Delete(*FullPath);

			if (!InTest.TestTrue(TEXT("Read the written file back"), bLoaded))
			{
				return false;
			}

			return InTest.TestTrue(TEXT("File parses as a RIFF wave with a data chunk"), ParseWave(Bytes, OutWave));
		}
	}

	// A whole block per channel per Execute, and nothing else. This is the invariant everything downstream of the
	// node depends on and the one that a short write would break silently.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundWaveWriterMonoLengthTest,
		"Audio.Metasound.Nodes.WaveWriter.MonoWritesAWholeBlockPerExecute",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundWaveWriterMonoLengthTest::RunTest(const FString&)
	{
		using namespace Private;

		const FString Prefix = MakeUniquePrefix();
		constexpr int32 NumBlocksToRender = 5;

		TUniquePtr<FMetasoundGenerator> Generator;
		{
			FNodeTestGraphBuilder Builder;

			const Frontend::FNodeHandle Sine = Builder.AddNode({ StandardNodes::Namespace, TEXT("Sine"), StandardNodes::AudioVariant }, 1);
			const Frontend::FNodeHandle Writer = Builder.AddNode({ StandardNodes::Namespace, TEXT("WaveWriter"), StandardNodes::AudioVariant }, 1);
			FNodeTestGraphBuilder::ConnectNodes(Sine, "Audio", Writer, "In");

			Builder.AddAndConnectDataReferenceInput(Writer, "Filename Prefix", GetMetasoundDataTypeName<FString>());
			Builder.AddAndConnectDataReferenceInput(Writer, "Enabled", GetMetasoundDataTypeName<bool>());

			// The wave writer has no outputs of its own, and a graph with no audio output is marked finished
			// without ever executing. Give the generator a channel to render so the writer actually runs.
			Builder.AddAndConnectDataReferenceOutput(Sine, "Audio", GetMetasoundDataTypeName<FAudioBuffer>());

			Generator = Builder.BuildGenerator();
		}
		UTEST_NOT_NULL("Created generator", Generator.Get());

		const int32 BlockSize = Generator->OperatorSettings.GetNumFramesPerBlock();
		Generator->SetInputValue("Filename Prefix", Prefix);
		Generator->SetInputValue("Enabled", true);

		FParsedWave Wave;
		if (!RenderAndMeasure(*this, MoveTemp(Generator), Prefix, NumBlocksToRender, /*InNumGeneratorChannels=*/1, Wave))
		{
			return false;
		}

		UTEST_EQUAL("Header channel count", Wave.NumChannels, 1);
		UTEST_EQUAL("Header is 32-bit float", Wave.BitsPerSample, 32);
		UTEST_EQUAL("Data chunk holds one whole block per Execute",
			Wave.DataChunkBytes, NumBlocksToRender * BlockSize * 1 * static_cast<int32>(sizeof(float)));

		return true;
	}

	// A channel the graph never drives still occupies its slots in the interleaved file.
	//
	// Today an unconnected pin is bound to a whole block of zeros by GetOrCreateDefaultDataReadReference, so this
	// passes whether the node interleaves sparsely or not. Its value is as a canary for when that stops being true:
	// once a buffer can be genuinely absent (UE-349019), an implementation that takes its frame count from the
	// inputs writes a short block here - or reads through an empty view - and this is the test that says so.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundWaveWriterUnconnectedChannelTest,
		"Audio.Metasound.Nodes.WaveWriter.UnconnectedChannelStillFillsItsSlots",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundWaveWriterUnconnectedChannelTest::RunTest(const FString&)
	{
		using namespace Private;

		const FString Prefix = MakeUniquePrefix();
		constexpr int32 NumBlocksToRender = 4;

		TUniquePtr<FMetasoundGenerator> Generator;
		{
			FNodeTestGraphBuilder Builder;

			const Frontend::FNodeHandle Sine = Builder.AddNode({ StandardNodes::Namespace, TEXT("Sine"), StandardNodes::AudioVariant }, 1);
			const Frontend::FNodeHandle Writer = Builder.AddNode({ StandardNodes::Namespace, TEXT("Wave Writer (Stereo)"), StandardNodes::AudioVariant }, 1);

			// Left only. "In 1 R" is deliberately left unconnected.
			FNodeTestGraphBuilder::ConnectNodes(Sine, "Audio", Writer, "In 0 L");

			Builder.AddAndConnectDataReferenceInput(Writer, "Filename Prefix", GetMetasoundDataTypeName<FString>());
			Builder.AddAndConnectDataReferenceInput(Writer, "Enabled", GetMetasoundDataTypeName<bool>());

			// The wave writer has no outputs of its own, and a graph with no audio output is marked finished
			// without ever executing. Give the generator a channel to render so the writer actually runs.
			Builder.AddAndConnectDataReferenceOutput(Sine, "Audio", GetMetasoundDataTypeName<FAudioBuffer>());

			Generator = Builder.BuildGenerator();
		}
		UTEST_NOT_NULL("Created generator", Generator.Get());

		const int32 BlockSize = Generator->OperatorSettings.GetNumFramesPerBlock();
		Generator->SetInputValue("Filename Prefix", Prefix);
		Generator->SetInputValue("Enabled", true);

		FParsedWave Wave;
		if (!RenderAndMeasure(*this, MoveTemp(Generator), Prefix, NumBlocksToRender, /*InNumGeneratorChannels=*/1, Wave))
		{
			return false;
		}

		UTEST_EQUAL("Header channel count is the agreed two", Wave.NumChannels, 2);
		UTEST_EQUAL("Both channels' slots are written even though only one is driven",
			Wave.DataChunkBytes, NumBlocksToRender * BlockSize * 2 * static_cast<int32>(sizeof(float)));

		return true;
	}

	// Disabled means no file at all, not an empty one - the node is a debugging tool and is left in graphs switched off.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundWaveWriterDisabledTest,
		"Audio.Metasound.Nodes.WaveWriter.DisabledWritesNothing",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundWaveWriterDisabledTest::RunTest(const FString&)
	{
		using namespace Private;

		const FString Prefix = MakeUniquePrefix();

		TUniquePtr<FMetasoundGenerator> Generator;
		{
			FNodeTestGraphBuilder Builder;

			const Frontend::FNodeHandle Sine = Builder.AddNode({ StandardNodes::Namespace, TEXT("Sine"), StandardNodes::AudioVariant }, 1);
			const Frontend::FNodeHandle Writer = Builder.AddNode({ StandardNodes::Namespace, TEXT("WaveWriter"), StandardNodes::AudioVariant }, 1);
			FNodeTestGraphBuilder::ConnectNodes(Sine, "Audio", Writer, "In");

			Builder.AddAndConnectDataReferenceInput(Writer, "Filename Prefix", GetMetasoundDataTypeName<FString>());
			Builder.AddAndConnectDataReferenceInput(Writer, "Enabled", GetMetasoundDataTypeName<bool>());

			// The wave writer has no outputs of its own, and a graph with no audio output is marked finished
			// without ever executing. Give the generator a channel to render so the writer actually runs.
			Builder.AddAndConnectDataReferenceOutput(Sine, "Audio", GetMetasoundDataTypeName<FAudioBuffer>());

			Generator = Builder.BuildGenerator();
		}
		UTEST_NOT_NULL("Created generator", Generator.Get());

		const int32 BlockSize = Generator->OperatorSettings.GetNumFramesPerBlock();
		Generator->SetInputValue("Filename Prefix", Prefix);
		Generator->SetInputValue("Enabled", false);

		TArray<float> ScratchOutput;
		ScratchOutput.SetNumZeroed(BlockSize);
		for (int32 BlockIndex = 0; BlockIndex < 4; ++BlockIndex)
		{
			Generator->OnGenerateAudio(ScratchOutput.GetData(), ScratchOutput.Num());
		}
		Generator.Reset();

		FString FullPath;
		const bool bFoundFile = FindWrittenFile(Prefix, FullPath);
		if (bFoundFile)
		{
			IFileManager::Get().Delete(*FullPath);
		}
		UTEST_FALSE("No file written while disabled", bFoundFile);

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
