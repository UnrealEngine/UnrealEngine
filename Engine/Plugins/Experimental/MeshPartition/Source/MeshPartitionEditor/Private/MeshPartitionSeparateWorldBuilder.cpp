// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionSeparateWorldBuilder.h"

#include "Algo/IsSorted.h"
#include "MeshPartition.h"
#include "MeshPartitionChannelCollection.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionDescriptorCache.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionEditorModule.h"
#include "MeshPartitionEditorSubsystem.h"
#include "MeshPartitionMeshBuilder.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionWorldPartitionHelpers.h"
#include "EditorWorldUtils.h"
#include "EngineUtils.h"
#include "MaterialCache/MaterialCache.h"
#include "UObject/Package.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionHandle.h"
#include "WorldPartition/WorldPartitionHelpers.h"
#include "WorldPartition/WorldPartitionSubsystem.h"

static TAutoConsoleVariable<bool> CVarFillModifiersToProcess(
	TEXT("MeshPartition.SeparateWorldBuilder.FillModifiersToProcess"),
	true,
	TEXT("When false, skips filling ModifiersToProcess during PIE build (debug only)."));

namespace UE::MeshPartition
{

struct FModifierGroupBuildCacheKey
{
	FGuid MeshPartitionGUID;
	FName BuildVariantName;
	TArray<FSoftObjectPath> BaseModifierPaths;

	bool operator==(const FModifierGroupBuildCacheKey& InOther) const
	{
		return MeshPartitionGUID == InOther.MeshPartitionGUID
			&& BuildVariantName == InOther.BuildVariantName
			&& BaseModifierPaths == InOther.BaseModifierPaths;
	}

	friend uint32 GetTypeHash(const FModifierGroupBuildCacheKey& InKey)
	{
		return HashCombine(HashCombine(GetTypeHash(InKey.MeshPartitionGUID), GetTypeHash(InKey.BuildVariantName)), HashBaseModifierPaths(InKey.BaseModifierPaths));
	}

	// Compute a stable hash from the sorted base modifier paths on the BuildInfo.
	static uint32 HashBaseModifierPaths(const TArray<FSoftObjectPath>& InBaseModifierPaths)
	{
		// HashCombine is order-dependent; paths must be sorted for deterministic results.
		ensure(Algo::IsSorted(InBaseModifierPaths, [](const FSoftObjectPath& A, const FSoftObjectPath& B) { return A.GetAssetPath().Compare(B.GetAssetPath()) < 0; }));

		uint32 Hash = 0;
		for (const FSoftObjectPath& Path : InBaseModifierPaths)
		{
			Hash = HashCombine(Hash, GetTypeHash(Path));
		}
		return Hash;
	}
};

struct FCachedModifierGroupBuild
{
	TSharedPtr<const FSectionChannels> Channels;
	TMap<FIntVector, TSharedPtr<const FMeshData>> CellMeshes;		// Keyed by absolute world-space grid coordinate
	FModifierGroup ModifierGroup;
	FGuid ModifiersHash;										// Computed once on cache miss, reused for subsequent siblings
	TSet<FWorldPartitionReference> ActorRefs;			// Keeps modifier actors loaded while cache is alive
};

struct FModifierGroupBuildCache
{
	TMap<FModifierGroupBuildCacheKey, FCachedModifierGroupBuild> Entries;
};

namespace MeshPartitionSeparateWorldBuilderLocals
{

void ApplyGridCellToSection(ACompiledSection*					InCompiledSection,
							const FCachedModifierGroupBuild&	InCachedBuild,
							UMeshPartitionEditorComponent*		InEditorComponent)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::SeparateWorldBuilder::ApplyGridCellToSection);

	const FCompiledSectionBuildInfo& BuildInfo = InCompiledSection->GetBuildInfo();
	const FIntVector& GridCellCoord = BuildInfo.GridCellCoord;

	const TSharedPtr<const FMeshData>* CellMeshPtr = InCachedBuild.CellMeshes.Find(GridCellCoord);

	if (!CellMeshPtr || !*CellMeshPtr)
	{
		UE_LOG(LogMegaMeshEditor, Verbose, TEXT("No geometry for grid cell (%d,%d,%d) — leaving as placeholder."), GridCellCoord.X, GridCellCoord.Y, GridCellCoord.Z);
		return;
	}

	if (!ensure(InCachedBuild.Channels.IsValid()))
	{
		UE_LOG(LogMegaMeshEditor, Warning, TEXT("No section channels for grid cell (%d,%d,%d) — leaving as placeholder."), GridCellCoord.X, GridCellCoord.Y, GridCellCoord.Z);
		return;
	}

	InEditorComponent->ApplyBuiltMeshToSection(InCompiledSection, *CellMeshPtr, *InCachedBuild.Channels, InCachedBuild.ModifierGroup);
	InCompiledSection->SetIsPlaceholder(false);

	UE_LOG(LogMegaMeshEditor, Verbose, TEXT("Built grid cell (%d,%d,%d): %p %s (%d vertices, %d tris)"),
		   GridCellCoord.X, GridCellCoord.Y, GridCellCoord.Z, InCompiledSection, *InCompiledSection->GetActorNameOrLabel(),
		   (*CellMeshPtr)->VertexCount(), (*CellMeshPtr)->TriangleCount());
}

// Splits the full mesh into grid cells, stores the result in the build cache, and
// returns a pointer to the cached entry. Returns nullptr if the split could not be
// performed (caller falls through to single-section path).
FCachedModifierGroupBuild* SplitAndCacheGridBuild(const FCompiledSectionBuildInfo&				InBuildInfo,
												  const FBuildTaskHandle&						InTaskHandle,
												  FModifierGroup&&								InModifierGroup,
												  TSet<FWorldPartitionReference>&&				InActorRefs,
												  FModifierGroupBuildCache&						InCache)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::SeparateWorldBuilder::SplitAndCacheGridBuild);

	// Read from BuildInfo — set by the WorldUpdater when creating placeholders.
	// ResolveGridCellSizeFromPipeline requires access to WP RuntimeHash, which is not
	// available in the PIE world; the editor world resolved and stamped it at placeholder creation.
	const uint32 ResolvedGridCellSize = InBuildInfo.ResolvedGridCellSize;
	TSharedPtr<const FMeshData> ProcessedMesh = InTaskHandle.GetTask()->GetMesh();

	UE_LOG(LogMegaMeshEditor, Verbose, TEXT("Grid-split build: GridCellCoord=(%d,%d,%d) ResolvedGridCellSize=%u MeshBounds=[%.1f,%.1f,%.1f]-[%.1f,%.1f,%.1f]"),
		   InBuildInfo.GridCellCoord.X, InBuildInfo.GridCellCoord.Y, InBuildInfo.GridCellCoord.Z, ResolvedGridCellSize,
		   ProcessedMesh ? ProcessedMesh->GetBounds().Min.X : 0.0, ProcessedMesh ? ProcessedMesh->GetBounds().Min.Y : 0.0, ProcessedMesh ? ProcessedMesh->GetBounds().Min.Z : 0.0,
		   ProcessedMesh ? ProcessedMesh->GetBounds().Max.X : 0.0, ProcessedMesh ? ProcessedMesh->GetBounds().Max.Y : 0.0, ProcessedMesh ? ProcessedMesh->GetBounds().Max.Z : 0.0);

	if ((ResolvedGridCellSize == 0) || !ProcessedMesh)
	{
		UE_LOG(LogMegaMeshEditor, Warning, TEXT("Grid cell size could not be resolved for grid-split build — falling back to single-section."));
		return nullptr;
	}

	// Split the full mesh into grid cells keyed by absolute world-space coordinates.
	// Absolute coordinates decouple this path from the WorldUpdater's placeholder creation:
	// both derive cell coordinates from world position and cell size alone, independent of
	// the bounding box used to enumerate cells. Extra cells (from modifiers growing the mesh
	// beyond ComputeBaseBounds) simply won't match any placeholder and are harmlessly skipped.
	TMap<FIntVector, FMeshData> RawCellMeshes = GridHelpers::BuildGridCellMeshes(*ProcessedMesh, static_cast<double>(ResolvedGridCellSize));

	UE_LOG(LogMegaMeshEditor, Verbose, TEXT("Grid-split produced %d non-empty cells (GridCellCoord=(%d,%d,%d))."),
		   RawCellMeshes.Num(), InBuildInfo.GridCellCoord.X, InBuildInfo.GridCellCoord.Y, InBuildInfo.GridCellCoord.Z);

	FCachedModifierGroupBuild NewCache;
	NewCache.Channels = InTaskHandle.GetTask()->GetSectionChannels();
	NewCache.CellMeshes.Reserve(RawCellMeshes.Num());

	for (TPair<FIntVector, FMeshData>& CellEntry : RawCellMeshes)
	{
		NewCache.CellMeshes.Add(CellEntry.Key, MakeShared<const FMeshData>(MoveTemp(CellEntry.Value)));
	}

	NewCache.ModifierGroup = MoveTemp(InModifierGroup);
	NewCache.ModifiersHash = InBuildInfo.ModifiersHash;
	NewCache.ActorRefs = MoveTemp(InActorRefs);

	FModifierGroupBuildCacheKey CacheKey{InBuildInfo.MegaMeshGUID, InBuildInfo.BuildVariantName, InBuildInfo.BaseModifierPaths};
	return &InCache.Entries.Add(CacheKey, MoveTemp(NewCache));
}

} // namespace MeshPartitionSeparateWorldBuilderLocals

// ---------------------------------------------------------------------------
// FSeparateWorldBuilder
// ---------------------------------------------------------------------------

void FSeparateWorldBuilder::InitializeToBuildOutOfWorldPackage(const FString& InWorldPackageName)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::SeparateWorldBuilder::InitializeToBuildOutOfWorldPackage);

	// unload existing world if necessary
	if (World != nullptr)
	{
		FString ExistingWorldPackageName = World->GetPackage()->GetPathName();

		if (ExistingWorldPackageName != InWorldPackageName)
		{
			UE_LOG(LogMegaMeshEditor, Verbose, TEXT("InitializeToBuildOutOfWorldPackage: Changing Worlds '%s' ==> '%s'"), *ExistingWorldPackageName, *InWorldPackageName);

			// delete existing world
			World->MarkObjectsPendingKill();
			World->DestroyWorld(false);
			World->RemoveFromRoot();
			World = nullptr;

			// ensure it will be garbage collected when we are done...
			// TODO: we might want to run our own GC as by default GC only runs at PIE transition / save / load in editor
			check(!BuilderPackage->HasAllFlags(EObjectFlags::RF_MarkAsRootSet));
		}
		else
		{
			UE_LOG(LogMegaMeshEditor, Verbose, TEXT("InitializeToBuildOutOfWorldPackage: Using Existing World '%s' == '%s'"), *ExistingWorldPackageName, *InWorldPackageName);
		}
	}
	else
	{
		UE_LOG(LogMegaMeshEditor, Verbose, TEXT("InitializeToBuildOutOfWorldPackage: Loading New World '%s'"), *InWorldPackageName);
	}

	if (BuilderPackage == nullptr)
	{
		BuilderPackage = CreatePackage(TEXT("/Temp/MeshPartitionBuilderPackage"));
	}

	ensure(BuilderPackage);

	if (World == nullptr)
	{
		const TCHAR* LongPackageName = *InWorldPackageName;
		ELoadFlags LoadFlags = (ELoadFlags)
				( ELoadFlags::LOAD_None
				| ELoadFlags::LOAD_NoWarn
				| ELoadFlags::LOAD_EditorOnly
				| ELoadFlags::LOAD_DisableCompileOnLoad);
		FArchive* ReaderArchive = nullptr;
		FLinkerInstancingContext* LinkerInstancingContext = nullptr;
		UPackage* MapPackage = LoadPackage(BuilderPackage, LongPackageName, LoadFlags, ReaderArchive, LinkerInstancingContext);

		check(MapPackage);

		World = UWorld::FindWorldInPackage(MapPackage);

		check(!World->IsPlayInEditor());
	}

	ensure(World);
}

void FSeparateWorldBuilder::BuildCompiledSectionMesh(MeshPartition::ACompiledSection* InCompiledSection, FName InBuildVariantName)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::SeparateWorldBuilder::BuildCompiledSectionMesh);

	// NOTE: the compiled section is the actor we need to build the mesh for
	// however, the compiled section does NOT belong to our World (our World is a temp world loaded just for building)
	check(InCompiledSection);
	UWorld* CompiledSectionWorld = InCompiledSection->GetWorld();

	if (CompiledSectionWorld == nullptr)
	{
		// The compiled section's level may have been streamed out. The actor is still
		// reachable via weak pointer but its world is gone — skip it.
		UE_LOG(LogMegaMeshEditor, Warning, TEXT("BuildCompiledSectionMesh: compiled section %s has no world — skipping (likely streamed out)."), *InCompiledSection->GetActorNameOrLabel());
		return;
	}

	MeshPartition::FCompiledSectionBuildInfo BuildInfo = InCompiledSection->GetBuildInfo();

	// Fix PIE paths early so that all downstream uses (cache keys, modifier group building)
	// operate on consistent editor-world paths.
	{
		MeshPartition::EditorUtils::FPIEPathFixer& PIEPathFixer = UMeshPartitionEditorSubsystem::GetPIEPathFixer();
		for (FSoftObjectPath& ModifierPath : BuildInfo.BaseModifierPaths)
		{
			PIEPathFixer.FixInPlace(ModifierPath);
		}

		// Re-sort after PIE-fixing: FixInPlace changes path strings, which can break the
		// lexicographic order that HashBaseModifierPaths requires for deterministic hashing.
		BuildInfo.BaseModifierPaths.Sort([](const FSoftObjectPath& A, const FSoftObjectPath& B) { return A.GetAssetPath().Compare(B.GetAssetPath()) < 0; });
	}

	// Get the mesh partition definition.  Note that the compiled section is in a streaming cell, and it's parent mesh partition may not be loaded
	// So instead we make sure to grab the definition from the path stored on the buildinfo
	FSoftObjectPath MeshPartitionDefinitionPath(BuildInfo.MegaMeshDefinitionPath);
	TSoftObjectPtr<UMeshPartitionDefinition> MeshPartitionDefinition(MeshPartitionDefinitionPath);
	UMeshPartitionDefinition* Definition = MeshPartitionDefinition.Get();

	if (Definition == nullptr)
	{
		Definition = UMeshPartitionDefinition::StaticClass()->GetDefaultObject<UMeshPartitionDefinition>();
	}

	const MeshPartition::FCompiledSectionBuildVariant& BuildVariant = Definition->GetCompiledSectionBuildVariantByName(InBuildVariantName);

	MeshPartition::FMeshBuilder* Builder = UMeshPartitionEditorSubsystem::GetMeshBuilder();

	if (Builder == nullptr)
	{
		return;
	}

	MeshPartition::FModifierDescriptorCache* DescriptorCache = UMeshPartitionEditorSubsystem::GetDescriptorCache();

	check(DescriptorCache);

	// We search by GUID because the path can be modified by PIE
	TSharedPtr<const MeshPartition::FCachedDescriptors> Descriptors = DescriptorCache->GetCachedDescriptorsByGuid(BuildInfo.MegaMeshGUID);

	if (!Descriptors.IsValid())
	{
		UE_LOG(LogMegaMeshEditor, Warning, TEXT("Failed to build compiled section: no cached descriptors for MeshPartition GUID %s"), *BuildInfo.MegaMeshGUID.ToString());
		return;
	}

	// find the mesh partition actor by GUID (NOTE: we can't find it by path, unless we use the PIE world path, otherwise it will get the mesh partition actor in the main editor world)
	FGuid MeshPartitionActorGUID = Descriptors->GetMeshPartitionGUID();
	const AMeshPartition* MeshPartitionActor = nullptr;

	for (AMeshPartition* MeshPartitionActorIt : TActorRange<AMeshPartition>(CompiledSectionWorld))
	{
		if (MeshPartitionActorIt && (MeshPartitionActorIt->GetActorGuid() == MeshPartitionActorGUID))
		{
			MeshPartitionActor = MeshPartitionActorIt;
			break;
		}
	}

	if (MeshPartitionActor == nullptr)
	{
		UE_LOG(LogMegaMeshEditor, Warning, TEXT("Failed to build compiled section: could not find parent MeshPartition actor %s in World %s"), *MeshPartitionActorGUID.ToString(), *CompiledSectionWorld->GetName());
		return;
	}

	UMeshPartitionEditorComponent* MeshPartitionEditorComponent = Cast<UMeshPartitionEditorComponent>(MeshPartitionActor->GetMeshPartitionComponent());

	check(MeshPartitionEditorComponent);
	check(MeshPartitionEditorComponent->GetWorld() == CompiledSectionWorld);

	// --- Grid-split cache: check for an existing build before doing expensive work ---
	if (BuildVariant.bSplitSectionsToMatchWorldPartitionRuntimeGrid)
	{
		if (!GroupBuildCache)
		{
			GroupBuildCache = MakeShared<FModifierGroupBuildCache>();
		}

		FModifierGroupBuildCacheKey CacheKey{BuildInfo.MegaMeshGUID, InBuildVariantName, BuildInfo.BaseModifierPaths};

		if (FCachedModifierGroupBuild* CachedBuild = GroupBuildCache->Entries.Find(CacheKey))
		{
			UE_LOG(LogMegaMeshEditor, Verbose, TEXT("Grid build cache hit for group %s — skipping mesh rebuild."), *BuildInfo.ModifierSetHash.ToString());

			// Stamp the PIE-fixed BuildInfo with the cached ModifiersHash so the section
			// carries correct metadata (matching what the first sibling received on cache miss).
			BuildInfo.ModifiersHash = CachedBuild->ModifiersHash;
			InCompiledSection->SetBuildInfo(BuildInfo);

			MeshPartitionSeparateWorldBuilderLocals::ApplyGridCellToSection(InCompiledSection, *CachedBuild, MeshPartitionEditorComponent);
			return;
		}
	}

	// --- Full mesh build (shared between grid miss and non-grid paths) ---

	MeshPartition::FModifierGroup ModifierGroup = Descriptors->BuildModifierGroupForBaseModifierPaths(BuildInfo.BaseModifierPaths);

	auto OnActorLoaded = [](AActor* InActor, bool bInIsInLevelInstance)
		{
			// In the commandlet build path we just record the actor refs to ensure they are not GCed while we are working.
			// As this path is synchronous currently, it's not necessary,
		};

	auto OnModifierLoaded = [](MeshPartition::UModifierComponent* InModifier, bool bInIsInLevelInstance)
		{
			InModifier->InitializeModifier();
		};

	TSet<FWorldPartitionReference> ActorRefs;

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::SeparateWorldBuilder::LoadModifiers);
		WorldPartitionHelpers::LoadAllRelevantMegaMeshActors(ModifierGroup, MeshPartitionActor, ActorRefs, OnActorLoaded, OnModifierLoaded);
	}

	FGuid GroupHash = ModifierGroup.UpdateAndComputeModifierGroupHash();
	BuildInfo.ModifiersHash = GroupHash;

	// Stamp the PIE-fixed, hash-updated BuildInfo on the section so that downstream code
	// (ApplyBuiltMeshToSection) can read it directly via GetBuildInfo().
	InCompiledSection->SetBuildInfo(BuildInfo);

	MeshPartition::FBuilderSettings BuilderSettings;
	{
		BuilderSettings.BuildType = MeshPartition::EBuildType::CompiledSection;
		BuilderSettings.Transform = FTransform::Identity;

		// Fill out modifiers to process
		BuilderSettings.ModifiersToProcess.Empty();

		if (CVarFillModifiersToProcess.GetValueOnGameThread())
		{
			ModifierGroup.ForAllModifiers([&BuilderSettings](MeshPartition::UModifierComponent* InModifierComponent)
			{
				if (ensure(InModifierComponent != nullptr))
				{
					BuilderSettings.ModifiersToProcess.Add(InModifierComponent);
				}

				return true;
			});
		}

		BuilderSettings.TypePriorities = Definition->GetModifierTypePriorities();
		// BuilderSettings.FilterBounds = ;				// optional bounds
		// BuilderSettings.ModifierFilter = ...;		// Optional filter function for the list of modifiers to process.
		BuilderSettings.MaxSectionComplexity = BuildVariant.MaxSectionComplexity;
		BuilderSettings.bRecomputeNormals = false;
		BuilderSettings.bRecomputeTangents = false;		// not yet supported
		BuilderSettings.bCacheResult = true;
		BuilderSettings.bBuildSpatial = false;
		BuilderSettings.bAllowDDCRead = true;			// Should builds with these settings be allowed to use the DDC cache to avoid processing.
		BuilderSettings.bAllowDDCWrite = true;			// Should builds produced with these settings be allowed to store their results in DDC.
		BuilderSettings.TexcoordGenerationOptions = FChannelCollectionUVLayoutOptions::GetFromDefinition(Definition);
		// Choose the higher quality layout method for compiled sections
		BuilderSettings.TexcoordGenerationOptions->UVLayoutMethod = EChannelCollectionUVLayoutMethod::ReferenceBoxProject;

		MeshPartition::FBuilderSettings::FChannelRenderSettings ChannelRenderSettings;
		ChannelRenderSettings.ChannelMap = Definition->GetChannelMap();
		ChannelRenderSettings.TexelSize = Definition->GetChannelTexelSize();
		BuilderSettings.ChannelRenderSettings.Emplace(MoveTemp(ChannelRenderSettings));
	}

	const bool bAllowDDC = false;
	MeshPartition::FBuildTaskHandle TaskHandle;

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::SeparateWorldBuilder::BuildMesh);
		TaskHandle = Builder->Build(BuilderSettings, ModifierGroup, bAllowDDC);
		TaskHandle.Wait();
	}

	check(TaskHandle.IsCompleted());

	// --- Grid-split: split mesh, cache, and apply the requested cell ---
	if (BuildVariant.bSplitSectionsToMatchWorldPartitionRuntimeGrid)
	{
		FCachedModifierGroupBuild* CachedBuild = MeshPartitionSeparateWorldBuilderLocals::SplitAndCacheGridBuild(BuildInfo, TaskHandle, MoveTemp(ModifierGroup), MoveTemp(ActorRefs), *GroupBuildCache);

		if (CachedBuild != nullptr)
		{
			MeshPartitionSeparateWorldBuilderLocals::ApplyGridCellToSection(InCompiledSection, *CachedBuild, MeshPartitionEditorComponent);
		}
		else
		{
			UE_LOG(LogMegaMeshEditor, Warning, TEXT("Grid-split build failed for compiled section %s — section left as placeholder."),
				   *InCompiledSection->GetActorNameOrLabel());
		}

		return;
	}

	// --- Non-grid path (bSplitSectionsToMatchWorldPartitionRuntimeGrid == false) ---
	TSharedPtr<const FMeshData> ProcessedMesh = TaskHandle.GetTask()->GetMesh();
	TSharedPtr<const MeshPartition::FSectionChannels> SectionChannel = TaskHandle.GetTask()->GetSectionChannels();

	if (ensure(ProcessedMesh.IsValid()) && ensure(SectionChannel.IsValid()))
	{
		MeshPartitionEditorComponent->ApplyBuiltMeshToSection(InCompiledSection, ProcessedMesh, *SectionChannel, ModifierGroup);
		InCompiledSection->SetIsPlaceholder(false);

		UE_LOG(LogMegaMeshEditor, Verbose, TEXT("Built Compiled Section: %p %s (%d bases, %d vertices, %d tris)"),
			   InCompiledSection, *InCompiledSection->GetActorNameOrLabel(), BuildInfo.BaseModifierPaths.Num(),
			   ProcessedMesh->VertexCount(), ProcessedMesh->TriangleCount());
	}
}

void FSeparateWorldBuilder::RequestCompiledSectionBuild(MeshPartition::ACompiledSection* InCompiledSection)
{
	if (ensure(InCompiledSection->IsPlaceholder()))
	{
		check(IsInGameThread());
		CompiledSectionsToBuild.Add(InCompiledSection);
	}
}

void FSeparateWorldBuilder::Tick()
{
	check(IsInGameThread());
	MeshPartition::EditorUtils::FPIEPathFixer& PIEPathFixer = UMeshPartitionEditorSubsystem::GetPIEPathFixer();

	// Swap into a local array before iterating. BuildCompiledSectionMesh pumps the game
	// thread (WaitOnGameThread), which can trigger streaming → new RequestCompiledSectionBuild
	// calls that Add to CompiledSectionsToBuild. Iterating the member directly would
	// invalidate the range-for iterator on reallocation.
	TArray<TWeakObjectPtr<MeshPartition::ACompiledSection>> SectionsToBuild;
	Swap(SectionsToBuild, CompiledSectionsToBuild);

	int32 SectionIndex = 0;
	for (TWeakObjectPtr<MeshPartition::ACompiledSection> CompiledSectionPtr : SectionsToBuild)
	{
		UE_LOG(LogMegaMeshEditor, Verbose, TEXT("Building Placeholder Compiled Section (%d/%d) ..."), SectionIndex, SectionsToBuild.Num());

		if (MeshPartition::ACompiledSection* CompiledSection = CompiledSectionPtr.Get())
		{
			if (CompiledSection->IsPlaceholder())
			{
				FSoftObjectPath MeshPartitionPath = CompiledSection->GetBuildInfo().MegaMeshPath;

				check(MeshPartitionPath.IsValid());

				// MeshPartition path may be a PIE path -- we need to fix it to get the NonPIE package name
				PIEPathFixer.FixInPlace(MeshPartitionPath);

				// TODO: we should ideally sort requests to avoid changing worlds as much as possible..
				// this could be terrible if requests are coming from multiple worlds simultaneously.
				// For now it should be ok as we generally work on one world at a time.
				InitializeToBuildOutOfWorldPackage(MeshPartitionPath.GetAssetPath().ToString());

				FName BuildVariantName = CompiledSection->GetBuildInfo().BuildVariantName;
				BuildCompiledSectionMesh(CompiledSection, BuildVariantName);
			}
		}

		UE_LOG(LogMegaMeshEditor, Verbose, TEXT("BUILT Placeholder Compiled Section (%d/%d)"), SectionIndex, SectionsToBuild.Num());
		SectionIndex++;
	}

	// Clear the build cache after processing all queued placeholders.
	// This ensures cached data (including actor refs) is released promptly.
	if (GroupBuildCache)
	{
		GroupBuildCache->Entries.Empty();
	}
}

FSeparateWorldBuilder::~FSeparateWorldBuilder()
{
	// GroupBuildCache is destroyed automatically via TSharedPtr
}

} // namespace UE::MeshPartition
