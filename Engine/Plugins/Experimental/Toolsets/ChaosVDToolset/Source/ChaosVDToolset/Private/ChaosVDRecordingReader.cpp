// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosVDRecordingReader.h"

#include "Algo/Sort.h"
#include "ChaosVDRecording.h"
#include "Containers/ArrayView.h"
#include "Misc/ScopeRWLock.h"

namespace UE::ChaosVDToolset
{
namespace Private
{
	FString NameToStringOrEmpty(FName Name)
	{
		if (Name.IsNone())
		{
			return FString();
		}
		return Name.ToString();
	}
} // namespace Private

TArray<FSolverSummary> GatherSolverSummaries(FChaosVDRecording& Recording)
{
	TArray<FSolverSummary> Summaries;

	FReadScopeLock ReadLock(Recording.GetRecordingDataLock());

	const TMap<int32, TArray<FChaosVDSolverFrameData>>& FramesPerSolver = Recording.GetAvailableSolvers_AssumesLocked();
	for (const TPair<int32, TArray<FChaosVDSolverFrameData>>& SolverFramesWithId : FramesPerSolver)
	{
		FSolverSummary& Summary = Summaries.AddDefaulted_GetRef();
		Summary.SolverId = SolverFramesWithId.Key;
		Summary.Name = Recording.GetSolverFName_AssumedLocked(SolverFramesWithId.Key).ToString();
		Summary.bIsServer = Recording.IsServerSolver_AssumesLocked(SolverFramesWithId.Key);
		Summary.FrameCount = SolverFramesWithId.Value.Num();

		for (const FChaosVDSolverFrameData& FrameData : SolverFramesWithId.Value)
		{
			if (FrameData.bIsKeyFrame)
			{
				++Summary.KeyFrameCount;
			}

			if (FrameData.bIsResimulated)
			{
				++Summary.ResimFrameCount;
			}

			if (FrameData.NetworkTickOffset != INDEX_NONE)
			{
				++Summary.FramesWithNetworkTickOffset;
			}

			if (FrameData.InternalFrameNumber != INDEX_NONE)
			{
				if (Summary.FirstInternalFrame == INDEX_NONE)
				{
					Summary.FirstInternalFrame = FrameData.InternalFrameNumber;
				}
				Summary.LastInternalFrame = FrameData.InternalFrameNumber;
			}
		}
	}

	Algo::SortBy(Summaries, &FSolverSummary::SolverId);
	return Summaries;
}

void BuildParticleCatalog(FChaosVDRecording& Recording, FParticleCatalog& OutCatalog)
{
	OutCatalog.Reset();

	FReadScopeLock ReadLock(Recording.GetRecordingDataLock());

	const TMap<int32, TArray<FChaosVDSolverFrameData>>& FramesPerSolver = Recording.GetAvailableSolvers_AssumesLocked();
	for (const TPair<int32, TArray<FChaosVDSolverFrameData>>& SolverFramesWithId : FramesPerSolver)
	{
		TMap<int32, FParticleCatalogEntry>& SolverParticles = OutCatalog.FindOrAdd(SolverFramesWithId.Key);
		const TConstArrayView<FChaosVDSolverFrameData> SolverFrames = SolverFramesWithId.Value;

		for (int32 SolverFrame = 0; SolverFrame < SolverFrames.Num(); ++SolverFrame)
		{
			for (const FChaosVDFrameStageData& StageData : SolverFrames[SolverFrame].SolverSteps)
			{
				for (const TSharedPtr<FChaosVDParticleDataWrapper>& ParticleData : StageData.RecordedParticlesData)
				{
					if (!ParticleData)
					{
						continue;
					}

					FParticleCatalogEntry& Entry = SolverParticles.FindOrAdd(ParticleData->ParticleIndex);
					if (Entry.FirstSolverFrame == INDEX_NONE)
					{
						Entry.SolverId = SolverFramesWithId.Key;
						Entry.ParticleIndex = ParticleData->ParticleIndex;
						Entry.FirstSolverFrame = SolverFrame;
					}

					if (Entry.LastSolverFrame != SolverFrame)
					{
						Entry.LastSolverFrame = SolverFrame;
						++Entry.UpdateCount;
					}

					Entry.Type = ParticleData->Type;

					if (Entry.OwnerName.IsEmpty() && Entry.ComponentName.IsEmpty())
					{
						if (const TSharedPtr<FChaosVDParticleMetadata>& Metadata = ParticleData->GetMetadataInstance())
						{
							Entry.OwnerName = Private::NameToStringOrEmpty(Metadata->OwnerName);
							Entry.ComponentName = Private::NameToStringOrEmpty(Metadata->ComponentName);
							Entry.DebugName = ParticleData->GetDebugName();
						}
						else if (Entry.DebugName.IsEmpty())
						{
							Entry.DebugName = ParticleData->GetDebugName();
						}
					}
				}
			}
		}
	}
}

int32 CalculateServerFrame(const FChaosVDSolverFrameData& FrameData, bool bIsServerSolver)
{
	if (FrameData.InternalFrameNumber == INDEX_NONE)
	{
		return INDEX_NONE;
	}

	if (bIsServerSolver)
	{
		return FrameData.InternalFrameNumber;
	}

	if (FrameData.NetworkTickOffset == INDEX_NONE)
	{
		return INDEX_NONE;
	}

	return FrameData.InternalFrameNumber + FrameData.NetworkTickOffset;
}

int32 GetSolverFrameCount(FChaosVDRecording& Recording, int32 SolverId)
{
	FReadScopeLock ReadLock(Recording.GetRecordingDataLock());
	const TArray<FChaosVDSolverFrameData>* SolverFrames = Recording.GetAvailableSolvers_AssumesLocked().Find(SolverId);
	if (!SolverFrames)
	{
		return 0;
	}
	return SolverFrames->Num();
}

} // namespace UE::ChaosVDToolset
