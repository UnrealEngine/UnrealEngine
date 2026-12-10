// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinearModelTests/LinearModelTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/TaskGraphInterfaces.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "LinearModel.h"
#include "Math/RandomStream.h"
#include "Tasks/Task.h"
#include "Tests/TextureSynthesisTestModel.h"
#include "Tests/TextureSynthesisTestUtils.h"

#include <atomic>

namespace UE::TextureSynthesis::LinearModel::ConcurrencyTests
{
using namespace UE::TextureSynthesis::LinearModel::Tests;

constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
constexpr int32 RequestSeed = 20261124;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisNativeConcurrencyTest, "TextureSynthesis.Native.Concurrency", UE::TextureSynthesis::LinearModel::ConcurrencyTests::TestFlags)

bool FTextureSynthesisNativeConcurrencyTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModel;
	using namespace UE::TextureSynthesis::LinearModel::ConcurrencyTests;

	// One FLinearModel shared by 8 tasks that call SynthesizeAlbedo and GetSkinTone at the same time, without a lock, as
	// TextureModel.cpp calls it. Every result must equal the serial call's bytes.
	const TSharedPtr<const IResourceSource> Source = UE::TextureSynthesis::Tests::GetDefaultModelSourceOrSkip(*this);
	if (!Source.IsValid())
	{
		return true;
	}
	static constexpr int32 NumTasks = 8;
	static constexpr int32 NumSynthesesPerTask = 3;
	static constexpr int32 NumSkinTonesPerTask = 64;
	static constexpr int32 NumRounds = 3;

	struct FTaskRequests
	{
		TArray<int32> HFIndices;
		TArray<FVector2f> AlbedoVUi;
		TArray<FVector2f> SkinToneVUi;
	};
	struct FTaskResults
	{
		TArray<TArray<FColor>> Albedos;
		TArray<FLinearColor> SkinTones;
		TArray<FString> Errors;
		bool bAllSucceeded = true;
	};

	for (const int32 NumThreads : {0, 8})
	{
		FLinearModel Model;
		FString Error;
		const bool bInit = Model.Init(*Source, UE::TextureSynthesis::Tests::BundledLinearModelFolder, Error, NumThreads);
		if (!TestTrue(FString::Printf(TEXT("The model loads with NumThreads %d: %s"), NumThreads, *Error), bInit))
		{
			return true;
		}
		const int32 NumCharacters = Model.GetNumCharacters();
		const int32 NumPixels = Model.GetTextureSize() * Model.GetTextureSize();

		TArray<FTaskRequests> Requests;
		Requests.SetNum(NumTasks);
		for (int32 TaskIndex = 0; TaskIndex < NumTasks; ++TaskIndex)
		{
			FRandomStream Random(RequestSeed + TaskIndex);
			FTaskRequests& Task = Requests[TaskIndex];
			for (int32 Index = 0; Index < NumSynthesesPerTask; ++Index)
			{
				Task.HFIndices.Add((TaskIndex * 19 + Index * 7) % NumCharacters);
				Task.AlbedoVUi.Add(FVector2f(Random.GetFraction(), Random.GetFraction()));
			}
			for (int32 Index = 0; Index < NumSkinTonesPerTask; ++Index)
			{
				Task.SkinToneVUi.Add(FVector2f(Random.GetFraction(), Random.GetFraction()));
			}
		}

		auto Run = [&Model, NumPixels](const FTaskRequests& Task, FTaskResults& Out)
		{
			Out.Albedos.SetNum(Task.HFIndices.Num());
			Out.Errors.SetNum(Task.HFIndices.Num());
			Out.SkinTones.SetNum(Task.SkinToneVUi.Num());
			// Interleave both calls so that skin tones run while other tasks synthesize.
			for (int32 Index = 0; Index < Task.HFIndices.Num(); ++Index)
			{
				Out.Albedos[Index].SetNumZeroed(NumPixels);
				Out.bAllSucceeded &= Model.SynthesizeAlbedo(Task.HFIndices[Index], Task.AlbedoVUi[Index], Out.Albedos[Index], Out.Errors[Index]);
				for (int32 ToneIndex = Index; ToneIndex < Task.SkinToneVUi.Num(); ToneIndex += Task.HFIndices.Num())
				{
					Out.bAllSucceeded &= Model.GetSkinTone(Task.SkinToneVUi[ToneIndex], Out.SkinTones[ToneIndex]);
				}
			}
		};

		TArray<FTaskResults> Serial;
		Serial.SetNum(NumTasks);
		for (int32 TaskIndex = 0; TaskIndex < NumTasks; ++TaskIndex)
		{
			Run(Requests[TaskIndex], Serial[TaskIndex]);
			if (!TestTrue(FString::Printf(TEXT("The serial calls of task %d succeed (NumThreads %d): %s"), TaskIndex, NumThreads, *FString::Join(Serial[TaskIndex].Errors, TEXT("; "))), Serial[TaskIndex].bAllSucceeded))
			{
				return true;
			}
		}

		int32 NumMismatches = 0;
		int32 MaxOverlap = 0;
		for (int32 Round = 0; Round < NumRounds; ++Round)
		{
			TArray<FTaskResults> Concurrent;
			Concurrent.SetNum(NumTasks);
			std::atomic<int32> NumRunning{0};
			std::atomic<int32> PeakRunning{0};
			// The tasks start together on worker threads (at most one per worker, so that the start barrier cannot wait for a
			// worker that never comes) and are waited for with a timeout; the game thread never runs one.
			const int32 NumConcurrent = FMath::Clamp(FTaskGraphInterface::Get().GetNumWorkerThreads(), 1, NumTasks);
			for (int32 First = 0; First < NumTasks; First += NumConcurrent)
			{
				const int32 Count = FMath::Min(NumConcurrent, NumTasks - First);
				UE::TextureSynthesis::Tests::RunOnWorkers(*this, FString::Printf(TEXT("Round %d, NumThreads %d"), Round, NumThreads), Count,
					[&Run, &Requests, &Concurrent, &NumRunning, &PeakRunning, First](int32 Offset)
					{
						const int32 TaskIndex = First + Offset;
						const int32 Running = NumRunning.fetch_add(1) + 1;
						int32 Peak = PeakRunning.load();
						while (Running > Peak && !PeakRunning.compare_exchange_weak(Peak, Running))
						{
						}
						Run(Requests[TaskIndex], Concurrent[TaskIndex]);
						NumRunning.fetch_sub(1);
					});
			}
			MaxOverlap = FMath::Max(MaxOverlap, PeakRunning.load());

			for (int32 TaskIndex = 0; TaskIndex < NumTasks; ++TaskIndex)
			{
				const FTaskResults& Expected = Serial[TaskIndex];
				const FTaskResults& Actual = Concurrent[TaskIndex];
				if (!Actual.bAllSucceeded)
				{
					AddError(FString::Printf(TEXT("Round %d task %d (NumThreads %d): a concurrent call failed: %s"), Round, TaskIndex, NumThreads, *FString::Join(Actual.Errors, TEXT("; "))));
					++NumMismatches;
					continue;
				}
				for (int32 Index = 0; Index < Expected.Albedos.Num(); ++Index)
				{
					if (Actual.Albedos[Index] != Expected.Albedos[Index])
					{
						AddError(FString::Printf(TEXT("Round %d task %d (NumThreads %d): SynthesizeAlbedo(%d, (%.9g, %.9g)) differs from the serial call"),
							Round, TaskIndex, NumThreads, Requests[TaskIndex].HFIndices[Index], Requests[TaskIndex].AlbedoVUi[Index].X, Requests[TaskIndex].AlbedoVUi[Index].Y));
						++NumMismatches;
					}
				}
				for (int32 Index = 0; Index < Expected.SkinTones.Num(); ++Index)
				{
					if (FMemory::Memcmp(&Actual.SkinTones[Index], &Expected.SkinTones[Index], sizeof(FLinearColor)) != 0)
					{
						AddError(FString::Printf(TEXT("Round %d task %d (NumThreads %d): GetSkinTone((%.9g, %.9g)) differs from the serial call"),
							Round, TaskIndex, NumThreads, Requests[TaskIndex].SkinToneVUi[Index].X, Requests[TaskIndex].SkinToneVUi[Index].Y));
						++NumMismatches;
					}
				}
			}
		}
		TestEqual(FString::Printf(TEXT("Concurrent results equal to the serial calls (NumThreads %d)"), NumThreads), NumMismatches, 0);
		AddInfo(FString::Printf(TEXT("NumThreads %d: %d rounds of %d tasks, %d syntheses and %d skin tones per round, at most %d tasks at once, %d mismatches"),
			NumThreads, NumRounds, NumTasks, NumTasks * NumSynthesesPerTask, NumTasks * NumSkinTonesPerTask, MaxOverlap, NumMismatches));
		if (MaxOverlap < 2)
		{
			AddWarning(FString::Printf(TEXT("NumThreads %d: the tasks never overlapped; the run says nothing about concurrency"), NumThreads));
		}
	}
	return true;
}

#endif
