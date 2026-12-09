// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Implementations/PVFoliageGenerator.h"

#include "AssetRegistry/IAssetRegistry.h"

#include "Engine/StaticMesh.h"

#include "Exporter/PVAssetHelpers.h"
#include "Exporter/PVExportHelper.h"
#include "Exporter/PVMeshExporter.h"

#include "Internationalization/Internationalization.h"

#include "Misc/Crc.h"
#include "Misc/PackageName.h"
#include "Misc/ScopedSlowTask.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "StaticMeshCompiler.h"

#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "PVFoliageGenerator"

FString FPVFoliageGenerator::MakeMeshPackageName(const FString& InNodePath, const FString& InExecutionSourcePath, int32 InEntryIndex)
{
	const FString GraphPackageName = FPackageName::ObjectPathToPackageName(InNodePath);

	return FString::Printf(
		TEXT("%s_GeneratedFoliage/PVGeneratedFoliage_%08X_%08X_%d"),
		*GraphPackageName,
		FCrc::StrCrc32(*InNodePath),
		InExecutionSourcePath.IsEmpty() ? 0 : FCrc::StrCrc32(*InExecutionSourcePath),
		InEntryIndex
	);
}

FSoftObjectPath FPVFoliageGenerator::GenerateMesh(const FManagedArrayCollection& InCollection, const TArray<FPVLODData>& InLODs, const FString& InPackageName)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVFoliageGenerator::GenerateMesh);

	// Package creation and UStaticMesh::Build both assert off the game thread.
	check(IsInGameThread());

	const FString AssetName = FPackageName::GetShortName(InPackageName);

	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("%s.%s"), *InPackageName, *AssetName), nullptr,
		LOAD_NoWarn | LOAD_Quiet);
	if (!Mesh)
	{
		UPackage* Package = PV::Utilities::CreateAssetPackage(InPackageName);
		if (!Package)
		{
			return FSoftObjectPath();
		}

		Mesh = NewObject<UStaticMesh>(Package, FName(*AssetName), PV::Utilities::NewObjectFlags);
		IAssetRegistry::Get()->AssetCreated(Mesh);
	}

	PV::Export::FPVExportOptions Options;

	Options.bFastBuild = true;

	// The graph rebuilds this mesh on its own, so neither the write nor a stale build belongs in the undo buffer.
	Options.bTransactional = false;
	Options.bEnableCollision = false;

	// Downstream only reads this mesh's description to merge it again, so a Nanite build of it is never sampled.
	Options.Nanite.bEnable = false;
	Options.Nanite.bBuildAssemblies = false;

	FScopedSlowTask GenerateSlowTask(2.0f, LOCTEXT("GeneratingFoliageMesh", "Generating foliage mesh ..."));

	GenerateSlowTask.MakeDialogDelayed(1.0f);

	GenerateSlowTask.EnterProgressFrame();

	TArray<UPackage*> ModifiedPackages;
	{
		PV::Export::FPVExportSource ExportSource;

		if (!PV::Export::BuildExportSource(InCollection, InLODs, true, ExportSource))
		{
			return FSoftObjectPath();
		}

		FScopedSlowTask ExportSlowTask(1.0f);
		float PreviousProgress = 0.0f;

		PV::Export::FExportProgressHandler ProgressHandler;
		ProgressHandler.Initialize();

		// The reporter takes OnExportProgressUpdate for itself, so the slow task is driven from its status sink.
		PV::Export::FPVLODProgressReporter ExportProgress(ProgressHandler,
			[&ExportSlowTask, &PreviousProgress](const FText& InStage, const float InProgress)
			{
				const float WorkThisFrame = InProgress - PreviousProgress;
				PreviousProgress = InProgress;

				ExportSlowTask.FrameMessage = InStage;
				ExportSlowTask.CompletedWork = InProgress;

				const float WorkRemaining = ExportSlowTask.TotalAmountOfWork - ExportSlowTask.CompletedWork;
				ExportSlowTask.CurrentFrameScope = FMath::Min(WorkRemaining, WorkThisFrame);
				ExportSlowTask.ForceRefresh();

				return true;
			});

		TArray<FText> Warnings;

		if (!PV::Export::ExportToStaticMesh(Mesh, ExportSource, Options, ModifiedPackages, Warnings, ExportProgress))
		{
			return FSoftObjectPath();
		}
	}

	GenerateSlowTask.EnterProgressFrame(1.0f, LOCTEXT("FinishingFoliageMeshBuild", "Finishing mesh build ..."));

	FStaticMeshCompilingManager::Get().FinishCompilation({ Mesh });

	Mesh->MarkPackageDirty();

	return FSoftObjectPath(Mesh);
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITOR
