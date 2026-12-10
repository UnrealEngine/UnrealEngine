// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionRuntimeHash.h"
#include "WorldPartition/WorldPartitionSettings.h"
#include "WorldPartition/DataLayer/ExternalDataLayerAsset.h"
#include "WorldPartition/DataLayer/ExternalDataLayerHelper.h"
#include "WorldPartition/DataLayer/ExternalDataLayerManager.h"
#include "WorldPartition/Cook/WorldPartitionCookPackage.h"
#include "WorldPartition/Cook/WorldPartitionCookPackageInterface.h"
#include "WorldPartition/Cook/WorldPartitionCookPackageContextInterface.h"
#include "WorldPartition/WorldPartitionStreamingDescriptor.h"
#include "WorldPartition/WorldPartitionLog.h"
#include "GameFramework/Actor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/ScopedTimers.h"

static FString GWorldPartitionExportStreamingCellsCSVDir;
static FAutoConsoleVariableRef CVarWorldPartitionExportStreamingCellsCSVDir(
	TEXT("wp.Cook.ExportStreamingCellsCSVDir"),
	GWorldPartitionExportStreamingCellsCSVDir,
	TEXT("When cooking, set to an output directory to emit <Dir>/<World>_cells.csv describing every generated runtime cell. Empty disables the export."));

static void WriteCookStreamingCellsCsv(UWorldPartition* WorldPartition)
{
	if (GWorldPartitionExportStreamingCellsCSVDir.IsEmpty() || !IsRunningCookCommandlet() || WorldPartition == nullptr)
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(WriteCookStreamingCellsCsv);

	const UWorld* World = WorldPartition->GetWorld();

	// Long package name, sanitized: short World->GetName() collides across maps/plugins sharing a name.
	const FString WorldName = World ? FPaths::MakeValidFileName(World->GetPackage()->GetName(), TEXT('_')) : TEXT("World");
	const FString CsvPath = GWorldPartitionExportStreamingCellsCSVDir / (WorldName + TEXT("_cells.csv"));

	UE_SCOPED_TIMER(*FString::Printf(TEXT("Streaming cells export for '%s'"), *GetPathNameSafe(World)), LogWorldPartition, Display);

	FWorldPartitionStreamingDescriptor Descriptor;
	{
		UE_SCOPED_TIMER(TEXT("Streaming cells export: build descriptor"), LogWorldPartition, Display);

		if (!FWorldPartitionStreamingDescriptor::BuildFromRuntimeHash(WorldPartition, Descriptor))
		{
			UE_LOGF(LogWorldPartition, Warning, "Streaming cells export: no streaming descriptor for '%ls'; CSV not written.", *GetPathNameSafe(World));
			return;
		}
	}

	TUniquePtr<FArchive> Csv{ IFileManager::Get().CreateFileWriter(*CsvPath) };
	if (!Csv)
	{
		UE_LOGF(LogWorldPartition, Warning, "Streaming cells export: could not create '%ls'.", *CsvPath);
		return;
	}

	Descriptor.WriteStreamingCellsCsv(*Csv);
	const int64 CsvBytes = Csv->Tell();
	if (!Csv->Close())
	{
		UE_LOGF(LogWorldPartition, Warning, "Streaming cells export: failed writing '%ls'.", *CsvPath);
		return;
	}

	if (UE_LOG_ACTIVE(LogWorldPartition, Display))
	{
		int32 NumCells = 0;
		int32 NumActorEntries = 0;
		for (const FWorldPartitionStreamingDescriptorGrid& Grid : Descriptor.StreamingGrids)
		{
			NumCells += Grid.StreamingCells.Num();
			for (const FWorldPartitionStreamingDescriptorCell& Cell : Grid.StreamingCells)
			{
				NumActorEntries += Cell.Actors.Num();
			}
		}

		UE_LOGF(LogWorldPartition, Display, "Streaming cells export: wrote '%ls' - %d grid(s), %d cell(s), %d actor entries, %.1f KiB.",
			*CsvPath, Descriptor.StreamingGrids.Num(), NumCells, NumActorEntries, CsvBytes / 1024.0);
	}
}

void UWorldPartition::BeginCook(IWorldPartitionCookPackageContext& CookContext)
{
	// A world loaded from a cooked package (e.g. by a cooked cooker) still has its cooked streaming; streaming is
	// generated again for this cook, which requires that none exists.
	FlushStreaming();

	if (bEnableStreaming && ShouldCookWithStreamingDisabled.IsBound() && ShouldCookWithStreamingDisabled.Execute(*this))
	{
		UE_LOGF(LogWorldPartition, Display, "[Cook] %ls is cooked with streaming disabled: all of its actors are saved in its persistent level.",
			*GetWorld()->GetPackage()->GetName());
		bEnableStreaming = false;
		bStreamingDisabledForCook = true;
	}

	OnBeginCook.Broadcast(CookContext);

	CookContext.RegisterPackageCookPackageGenerator(this);
}

void UWorldPartition::EndCook(IWorldPartitionCookPackageContext& CookContext)
{
	OnEndCook.Broadcast(CookContext);

	CookContext.UnregisterPackageCookPackageGenerator(this);

	WriteCookStreamingCellsCsv(this);

	FlushStreaming();

	if (bStreamingDisabledForCook)
	{
		bEnableStreaming = true;
		bStreamingDisabledForCook = false;
	}
}

UWorldPartition::FShouldCookWithStreamingDisabled UWorldPartition::ShouldCookWithStreamingDisabled;

bool UWorldPartition::GatherPackagesToCook(IWorldPartitionCookPackageContext& CookContext)
{
	TArray<FString> LevelPackagesToCook;
	TArray<URuntimeHashExternalStreamingObjectBase*> ExternalStreamingObjectsToCook;
	FGenerateStreamingContext Context = FGenerateStreamingContext()
		.SetLevelPackagesToGenerate(&LevelPackagesToCook)
		.SetGeneratedExternalStreamingObjects(&ExternalStreamingObjectsToCook);

	// Generate streaming
	FGenerateStreamingParams Params = FGenerateStreamingParams()
		.SetContainerInstanceCollection(*this, FStreamingGenerationContainerInstanceCollection::ECollectionType::BaseAndEDLs)
		.SetFilteredClasses(CookContext.GetParams().FilteredClasses);

	// Only dump streaming generation logs when cooking
	if (!IsRunningCookCommandlet())
	{
		Params.SetOutputLogType(TEXT(""));
	}

	if (!GenerateContainerStreaming(Params, Context))
	{
		return false;
	}

	bool bIsSuccess = true;
	const FString WorldPackageName = GetPackage()->GetName();
	auto AddPackageToCookContext = [this, &CookContext, &WorldPackageName, &bIsSuccess](IWorldPartitionCookPackageObject* InCookPackageObject, const FString& InPackageName)
	{
		if (InCookPackageObject)
		{
			check(InCookPackageObject->GetPackageNameToCreate() == InPackageName);
			const UExternalDataLayerAsset* ExternalDataLayerAsset = InCookPackageObject->GetExternalDataLayerAsset();

			// The EDL filter list, when set, will exclude any package which is not part of the EDL list
			const TSet<FTopLevelAssetPath>& EDLCookFilters = UWorldPartitionSettings::GetEDLCookFilters();
			if (!EDLCookFilters.IsEmpty())
			{
				if (!ExternalDataLayerAsset || !EDLCookFilters.Contains(FTopLevelAssetPath(ExternalDataLayerAsset)))
				{
					return;
				}
			}

			const FString ExternalContentRoot = ExternalDataLayerAsset ? ExternalDataLayerManager->GetExternalDataLayerLevelRootPath(ExternalDataLayerAsset) : FString();
			const FString& Root = ExternalDataLayerAsset ? ExternalContentRoot : WorldPackageName;
			if (!CookContext.GetParams().IsGeneratedRootPathIncluded(Root))
			{
				return;
			}
			if (CookContext.AddPackageToGenerate(this, InCookPackageObject, Root, InPackageName))
			{
				return;
			}
		}
		bIsSuccess = false;
	};

	// Add level packages to the CookContext
	for (const FString& PackageName : LevelPackagesToCook)
	{
		IWorldPartitionCookPackageObject* CookPackageObject = GetCookPackageObject(FWorldPartitionCookPackage(TEXT("<Root>"), PackageName, FWorldPartitionCookPackage::EType::Level, FWorldPartitionPackageHash()));
		AddPackageToCookContext(CookPackageObject, PackageName);
	}

	// Add external streaming objects to the CookContext
	for (IWorldPartitionCookPackageObject* CookPackageObject : ExternalStreamingObjectsToCook)
	{
		AddPackageToCookContext(CookPackageObject, CookPackageObject->GetPackageNameToCreate());
	}

	return bIsSuccess;
}

bool UWorldPartition::PrepareGeneratorPackageForCook(IWorldPartitionCookPackageContext& CookContext, TArray<UPackage*>& OutModifiedPackages)
{
	bool bIsSuccess = true;
	check(RuntimeHash);
	for (IWorldPartitionCookPackageObject* CookPackageObject : RuntimeHash->GetAlwaysLoadedCells())
	{
		if (!CookPackageObject->OnPrepareGeneratorPackageForCook(OutModifiedPackages))
		{
			bIsSuccess = false;
		}
	}
	ExternalDataLayerManager->ForEachExternalStreamingObjects([&OutModifiedPackages, &bIsSuccess](URuntimeHashExternalStreamingObjectBase* StreamingObject)
	{
		if (!StreamingObject->OnPrepareGeneratorPackageForCook(OutModifiedPackages))
		{
			bIsSuccess = false;
		}
		return true;
	});

	// Actors of other cells that got loaded through ResolveSubobject while the always loaded cells were prepared (a construction script loading a soft
	// reference to them) can't stay in the persistent level: when cooking, AActor::PreSaveFromRoot detaches the external package of every actor of the
	// level, so they would be saved with the generator package and a second time with their own cell. Release them; their cell loads them again.
	TArray<AActor*> ReleasedActors;
	for (int32 Index = LoadedSubobjects.Num() - 1; Index >= 0; --Index)
	{
		const FWorldPartitionReference& LoadedSubobject = LoadedSubobjects[Index];
		if (LoadedSubobject.IsValid())
		{
			AActor* Actor = LoadedSubobject.GetActor();
			if (Actor && Actor->IsPackageExternal() && !Actor->ShouldLevelKeepRefIfExternal() && (Actor->GetLevel() == World->PersistentLevel))
			{
				UE_LOGF(LogWorldPartition, Display, "Unloading actor %ls(%ls) that was loaded through a world partition reference while preparing the generator package", *Actor->GetActorNameOrLabel(), *Actor->GetName());
				ReleasedActors.AddUnique(Actor);
				LoadedSubobjects.RemoveAtSwap(Index);
			}
		}
	}

	// A released actor that is still in the persistent level wasn't unloaded: something else references it, or an outer loading context deferred the unload
	for (AActor* ReleasedActor : ReleasedActors)
	{
		if (World->PersistentLevel->Actors.Contains(ReleasedActor))
		{
			UE_LOGF(LogWorldPartition, Warning, "Actor %ls is still loaded after releasing its world partition references, it will be saved with the generator package and with its own cell", *ReleasedActor->GetPathName());
		}
	}

	return bIsSuccess;
}

bool UWorldPartition::PopulateGeneratorPackageForCook(IWorldPartitionCookPackageContext& CookContext, const TArray<FWorldPartitionCookPackage*>& InPackagesToCook, TArray<UPackage*>& OutModifiedPackages)
{
	auto OnPopulateGeneratorPackageForCook = [this, &CookContext](const FWorldPartitionCookPackage* InPackageToCook)
	{
		IWorldPartitionCookPackageObject* CookPackageObject = GetCookPackageObject(*InPackageToCook);
		return CookPackageObject && CookPackageObject->OnPopulateGeneratorPackageForCook(CookContext, InPackageToCook->GetPackage());
	};

	TArray<const FWorldPartitionCookPackage*> GenericPackagesToCook;
	for (const FWorldPartitionCookPackage* PackageToCook : InPackagesToCook)
	{
		if (PackageToCook->Type == FWorldPartitionCookPackage::EType::Level)
		{
			if (!OnPopulateGeneratorPackageForCook(PackageToCook))
			{
				return false;
			}
		}
		else // Delay generic packages as they depend on level packages
		{
			check(PackageToCook->Type == FWorldPartitionCookPackage::EType::Generic);
			GenericPackagesToCook.Add(PackageToCook);
		}
	}

	// Move on to delayed packages
	for (const FWorldPartitionCookPackage* GenericPackageToCook : GenericPackagesToCook)
	{
		if (!OnPopulateGeneratorPackageForCook(GenericPackageToCook))
		{
			return false;
		}
	}

	return true;
}

bool UWorldPartition::PopulateGeneratedPackageForCook(IWorldPartitionCookPackageContext& CookContext, const FWorldPartitionCookPackage& InPackageToCook, TArray<UPackage*>& OutModifiedPackages)
{
	auto GetCookPackageObjectPath = [this](IWorldPartitionCookPackageObject* InCookPackageObject)
	{
		const UExternalDataLayerAsset* ExternalDataLayerAsset = InCookPackageObject->GetExternalDataLayerAsset();
		const URuntimeHashExternalStreamingObjectBase* StreamingObject = ExternalDataLayerManager->ExternalStreamingObjects.FindChecked(ExternalDataLayerAsset);
		TStringBuilder<256> CookPackageObjectPath;
		CookPackageObjectPath += ExternalDataLayerManager->GetExternalStreamingObjectPackagePath(ExternalDataLayerAsset);
		CookPackageObjectPath += TEXT(".");
		CookPackageObjectPath += URuntimeHashExternalStreamingObjectBase::GetCookedExternalStreamingObjectName();
		CookPackageObjectPath += TEXT(".");
		CookPackageObjectPath += Cast<UObject>(InCookPackageObject)->GetName();
		return FSoftObjectPath(*CookPackageObjectPath);
	};

	OutModifiedPackages.Reset();
	if (IWorldPartitionCookPackageObject* CookPackageObject = GetCookPackageObject(InPackageToCook))
	{
		if (CookPackageObject->OnPopulateGeneratedPackageForCook(CookContext, InPackageToCook.GetPackage(), OutModifiedPackages))
		{
			// Since PopulateGeneratedPackageForCook on the external streaming object package changes its outer (which affects its cells object path) and can be
			// called after a call to PopulateGeneratedPackageForCook on a package of any cell external streaming object, we need to generate the cell path manually.
			if ((InPackageToCook.Type == FWorldPartitionCookPackage::EType::Level) && CookPackageObject->GetExternalDataLayerAsset())
			{
				if (UWorld* PackageWorld = UWorld::FindWorldInPackage(InPackageToCook.GetPackage()); ensure(PackageWorld))
				{
					FSetWorldPartitionRuntimeCell SetWorldPartitionRuntimeCell(PackageWorld->PersistentLevel, GetCookPackageObjectPath(CookPackageObject));
				}
			}
			return true;
		}
	}
	return false;
}

IWorldPartitionCookPackageObject* UWorldPartition::GetCookPackageObject(const FWorldPartitionCookPackage& InPackageToCook) const
{
	if (InPackageToCook.Type == FWorldPartitionCookPackage::EType::Level)
	{
		return GetCellForPackage(InPackageToCook);
	}
	else if (InPackageToCook.Type == FWorldPartitionCookPackage::EType::Generic)
	{
		return ExternalDataLayerManager->GetExternalStreamingObjectForCookPackage(InPackageToCook.RelativePath);
	}
	return nullptr;
}

UWorldPartitionRuntimeCell* UWorldPartition::GetCellForPackage(const FWorldPartitionCookPackage& InPackageToCook) const
{
	if (InPackageToCook.Type == FWorldPartitionCookPackage::EType::Level)
	{
		if (UWorldPartitionRuntimeCell* Cell = RuntimeHash->GetCellForCookPackage(InPackageToCook.RelativePath))
		{
			return Cell;
		}
		return ExternalDataLayerManager->GetCellForCookPackage(InPackageToCook.RelativePath);
	}
	return nullptr;
}

#endif