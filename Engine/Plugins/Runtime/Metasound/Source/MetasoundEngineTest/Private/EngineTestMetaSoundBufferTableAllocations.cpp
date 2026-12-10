// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CatNodeTestHelpers.h"
#include "Containers/Array.h"
#include "DSP/AudioBufferLifetime.h"
#include "HAL/PlatformTime.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundGenerator.h"
#include "MetasoundLog.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "NodeTestGraphBuilder.h"
#include "TypeFamily/ChannelTypeFamily.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::BufferTableAllocations
{
	namespace Private
	{
		using namespace Metasound::Test::CatNodeTest;

		const FName Ambi7Format = TEXT("Cat:AmbisonicsOrder7");
		const FName StereoFormat = TEXT("Cat:Stereo2Dot0");

		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 BlockSize = 480;
		constexpr int32 NumVoices = 4;
		constexpr int32 NumWarmupBlocks = 32;
		constexpr int32 NumTimedBlocks = 256;

		// Times the hooks on their own, at the row size this graph allocates, in the same process and heap state.
		double MeasureRowAllocationNanos(const SIZE_T InRowBytes, const int32 InRowsPerBlock)
		{
			TArray<void*> Rows;
			Rows.SetNumUninitialized(InRowsPerBlock);

			const double Start = FPlatformTime::Seconds();
			for (int32 Block = 0; Block < NumTimedBlocks; ++Block)
			{
				for (void*& Row : Rows)
				{
					Row = Audio::AudioBufferMemory::Malloc(InRowBytes);
				}
				for (void* Row : Rows)
				{
					Audio::AudioBufferMemory::Free(Row);
				}
			}
			const double Seconds = FPlatformTime::Seconds() - Start;
			return Seconds * 1e9 / (static_cast<double>(NumTimedBlocks) * InRowsPerBlock);
		}
	}

	// Reports rather than asserts: it is the measurement that decides whether a shared row pool is worth building, and
	// a threshold would only be a guess about the machine it runs on. An order-7 soundfield is 64 rows, each allocated
	// and freed every block.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundBufferTableOrder7AllocationsTest,
		"Audio.Metasound.Perf.BufferTable.Order7RowAllocations",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter)

	bool FMetasoundBufferTableOrder7AllocationsTest::RunTest(const FString&)
	{
		using namespace Private;

		// What this prices is the per-block row malloc and free, which warm rows take away.
		const FScopedCVar<int32> NoWarmRows(TEXT("au.AudioBuffer.WarmRows"), 0, "MetasoundBufferTableOrder7AllocationsTest");

		const Frontend::FNodeClassRegistryKey PointSourceKey(EMetasoundFrontendClassType::External, PointSource, 1, 0);
		if (!Frontend::INodeClassRegistry::Get()->IsNodeRegistered(PointSourceKey))
		{
			AddInfo(TEXT("Point Source is not registered, so MetasoundExperimental is off. Nothing to measure."));
			return true;
		}
		UTEST_NOT_NULL("Order-7 ambisonics is registered", Audio::GetChannelRegistry().FindConcreteChannel(Ambi7Format));

		// Sine -> NumVoices x (Point Source at order 7 -> Cast to stereo -> Break).
		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
		// The generator only renders when it has an audio output, and the CAT outputs below are data outputs.
		Builder.AddAndConnectDataReferenceOutput(Sine, TEXT("Audio"), GetMetasoundDataTypeName<FAudioBuffer>(), TEXT("Source"));
		for (int32 Voice = 0; Voice < NumVoices; ++Voice)
		{
			// Off the horizon, so no harmonic is exactly zero and silent by omission.
			const float Azimuth = -90.f + 60.f * Voice;
			constexpr float Elevation = 25.f;
			const Frontend::FNodeHandle Source = AddPointSource(*this, Builder, Ambi7Format, Azimuth, Elevation, 7);
			const Frontend::FNodeHandle Cast = Builder.AddNode(CatCast, 1);
			UTEST_TRUE("Configure Cast", Cast->IsValid() && ConfigureNode(*this, Cast, [](const UScriptStruct& InStruct, void* InMemory) { return SetName(InStruct, InMemory, TEXT("ToType"), StereoFormat); }));
			UTEST_TRUE("Sine -> Point Source", FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Source, TEXT("Input")));
			UTEST_TRUE("Point Source -> Cast", FNodeTestGraphBuilder::ConnectNodes(Source, TEXT("Output"), Cast, TEXT("Input")));

			TArray<FName> Outputs;
			UTEST_TRUE("Break the stereo cast", AddBreakOutputs(*this, Builder, Cast, StereoFormat, FString::Printf(TEXT("Voice %d "), Voice), Outputs));
		}

		TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
		UTEST_NOT_NULL("Built the generator", Generator.Get());

		TArray<float> Interleaved;
		Interleaved.SetNumZeroed(BlockSize);
		for (int32 Block = 0; Block < NumWarmupBlocks; ++Block)
		{
			Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());
		}

		// Counted on this generator's own table, since the editor's audio device may be rendering other graphs too.
		const Audio::FAudioBufferTable* Table = Generator->GetBufferTable();
		UTEST_NOT_NULL("The generator leased a buffer table", Table);
		const int32 MaterializedBefore = Table->GetNumRowsMaterialized();
		const double Start = FPlatformTime::Seconds();
		for (int32 Block = 0; Block < NumTimedBlocks; ++Block)
		{
			Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());
		}
		const double RenderMicros = (FPlatformTime::Seconds() - Start) * 1e6 / NumTimedBlocks;
		const double AllocationsPerBlock = static_cast<double>(Table->GetNumRowsMaterialized() - MaterializedBefore) / NumTimedBlocks;
		UTEST_TRUE("The graph allocated rows", AllocationsPerBlock > 0.0);

		const int32 RowsPerBlock = FMath::RoundToInt32(AllocationsPerBlock);
		const double RowNanos = MeasureRowAllocationNanos(BlockSize * sizeof(float), RowsPerBlock);
		const double AllocatorMicros = RowNanos * AllocationsPerBlock / 1000.0;
		const double BlockMicros = 1e6 * BlockSize / SampleRate;

		const FString Report = FString::Printf(
			TEXT("%d order-7 voices, %d frames: %.1f us/block to render, %.1f allocations/block, %.1f ns per row malloc+free, ")
			TEXT("so ~%.1f us/block in the allocator (%.1f%% of the render, %.2f%% of the %.0f us block)."),
			NumVoices, BlockSize, RenderMicros, AllocationsPerBlock, RowNanos, AllocatorMicros,
			100.0 * AllocatorMicros / RenderMicros, 100.0 * AllocatorMicros / BlockMicros, BlockMicros);
		AddInfo(Report);
		UE_LOGF(LogMetaSound, Display, "BufferTable allocations: %ls", *Report);

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
