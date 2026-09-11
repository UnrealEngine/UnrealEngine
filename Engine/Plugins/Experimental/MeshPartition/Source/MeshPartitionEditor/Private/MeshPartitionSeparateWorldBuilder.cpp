// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionSeparateWorldBuilder.h"

#include "MeshPartition.h"
#include "MeshPartitionChannelCollection.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionCompiledSectionBuildPipeline.h"
#include "MeshPartitionDescriptorCache.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionEditorModule.h"
#include "MeshPartitionEditorSubsystem.h"
#include "MeshPartitionMeshBuilder.h"
#include "MeshPartitionCluster.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionModifierComponentDesc.h"
#include "EditorWorldUtils.h"
#include "EngineUtils.h"
#include "MaterialCache/MaterialCache.h"
#include "UObject/Package.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"
#include "WorldPartition/WorldPartitionHandle.h"
#include "WorldPartition/WorldPartitionLevelHelper.h"
#include "WorldPartition/WorldPartitionSubsystem.h"
#include "Misc/PackagePath.h"
#include "Editor/EditorEngine.h"
#include "WorldPartition/DataLayer/WorldDataLayers.h"
#include "WorldPartition/ContentBundle/ContentBundlePaths.h"
#include "UObject/UObjectGlobalsInternal.h"
#include "LevelInstance/LevelInstanceActor.h"
#include "LevelInstance/LevelInstanceSubsystem.h"
#include "Engine/LevelStreaming.h"
#include "WorldPartition/ActorDescContainerInstance.h"
#include "WorldPartition/WorldPartitionRuntimeCell.h"

extern UNREALED_API UEditorEngine* GEditor;

static TAutoConsoleVariable<bool> CVarFillModifiersToProcess(
	TEXT("MeshPartition.SeparateWorldBuilder.FillModifiersToProcess"),
	true,
	TEXT("When false, skips filling ModifiersToProcess during PIE build (debug only)."));

namespace UE::MeshPartition
{

// Resolver that remaps modifier paths from the editor world package to the transient
// BuilderPackage so that ResolveModifierPtrs finds the instanced actors loaded there.
class FBuilderPackageModifierResolver : public MeshPartition::IModifierResolver
{
public:
	FBuilderPackageModifierResolver(FName InOriginalPackageName, FName InBuilderPackageName)
		: OriginalPackageName(InOriginalPackageName)
		, BuilderPackageName(InBuilderPackageName)
	{}

	virtual MeshPartition::UModifierComponent* ResolveModifier(const MeshPartition::FModifierDesc& ModifierDesc) override
	{
		FSoftObjectPath RemappedPath = ModifierDesc.ModifierPath;
		FName OldPackageName = RemappedPath.GetAssetPath().GetPackageName();
		if (OldPackageName == OriginalPackageName)
		{
			RemappedPath.RemapPackage(OldPackageName, BuilderPackageName);
		}
		UObject* Resolved = RemappedPath.ResolveObject();
		return Cast<MeshPartition::UModifierComponent>(Resolved);
	}

private:
	FName OriginalPackageName;
	FName BuilderPackageName;
};

namespace MeshPartitionSeparateWorldBuilderLocals
{

// Walks every level-instance child container under InEditorWorldPartition and appends an FWorldPartitionRuntimeCellObjectMapping
// for each non-ALevelInstance actor desc. Clusters are mapped in alongside their members, which take their layer and order from
// the cluster once both are loaded into the same level. Clusters in the main container are left to the caller to locate.
static void GatherLevelInstanceActorMappings(
	UWorldPartition*                                 InEditorWorldPartition,
	FName                                            InOriginalPackageName,
	TArray<FWorldPartitionRuntimeCellObjectMapping>& InOutActorPackagesToLoad,
	TSet<FSoftObjectPath>&                           InOutClusterPathsToLoad)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::SeparateWorldBuilder::GatherLevelInstanceActorMappings);

	if (InEditorWorldPartition == nullptr)
	{
		return;
	}

	UActorDescContainerInstance* RootContainer = InEditorWorldPartition->GetActorDescContainerInstance();
	if (RootContainer == nullptr)
	{
		return;
	}

	TSet<FSoftObjectPath> GatheredClusterPaths;

	TFunction<void(UActorDescContainerInstance*)> VisitContainer = [&](UActorDescContainerInstance* Container)
	{
		TSet<FGuid> ChildContainerActorGuids;
		for (const TPair<FGuid, TObjectPtr<UActorDescContainerInstance>>& Child : Container->GetChildContainerInstances())
		{
			ChildContainerActorGuids.Add(Child.Key);
			if (UActorDescContainerInstance* ChildContainer = Child.Value.Get())
			{
				VisitContainer(ChildContainer);
			}
		}

		// Skip the root — its actors are the parent world's own actors; the caller handles those
		// directly through AddActorToLoad.
		if (Container == RootContainer)
		{
			return;
		}

		const FActorContainerID& ContainerID = Container->GetContainerID();
		const FTransform ContainerTransform = Container->GetTransform();
		const FName ContainerPackage = Container->GetContainerPackage();

		for (UActorDescContainerInstance::TIterator<> It(Container); It; ++It)
		{
			FWorldPartitionActorDescInstance* DescInstance = *It;
			if (DescInstance == nullptr)
			{
				continue;
			}

			if (ChildContainerActorGuids.Contains(DescInstance->GetGuid()))
			{
				continue;
			}

			// Skip nested level instances. We don't need to handle them here as they will be
			// included in their parent's container map.
			UClass* NativeClass = DescInstance->GetActorNativeClass();
			if (NativeClass && NativeClass->IsChildOf(ALevelInstance::StaticClass()))
			{
				continue;
			}
			
			const bool bIsCluster = NativeClass && NativeClass->IsChildOf(MeshPartition::AMeshPartitionCluster::StaticClass());
			if (bIsCluster)
			{
				GatheredClusterPaths.Add(DescInstance->GetActorSoftPath());
			}

			// Only modifier clusters and actors with modifier components matter here
			bool bIsRelevantToMeshPartition = bIsCluster;

			if (!bIsCluster)
			{
				const FWorldPartitionActorDesc* ActorDesc = DescInstance->GetActorDesc();
				for (const TUniquePtr<FWorldPartitionComponentDesc>& ComponentDesc : ActorDesc->GetComponentDescs())
				{
					if (!ensure(ComponentDesc.IsValid()))
					{
						continue;
					}

					UClass* ComponentDescClass = ComponentDesc->GetComponentNativeClass();
					if (ComponentDescClass->IsChildOf<MeshPartition::UModifierComponent>())
					{
						bIsRelevantToMeshPartition = true;

						// The caller never sees modifiers inside level instances, so name their clusters here for it to load too.
						const MeshPartition::FWorldPartitionModifierComponentDesc* ModifierComponentDesc = static_cast<const MeshPartition::FWorldPartitionModifierComponentDesc*>(ComponentDesc.Get());
						if (!ModifierComponentDesc->ClusterPath.IsNull())
						{
							InOutClusterPathsToLoad.Add(ModifierComponentDesc->ClusterPath);
						}
					}
				}
			}
			
			if (!bIsRelevantToMeshPartition)
			{
				continue;
			}

			FWorldPartitionRuntimeCellObjectMapping Mapping(
				DescInstance->GetActorPackage(),
				FName(DescInstance->GetActorSoftPath().ToString()),
				DescInstance->GetBaseClass(),
				DescInstance->GetNativeClass(),
				ContainerID,
				ContainerTransform,
				FTransform::Identity,
				ContainerPackage,
				InOriginalPackageName,
				ContainerID.GetActorGuid(DescInstance->GetGuid()),
				false);

			TArray<FWorldPartitionRuntimeCellPropertyOverride> PropertyOverrides;
			Container->GetPropertyOverridesForActor(ContainerID, DescInstance->GetGuid(), PropertyOverrides);
			if (PropertyOverrides.Num())
			{
				Mapping.PropertyOverrides = MoveTemp(PropertyOverrides);
			}

			InOutActorPackagesToLoad.Add(MoveTemp(Mapping));
		}
	};

	VisitContainer(RootContainer);

	// Clusters found here are already mapped in above, so drop them from what the caller still has to locate itself.
	InOutClusterPathsToLoad = InOutClusterPathsToLoad.Difference(GatheredClusterPaths);
}
static bool LoadAndInitializeModifiers(
	MeshPartition::FModifierGroup& InOutModifierGroup,
	const FSoftObjectPath& InMeshPartitionPath,
	UPackage* InBuilderPackage,
	UWorld* InBuilderWorld)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::FSeparateWorldBuilder::LoadAndInitializeModifiers);

	UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	check(EditorWorld);

	const FName OriginalPackageName = EditorWorld->GetPackage()->GetFName();
	const FName BuilderPackageName = InBuilderPackage->GetFName();

	UWorldPartition* WorldPartition = EditorWorld->GetWorldPartition();
	if (!WorldPartition)
	{
		return false;
	}
	

	// Gather actor packages for each unique modifier owner from the editor world's WorldPartition.
	TArray<FWorldPartitionRuntimeCellObjectMapping> ActorPackagesToLoad;

	auto AddActorDescToLoad = [&OriginalPackageName, &ActorPackagesToLoad](const FWorldPartitionActorDescInstance* ActorDescInstance)
	{
		check(ActorDescInstance);

		const UActorDescContainerInstance* Container = ActorDescInstance->GetContainerInstance();
		if (!Container)
		{
			UE_LOGF(LogMegaMeshEditor, Warning, "No actor descriptor container found for actor: %ls", *ActorDescInstance->GetActorSoftPath().ToString());
			return;
		}
		const FActorContainerID& ContainerID = Container->GetContainerID();

		FWorldPartitionRuntimeCellObjectMapping Mapping = FWorldPartitionRuntimeCellObjectMapping(
			ActorDescInstance->GetActorPackage(),
			FName(ActorDescInstance->GetActorSoftPath().ToString()),
			ActorDescInstance->GetBaseClass(),
			ActorDescInstance->GetNativeClass(),
			ContainerID,
			Container->GetTransform(),
			FTransform::Identity,
			Container->GetPackage()->GetFName(),
			OriginalPackageName,
			ContainerID.GetActorGuid(ActorDescInstance->GetGuid()),
			false
		);

		// Note: We do not need to set up any property overrides on the FWPRuntimeCellObjectMapping for actors not inside of level instances.

		ActorPackagesToLoad.Add(MoveTemp(Mapping));
	};

	// Modifier owners are actors in this same world, so resolving them by actor GUID is unambiguous.
	auto AddActorToLoad = [WorldPartition, &AddActorDescToLoad](const FGuid& ActorGuid)
	{
		const FWorldPartitionActorDescInstance* ActorDescInstance = WorldPartition->GetActorDescInstance(ActorGuid);
		if (ActorDescInstance == nullptr)
		{
			UE_LOGF(LogMegaMeshEditor, Warning, "No actor descriptor found for modifier owner guid: %ls", *ActorGuid.ToString());
			return;
		}

		AddActorDescToLoad(ActorDescInstance);
	};

	// The mesh partition actor is resolved by PATH, not by the GUID recorded on the compiled section: the path is fixed up when a
	// map is duplicated / saved-as while the recorded GUID goes stale, so a GUID lookup would fail for every section in a copied map.
	// (Note that UActorDescContainer::GetActorDescByPath matches on the actor's object name, which duplication preserves.)
	const FWorldPartitionActorDescInstance* MeshPartitionDescInstance = WorldPartition->GetActorDescInstanceByPath(InMeshPartitionPath);
	if (MeshPartitionDescInstance == nullptr)
	{
		// nothing can be built without the mesh partition actor, so bail out rather than proceeding with a partial load
		UE_LOGF(LogMegaMeshEditor, Warning, "No actor descriptor found for mesh partition '%ls' in world '%ls'", *InMeshPartitionPath.ToString(), *OriginalPackageName.ToString());
		return false;
	}

	// the actor GUID of the mesh partition in THIS world (the one recorded on the compiled section may be stale)
	const FGuid MeshPartitionActorGuid = MeshPartitionDescInstance->GetGuid();
	AddActorDescToLoad(MeshPartitionDescInstance);

	// seeded with the mesh partition actor, which we just added, and which may itself own modifiers
	TSet<FGuid> SeenOwnerGuids;
	SeenOwnerGuids.Add(MeshPartitionActorGuid);

	// Separate from SeenOwnerGuids: an actor can be both a modifier owner and some member's cluster.
	TSet<FGuid> QueuedActorGuids;
	QueuedActorGuids.Add(MeshPartitionActorGuid);

	TSet<FSoftObjectPath> ClusterPathsToLoad;

	for (const MeshPartition::FModifierDesc& ModifierDesc : InOutModifierGroup.AllModifierDescs())
	{
		if (!ModifierDesc.ClusterPath.IsNull())
		{
			ClusterPathsToLoad.Add(ModifierDesc.ClusterPath);
		}

		SeenOwnerGuids.Add(ModifierDesc.OwnerGuid);

		bool bAlreadyQueued = false;
		QueuedActorGuids.Add(ModifierDesc.OwnerGuid, &bAlreadyQueued);
		if (!bAlreadyQueued)
		{
			AddActorToLoad(ModifierDesc.OwnerGuid);
		}
	}

	// Remap the package and into the BuilderPackage so they are instanced and loaded actors resolve under our transient world.
	FLinkerInstancingContext InstancingContext;
	InstancingContext.SetSoftObjectPathRemappingEnabled(false);
	InstancingContext.AddPackageMapping(OriginalPackageName, BuilderPackageName);

	GatherLevelInstanceActorMappings(WorldPartition, OriginalPackageName, ActorPackagesToLoad, ClusterPathsToLoad);

	for (const FSoftObjectPath& ClusterPath : ClusterPathsToLoad)
	{
		const FWorldPartitionActorDescInstance* ClusterDescInstance = WorldPartition->GetActorDescInstanceByPath(ClusterPath);
		if (ClusterDescInstance == nullptr) // common for cluster paths to not have a desc, e.g. if the cluster was deleted
		{
			continue;
		}

		bool bAlreadyQueued = false;
		QueuedActorGuids.Add(ClusterDescInstance->GetGuid(), &bAlreadyQueued);
		if (!bAlreadyQueued)
		{
			AddActorDescToLoad(ClusterDescInstance);
		}
	}

	for (const FWorldPartitionRuntimeCellObjectMapping& Mapping : ActorPackagesToLoad)
	{
		if (ContentBundlePaths::IsAContentBundlePath(Mapping.ContainerPackage.ToString()) ||
			FExternalDataLayerHelper::IsExternalDataLayerPath(Mapping.ContainerPackage.ToString()))
		{
			check(Mapping.ContainerPackage != Mapping.WorldPackage);
			if (InstancingContext.RemapPackage(Mapping.ContainerPackage) == Mapping.ContainerPackage)
			{
				InstancingContext.AddPackageMapping(Mapping.ContainerPackage, BuilderPackageName);
			}
		}
	}

	// Load actors with DestLevel=nullptr so the helper leaves each actor in its instanced external package.
	// Without this, the actors would load into the main world package and end up getting trashed on subsequent loads.
	// This mirrors what happens during streaming generation.
	TArray<int32> AsyncLoadIDs;
	FWorldPartitionLevelHelper::FPackageReferencer PackageReferencer;

	FWorldPartitionLevelHelper::LoadActors(
		FWorldPartitionLevelHelper::FLoadActorsParams()
			.SetOuterWorld(InBuilderWorld)
			.SetDestLevel(nullptr)
			.SetActorPackages(ActorPackagesToLoad)
			.SetPackageReferencer(&PackageReferencer)
			.SetLoadAsync(true, &AsyncLoadIDs)
			.SetCompletionCallback([](bool) {})
			.SetInstancingContext(MoveTemp(InstancingContext)));

	FlushAsyncLoading(AsyncLoadIDs);

	// Migrate loaded actors from their instanced external packages into the builder world's persistent level.
	// Collapses the external packages and trashes them when empty.
	TArray<UPackage*> ModifiedPackages;
	FWorldPartitionLevelHelper::MoveExternalActorsToLevel(ActorPackagesToLoad, InBuilderWorld->PersistentLevel, ModifiedPackages);

	// UpdateWorldComponents allows component registration which is required to initialize modifier components to a valid state (eg. ComponentToWorld transform).
	InBuilderWorld->UpdateWorldComponents(false, true);

	AMeshPartition* BuilderMeshPartition = nullptr;
	for (AMeshPartition* MeshPartition : TActorRange<AMeshPartition>(InBuilderWorld))
	{
		if (MeshPartition->GetActorGuid() == MeshPartitionActorGuid)
		{
			BuilderMeshPartition = MeshPartition;
			break;
		}
	}
	
	if (!ensure(BuilderMeshPartition && InBuilderWorld->PersistentLevel))
	{
		return false;
	}

	// Discover modifiers that came in from level-instance actors.
	// Those actors are now in BuilderWorld->PersistentLevel because GatherLevelInstanceActorMappings added them to
	// ActorPackagesToLoad above. Walk them here and add their modifiers into the group.
	{
		TConstArrayView<FName> ModifierTypePriorities = BuilderMeshPartition->GetMeshPartitionDefinition()
			? BuilderMeshPartition->GetMeshPartitionDefinition()->GetModifierTypePriorities()
			: TConstArrayView<FName>();

		const FBox BaseBounds = InOutModifierGroup.ComputeBaseBounds();

		for (AActor* Actor : InBuilderWorld->PersistentLevel->Actors)
		{
			if (Actor == nullptr)
			{
				continue;
			}
			
			TInlineComponentArray<MeshPartition::UModifierComponent*> ActorModifiers(Actor);
			for (MeshPartition::UModifierComponent* Modifier : ActorModifiers)
			{
				// All modifiers must point to the same affected mesh partition, otherwise they would not have been loaded.
				// Since their affected mesh partition pointer is currently assigned to the mesh partition in the PIE world,
				// (or null in the case of modifiers in level instances), reassign it here so we are in a consistent world state.
				Modifier->SetAffectedMeshPartition(BuilderMeshPartition);
				
				if (!Modifier->IntersectsAnyBounds({ BaseBounds }))
				{
					continue;
				}

				// Skip actors whose modifiers are already in the group, leaving the ones that came in alongside them from level instances.
				if (!SeenOwnerGuids.Contains(Actor->GetActorGuid()))
				{
					if (Modifier->IsBase())
					{
						UE_LOGF(LogMegaMeshEditor, Warning, "Modifier %ls on actor %ls is a BaseModifier and will be ignored; base modifiers are not supported inside level instances.",
							*Modifier->GetName(), *Actor->GetName());
						continue;
					}

					InOutModifierGroup.AddModifierSorted(ModifierTypePriorities, MeshPartition::FModifierDesc(*Modifier));
				}
			}
		}
	}

	CastChecked<UMeshPartitionEditorComponent>(BuilderMeshPartition->GetMeshPartitionComponent())->UpdateModifierList();

	InOutModifierGroup.SetModifierResolver(MakeShared<FBuilderPackageModifierResolver>(OriginalPackageName, BuilderPackageName));
	InOutModifierGroup.RemoveDisabledModifiers();
	InOutModifierGroup.ProgressToState(MeshPartition::FModifierGroup::EState::ModifiersResolved);

	return true;
}

} // namespace MeshPartitionSeparateWorldBuilderLocals

// ---------------------------------------------------------------------------
// FSeparateWorldBuilder
// ---------------------------------------------------------------------------

FSeparateWorldBuilder::FBuilderWorldScope::FBuilderWorldScope(const FString& InWorldPackageName)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::SeparateWorldBuilder::FBuilderWorldScope);

	check(GEditor);

	const FName PackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/MeshPartitionBuilderPackage"));

	BuilderPackage = TStrongObjectPtr<UPackage>(CreatePackage(*PackageName.ToString()));

	UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();

	// Create a World + PersistentLevel inside the BuilderPackage so the actor outer
	// chain (Package.WorldName:PersistentLevel.ActorName) resolves during loading.
	UWorld::InitializationValues IVS;
	IVS.InitializeScenes(false)
		.CreateWorldPartition(true)
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(false)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.EnableTraceCollision(false)
		.CreateFXSystem(false);
	
	BuilderWorld = TStrongObjectPtr<UWorld>(UWorld::CreateWorld(EWorldType::Inactive, /*bInformEngineOfWorld*/false, *InWorldPackageName, BuilderPackage.Get(), /*bAddToRoot*/false, EditorWorld->GetShaderPlatform(), &IVS, /*bInSkipInitWorld*/false));
	
	check(BuilderWorld.Get());
	BuilderWorld->SetFlags(RF_Public | RF_Transient);

	FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Inactive);
	WorldContext.SetCurrentWorld(BuilderWorld.Get());
}

FSeparateWorldBuilder::FBuilderWorldScope::~FBuilderWorldScope()
{
	if (!ensure(BuilderWorld))
	{
		return;
	}

	BuilderWorld->DestroyWorld(false /*bBroadcastWorldDestroyedEvent*/);
	GEngine->DestroyWorldContext(BuilderWorld.Get());

	TrashObject(BuilderPackage.Get());
}

struct FSeparateWorldBuilder::FSeparateWorldBuildBatch
{
	// Declared first so the modifier world outlives the pipelines during destruction.
	TUniquePtr<FBuilderWorldScope> WorldScope;
	TArray<MeshPartition::FCompiledSectionBuildPipeline> Pipelines;
};

bool FSeparateWorldBuilder::LaunchCompiledSectionBuild(MeshPartition::ACompiledSection* InCompiledSection, FName InBuildVariantName, FSeparateWorldBuildBatch& InOutBatch)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::SeparateWorldBuilder::LaunchCompiledSectionBuild);

	// NOTE: the compiled section is the actor we need to build the mesh for
	// however, the compiled section does NOT belong to our World (our World is a temp world loaded just for building)
	check(InCompiledSection);
	UWorld* CompiledSectionWorld = InCompiledSection->GetWorld();

	if (CompiledSectionWorld == nullptr)
	{
		// The compiled section's level may have been streamed out. The actor is still
		// reachable via weak pointer but its world is gone — skip it.
		UE_LOGF(LogMegaMeshEditor, Warning, "LaunchCompiledSectionBuild: compiled section %ls has no world — skipping (likely streamed out).", *InCompiledSection->GetActorNameOrLabel());
		return false;
	}

	MeshPartition::FCompiledSectionBuildInfo BuildInfo = InCompiledSection->GetBuildInfo();
	const FBox& SectionBounds = InCompiledSection->GetPlaceholderBounds();

	// Fix PIE paths early so that all downstream uses (cache keys, modifier group building,
	// and world naming) operate on consistent editor-world paths.
	{
		MeshPartition::EditorUtils::FPIEPathFixer& PIEPathFixer = UMeshPartitionEditorSubsystem::GetPIEPathFixer();
		PIEPathFixer.FixInPlace(BuildInfo.MegaMeshPath);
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
		return false;
	}

	MeshPartition::FModifierDescriptorCache* DescriptorCache = UMeshPartitionEditorSubsystem::GetDescriptorCache();

	check(DescriptorCache);

	// We search by path, not by GUID: the path identifies the mesh partition this section was actually built for, even after
	// the map was duplicated (which regenerates actor GUIDs).  PIE mangling was already stripped from MegaMeshPath above.
	TSharedPtr<const MeshPartition::FCachedDescriptors> Descriptors = DescriptorCache->GetCachedDescriptorsByPath(BuildInfo.MegaMeshPath);

	if (!Descriptors.IsValid())
	{
		UE_LOGF(LogMegaMeshEditor, Warning, "Failed to build compiled section: no cached descriptors for MeshPartition '%ls'", *BuildInfo.MegaMeshPath.ToString());
		return false;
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
		UE_LOGF(LogMegaMeshEditor, Warning, "Failed to build compiled section: could not find parent MeshPartition actor %ls in World %ls", *MeshPartitionActorGUID.ToString(), *CompiledSectionWorld->GetName());
		return false;
	}

	UMeshPartitionEditorComponent* MeshPartitionEditorComponent = Cast<UMeshPartitionEditorComponent>(MeshPartitionActor->GetMeshPartitionComponent());

	check(MeshPartitionEditorComponent);
	check(MeshPartitionEditorComponent->GetWorld() == CompiledSectionWorld);

	MeshPartition::FModifierGroup ModifierGroup = Descriptors->BuildModifierGroupForBaseModifierPaths(BuildInfo.BaseModifierPaths);

	if (!ensure(BuildInfo.MegaMeshPath.IsValid()))
	{
		return false;
	}

	bool bAllModifiersLoaded = MeshPartitionSeparateWorldBuilderLocals::LoadAndInitializeModifiers(ModifierGroup, BuildInfo.MegaMeshPath, InOutBatch.WorldScope->GetBuilderPackage(), InOutBatch.WorldScope->GetBuilderWorld());
	
	if (!bAllModifiersLoaded)
	{
		return false;
	}

	FGuid GroupHash = ModifierGroup.UpdateAndComputeModifierGroupHash();
	BuildInfo.ModifiersHash = GroupHash;

	InCompiledSection->SetBuildInfo(BuildInfo);

	MeshPartition::FBuilderSettings BuilderSettings;
	{
		BuilderSettings.BuildType = MeshPartition::EBuildType::CompiledSection;
		BuilderSettings.Transform = MeshPartitionActor->GetActorTransform();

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
		BuilderSettings.FilterBounds = { Geometry::FOrientedBox3d(FBox3d(SectionBounds)) };
		BuilderSettings.FilterBoundsMode = MeshPartition::EFilterBoundsMode::InclusiveCut;
		BuilderSettings.MaxSectionComplexity = BuildVariant.MaxSectionComplexity;
		BuilderSettings.bRecomputeNormals = false;
		BuilderSettings.bRecomputeTangents = false;		// not yet supported
		BuilderSettings.bCacheResult = true;
		BuilderSettings.bBuildSpatial = false;
		BuilderSettings.bAllowDDCRead = true;			// Should builds with these settings be allowed to use the DDC cache to avoid processing.
		BuilderSettings.bAllowDDCWrite = true;			// Should builds produced with these settings be allowed to store their results in DDC.
		BuilderSettings.TexcoordGenerationOptions = FChannelCollectionUVLayoutOptions::GetFromDefinition(Definition);
		// If builder is using the FastBoxProject channel UV option (intended for preview only), automatically switch it to a better method for compiled sections
		if (BuilderSettings.TexcoordGenerationOptions->UVLayoutMethod == EChannelCollectionUVLayoutMethod::FastBoxProject)
		{
			BuilderSettings.TexcoordGenerationOptions->UVLayoutMethod = EChannelCollectionUVLayoutMethod::ReferenceBoxProject;
		}

		if (BuildVariant.bBuildChannelResources)
		{
			MeshPartition::FBuilderSettings::FChannelRenderSettings ChannelRenderSettings;
			ChannelRenderSettings.ChannelMap = Definition->GetChannelMap();
			ChannelRenderSettings.TexelSize = Definition->GetChannelTexelSize();
			BuilderSettings.ChannelRenderSettings.Emplace(MoveTemp(ChannelRenderSettings));
		}
	}

	constexpr bool bShouldEverAllowDDC = true;

	MeshPartition::FCompiledSectionBuildPipeline::FParams PipelineParams;
	PipelineParams.EditorComponent = MeshPartitionEditorComponent;
	PipelineParams.SectionToUse = InCompiledSection;
	PipelineParams.BuildInfo = BuildInfo;
	PipelineParams.ModifierGroup = MoveTemp(ModifierGroup);
	PipelineParams.bClaimChannelTextureOwnership = false;

	PipelineParams.MeshBuildTask = Builder->Build(BuilderSettings, PipelineParams.ModifierGroup, bShouldEverAllowDDC);

	InOutBatch.Pipelines.Emplace(MoveTemp(PipelineParams));

	return true;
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

	// Swap into a local set before iterating. Launching and waiting on builds pumps the
	// game thread (FlushAsyncLoading / WaitOnGameThread), which can trigger streaming -> new
	// RequestCompiledSectionBuild calls that Add to CompiledSectionsToBuild. Iterating the
	// member directly would invalidate the range-for iterator on reallocation.
	TSet<TWeakObjectPtr<MeshPartition::ACompiledSection>> SectionsToBuild;
	Swap(SectionsToBuild, CompiledSectionsToBuild);

	// Bucket sections by their MeshPartition asset path so sections for the same
	// MeshPartition can be built in one transient BuilderWorld.
	TMap<FSoftObjectPath, TArray<TWeakObjectPtr<MeshPartition::ACompiledSection>>> SectionsByMeshPartition;
	int32 TotalSections = 0;

	for (const TWeakObjectPtr<MeshPartition::ACompiledSection>& CompiledSectionPtr : SectionsToBuild)
	{
		MeshPartition::ACompiledSection* CompiledSection = CompiledSectionPtr.Get();

		if ((CompiledSection == nullptr) || !CompiledSection->IsPlaceholder())
		{
			// Filter non-placeholders here so a bucket of all-stale sections never
			// pays the BuilderWorld init+teardown cost (CollectGarbage etc.).
			continue;
		}

		FSoftObjectPath MeshPartitionPath = CompiledSection->GetBuildInfo().MegaMeshPath;

		if (!ensure(MeshPartitionPath.IsValid()))
		{
			UE_LOGF(LogMegaMeshEditor, Error, "Compiled section %ls has invalid MeshPartition path in BuildInfo — skipping build.", *CompiledSection->GetActorNameOrLabel());
			continue;
		}

		// PIE-fix during gather so sections from different PIE prefixes for the same
		// editor asset bucket together (cache reuse correct by construction, not by
		// the prose assumption that all sections in a Tick share one PIE prefix).
		PIEPathFixer.FixInPlace(MeshPartitionPath);

		SectionsByMeshPartition.FindOrAdd(MeshPartitionPath).Add(CompiledSectionPtr);
		++TotalSections;
	}

	int32 SectionIndex = 0;

	TArray<FSeparateWorldBuildBatch> BuildBatches;
	BuildBatches.Reserve(SectionsByMeshPartition.Num());
	int32 TotalPipelines = 0;

	for (const TPair<FSoftObjectPath, TArray<TWeakObjectPtr<MeshPartition::ACompiledSection>>>& Bucket : SectionsByMeshPartition)
	{
		FSeparateWorldBuildBatch& Batch = BuildBatches.AddDefaulted_GetRef();
		Batch.WorldScope = MakeUnique<FBuilderWorldScope>(Bucket.Key.GetAssetPath().GetAssetName().ToString());
		Batch.Pipelines.Reserve(Bucket.Value.Num());

		for (const TWeakObjectPtr<MeshPartition::ACompiledSection>& CompiledSectionPtr : Bucket.Value)
		{
			MeshPartition::ACompiledSection* CompiledSection = CompiledSectionPtr.Get();

			UE_LOGF(LogMegaMeshEditor, Verbose, "Launching build for Placeholder Compiled Section (%d/%d) ...", SectionIndex, TotalSections);
			
			if ((CompiledSection != nullptr) && CompiledSection->IsPlaceholder())
			{
				const FName BuildVariantName = CompiledSection->GetBuildInfo().BuildVariantName;

				LaunchCompiledSectionBuild(CompiledSection, BuildVariantName, Batch);
			}

			++SectionIndex;
		}

		TotalPipelines += Batch.Pipelines.Num();
	}

	// Launch all transformer pipelines before waiting for any of them.
	int32 BuildIndex = 0;
	for (FSeparateWorldBuildBatch& Batch : BuildBatches)
	{
		for (MeshPartition::FCompiledSectionBuildPipeline& Pipeline : Batch.Pipelines)
		{
			UE_LOGF(LogMegaMeshEditor, Verbose, "Applying built Placeholder Compiled Section (%d/%d) ...", BuildIndex, TotalPipelines);
			Pipeline.AdvanceToState(MeshPartition::FCompiledSectionBuildPipeline::EState::TransformersInFlight, MeshPartition::FCompiledSectionBuildPipeline::EAdvanceMode::Blocking);
			++BuildIndex;
		}
	}

	int32 FinalizeIndex = 0;
	for (FSeparateWorldBuildBatch& Batch : BuildBatches)
	{
		for (MeshPartition::FCompiledSectionBuildPipeline& Pipeline : Batch.Pipelines)
		{
			UE_LOGF(LogMegaMeshEditor, Verbose, "Finalizing Placeholder Compiled Section (%d/%d) ...", FinalizeIndex, TotalPipelines);
			Pipeline.AdvanceToState(MeshPartition::FCompiledSectionBuildPipeline::EState::Completed, MeshPartition::FCompiledSectionBuildPipeline::EAdvanceMode::Blocking);
			UE_CLOGF(!Pipeline.GetErrorMessage().IsEmpty(), LogMegaMeshEditor, Warning, "Placeholder Compiled Section (%d/%d) not built: %ls", FinalizeIndex, TotalPipelines, *Pipeline.GetErrorMessage());
			UE_LOGF(LogMegaMeshEditor, Verbose, "BUILT Placeholder Compiled Section (%d/%d)", FinalizeIndex, TotalPipelines);
			++FinalizeIndex;
		}
	}

	const bool bHadBuildBatches = !BuildBatches.IsEmpty();
	BuildBatches.Empty();

	if (bHadBuildBatches)
	{
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}
}

void FSeparateWorldBuilder::ClearRequests()
{
	CompiledSectionsToBuild.Empty();
}

} // namespace UE::MeshPartition