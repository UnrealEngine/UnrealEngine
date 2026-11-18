// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityWorldMetaData.h"

#include "Engine/World.h"
#include "Entity.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataDump.h"
#include "EntityMetaDataLog.h"
#include "EntityMetaDataPackageScan.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityWorldMetaData)

namespace UE::EntityMetaData::Private
{
	static void DumpWorldMetaData(const TArray<FString>& Args, UWorld* World)
	{
		const UEntityWorldMetaData* MetaData = UEntityWorldMetaData::Get(World);
		if (!MetaData)
		{
			UE_LOGF(LogEntityMetaData, Display, "No entity metadata for world '%ls'", *GetNameSafe(World));
			return;
		}

		const UE::EntityMetaData::FEntityMetaDataStore& Store = MetaData->GetStore();
		TStringBuilder<4096> Text;
		DumpStore(Store, GetPathNameSafe(World), Text);
		const FString Filename = WriteDumpFile(GetNameSafe(World), Text);
		UE_LOGF(LogEntityMetaData, Display, "Entity metadata of '%ls': %d entities, dumped to '%ls'",
			*GetNameSafe(World), Store.Num(), Filename.IsEmpty() ? TEXT("<failed to write>") : *Filename);

		if (Args.Contains(TEXT("-log")))
		{
			LogStore(Store, FString::Printf(TEXT("Entity metadata of %s"), *GetNameSafe(World)));
		}
	}

	static FAutoConsoleCommandWithWorldAndArgs CmdDumpWorldMetaData(
		TEXT("SceneGraph.EntityMetaData.Dump"),
		TEXT("Writes the entity metadata UEntityWorldMetaData holds for the world to Saved/EntityMetaData: every entity sorted by path with its")
		TEXT(" parent, package, class, flags and metadata, and the source of each package. -log also logs the entity tree."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&DumpWorldMetaData)
	);

	static void RefreshWorldMetaData(UWorld* World)
	{
		UEntityWorldMetaData* MetaData = UEntityWorldMetaData::Get(World);
		if (!MetaData)
		{
			UE_LOGF(LogEntityMetaData, Display, "No entity metadata for world '%ls'", *GetNameSafe(World));
			return;
		}

		MetaData->Refresh();
	}

	static FAutoConsoleCommandWithWorld CmdRefreshWorldMetaData(
		TEXT("SceneGraph.EntityMetaData.Refresh"),
		TEXT("Rescans the world's entity metadata from the package files on disk."),
		FConsoleCommandWithWorldDelegate::CreateStatic(&RefreshWorldMetaData)
	);

	static void BenchmarkScan(const TArray<FString>& Args, UWorld* World)
	{
		const UPackage* WorldPackage = World ? World->GetPackage() : nullptr;
		FPackagePath PackagePath = WorldPackage ? WorldPackage->GetLoadedPath() : FPackagePath();
		if (!WorldPackage || PackagePath.IsEmpty() || !FPackageName::DoesPackageExist(PackagePath, &PackagePath))
		{
			UE_LOGF(LogEntityMetaData, Display, "World '%ls' has no package file to scan", *GetNameSafe(World));
			return;
		}

		const int32 Count = Args.IsEmpty() ? 10 : FMath::Max(1, FCString::Atoi(*Args[0]));
		const FString Filename = PackagePath.GetLocalFullPath();
		const FName PackageName = WorldPackage->GetLoadedPath().GetPackageFName();

		// Same options as Refresh; the scans go to a local store, so the world's store is left as it is
		FScanOptions Options;
		Options.ClassProvider = UEntityClassMetaData::Get();
		TArray<double> Milliseconds;
		FScanResult Result;
		int32 NumEntities = 0;
		int32 NumMetadataStructs = 0;
		for (int32 Iteration = 0; Iteration < Count; ++Iteration)
		{
			FEntityMetaDataStore Store;
			const double Start = FPlatformTime::Seconds();
			if (!ScanPackageMetaData(Filename, PackageName, Options, Store, &Result))
			{
				UE_LOGF(LogEntityMetaData, Warning, "Benchmark: could not scan '%ls'", *PackageName.ToString());
				return;
			}
			Milliseconds.Add((FPlatformTime::Seconds() - Start) * 1000.0);
			NumEntities = Store.Num();
			NumMetadataStructs = Store.NumMetadataStructs();
		}

		// The first scan may read class metadata the later ones find cached
		const double First = Milliseconds[0];
		Milliseconds.Sort();
		double Total = 0.0;
		for (const double Value : Milliseconds)
		{
			Total += Value;
		}
		UE_LOGF(LogEntityMetaData, Display,
			"Benchmark of '%ls', %d scans: min %.3f ms, median %.3f ms, mean %.3f ms, max %.3f ms, first %.3f ms;"
			" %d packages, %d exports, %d entities, %d metadata structs, %d unresolved object references per scan",
			*PackageName.ToString(), Count, Milliseconds[0], Milliseconds[Count / 2], Total / Count, Milliseconds.Last(), First,
			Result.NumPackagesRead, Result.NumExports, NumEntities, NumMetadataStructs, Result.NumUnresolvedObjectPaths);
	}

	static FAutoConsoleCommandWithWorldAndArgs CmdBenchmarkScan(
		TEXT("SceneGraph.EntityMetaData.BenchmarkScan"),
		TEXT("Scans the world's package files N times (default 10) into a scratch store and logs the timings and counts."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&BenchmarkScan)
	);
}

UEntityWorldMetaData* UEntityWorldMetaData::Get(const UWorld* InWorld)
{
	if (InWorld)
	{
		return InWorld->GetSubsystem<UEntityWorldMetaData>();
	}

	return nullptr;
}

void UEntityWorldMetaData::OnPreLoadWorldPackage(FName PackageName, TSet<FName>& LoadTags)
{
	if (UE::EntityMetaData::IsEnabled())
	{
		LoadTags.Add(UE::EntityPackage::GetDontLoadExternalEntitiesTag());
	}
}

bool UEntityWorldMetaData::ShouldCreateSubsystem(UObject* Outer) const
{
	return UE::EntityMetaData::IsEnabled() && Super::ShouldCreateSubsystem(Outer);
}

bool UEntityWorldMetaData::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	// Only the main editor world. Not PIE, game, or preview worlds (Blueprint editor, Static Mesh editor, etc.).
	return WorldType == EWorldType::Editor;
}

void UEntityWorldMetaData::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// The store mirrors the files: every save or delete of a package of this world is applied to it
	PackageWatcher.Start(
		[this](FName PackageName)
		{
			return IsWorldEntityPackage(PackageName);
		},
		[this](TConstArrayView<UE::EntityMetaData::FPackageChange> Changes)
		{
			OnPackagesChanged(Changes);
		});

	// Replaced objects (Blueprint reinstancing, asset reload) must not be left referenced by the metadata
	ObjectsReplacedHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddUObject(this, &UEntityWorldMetaData::OnObjectsReplaced);

	// The metadata does not keep the objects it references alive: the ones about to be destroyed become unresolved paths
	PostReachabilityAnalysisHandle = FCoreUObjectDelegates::PostReachabilityAnalysis.AddUObject(this, &UEntityWorldMetaData::OnPostReachabilityAnalysis);

	// Instances of a saved or deleted prefab, or of a prefab deriving from it, no longer build on the same class metadata
	if (UEntityClassMetaData* ClassMetaData = UEntityClassMetaData::Get())
	{
		ClassesInvalidatedHandle = ClassMetaData->OnClassesInvalidated().AddUObject(this, &UEntityWorldMetaData::OnClassesInvalidated);
	}
}

void UEntityWorldMetaData::PostInitialize()
{
	Super::PostInitialize();

	UE_LOGF(LogEntityMetaData, Verbose, "UEntityWorldMetaData initialized for world '%ls'", *GetNameSafe(GetWorld()));

	// The world package is fully loaded at this point; read the entity metadata its file (and external entity packages) hold
	Refresh();
}

void UEntityWorldMetaData::PreDeinitialize()
{
	PackageWatcher.Stop();
	FCoreUObjectDelegates::OnObjectsReplaced.Remove(ObjectsReplacedHandle);
	ObjectsReplacedHandle.Reset();
	FCoreUObjectDelegates::PostReachabilityAnalysis.Remove(PostReachabilityAnalysisHandle);
	PostReachabilityAnalysisHandle.Reset();
	if (UEntityClassMetaData* ClassMetaData = UEntityClassMetaData::Get())
	{
		ClassMetaData->OnClassesInvalidated().Remove(ClassesInvalidatedHandle);
	}
	ClassesInvalidatedHandle.Reset();
	Store.Reset();

	Super::PreDeinitialize();
}

void UEntityWorldMetaData::Deinitialize()
{
	UE_LOGF(LogEntityMetaData, Verbose, "UEntityWorldMetaData deinitialized for world '%ls'", *GetNameSafe(GetWorld()));

	Super::Deinitialize();
}

void UEntityWorldMetaData::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);
	UEntityWorldMetaData* This = static_cast<UEntityWorldMetaData*>(InThis);
	This->Store.AddReferencedObjects(Collector, InThis);
}

void UEntityWorldMetaData::Refresh()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UEntityWorldMetaData::Refresh);

	// The rescan reads every package as it is now, including the pending ones
	PackageWatcher.DiscardPending();

	const UWorld* World = GetWorld();
	const UPackage* WorldPackage = World ? World->GetPackage() : nullptr;
	if (!WorldPackage)
	{
		Store.Reset();
		return;
	}

	// The class metadata resolves each entity's class chain ahead of the entity itself: prefab instances only save themselves
	// and their overrides, so their template trees come from the class metadata the scan makes present first.
	UE::EntityMetaData::ScanWorldPackageMetaData(*WorldPackage, UEntityClassMetaData::Get(), Store);
}

bool UEntityWorldMetaData::IsWorldEntityPackage(FName PackageName) const
{
	const UWorld* World = GetWorld();
	const UPackage* WorldPackage = World ? World->GetPackage() : nullptr;
	if (!WorldPackage || PackageName.IsNone())
	{
		return false;
	}

	const FName WorldPackageName = UE::EntityMetaData::GetPackageIdentityName(*WorldPackage);
	if (PackageName == WorldPackageName)
	{
		return true;
	}

	// External entity packages nest under the folder named after the world package: <World>/<Entity>/<Child>
	TStringBuilder<256> Prefix;
	Prefix << WorldPackageName << TEXT('/');
	TStringBuilder<256> Name;
	Name << PackageName;
	return Name.ToView().StartsWith(Prefix.ToView(), ESearchCase::IgnoreCase);
}

void UEntityWorldMetaData::ApplySavedPackage(FName PackageName, const FString& Filename)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UEntityWorldMetaData::ApplySavedPackage);
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(PackageName);

	// Same reading options as Refresh: class chains first
	UE::EntityMetaData::FScanOptions Options;
	Options.ClassProvider = UEntityClassMetaData::Get();

	// The objects that were just saved are what the file holds; the file is read only when the package is no longer clean
	UE::EntityMetaData::FPackageContents Contents;
	if (const UPackage* SavedPackage = UE::EntityMetaData::FindCleanLoadedPackage(PackageName))
	{
		UE::EntityMetaData::GatherLivePackageContents(*SavedPackage, PackageName, Options, Contents);
	}
	else if (!UE::EntityMetaData::ReadPackageContents(Filename, PackageName, Options, Contents))
	{
		return;
	}

	UE::EntityMetaData::FEntityMetaDataChanges Changes;
	Store.ApplyPackage(Contents, &Changes);
	ApplyChanges(Changes);
}

void UEntityWorldMetaData::RemoveDeletedPackage(FName PackageName)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UEntityWorldMetaData::RemoveDeletedPackage);

	UE::EntityMetaData::FEntityMetaDataChanges Changes;
	Store.RemovePackage(PackageName, &Changes);
	ApplyChanges(Changes);
}

void UEntityWorldMetaData::FlushPendingPackages()
{
	PackageWatcher.Flush();
}

void UEntityWorldMetaData::OnPackagesChanged(TConstArrayView<UE::EntityMetaData::FPackageChange> Changes)
{
	for (const UE::EntityMetaData::FPackageChange& Change : Changes)
	{
		if (Change.IsDeleted())
		{
			RemoveDeletedPackage(Change.PackageName);
		}
		else
		{
			ApplySavedPackage(Change.PackageName, Change.Filename);
		}
	}
}

void UEntityWorldMetaData::ApplyChanges(const UE::EntityMetaData::FEntityMetaDataChanges& Changes)
{
	if (Changes.IsEmpty())
	{
		return;
	}

	UE_LOGF(LogEntityMetaData, Verbose, "Entity metadata of '%ls': %d added, %d updated, %d reparented, %d removed",
		*GetNameSafe(GetWorld()), Changes.Added.Num(), Changes.Updated.Num(), Changes.Reparented.Num(), Changes.Removed.Num());

	StoreChangedEvent.Broadcast(Store, Changes);
}

void UEntityWorldMetaData::OnObjectsReplaced(const TMap<UObject*, UObject*>& ReplacementMap)
{
	UE::EntityMetaData::FEntityMetaDataChanges Changes;
	Store.ReplaceObjectReferences(ReplacementMap, &Changes);
	ApplyChanges(Changes);
}

void UEntityWorldMetaData::OnPostReachabilityAnalysis()
{
	Store.ReleaseUnreachableReferences();
}

void UEntityWorldMetaData::OnClassesInvalidated(TConstArrayView<FTopLevelAssetPath> ClassPaths)
{
	const TSet<FTopLevelAssetPath> Invalidated(ClassPaths);
	TArray<UE::EntityMetaData::FEntityMetaDataId> Instances;
	Store.ForEachEntity([this, &Invalidated, &Instances](UE::EntityMetaData::FEntityMetaDataId Id)
	{
		if (Invalidated.Contains(Store.GetClassPath(Id)))
		{
			Instances.Add(Id);
		}
	});

	UE::EntityMetaData::FEntityMetaDataChanges Changes;
	Store.MarkUpdated(Instances, &Changes);
	ApplyChanges(Changes);
}
