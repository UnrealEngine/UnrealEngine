// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGAddVersePackedMesh.h"

#include "PCGEntityManagedResource.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "HAL/IConsoleManager.h"
#include "Helpers/PCGEntityOverride.h"
#include "Helpers/PCGHelpers.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "LevelEntity.h"
#include "Materials/MaterialInterface.h"
#include "Math/Box.h"
#include "Math/Quat.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "PackedMesh.h"
#include "PackedMeshBuilder.h"
#include "MeshEntityComponent.h"
#include "MeshSelectors/PCGISMDescriptor.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "Misc/NotNull.h"
#include "Misc/Optional.h"
#include "PCGContext.h"
#include "PCGData.h"
#include "PCGManagedResourceContainer.h"
#include "PCGPin.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "TransformEntityComponent.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "Utils/PCGLogErrors.h"
#include "VersePackedMesh.h"

#if WITH_EDITOR
#include "AssetRegistry/AssetData.h"
#include "Components/AssetComponentHelpers.h"
#include "Templates/SubclassOf.h"
#include "UObject/TopLevelAssetPath.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGAddVersePackedMesh)

#define LOCTEXT_NAMESPACE "PCGAddVersePackedMesh"

#if WITH_EDITOR
namespace PCGAddVersePackedMesh
{
	struct FGenerationSite
	{
		UWorld* World = nullptr;
		ULevel* Level = nullptr;
		UObject* ExecutionSourceObject = nullptr;
	};

	/** Where the node generates. Unset when it cannot generate; a cause the graph can fix is reported on the graph. */
	static TOptional<FGenerationSite> ResolveGenerationSite(const UPCGAddVersePackedMeshSettings& Settings, FPCGContext& Context)
	{
		if (PCGHelpers::IsRuntimeOrPIE())
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("CannotBuildAtRuntime", "Packed meshes can only be built in the editor."), &Context);
			return {};
		}

		if (!Context.ExecutionSource.IsValid())
		{
			return {};
		}

		FGenerationSite Site;
		Site.World = Context.ExecutionSource->GetExecutionState().GetWorld();
		Site.Level = Site.World ? Site.World->GetCurrentLevel() : nullptr;
		Site.ExecutionSourceObject = Context.ExecutionSource.GetWeakObjectPtr().Get();
		if (!Site.Level || !Site.ExecutionSourceObject)
		{
			return {};
		}

		// A root entity that is set but does not resolve would otherwise fall back silently to another target, and the
		// output would be parented and streamed there.
		if (!Settings.RootEntity.IsNull() && !Cast<verse::entity>(Settings.RootEntity.Get()))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("UnresolvedRootEntity", "Root entity '{0}' is not loaded or is not an entity, so no packed mesh was generated."), FText::FromString(Settings.RootEntity.ToString())), &Context);
			return {};
		}

		return Site;
	}

	/** The entity that owns the generated packed mesh entity: the root entity override, else the execution target entity, else the level entity. */
	static verse::entity* ResolveParentEntity(const UPCGAddVersePackedMeshSettings& Settings, FPCGContext& Context, TNotNull<ULevel*> Level)
	{
		if (verse::entity* RootEntity = Cast<verse::entity>(Settings.RootEntity.Get()))
		{
			return RootEntity;
		}

		if (verse::entity* ExecutionTargetEntity = Context.GetTypedExecutionTarget<verse::entity>())
		{
			return ExecutionTargetEntity;
		}

		return ALevelEntity::GetOrCreateLevelEntityActor(Level)->GetLevelEntity();
	}

	/** Gives the forwarded points of each loaded mesh that mesh's bounds, when the settings ask for it. */
	static void ApplyMeshBoundsToForwardedPoints(const UPCGAddVersePackedMeshSettings& Settings, FPCGMeshSpawnerContextBase& Context)
	{
		if (!Settings.bApplyMeshBoundsToPoints)
		{
			return;
		}

		for (TPair<TSoftObjectPtr<UObject>, TMap<UPCGBasePointData*, TArray<int32>>>& MeshAndPoints : Context.MeshToOutPoints)
		{
			const UStaticMesh* Mesh = Cast<UStaticMesh>(MeshAndPoints.Key.Get());
			if (!Mesh)
			{
				continue;
			}

			const FBox Bounds = Mesh->GetBoundingBox();
			for (TPair<UPCGBasePointData*, TArray<int32>>& PointDataAndIndices : MeshAndPoints.Value)
			{
				check(PointDataAndIndices.Key);
				TPCGValueRange<FVector> BoundsMinRange = PointDataAndIndices.Key->GetBoundsMinValueRange();
				TPCGValueRange<FVector> BoundsMaxRange = PointDataAndIndices.Key->GetBoundsMaxValueRange();
				for (const int32 PointIndex : PointDataAndIndices.Value)
				{
					BoundsMinRange[PointIndex] = Bounds.Min;
					BoundsMaxRange[PointIndex] = Bounds.Max;
				}
			}
		}
	}

	/** Same lookup as the Add Static Mesh Entities node: the Verse mesh_component class of the mesh, or null when the mesh has none. */
	static TSubclassOf<verse::mesh_component> FindMeshComponentClassForMesh(const UStaticMesh* InMesh)
	{
		if (!InMesh)
		{
			return nullptr;
		}

		const FAssetData MeshAssetData{ InMesh };
		TSubclassOf<verse::component> MeshComponentClass = FAssetComponentHelpers::FindAssetComponentChildClassForAssetData(MeshAssetData);

		if (IsValid(MeshComponentClass.Get()) == false)
		{
			const FTopLevelAssetPath MeshTopLevelAssetPath{ InMesh };
			MeshComponentClass = FAssetComponentHelpers::FindAssetComponentChildClassForAssetPath(MeshTopLevelAssetPath);
		}

		if (IsValid(MeshComponentClass.Get()))
		{
			return MeshComponentClass.Get();
		}

		return nullptr;
	}

	/**
	 * Fills OutInput with the selected instances whose mesh resolves, keeping their transforms in world space for now.
	 * Returns the bounds of their pivots.
	 */
	static FBox GatherInstances(const UPCGAddVersePackedMeshSettings& Settings, FPCGMeshSpawnerContextBase& Context, FPackedMeshBuildInput& OutInput)
	{
		FBox PointBounds(ForceInit);

		// A mesh that thousands of instances share is reported at most once.
		TSet<FSoftObjectPath> ReportedMeshes;

		// One reservation for the instances of every list, so the array is not reallocated as the lists are appended.
		int32 NumSelectedInstances = 0;
		for (const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData : Context.MeshInstancesData)
		{
			for (const FPCGMeshInstanceList& InstanceList : InstanceListData.MeshInstances)
			{
				NumSelectedInstances += InstanceList.Instances.Num();
			}
		}
		OutInput.Instances.Reserve(NumSelectedInstances);

		for (const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData : Context.MeshInstancesData)
		{
			for (int32 ListIndex = 0; ListIndex < InstanceListData.MeshInstances.Num(); ++ListIndex)
			{
				const FPCGMeshInstanceList& InstanceList = InstanceListData.MeshInstances[ListIndex];
				const FPCGStaticMeshDescriptorWrapper* DescriptorWrapper = InstanceList.DescriptorWrapper.GetPtr<FPCGStaticMeshDescriptorWrapper>();
				if (!DescriptorWrapper || InstanceList.Instances.IsEmpty())
				{
					continue;
				}

				// Preparing the data has every mesh and override material in memory already, unless the settings ask for a
				// synchronous load, which then happens here.
				const FPCGSoftISMComponentDescriptor& Descriptor = DescriptorWrapper->Descriptor;
				UStaticMesh* Mesh = Descriptor.StaticMesh.LoadSynchronous();
				if (Mesh == nullptr)
				{
					bool bAlreadyReported = false;
					ReportedMeshes.Add(Descriptor.StaticMesh.ToSoftObjectPath(), &bAlreadyReported);
					if (!bAlreadyReported && !Settings.bMuteOnEmptyMesh)
					{
						PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InvalidMesh", "Invalid static mesh from path '{0}'."), FText::FromString(Descriptor.StaticMesh.ToString())), &Context);
					}
					continue;
				}

				// Like Add Static Mesh Entities, the node only takes a mesh that has a Verse class.
				if (!FindMeshComponentClassForMesh(Mesh))
				{
					bool bAlreadyReported = false;
					ReportedMeshes.Add(Descriptor.StaticMesh.ToSoftObjectPath(), &bAlreadyReported);
					if (!bAlreadyReported)
					{
						PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InvalidAssetComponentClass", "Invalid asset component class from path '{0}'. Mesh might not have a corresponding verse class."), FText::FromString(Descriptor.StaticMesh.ToString())), &Context);
					}
					continue;
				}

				// An unset or unresolvable override keeps the mesh default.
				TArray<TObjectPtr<UMaterialInterface>> MaterialOverrides;
				MaterialOverrides.Reserve(Descriptor.OverrideMaterials.Num());
				for (const TSoftObjectPtr<UMaterialInterface>& OverrideMaterial : Descriptor.OverrideMaterials)
				{
					MaterialOverrides.Add(OverrideMaterial.LoadSynchronous());
				}

				// Every table entry costs the builder a bake and a hash, so the instances of a list share one entry
				// instead of each adding its own copy of the same descriptor.
				const int32 DescriptorIndex = OutInput.AddDescriptor(Descriptor);

				const FPCGPackedCustomData* PackedCustomData = InstanceListData.PackedCustomData.IsValidIndex(ListIndex) ? &InstanceListData.PackedCustomData[ListIndex] : nullptr;

				for (int32 InstanceIndex = 0; InstanceIndex < InstanceList.Instances.Num(); ++InstanceIndex)
				{
					const FTransform& WorldTransform = InstanceList.Instances[InstanceIndex];
					PointBounds += WorldTransform.GetLocation();

					FPackedMeshBuildInput::FInstance& Instance = OutInput.Instances.AddDefaulted_GetRef();
					Instance.Mesh = Mesh;
					// Kept in world space here; re-expressed in the packed mesh entity frame once its location is known.
					Instance.Transform = WorldTransform;
					Instance.DescriptorIndex = DescriptorIndex;
					Instance.MaterialOverrides = MaterialOverrides;
					if (PackedCustomData)
					{
						Instance.CustomData.Append(PackedCustomData->GetViewForIndex(InstanceIndex));
					}
				}
			}
		}

		return PointBounds;
	}

	/**
	 * Creates the packed mesh entity under ParentEntity without adding it to it: a transform_component, the packed mesh
	 * baked from Input and inlined in the entity, and a mesh_component whose packed_mesh wrapper holds that packed mesh by
	 * reference rather than by path. Returns nullptr, after reporting it on the graph, when the builder has nothing to
	 * bake. The entity was not added to anything by then, so nothing is left in the level.
	 */
	static verse::entity* BuildPackedMeshEntity(const UPCGAddVersePackedMeshSettings& Settings, FPCGContext& Context, FPackedMeshBuildInput& Input, TNotNull<verse::entity*> ParentEntity, const FTransform& EntityWorldTransform)
	{
		// Constructed directly under its parent, so the entity already has its final outer and adding it renames nothing.
		verse::entity* PackedMeshEntity = UE::SceneGraphAPI::ConstructEntity(ParentEntity, verse::entity::StaticClass(), FName("PackedMeshEntity"));

		const FTransform ParentGlobalTransform = UE::SceneGraphAPI::GetGlobalFTransform(ParentEntity);
		const FTransform EntityLocalTransform = EntityWorldTransform.GetRelativeTransform(ParentGlobalTransform);
		verse::transform_component* TransformComponent = UE::SceneGraphAPI::AddTransformComponent(PackedMeshEntity, &EntityLocalTransform);
		check(TransformComponent);

		for (FPackedMeshBuildInput::FInstance& Instance : Input.Instances)
		{
			Instance.Transform = Instance.Transform.GetRelativeTransform(EntityWorldTransform);
		}

		Input.Settings = Settings.BuildSettings;

		// The builder leaves some instances out, the ones with an editor-only descriptor for example, so it can end up
		// with nothing to bake even though every gathered instance has a mesh.
		UPackedMesh* PackedMesh = FPackedMeshBuilder::Build(Input, PackedMeshEntity);
		if (!PackedMesh)
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("NothingToBake", "No instance can be baked into a packed mesh (instances with an editor-only descriptor are left out), so no packed mesh was generated."), &Context);
			return nullptr;
		}

		verse::mesh_component* MeshComponent = UE::SceneGraphAPI::ConstructComponent<verse::mesh_component>(PackedMeshEntity);
		check(MeshComponent);
		verse::packed_mesh* Wrapper = NewObject<verse::packed_mesh>(MeshComponent, NAME_None, RF_Transactional);
		Wrapper->SetInlinedPackedMesh(PackedMesh);
		MeshComponent->Mesh.Init(Wrapper, MeshComponent);
		checkf(MeshComponent->GetUEAsset() == PackedMesh, TEXT("Mesh component must resolve the packed mesh inlined in its own entity"));

		// Only the runtime gates are set on the component; its appearance stays at the class defaults so the batch
		// descriptors decide shadows, decals, lighting channels and the rest.
		MeshComponent->SetCollidable(Eaccessor{}, Settings.bCollidable);
		MeshComponent->SetQueryable(Eaccessor{}, Settings.bQueryable);
		MeshComponent->SetIsVisible(Eaccessor{}, Settings.bVisible);
		MeshComponent->SetHiddenInGame(Settings.bHiddenInGame);

		// An entity that refused its mesh_component would reach the level with nothing to draw.
		const bool bAddedMeshComponent = UE::SceneGraphAPI::AddComponent(PackedMeshEntity, MeshComponent);
		if (!ensure(bAddedMeshComponent))
		{
			return nullptr;
		}

		return PackedMeshEntity;
	}

	/**
	 * Adds the packed mesh entity to its parent. The entity is complete by then, so this one add puts it in the scene
	 * with its packed mesh and is the only change its parent sees. Returns false when the parent refuses the entity.
	 */
	static bool AttachPackedMeshEntity(TNotNull<verse::entity*> ParentEntity, TNotNull<verse::entity*> PackedMeshEntity)
	{
		// The entity was constructed directly under its parent, which skips the rename that normally creates the
		// package, and adding a child whose packaging disagrees with its parent's asserts.
		if (ParentEntity->GetSaveOwnedEntitiesAsExternalFiles())
		{
			UE::EntityOverrideHelpers::CreateExternalObjectPackage(ParentEntity, PackedMeshEntity, true);
		}

		const IConsoleVariable* IDOEnableCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("IDO.Enable"));
		const bool bIsIDOEnabled = IDOEnableCVar ? IDOEnableCVar->GetBool() : true;
		if (bIsIDOEnabled)
		{
			return UE::SceneGraphAPI::AddEntity(ParentEntity, PackedMeshEntity);
		}

		const TArray<TNonNullPtr<verse::entity>> AddedEntities = { PackedMeshEntity };
		ParentEntity->AddEntities(AddedEntities);
		PCGEntityHelpers::SendOwnedEntitiesAddedEvent(ParentEntity, AddedEntities);
		return true;
	}
}
#endif // WITH_EDITOR

void UPCGAddVersePackedMeshSettings::PostLoad()
{
	Super::PostLoad();

	// FBodyInstance keeps its per-channel collision responses in a transient container rebuilt from the serialized
	// array; without this the mesh selector's descriptors revert to their class defaults every time the settings are loaded.
	PostLoadMeshSelector();

	if (!InstancePackerParameters)
	{
		RefreshInstancePacker();
	}
	else
	{
		InstancePackerParameters->SetFlags(GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional);
	}
}

#if WITH_EDITOR
bool UPCGAddVersePackedMeshSettings::CanEditChange(const FProperty* InProperty) const
{
	// These only apply to the instanced mesh components the mesh spawners create on an actor.
	const FName PropertyName = InProperty->GetFName();
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UPCGMeshSpawnerSettingsBase, PostProcessFunctionNames)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UPCGMeshSpawnerSettingsBase, bAllowMergeDifferentDataInSameInstancedComponents)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UPCGMeshSpawnerSettingsBase, bWarnOnIdenticalSpawn))
	{
		return false;
	}

	return Super::CanEditChange(InProperty);
}

TArray<FPCGSettingsOverridableParam> UPCGAddVersePackedMeshSettings::GatherOverridableParams() const
{
	// Packed meshes do not animate, and they are not instanced mesh components that inputs could share.
	TArray<FPCGSettingsOverridableParam> OverridableParams = Super::GatherOverridableParams();
	OverridableParams.RemoveAll([](const FPCGSettingsOverridableParam& Param)
	{
		if (Param.PropertiesNames.IsEmpty())
		{
			return false;
		}
		const FName PropertyName = Param.PropertiesNames[0];
		return PropertyName == GET_MEMBER_NAME_CHECKED(UPCGMeshSpawnerSettingsBase, SequenceIndexAttribute)
			|| PropertyName == GET_MEMBER_NAME_CHECKED(UPCGMeshSpawnerSettingsBase, bAllowMergeDifferentDataInSameInstancedComponents);
	});
	return OverridableParams;
}
#endif // WITH_EDITOR

FPCGElementPtr UPCGAddVersePackedMeshSettings::CreateElement() const
{
	return MakeShared<FPCGAddVersePackedMeshElement>();
}

UObject* FPCGAddVersePackedMeshElement::GetTargetEntity(FPCGMeshSpawnerContextBase* Context) const
{
#if WITH_EDITOR
	check(Context);
	const UPCGAddVersePackedMeshSettings* Settings = Context->GetInputSettings<UPCGAddVersePackedMeshSettings>();
	check(Settings);

	UWorld* World = Context->ExecutionSource.IsValid() ? Context->ExecutionSource->GetExecutionState().GetWorld() : nullptr;
	ULevel* Level = World ? World->GetCurrentLevel() : nullptr;
	return Level ? PCGAddVersePackedMesh::ResolveParentEntity(*Settings, *Context, Level) : nullptr;
#else // !WITH_EDITOR
	return nullptr;
#endif // WITH_EDITOR
}

bool FPCGAddVersePackedMeshElement::PrepareDataInternal(FPCGContext* InContext) const
{
	check(InContext);

#if WITH_EDITOR
	FPCGMeshSpawnerContextBase* Context = static_cast<FPCGMeshSpawnerContextBase*>(InContext);
	const UPCGAddVersePackedMeshSettings* Settings = Context->GetInputSettings<UPCGAddVersePackedMeshSettings>();
	check(Settings);

	// Nothing is selected or loaded for a node that cannot generate; the points go through untouched.
	if (!PCGAddVersePackedMesh::ResolveGenerationSite(*Settings, *Context).IsSet())
	{
		Context->OutputData.TaggedData = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
		return true;
	}

	// Selects the mesh instances, packs their custom data, forwards the points and loads the meshes and materials.
	return FPCGMeshSpawnerElementBase::PrepareDataInternal(Context);
#else // !WITH_EDITOR
	PCGLog::LogErrorOnGraph(LOCTEXT("EditorOnly", "Packed meshes can only be built in editor builds."), InContext);
	InContext->OutputData.TaggedData = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	return true;
#endif // WITH_EDITOR
}

bool FPCGAddVersePackedMeshElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGAddVersePackedMeshElement::Execute);
	check(InContext);
	check(IsInGameThread());

#if WITH_EDITOR
	using namespace PCGAddVersePackedMesh;

	FPCGMeshSpawnerContextBase* Context = static_cast<FPCGMeshSpawnerContextBase*>(InContext);
	const UPCGAddVersePackedMeshSettings* Settings = Context->GetInputSettings<UPCGAddVersePackedMeshSettings>();
	check(Settings);

	// Nothing was selected, or preparing the data already reported why nothing can be generated.
	if (Context->MeshInstancesData.IsEmpty())
	{
		return true;
	}

	const TOptional<FGenerationSite> Site = ResolveGenerationSite(*Settings, *Context);
	if (!Site.IsSet())
	{
		return true;
	}

	FPackedMeshBuildInput Input;
	const FBox PointBounds = GatherInstances(*Settings, *Context, Input);

	// After the instances are gathered, which is when a synchronous load brings the meshes in.
	ApplyMeshBoundsToForwardedPoints(*Settings, *Context);

	if (Input.Instances.IsEmpty())
	{
		return true;
	}

	// Every input of an execution is prepared with the same target entity. Loading can span several frames, so the
	// entity is looked up again rather than assumed to still be there.
	verse::entity* ParentEntity = Cast<verse::entity>(Context->MeshInstancesData[0].TargetEntity.Get());
	if (!ParentEntity)
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("TargetEntityGone", "The entity the packed mesh was to be added to no longer exists, so no packed mesh was generated."), Context);
		return true;
	}

	// Checked before anything is created: an entity its execution source cannot track would never be cleaned up.
	FPCGManagedResourceContainerHelper ContainerHelper(Context->ExecutionSource.Get());
	if (!ensure(ContainerHelper.IsValid()))
	{
		return true;
	}

	UE::SceneGraphAPI::FBatchOperationScope BatchOperationScope(Site->World);

	// The entity gets its packed mesh before its parent gets the entity, so a bake that yields nothing leaves nothing
	// in the level.
	const FTransform EntityWorldTransform(FQuat::Identity, PointBounds.GetCenter());
	verse::entity* PackedMeshEntity = BuildPackedMeshEntity(*Settings, *Context, Input, ParentEntity, EntityWorldTransform);
	if (!PackedMeshEntity)
	{
		return true;
	}

	const bool bAttached = AttachPackedMeshEntity(ParentEntity, PackedMeshEntity);
	if (!ensure(bAttached))
	{
		return true;
	}

	UPCGManagedEntities* ManagedEntities = NewObject<UPCGManagedEntities>(Site->ExecutionSourceObject);
	ManagedEntities->RootEntity = TSoftObjectPtr<UObject>(ParentEntity);
	ManagedEntities->GeneratedEntities.Emplace(PackedMeshEntity);
	ContainerHelper.AddManagedResource(ManagedEntities);
#endif // WITH_EDITOR

	return true;
}

#undef LOCTEXT_NAMESPACE
