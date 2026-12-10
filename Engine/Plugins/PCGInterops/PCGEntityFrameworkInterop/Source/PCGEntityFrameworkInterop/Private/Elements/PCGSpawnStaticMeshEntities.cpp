// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGSpawnStaticMeshEntities.h"

#include "PCGEntityManagedResource.h"
#include "Helpers/PCGEntityChangeOrigin.h"
#include "Helpers/PCGEntityHelpers.h"
#include "Helpers/PCGEntityOverride.h"

#include "PCGContext.h"
#include "PCGManagedResourceContainer.h"
#include "PCGPin.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Graph/DataOverride/PCGDataOverride.h"
#include "Graph/DataOverride/PCGDataOverrideHelpers.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "Utils/PCGLogErrors.h"

#include "Assets/AssetTypes.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "Materials/MaterialInterface.h"
#include "MeshEntityComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/Function.h"
#include "TransformEntityComponent.h"
#include "UObject/Class.h"
#include "UObject/OverridableManager.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"
#include "VersePropertyStateTracking.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSpawnStaticMeshEntities)

#define LOCTEXT_NAMESPACE "PCGSpawnStaticMeshEntitiesSettings"

namespace PCGSpawnStaticMeshEntities
{
	/** Puts the input points on the output pin as they came. */
	static void ForwardInputPoints(FPCGContext& Context)
	{
		Context.OutputData.TaggedData = Context.InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	}

	/**
	 * The root entity override, else the execution target entity. Null when the override is set but does not resolve,
	 * rather than the execution target entity, which the mesh entities would then silently go under. Never the level
	 * entity: with One File Per Entity, each of its direct children becomes its own package.
	 */
	static verse::entity* FindTargetEntity(const UPCGSpawnStaticMeshEntitiesSettings& Settings, FPCGContext& Context)
	{
		verse::entity* TargetEntity = Settings.RootEntity.IsNull() ? Context.GetTypedExecutionTarget<verse::entity>() : Cast<verse::entity>(Settings.RootEntity.Get());
		return (TargetEntity && !TargetEntity->IsRootEntity()) ? TargetEntity : nullptr;
	}

	/** The entity to spawn under. Null when the node cannot spawn, which is reported on the graph. */
	static verse::entity* ResolveTargetEntity(const UPCGSpawnStaticMeshEntitiesSettings& Settings, FPCGContext& Context)
	{
		verse::entity* TargetEntity = FindTargetEntity(Settings, Context);
		if (!TargetEntity)
		{
			if (!Settings.RootEntity.IsNull() && !Cast<verse::entity>(Settings.RootEntity.Get()))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("UnresolvedRootEntity", "Root entity '{0}' is not loaded or is not an entity, so no mesh entity was spawned."), FText::FromString(Settings.RootEntity.ToString())), &Context);
			}
			else
			{
				PCGLog::LogErrorOnGraph(LOCTEXT("MissingTargetEntity", "A target entity is required: override Root Entity with an entity reference (e.g. from a Create Target Entity node). Entities cannot be added directly to the level entity."), &Context);
			}
		}

		return TargetEntity;
	}

	/** Loads the descriptor's mesh and finds its mesh_component class, reporting each mesh that has none at most once. */
	static TSubclassOf<verse::mesh_component> ResolveMeshComponentClass(const UPCGSpawnStaticMeshEntitiesSettings& Settings, FPCGContext& Context, const FPCGMeshEntityComponentDescriptor& Descriptor, TMap<FSoftObjectPath, TSubclassOf<verse::mesh_component>>& InOutMeshComponentClasses)
	{
		const FSoftObjectPath MeshPath = Descriptor.StaticMesh.ToSoftObjectPath();
		if (const TSubclassOf<verse::mesh_component>* MeshComponentClass = InOutMeshComponentClasses.Find(MeshPath))
		{
			return *MeshComponentClass;
		}

		// Preparing the data has every mesh in memory already, unless the settings ask for a synchronous load, which then happens here.
		const UStaticMesh* StaticMesh = Descriptor.StaticMesh.LoadSynchronous();
		if (!StaticMesh && !Settings.bMuteOnEmptyStaticMesh)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InvalidStaticMesh", "Invalid loaded static mesh from path '{0}'."), FText::FromString(MeshPath.ToString())), &Context);
		}

		const TSubclassOf<verse::mesh_component> MeshComponentClass = PCGEntityHelpers::FindMeshComponentClassForMesh(StaticMesh);
		if (!MeshComponentClass && StaticMesh)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InvalidAssetComponentClass", "Invalid asset component class from path '{0}'. Mesh might not have a corresponding verse class."), FText::FromString(MeshPath.ToString())), &Context);
		}

		InOutMeshComponentClasses.Add(MeshPath, MeshComponentClass);
		return MeshComponentClass;
	}

	static void SetMeshComponentProperties(const FPCGMeshEntityDescriptorWrapper& DescriptorWrapper, verse::mesh_component& MeshComponent)
	{
		const FPCGMeshEntityComponentDescriptor& Descriptor = DescriptorWrapper.Descriptor;
		MeshComponent.SetCollidable(Eaccessor{}, Descriptor.bCollidable);
		MeshComponent.SetQueryable(Eaccessor{}, Descriptor.bQueryable);
		MeshComponent.SetIsVisible(Eaccessor{}, Descriptor.bVisible);
		MeshComponent.SetHiddenInGame(Descriptor.bHiddenInGame);
		MeshComponent.SetCastShadow(Descriptor.bCastShadow);
		MeshComponent.SetCastShadowAsTwoSided(Descriptor.bCastShadowAsTwoSided);
		MeshComponent.SetCastHiddenShadow(Descriptor.bCastHiddenShadow);
		MeshComponent.SetAffectDynamicIndirectLighting(Descriptor.bAffectDynamicIndirectLighting);
		MeshComponent.SetAffectIndirectLightingWhileHidden(Descriptor.bAffectIndirectLightingWhileHidden);
		MeshComponent.SetReceivesDecals(Descriptor.bReceivesDecals);
		MeshComponent.SetTranslucencySortPriority(Descriptor.TranslucencySortPriority);
		MeshComponent.SetNeverDistanceCull(Descriptor.bNeverDistanceCull);
	}

	/** A material override of an instance list that its mesh entities take. */
	struct FMaterialSlotOverride
	{
		int32 SlotIndex = INDEX_NONE;
		FSoftObjectPath MaterialPath;

		/** Field of the mesh_component class for the slot. */
		const FObjectProperty* SlotProperty = nullptr;
	};

	/** The field a mesh_component class has for a material slot of its mesh, or nullptr when it has none. */
	static const FObjectProperty* FindMaterialSlotProperty(const UClass& MeshComponentClass, TConstArrayView<FStaticMaterial> StaticMaterials, int32 SlotIndex)
	{
		// The classes generated for a mesh have one material field per slot name, and mesh_component pairs a field with the
		// first slot of its name: a later slot sharing that name has no field of its own.
		const FName SlotName = StaticMaterials[SlotIndex].MaterialSlotName;
		const int32 FirstSlotOfThatName = StaticMaterials.IndexOfByPredicate([SlotName](const FStaticMaterial& StaticMaterial) { return StaticMaterial.MaterialSlotName == SlotName; });
		if (FirstSlotOfThatName != SlotIndex)
		{
			return nullptr;
		}

		for (const UVerseClass* Class = Cast<UVerseClass>(&MeshComponentClass); Class && !Class->IsNativeBound(); Class = Cast<UVerseClass>(Class->GetSuperClass()))
		{
			for (TFieldIterator<FObjectProperty> PropertyIt(Class, EFieldIteratorFlags::ExcludeSuper); PropertyIt; ++PropertyIt)
			{
				if (PropertyIt->HasAnyPropertyFlags(CPF_Net)
					&& PropertyIt->PropertyClass
					&& PropertyIt->PropertyClass->IsChildOf<verse::material>()
					&& Verse::Names::UEPropToVerseFName(PropertyIt->GetFName()) == SlotName)
				{
					return *PropertyIt;
				}
			}
		}

		return nullptr;
	}

	/**
	 * The override materials of the descriptor that mesh entities of MeshComponentClass take. Loads them, which preparing
	 * the data did already unless the settings ask for a synchronous load. Reports the ones that are left out.
	 */
	static TArray<FMaterialSlotOverride> ResolveMaterialOverrides(const FPCGMeshEntityDescriptorWrapper& DescriptorWrapper, const UClass& MeshComponentClass, TFunctionRef<void(const FText&)> Report)
	{
		TArray<FMaterialSlotOverride> SlotOverrides;

		const UStaticMesh* Mesh = DescriptorWrapper.Descriptor.StaticMesh.Get();
		if (!Mesh || DescriptorWrapper.OverrideMaterials.IsEmpty())
		{
			return SlotOverrides;
		}

		const TArray<FStaticMaterial>& StaticMaterials = Mesh->GetStaticMaterials();
		const FText MeshText = FText::FromString(DescriptorWrapper.Descriptor.StaticMesh.ToString());

		for (int32 SlotIndex = 0; SlotIndex < DescriptorWrapper.OverrideMaterials.Num(); ++SlotIndex)
		{
			const TSoftObjectPtr<UMaterialInterface>& OverrideMaterial = DescriptorWrapper.OverrideMaterials[SlotIndex];
			if (OverrideMaterial.IsNull())
			{
				continue;
			}

			if (!StaticMaterials.IsValidIndex(SlotIndex))
			{
				Report(FText::Format(LOCTEXT("NoMaterialSlot", "Mesh '{0}' has no material slot {1}, so its material override for that slot was not applied."), MeshText, SlotIndex));
				continue;
			}

			// A slot without a field can still be given a material, but saves and copies drop it: the entities would not
			// look the same once reloaded or in a play session.
			const FObjectProperty* SlotProperty = FindMaterialSlotProperty(MeshComponentClass, StaticMaterials, SlotIndex);
			if (!SlotProperty)
			{
				Report(FText::Format(LOCTEXT("MaterialOverrideNotSaved", "The mesh_component class of '{0}' has no field for material slot {1}, so its material override for that slot cannot be saved and was not applied."), MeshText, SlotIndex));
				continue;
			}

			if (!OverrideMaterial.LoadSynchronous())
			{
				Report(FText::Format(LOCTEXT("OverrideMaterialLoadFailed", "Unable to load override material '{0}'."), FText::FromString(OverrideMaterial.ToString())));
				continue;
			}

			FMaterialSlotOverride& SlotOverride = SlotOverrides.AddDefaulted_GetRef();
			SlotOverride.SlotIndex = SlotIndex;
			SlotOverride.MaterialPath = OverrideMaterial.ToSoftObjectPath();
			SlotOverride.SlotProperty = SlotProperty;
		}

		return SlotOverrides;
	}

	/** Gives an initialized mesh_component a material override of its instance list. */
	static void ApplyMaterialOverride(const FMaterialSlotOverride& SlotOverride, verse::mesh_component& MeshComponent)
	{
		// The base Verse material class can wrap any material asset, but does not expose its parameters to Verse.
		verse::material* Material = NewObject<verse::material>(&MeshComponent, NAME_None, MeshComponent.GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional);
		Material->SetAssetPath(SlotOverride.MaterialPath.ToString());

		// Saves and copies only keep what is recorded as overridden, which a property set from code is not. The material
		// records everything it holds, and its field is written between the notifications of a Verse assignment.
		FOverridableManager::Get().OverrideAllObjectProperties(Material);

		const void* SlotField = SlotOverride.SlotProperty->ContainerPtrToValuePtr<void>(&MeshComponent);
		verse::SetPropertyValuePreInitializeInternal(&MeshComponent, SlotField);
		SlotOverride.SlotProperty->SetObjectPropertyValue_InContainer(&MeshComponent, Material);
		verse::SetPropertyValueInitializedInternal(&MeshComponent, SlotField);

		// Brings the slots and the render state of the component along.
		MeshComponent.SetMaterial(Material, SlotOverride.SlotIndex);
	}
}

void UPCGSpawnStaticMeshEntitiesSettings::PostLoad()
{
	Super::PostLoad();
	PostLoadMeshSelector();
}

#if WITH_EDITOR
bool UPCGSpawnStaticMeshEntitiesSettings::CanEditChange(const FProperty* InProperty) const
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

TArray<FPCGSettingsOverridableParam> UPCGSpawnStaticMeshEntitiesSettings::GatherOverridableParams() const
{
	// Mesh entities do not animate, and they are not instanced mesh components that inputs could share.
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

FPCGElementPtr UPCGSpawnStaticMeshEntitiesSettings::CreateElement() const
{
	return MakeShared<FPCGSpawnStaticMeshEntitiesElement>();
}

UObject* FPCGSpawnStaticMeshEntitiesElement::GetTargetEntity(FPCGMeshSpawnerContextBase* Context) const
{
	check(Context);
	const UPCGSpawnStaticMeshEntitiesSettings* Settings = Context->GetInputSettings<UPCGSpawnStaticMeshEntitiesSettings>();
	check(Settings);

	return PCGSpawnStaticMeshEntities::FindTargetEntity(*Settings, *Context);
}

bool FPCGSpawnStaticMeshEntitiesElement::PrepareDataInternal(FPCGContext* InContext) const
{
	check(InContext);

	FPCGMeshSpawnerContextBase* Context = static_cast<FPCGMeshSpawnerContextBase*>(InContext);
	const UPCGSpawnStaticMeshEntitiesSettings* Settings = Context->GetInputSettings<UPCGSpawnStaticMeshEntitiesSettings>();
	check(Settings);

	// Nothing is selected or loaded for a node that cannot spawn; the points go through untouched.
	if (!PCGSpawnStaticMeshEntities::ResolveTargetEntity(*Settings, *Context))
	{
		// Preparing the data can take several frames, and the instances an earlier one selected must not be spawned.
		Context->MeshInstancesData.Reset();
		PCGSpawnStaticMeshEntities::ForwardInputPoints(*Context);
		return true;
	}

	return FPCGMeshSpawnerElementBase::PrepareDataInternal(Context);
}

FPCGContext* FPCGSpawnStaticMeshEntitiesElement::CreateContext()
{
	return new FPCGSpawnStaticMeshEntitiesContext();
}

void FPCGSpawnStaticMeshEntitiesContext::AddExtraStructReferencedObjects(FReferenceCollector& Collector)
{
	FPCGMeshSpawnerContextBase::AddExtraStructReferencedObjects(Collector);
	for (const TPair<FSoftObjectPath, TSubclassOf<verse::mesh_component>>& MeshComponentClass : MeshComponentClasses)
	{
		TObjectPtr<UClass> Class = MeshComponentClass.Value.Get();
		Collector.AddReferencedObject(Class);
	}
	Collector.AddReferencedObject(ManagedEntities);
}

bool FPCGSpawnStaticMeshEntitiesElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSpawnStaticMeshEntitiesElement::Execute);
	check(InContext);
	check(IsInGameThread());

	using namespace PCGSpawnStaticMeshEntities;

	FPCGSpawnStaticMeshEntitiesContext* Context = static_cast<FPCGSpawnStaticMeshEntitiesContext*>(InContext);
	const UPCGSpawnStaticMeshEntitiesSettings* Settings = Context->GetInputSettings<UPCGSpawnStaticMeshEntitiesSettings>();
	check(Settings);

	// Nothing was selected, or preparing the data already reported why nothing can be spawned.
	if (Context->MeshInstancesData.IsEmpty() || !Context->ExecutionSource.IsValid())
	{
		return true;
	}

	UWorld* World = Context->ExecutionSource->GetExecutionState().GetWorld();
	UObject* ExecutionSourceObject = Context->ExecutionSource.GetWeakObjectPtr().Get();
	if (!World || !ExecutionSourceObject)
	{
		return true;
	}

	verse::entity* TargetEntity = nullptr;
	if (!Context->bSpawnStarted)
	{
		// Resolved again rather than taken from the prepared data: the meshes can take several frames to load, in which
		// the entity can go away and a play session can start.
		TargetEntity = ResolveTargetEntity(*Settings, *Context);
		if (!TargetEntity)
		{
			return true;
		}

		Context->bSpawnStarted = true;
		Context->TargetEntity = TargetEntity;
		Context->ParentTransform = UE::SceneGraphAPI::GetGlobalFTransform(TargetEntity);
	}
	else
	{
		TargetEntity = Context->TargetEntity.Get();
		if (!TargetEntity || TargetEntity != FindTargetEntity(*Settings, *Context))
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("TargetEntityChanged", "The target entity went away or changed while the mesh entities were spawned over several frames, so no more were spawned."), Context);
			Context->MeshInstancesData.Reset();
			return true;
		}
	}

	// Checked before anything is created: an entity its execution source cannot track would never be cleaned up.
	FPCGManagedResourceContainerHelper ContainerHelper(Context->ExecutionSource.Get());
	if (!ensure(ContainerHelper.IsValid()))
	{
		return true;
	}

#if WITH_EDITOR
	FPCGEntityChangeOriginScope ChangeOrigin(ExecutionSourceObject);
#endif // WITH_EDITOR

	const auto ReportOnce = [Context](const FText& Issue)
	{
		bool bAlreadyReported = false;
		Context->ReportedIssues.Add(Issue.ToString(), &bAlreadyReported);
		if (!bAlreadyReported)
		{
			PCGLog::LogWarningOnGraph(Issue, Context);
		}
	};

	// Instance lists are taken from the back, as the base element does, and the instances of a list in order.
	bool bStopped = false;
	while (!bStopped && !Context->MeshInstancesData.IsEmpty())
	{
		const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData = Context->MeshInstancesData.Last();
		while (!bStopped && Context->CurrentDataIndex < InstanceListData.MeshInstances.Num())
		{
			const FPCGMeshInstanceList& InstanceList = InstanceListData.MeshInstances[Context->CurrentDataIndex];
			const FPCGMeshEntityDescriptorWrapper* DescriptorWrapper = InstanceList.DescriptorWrapper.GetPtr<FPCGMeshEntityDescriptorWrapper>();
			const TSubclassOf<verse::mesh_component> MeshComponentClass = (DescriptorWrapper && !InstanceList.Instances.IsEmpty())
				? ResolveMeshComponentClass(*Settings, *Context, DescriptorWrapper->Descriptor, Context->MeshComponentClasses)
				: nullptr;

			if (MeshComponentClass)
			{
				const TArray<FMaterialSlotOverride> SlotOverrides = ResolveMaterialOverrides(*DescriptorWrapper, *MeshComponentClass.Get(), ReportOnce);
				TArray<TNonNullPtr<verse::entity>> ConstructedEntities;
				TArray<verse::mesh_component*> MeshComponents;
				TArray<TNonNullPtr<verse::entity>> AddedEntities;
#if WITH_EDITOR
				TArray<FTransform> SpawnTransforms;
				TArray<int32> SpawnPointIndices;
#endif // WITH_EDITOR

				{
					UE::SceneGraphAPI::FBatchOperationScope BatchOperationScope(World);

					while (Context->CurrentInstanceIndex < InstanceList.Instances.Num())
					{
						const int32 InstanceIndex = Context->CurrentInstanceIndex++;
						const FTransform& GlobalTransform = InstanceList.Instances[InstanceIndex];
						// TODO: For now, count 0 scale as invisible.
						if (GlobalTransform.GetScale3D().IsNearlyZero())
						{
							if (Context->AsyncState.ShouldStop())
							{
								bStopped = true;
								break;
							}

							continue;
						}

						if (!Context->ManagedEntities)
						{
							// Registered before the first entity, so that a cleanup after a cancel releases whatever was spawned.
							Context->ManagedEntities = NewObject<UPCGManagedSpawnedEntities>(ExecutionSourceObject);
							Context->ManagedEntities->RootEntity = TSoftObjectPtr<UObject>(TargetEntity);
#if WITH_EDITOR
							if (const FPCGStack* Stack = Context->GetStack(); Stack && Context->Node)
							{
								Context->ManagedEntities->SpawnerNode = Context->Node;
								const FXxHash64 InputOverrideKey = PCG::DataOverride::Helpers::ComputePinOverrideKey(*Stack, Context->Node, PCGPinConstants::DefaultInputLabel);
								Context->ManagedEntities->SpawnerInputStorageKey = FPCGSourceDataStorageKey(PCG::DataOverride::Constants::DefaultOverrideLabel, InputOverrideKey.Hash);
							}
#endif // WITH_EDITOR
							ContainerHelper.AddManagedResource(Context->ManagedEntities);
						}

						verse::entity* Entity = UE::SceneGraphAPI::ConstructEntity(TargetEntity, verse::entity::StaticClass());

						verse::transform_component* TransformComponent = UE::SceneGraphAPI::AddTransformComponent(Entity);
						check(TransformComponent);

						verse::mesh_component* MeshComponent = UE::SceneGraphAPI::CreateComponent<verse::mesh_component>(Entity, MeshComponentClass.Get());
						check(MeshComponent);

						UE::SceneGraphAPI::SetLocalTransformOnComponent(TransformComponent, GlobalTransform.GetRelativeTransform(Context->ParentTransform));
						SetMeshComponentProperties(*DescriptorWrapper, *MeshComponent);

						ConstructedEntities.Add(Entity);
						MeshComponents.Add(MeshComponent);
#if WITH_EDITOR
						SpawnTransforms.Add(GlobalTransform);
						SpawnPointIndices.Add(InstanceList.InstancesIndices.IsValidIndex(InstanceIndex) ? InstanceList.InstancesIndices[InstanceIndex] : INDEX_NONE);
#endif // WITH_EDITOR

						if (Context->AsyncState.ShouldStop())
						{
							bStopped = true;
							break;
						}
					}

					AddedEntities = PCGEntityHelpers::AddConstructedEntitiesForWorld(Context->ExecutionSource.Get(), *World, TargetEntity, ConstructedEntities);
					ensure(AddedEntities.Num() == ConstructedEntities.Num());
				}

				for (const TNonNullPtr<verse::entity>& Entity : AddedEntities)
				{
					Context->ManagedEntities->GeneratedEntities.Emplace(Entity.Get());
				}

#if WITH_EDITOR
				// The record shares slot numbers with GeneratedEntities, so a batch that loses an entity clears the record instead of shifting it.
				if (UPCGManagedSpawnedEntities* ManagedEntities = Context->ManagedEntities)
				{
					if (!ManagedEntities->SpawnerNode.IsNull() && AddedEntities.Num() == SpawnTransforms.Num())
					{
						ManagedEntities->SpawnTransforms.Append(MoveTemp(SpawnTransforms));
						ManagedEntities->SpawnPointIndices.Append(MoveTemp(SpawnPointIndices));
					}
					else
					{
						ManagedEntities->SpawnerNode.Reset();
						ManagedEntities->SpawnTransforms.Empty();
						ManagedEntities->SpawnPointIndices.Empty();
					}
				}
#endif // WITH_EDITOR

				// A component only has material slots once its entity is added.
				for (verse::mesh_component* MeshComponent : MeshComponents)
				{
					for (const FMaterialSlotOverride& SlotOverride : SlotOverrides)
					{
						ApplyMaterialOverride(SlotOverride, *MeshComponent);
					}
				}
			}

			if (!MeshComponentClass || Context->CurrentInstanceIndex >= InstanceList.Instances.Num())
			{
				// After the mesh is resolved, which is when a synchronous load brings it in.
				if (const FPCGMeshDescriptorWrapperBase* DescriptorWrapperBase = InstanceList.DescriptorWrapper.GetPtr<FPCGMeshDescriptorWrapperBase>())
				{
					bool bAlreadyApplied = false;
					Context->MeshesWithBoundsApplied.Add(DescriptorWrapperBase->GetMesh(), &bAlreadyApplied);
					if (!bAlreadyApplied)
					{
						ApplyMeshBoundsToOutputPoints(Context, *DescriptorWrapperBase);
					}
				}

				++Context->CurrentDataIndex;
				Context->CurrentInstanceIndex = 0;

				// Lists that spawn nothing never reach the check in the spawn loop.
				if (!bStopped && Context->AsyncState.ShouldStop())
				{
					bStopped = true;
				}
			}
		}

		if (Context->CurrentDataIndex >= InstanceListData.MeshInstances.Num())
		{
			Context->MeshInstancesData.RemoveAtSwap(Context->MeshInstancesData.Num() - 1);
			Context->CurrentDataIndex = 0;
		}
	}

	return Context->MeshInstancesData.IsEmpty();
}

#undef LOCTEXT_NAMESPACE
