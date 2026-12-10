// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosVDToolset.h"

#include "ChaosVDRecordingReader.h"
#include "ChaosVDToolsetShared.h"
#include "Series/ChaosVDSeriesSources.h"

// Core / CoreUObject
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/ScopeRWLock.h"

// Chaos Visual Debugger
#include "ChaosVDRecording.h"
#include "DataWrappers/ChaosVDCollisionDataWrappers.h"

namespace UE::ChaosVDToolset::Inspection
{
	using namespace UE::ChaosVDToolset::Private;
	using UE::ChaosVDToolset::Series::StructToJson;

	/** Loaded recording with its catalog and recording resolved, or an error string. */
	struct FResolvedRecording
	{
		TSharedPtr<FLoadedRecording> Loaded;
		FChaosVDRecording* Recording = nullptr;
		const FParticleCatalog* Catalog = nullptr;
	};

	bool ResolveLoadedRecording(UChaosVDToolset* Toolset, int32 RecordingId, FResolvedRecording& Out, FString& OutError)
	{
		Out.Loaded = Toolset ? Toolset->FindRecordingShared(RecordingId) : nullptr;
		if (!Out.Loaded.IsValid())
		{
			OutError = FString::Printf(TEXT("Unknown RecordingId %d; call CvdLoadRecording first."), RecordingId);
			return false;
		}

		Out.Catalog = Out.Loaded->ResolveCatalog();
		Out.Recording = Out.Loaded->ResolveRecording();
		if (!Out.Catalog || !Out.Recording)
		{
			OutError = FString::Printf(TEXT("Recording %d has no CVD data yet."), RecordingId);
			return false;
		}
		return true;
	}

	/** Owner or debug name of a particle index in a solver, or the index as text when the catalog does not know it. */
	FString ParticleDisplayName(const FParticleCatalog& Catalog, int32 SolverId, int32 ParticleIndex)
	{
		if (const TMap<int32, FParticleCatalogEntry>* SolverParticles = Catalog.Find(SolverId))
		{
			if (const FParticleCatalogEntry* Entry = SolverParticles->Find(ParticleIndex))
			{
				if (!Entry->OwnerName.IsEmpty())
				{
					return Entry->OwnerName;
				}
				if (!Entry->DebugName.IsEmpty())
				{
					return Entry->DebugName;
				}
			}
		}
		return FString::Printf(TEXT("Particle %d"), ParticleIndex);
	}

	bool ResolveFrameRange(FChaosVDRecording& Recording, int32 SolverId, int32 FrameStart, int32 FrameEnd, int32& OutFirst, int32& OutLast, FString& OutError)
	{
		const int32 FrameCount = GetSolverFrameCount(Recording, SolverId);
		if (FrameCount == 0)
		{
			OutError = FString::Printf(TEXT("Solver %d has no recorded frames."), SolverId);
			return false;
		}
		if (FrameStart >= FrameCount)
		{
			OutError = FString::Printf(TEXT("FrameStart %d is past the last frame of solver %d, which has %d frames."), FrameStart, SolverId, FrameCount);
			return false;
		}
		if (FrameEnd >= 0 && FrameEnd < FrameStart)
		{
			OutError = FString::Printf(TEXT("FrameEnd %d is before FrameStart %d."), FrameEnd, FrameStart);
			return false;
		}
		OutFirst = FMath::Max(FrameStart, 0);
		OutLast = FrameEnd < 0 ? FrameCount - 1 : FMath::Min(FrameEnd, FrameCount - 1);
		return true;
	}

	TSharedRef<FJsonObject> MakeFrameHeaderJson(const FChaosVDSolverFrameData& FrameData, int32 SolverFrame, bool bIsServerSolver)
	{
		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetNumberField(TEXT("SolverFrame"), SolverFrame);
		Json->SetNumberField(TEXT("ServerFrame"), CalculateServerFrame(FrameData, bIsServerSolver));
		Json->SetNumberField(TEXT("InternalFrame"), FrameData.InternalFrameNumber);
		Json->SetNumberField(TEXT("NetworkTickOffset"), FrameData.NetworkTickOffset);
		Json->SetBoolField(TEXT("bResim"), FrameData.bIsResimulated);
		Json->SetBoolField(TEXT("bKeyFrame"), FrameData.bIsKeyFrame);
		Json->SetNumberField(TEXT("StartTime"), RoundToDecimals(FrameData.StartTime, 4));
		return Json;
	}

	bool DumpRowsJson(const FString& DumpPath, const TArray<TSharedPtr<FJsonValue>>& Rows, FString& OutError)
	{
		const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetArrayField(TEXT("Rows"), Rows);
		return SaveDumpFile(DumpPath, SerializeJsonObject(Root), OutError);
	}

	/** Adds a row to the inline list while under MaxRows and always to the dump list. */
	void AddRow(const TSharedRef<FJsonObject>& Row, int32 MaxRows, TArray<TSharedPtr<FJsonValue>>& InlineRows, TArray<TSharedPtr<FJsonValue>>& AllRows)
	{
		const TSharedRef<FJsonValueObject> Value = MakeShared<FJsonValueObject>(Row);
		AllRows.Add(Value);
		if (MaxRows <= 0 || InlineRows.Num() < MaxRows)
		{
			InlineRows.Add(Value);
		}
	}

	TSharedRef<FJsonObject> ConstraintSummaryJson(const FChaosVDConstraint& Constraint)
	{
		double MinPhi = TNumericLimits<double>::Max();
		FVector NetPushOut = FVector::ZeroVector;
		FVector NetImpulse = FVector::ZeroVector;
		for (const FChaosVDManifoldPoint& Point : Constraint.ManifoldPoints)
		{
			MinPhi = FMath::Min(MinPhi, static_cast<double>(Point.ContactPoint.Phi));
			NetPushOut += Point.NetPushOut;
			NetImpulse += Point.NetImpulse;
		}

		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetNumberField(TEXT("NumManifoldPoints"), Constraint.ManifoldPoints.Num());
		if (!Constraint.ManifoldPoints.IsEmpty())
		{
			Json->SetNumberField(TEXT("MinPhi"), RoundToDecimals(MinPhi, 4));
			Json->SetField(TEXT("SumNetPushOut"), MakeVectorJson(NetPushOut, 4));
			Json->SetField(TEXT("SumNetImpulse"), MakeVectorJson(NetImpulse, 4));
			Json->SetField(TEXT("FirstContactNormal"), MakeVectorJson(Constraint.ManifoldPoints[0].ContactPoint.ShapeContactNormal, 4));
		}
		Json->SetBoolField(TEXT("bDisabled"), Constraint.bDisabled);
		Json->SetBoolField(TEXT("bIsProbe"), Constraint.bIsProbe);
		Json->SetField(TEXT("AccumulatedImpulse"), MakeVectorJson(Constraint.AccumulatedImpulse, 4));
		return Json;
	}
	TArray<const FChaosVDConstraint*> CollectParticleContacts(const FChaosVDFrameStageData& Stage, int32 ParticleIndex)
	{
		TArray<const FChaosVDConstraint*> Contacts;
		if (const TArray<TSharedPtr<FChaosVDParticlePairMidPhase>>* MidPhases = Stage.RecordedMidPhasesByParticleID.Find(ParticleIndex))
		{
			for (const TSharedPtr<FChaosVDParticlePairMidPhase>& MidPhase : *MidPhases)
			{
				if (!MidPhase)
				{
					continue;
				}
				for (const FChaosVDConstraint& Constraint : MidPhase->Constraints)
				{
					if (!Constraint.ManifoldPoints.IsEmpty())
					{
						Contacts.Add(&Constraint);
					}
				}
			}
		}
		return Contacts;
	}
} // namespace UE::ChaosVDToolset::Inspection

TSharedPtr<UE::ChaosVDToolset::FLoadedRecording> UChaosVDToolset::FindRecordingShared(int32 RecordingId) const
{
	return FindRecording(RecordingId);
}

FString UChaosVDToolset::CvdQueryContacts(
	int32 RecordingId,
	const FString& Particle,
	int32 SolverId,
	int32 FrameStart,
	int32 FrameEnd,
	int32 MaxRows,
	bool bIncludeMidPhases,
	bool bFullConstraintData,
	const FString& DumpName)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Private;
	using namespace UE::ChaosVDToolset::Inspection;

	FResolvedRecording Resolved;
	FString Error;
	if (!ResolveLoadedRecording(Get(), RecordingId, Resolved, Error))
	{
		return MakeErrorJson(Error);
	}

	const FParticleCatalogEntry* Entry = ResolveParticle(*Resolved.Catalog, Particle, SolverId, Error);
	if (!Entry)
	{
		return MakeErrorJson(Error);
	}

	int32 FirstFrame = 0;
	int32 LastFrame = 0;
	if (!ResolveFrameRange(*Resolved.Recording, Entry->SolverId, FrameStart, FrameEnd, FirstFrame, LastFrame, Error))
	{
		return MakeErrorJson(Error);
	}

	FString NormalizedDumpPath;
	if (!DumpName.IsEmpty() && !ResolveDumpFile(DumpName, NormalizedDumpPath, Error))
	{
		return MakeErrorJson(Error);
	}

	TArray<TSharedPtr<FJsonValue>> InlineRows;
	TArray<TSharedPtr<FJsonValue>> AllRows;
	int32 RowCount = 0;
	int32 FramesWithContacts = 0;
	int32 FramesWithMidPhases = 0;
	TMap<int32, int32> ContactFramesByOtherParticle;

	{
		FReadScopeLock ReadLock(Resolved.Recording->GetRecordingDataLock());
		const TArray<FChaosVDSolverFrameData>* SolverFrames = Resolved.Recording->GetAvailableSolvers_AssumesLocked().Find(Entry->SolverId);
		const bool bIsServerSolver = Resolved.Recording->IsServerSolver_AssumesLocked(Entry->SolverId);
		const int32 ParticleIndex = Entry->ParticleIndex;

		for (int32 SolverFrame = FirstFrame; SolverFrames && SolverFrame <= LastFrame; ++SolverFrame)
		{
			const FChaosVDSolverFrameData& FrameData = (*SolverFrames)[SolverFrame];
			const bool bBuildRow = !NormalizedDumpPath.IsEmpty() || MaxRows <= 0 || InlineRows.Num() < MaxRows;
			TArray<TSharedPtr<FJsonValue>> ContactsJson;
			TArray<TSharedPtr<FJsonValue>> MidPhasesJson;
			int32 ContactCount = 0;
			int32 MidPhaseCount = 0;
			TSet<int32> OthersThisFrame;

			for (const FChaosVDFrameStageData& Stage : FrameData.SolverSteps)
			{
				const TArray<const FChaosVDConstraint*> StageConstraints = CollectParticleContacts(Stage, ParticleIndex);

				for (const FChaosVDConstraint* Constraint : StageConstraints)
				{
					const int32 OtherIndex = Constraint->Particle0Index == ParticleIndex ? Constraint->Particle1Index : Constraint->Particle0Index;
					OthersThisFrame.Add(OtherIndex);
					++ContactCount;
					if (!bBuildRow)
					{
						continue;
					}

					const TSharedRef<FJsonObject> ContactJson = bFullConstraintData
						? StructToJson(FChaosVDConstraint::StaticStruct(), Constraint)
						: ConstraintSummaryJson(*Constraint);
					ContactJson->SetStringField(TEXT("Stage"), Stage.StepName);
					ContactJson->SetNumberField(TEXT("OtherParticleIndex"), OtherIndex);
					ContactJson->SetStringField(TEXT("OtherParticle"), ParticleDisplayName(*Resolved.Catalog, Entry->SolverId, OtherIndex));
					ContactJson->SetBoolField(TEXT("bThisIsParticle0"), Constraint->Particle0Index == ParticleIndex);
					if (bFullConstraintData)
					{
						ContactJson->SetObjectField(TEXT("Summary"), ConstraintSummaryJson(*Constraint));
					}
					ContactsJson.Add(MakeShared<FJsonValueObject>(ContactJson));
				}

				if (bIncludeMidPhases)
				{
					if (const TArray<TSharedPtr<FChaosVDParticlePairMidPhase>>* MidPhases = Stage.RecordedMidPhasesByParticleID.Find(ParticleIndex))
					{
						for (const TSharedPtr<FChaosVDParticlePairMidPhase>& MidPhase : *MidPhases)
						{
							if (!MidPhase)
							{
								continue;
							}
							++MidPhaseCount;
							if (!bBuildRow)
							{
								continue;
							}
							const int32 OtherIndex = MidPhase->Particle0Idx == ParticleIndex ? MidPhase->Particle1Idx : MidPhase->Particle0Idx;
							const TSharedRef<FJsonObject> MidPhaseJson = MakeShared<FJsonObject>();
							MidPhaseJson->SetStringField(TEXT("Stage"), Stage.StepName);
							MidPhaseJson->SetNumberField(TEXT("OtherParticleIndex"), OtherIndex);
							MidPhaseJson->SetStringField(TEXT("OtherParticle"), ParticleDisplayName(*Resolved.Catalog, Entry->SolverId, OtherIndex));
							MidPhaseJson->SetStringField(TEXT("Type"), StaticEnum<EChaosVDMidPhaseType>()->GetNameStringByValue(static_cast<int64>(MidPhase->MidPhaseType)));
							MidPhaseJson->SetBoolField(TEXT("bIsActive"), MidPhase->bIsActive);
							MidPhaseJson->SetBoolField(TEXT("bIsCCD"), MidPhase->bIsCCD);
							MidPhaseJson->SetBoolField(TEXT("bIsSleeping"), MidPhase->bIsSleeping);
							MidPhaseJson->SetBoolField(TEXT("bIsModified"), MidPhase->bIsModified);
							MidPhaseJson->SetNumberField(TEXT("NumConstraints"), MidPhase->Constraints.Num());
							MidPhasesJson.Add(MakeShared<FJsonValueObject>(MidPhaseJson));
						}
					}
				}
			}

			if (ContactCount == 0 && MidPhaseCount == 0)
			{
				continue;
			}

			++RowCount;
			if (ContactCount > 0)
			{
				++FramesWithContacts;
			}
			if (MidPhaseCount > 0)
			{
				++FramesWithMidPhases;
			}
			for (const int32 Other : OthersThisFrame)
			{
				++ContactFramesByOtherParticle.FindOrAdd(Other);
			}

			if (!bBuildRow)
			{
				continue;
			}
			const TSharedRef<FJsonObject> Row = MakeFrameHeaderJson(FrameData, SolverFrame, bIsServerSolver);
			Row->SetArrayField(TEXT("Contacts"), ContactsJson);
			if (bIncludeMidPhases)
			{
				Row->SetArrayField(TEXT("MidPhases"), MidPhasesJson);
			}
			AddRow(Row, MaxRows, InlineRows, AllRows);
		}
	}

	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("RecordingId"), RecordingId);
	Root->SetObjectField(TEXT("Particle"), MakeParticleJson(*Entry));
	Root->SetField(TEXT("FrameRange"), MakeRangeJson(FirstFrame, LastFrame));
	Root->SetNumberField(TEXT("FramesWithContacts"), FramesWithContacts);
	Root->SetNumberField(TEXT("FramesWithMidPhases"), FramesWithMidPhases);

	TArray<TSharedPtr<FJsonValue>> OthersJson;
	for (const TPair<int32, int32>& OtherCount : ContactFramesByOtherParticle)
	{
		const TSharedRef<FJsonObject> OtherJson = MakeShared<FJsonObject>();
		OtherJson->SetNumberField(TEXT("ParticleIndex"), OtherCount.Key);
		OtherJson->SetStringField(TEXT("Name"), ParticleDisplayName(*Resolved.Catalog, Entry->SolverId, OtherCount.Key));
		OtherJson->SetNumberField(TEXT("Frames"), OtherCount.Value);
		OthersJson.Add(MakeShared<FJsonValueObject>(OtherJson));
	}
	Root->SetArrayField(TEXT("ContactPartners"), OthersJson);
	Root->SetNumberField(TEXT("RowCount"), RowCount);
	Root->SetArrayField(TEXT("Rows"), InlineRows);

	if (FramesWithContacts == 0)
	{
		Root->SetStringField(TEXT("Status"), TEXT("No collision constraints involve this particle in the range. Contacts are traced per solver stage when the EndOfEvolutionCollisionConstraints or CollisionDetectionNarrowPhase channels are enabled, and only for frames that recorded them."));
	}

	if (!NormalizedDumpPath.IsEmpty())
	{
		if (!DumpRowsJson(NormalizedDumpPath, AllRows, Error))
		{
			return MakeErrorJson(Error);
		}
		Root->SetStringField(TEXT("DumpPath"), NormalizedDumpPath);
	}

	return SerializeJsonObject(Root);
}
