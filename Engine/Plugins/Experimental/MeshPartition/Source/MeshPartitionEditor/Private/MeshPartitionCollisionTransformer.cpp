// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionCollisionTransformer.h"

#include "MeshPartition.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionPreviewSection.h"
#include "MeshPartitionDependencyContext.h"
#include "MeshPartitionDependencyInterface.h"
#include "MeshPartitionEditorModule.h"
#include "MeshPartitionCollisionGeneration.h"
#include "PhysicalMaterials/PhysicalMaterial.h"

#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "Hash/Blake3.h"
#include "Interface_CollisionDataProviderCore.h"
#include "MeshPartitionDerivedDataUtils.h"
#include "MeshPartitionHashUtils.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/LargeMemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "UObject/SoftObjectPath.h"

namespace UE::MeshPartition::CollisionTransformerPrivate
{
	/** Per-transformer-unit collision build state, shared between the build tasks and the finalize phase. */
	struct FBuildEntry
	{
		TSharedPtr<FMeshPartitionCollisionData> CollisionData;

		/**
		 * Physical materials referenced by the collision mesh's material indices, kept as paths because DDC payloads are
		 * produced and consumed off the game thread. Only filled in on a DDC hit; turned back into object references by
		 * the finalize phase, where we are allowed to resolve/load them.
		 */
		TArray<FString> PendingPhysicalMaterialPaths;

		/**
		 * Decompressed payload delivered by the async DDC get.
		 * Unset on a miss or when no read was issued.
		 */
		TOptional<FSharedBuffer> DDCPayload;
	};

	/** DDC location and naming for built collision payloads. */
	const FDerivedDataChannel& GetCollisionDataChannel()
	{
		static const FDerivedDataChannel Channel{
			UE::DerivedData::FCacheBucket(TEXT("MeshPartitionCollisionTransformer")),
			UE::DerivedData::FValueId::FromName("BuiltMeshPartitionCollisionTransformerData"),
			UE::FSharedString(TEXT("MeshPartitionCollisionTransformer")) };
		return Channel;
	}

	/**
	 * Harvest the custom versions used by DDC-serialized structs out of our control to ensure that we don't
	 * attempt to serialize incompatible data. The custom version id is hashed into the ddc key to prevent these hits.
	 */
	const FCustomVersionContainer& GetCollisionPayloadCustomVersions()
	{
		static const FCustomVersionContainer CustomVersions = HarvestPayloadCustomVersions(
			[](FArchive& Ar)
			{
				FTriMeshCollisionData EmptyMesh;
				Ar << EmptyMesh;
			});
		return CustomVersions;
	}

	FBlake3Hash ComputeCollisionBuildKey(const Collision::FMeshToCollisionSettings& InSettings, const MeshPartition::FMeshData& InMeshData)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::Collision::ComputeCollisionBuildKey);

		MeshPartition::FDependencyHash SettingsHash;

		static constexpr FGuid CollisionBuildVersionKey(TEXT("0b7e6a1d-3f2c-4a6e-9c5b-8d41f0e27a34"));
		SettingsHash += CollisionBuildVersionKey;

		for (const FCustomVersion& CustomVersion : GetCollisionPayloadCustomVersions().GetAllVersions())
		{
			SettingsHash += CustomVersion.Key;
			SettingsHash += CustomVersion.Version;
		}

		InSettings.SimplificationSettings.GatherDependencies(SettingsHash);

		SettingsHash += InSettings.bFastCook;
		SettingsHash += InSettings.bDisableActiveEdgePrecompute;

		// LocalToWorld is only consumed by the world-Z error tolerance override. Hashing it unconditionally would stop
		// two identical MeshPartition actors at different locations from sharing entries.
		if (InSettings.SimplificationSettings.bOverrideErrorToleranceBelowWorldZ)
		{
			SettingsHash += InSettings.LocalToWorld;
		}

		for (const MeshPartition::FPhysicalMaterialChannel& PhysicalMaterialChannel : InSettings.PhysicalMaterialChannels)
		{
			SettingsHash += PhysicalMaterialChannel.ChannelName.GetName();
			SettingsHash += PhysicalMaterialChannel.MinimumCollisionRelevanceWeight;
			SettingsHash += FSoftObjectPath(PhysicalMaterialChannel.Material.Get()).ToString();
		}
		SettingsHash += FSoftObjectPath(InSettings.DefaultPhysicalMaterial).ToString();

		FBlake3 Hasher;

		AppendHashPODType(Hasher, SettingsHash.GetDependentDataHash());

		AppendHash(Hasher, InMeshData);

		return Hasher.Finalize();
	}
	
	void SerializeCollisionPayload(FArchive& Ar, FTriMeshCollisionData& Mesh, TArray<FString>& PhysicalMaterialPaths)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartitionCollisionTransformer::SerializeCollisionPayload);
		Ar << Mesh; 
		Ar << PhysicalMaterialPaths;
	}

	void SaveBuiltCollisionToDDC(const FBlake3Hash& InBuildKey, const FMeshPartitionCollisionData& InCollisionData)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SaveBuiltCollisionToDDC);

		check(InCollisionData.Mesh.IsSet());

		TArray<FString> PhysicalMaterialPaths;
		PhysicalMaterialPaths.Reserve(InCollisionData.PhysicalMaterials.Num());
		for (const TObjectPtr<UPhysicalMaterial>& PhysicalMaterial : InCollisionData.PhysicalMaterials)
		{
			// Invalid physical materials still should serialize an empty string to keep the index->material mapping correct.
			PhysicalMaterialPaths.Add(PhysicalMaterial != nullptr ? FSoftObjectPath(PhysicalMaterial.Get()).ToString() : FString());
		}

		FLargeMemoryWriter Ar(0, true);

		SerializeCollisionPayload(Ar, const_cast<FTriMeshCollisionData&>(*InCollisionData.Mesh), PhysicalMaterialPaths);

		SaveDerivedDataPayload(GetCollisionDataChannel(), InBuildKey, MakeMemoryView(Ar.GetData(), Ar.TotalSize()));
	}

	/** Turns the serialized physical material paths back into object references. Game thread only, as this can load packages. */
	TArray<TObjectPtr<UPhysicalMaterial>> ResolvePhysicalMaterials(TConstArrayView<FString> InPhysicalMaterialPaths)
	{
		check(IsInGameThread());

		TArray<TObjectPtr<UPhysicalMaterial>> PhysicalMaterials;
		PhysicalMaterials.Reserve(InPhysicalMaterialPaths.Num());

		for (const FString& PhysicalMaterialPath : InPhysicalMaterialPaths)
		{
			UPhysicalMaterial* PhysicalMaterial = nullptr;

			if (!PhysicalMaterialPath.IsEmpty())
			{
				const FSoftObjectPath SoftPath(PhysicalMaterialPath);
				PhysicalMaterial = Cast<UPhysicalMaterial>(SoftPath.ResolveObject());
				if (PhysicalMaterial == nullptr)
				{
					PhysicalMaterial = Cast<UPhysicalMaterial>(SoftPath.TryLoad());
				}

				UE_CLOGF(PhysicalMaterial == nullptr, LogMegaMeshEditor, Warning,
					"Cached collision data references physical material '%ls' which could not be resolved; triangles using it will fall back to no material.",
					*PhysicalMaterialPath);
			}

			PhysicalMaterials.Add(PhysicalMaterial);
		}

		return PhysicalMaterials;
	}
} // namespace UE::MeshPartition::CollisionTransformerPrivate

namespace UE::MeshPartition
{

namespace MeshPartitionCollisionTransformerLocals
{
	// Collision meshes are built in MeshPartition-actor-local space, while sections spawn at identity,
	// so we use the section's parent AMeshPartition actor to find the world transform of the collision mesh
	FTransform GetSectionLocalToWorld(AActor* InSection)
	{
		const MeshPartition::AMeshPartition* Parent = nullptr;
		if (const MeshPartition::APreviewSection* PreviewSection = Cast<MeshPartition::APreviewSection>(InSection))
		{
			Parent = PreviewSection->GetParent();
		}
		else if (const MeshPartition::ACompiledSection* CompiledSection = Cast<MeshPartition::ACompiledSection>(InSection))
		{
			Parent = CompiledSection->GetParentMegaMesh();
		}
		return Parent ? Parent->GetActorTransform() : FTransform::Identity;
	}

	void WarnIfDensityWeightChannelMissing(const Collision::FCollisionSimplificationSettings& InSettings, const MeshPartition::FTransformerContext& InTransformerContext)
	{
		const bool bWillSimplify = InSettings.bSimplifyCollision
			&& (InSettings.SimplifyMethod == Collision::ECollisionSimplificationMethod::QEM || InSettings.EdgeLength > 0.f);
		if (!bWillSimplify || !InSettings.HasDensityWeightEffect())
		{
			return;
		}

		const FName ChannelName = InSettings.DensityWeightChannelName;
		int32 MissingCount = 0;
		for (const MeshPartition::FTransformerUnit& TransformerUnit : InTransformerContext.TransformerUnits)
		{
			if (TransformerUnit.MeshData && !TransformerUnit.MeshData->HasWeightLayer(ChannelName))
			{
				++MissingCount;
			}
		}

		const int32 TotalCount = InTransformerContext.TransformerUnits.Num();
		UE_CLOGF(MissingCount > 0 && TotalCount == MissingCount, LogMegaMeshEditor, Warning,
			"Collision density weight channel '%ls' is missing from all section meshes; collision accuracy will not be weighted.",
			*ChannelName.ToString());
	}
} // namespace MeshPartitionCollisionTransformerLocals

void FCollisionTransformer::Initialize(const MeshPartition::UMeshPartitionDefinition* InDefinition, const MeshPartition::FCommonBuildVariant& InVariant, MeshPartition::ETransformerMode InMode)
{
	if (!ensure(InDefinition != nullptr))
	{
		return;
	}

	PhysicalMaterialChannels = InDefinition->GetPhysicalMaterialChannels();
	DefaultPhysicalMaterial = InDefinition->GetDefaultPhysicalMaterial();
}

bool FCollisionTransformer::Execute(MeshPartition::FTransformerContext& InTransformerContext) const
{
	using namespace CollisionTransformerPrivate;

	MeshPartitionCollisionTransformerLocals::WarnIfDensityWeightChannelMissing(CollisionSimplificationSettings, InTransformerContext);

	// Currently using one collision surface per preview mesh
	const int32 TaskNumber = InTransformerContext.TransformerUnits.Num();

	TArray<FBuildEntry> BuildEntries;
	TArray<UE::Tasks::FTask> CollisionBuildTasks;
	BuildEntries.SetNum(TaskNumber);
	CollisionBuildTasks.SetNum(TaskNumber);

	for (int32 Index = 0; Index < TaskNumber; ++Index)
	{
		BuildEntries[Index].CollisionData = MakeShared<FMeshPartitionCollisionData>();
	}

	UE::DerivedData::FRequestOwner DDCRequestOwner(UE::DerivedData::EPriority::Normal);

	{
		// Every request appended to DDCRequestOwner must be issued while this barrier is alive, otherwise the owner
		// could consider itself complete in between two requests, eg. if the first request already came back before
		// we queued up the next one
		UE::DerivedData::FRequestBarrier RequestBarrier(DDCRequestOwner);
		for (int32 Index = 0; Index < TaskNumber; ++Index)
		{
			CollisionBuildTasks[Index] = StartCollisionDataBuild(InTransformerContext, DDCRequestOwner, Index, BuildEntries);
		}
	}

	// Runs on the game thread once every entry's build task has completed
	UE::Tasks::FTask FinalizeCollisions = UE::Tasks::Launch(TEXT("FCollisionTransformer::FinalizeCollisions"),
		[this, &InTransformerContext, &BuildEntries]()
		{
			FinalizeCollisionData(InTransformerContext, BuildEntries);
		},
		UE::Tasks::Prerequisites(CollisionBuildTasks),
		UE::Tasks::ETaskPriority::Normal,
		UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri
	);

	// Required to wait on the DDC request owner before blocking this worker thread on anything dependent on the
	// requests. If we were to block on a dependent task first while there are no other available workers, it could
	// create a deadlock situation where the DDC is unable to progress and task retraction cannot help us to move it
	// forward. When the transformer pipeline is made non-blocking, we can also lift this block as well.
	DDCRequestOwner.Wait();
	FinalizeCollisions.Wait();

	return true;
}

void FCollisionTransformer::GatherDependencies(MeshPartition::IDependencyInterface& InDependencies) const
{
	CollisionSimplificationSettings.GatherDependencies(InDependencies);
	InDependencies += CollisionProfile.Name;
	InDependencies += bCanEverAffectNavigation;
	InDependencies += bShouldSkipDirtyNavOnAddOrRemove;
	InDependencies += bFastCook;
	InDependencies += bDisableActiveEdgePrecompute;
}

Collision::FMeshToCollisionSettings FCollisionTransformer::MakeCollisionSettings(const MeshPartition::FTransformerUnit& InTransformerUnit) const
{
	Collision::FMeshToCollisionSettings Settings;

	Settings.SimplificationSettings = CollisionSimplificationSettings;
	Settings.bFastCook = bFastCook; //todo(luc.eygasier): should we take into account preview vs compiled sections? (true also for disable active edge precompute)
	Settings.bDisableActiveEdgePrecompute = bDisableActiveEdgePrecompute;
	Settings.PhysicalMaterialChannels = PhysicalMaterialChannels;
	Settings.DefaultPhysicalMaterial = DefaultPhysicalMaterial;
	Settings.LocalToWorld = MeshPartitionCollisionTransformerLocals::GetSectionLocalToWorld(MeshPartition::GetSectionChecked(InTransformerUnit));

	return Settings;
}

UE::Tasks::FTask FCollisionTransformer::StartCollisionDataBuild(const MeshPartition::FTransformerContext& InTransformerContext, UE::DerivedData::FRequestOwner& InDDCRequestOwner, const int32 InEntryIndex, TArray<CollisionTransformerPrivate::FBuildEntry>& InOutBuildEntries) const
{
	using namespace CollisionTransformerPrivate;

	if (InTransformerContext.bWasCancelled)
	{
		return {};
	}

	if (!ensure(InEntryIndex < InTransformerContext.TransformerUnits.Num()))
	{
		return {};
	}
	if (!ensure(InEntryIndex < InOutBuildEntries.Num()))
	{
		return {};
	}

	const MeshPartition::FTransformerUnit& TransformerUnit = InTransformerContext.TransformerUnits[InEntryIndex];

	if (!ensureMsgf(TransformerUnit.MeshData != nullptr, TEXT("Cannot get MeshData")))
	{
		return {};
	}

	FBuildEntry& BuildEntry = InOutBuildEntries[InEntryIndex];

	Collision::FMeshToCollisionSettings Settings = MakeCollisionSettings(TransformerUnit);

	// An empty section produces empty collision, which is cheaper to regenerate than to round trip through the cache.
	const bool bIsNotEmpty = TransformerUnit.MeshData->TriangleCount() > 0;

	const bool bAllowDDCRead = bIsNotEmpty && IsMeshPartitionDerivedDataReadEnabled();
	const bool bAllowDDCWrite = bIsNotEmpty && IsMeshPartitionDerivedDataWriteEnabled();

	const FBlake3Hash BuildKey = (bAllowDDCRead || bAllowDDCWrite) ? ComputeCollisionBuildKey(Settings, *TransformerUnit.MeshData) : FBlake3Hash();

	if (!bAllowDDCRead)
	{
		return UE::Tasks::Launch(TEXT("FCollisionTransformer::BuildCollisionData"),
			[this, &InTransformerContext, &TransformerUnit, &BuildEntry, Settings = MoveTemp(Settings), BuildKey, bAllowDDCWrite]()
			{
				BuildCollisionData(InTransformerContext, TransformerUnit, Settings, BuildKey, bAllowDDCWrite, BuildEntry);
			});
	}

	return RequestDerivedDataPayload(GetCollisionDataChannel(), BuildKey, InDDCRequestOwner,
		[this, &InTransformerContext, &TransformerUnit, &BuildEntry, Settings = MoveTemp(Settings), BuildKey, bAllowDDCWrite](FSharedBuffer&& InPayload)
		{
			if (!InPayload.IsNull())
			{
				BuildEntry.DDCPayload.Emplace(MoveTemp(InPayload));
			}

			BuildCollisionData(InTransformerContext, TransformerUnit, Settings, BuildKey, bAllowDDCWrite, BuildEntry);
		});
}

void FCollisionTransformer::BuildCollisionData(const MeshPartition::FTransformerContext& InTransformerContext, const MeshPartition::FTransformerUnit& InTransformerUnit, const Collision::FMeshToCollisionSettings& InSettings, const FBlake3Hash& InBuildKey, const bool bInAllowDDCWrite, CollisionTransformerPrivate::FBuildEntry& InOutBuildEntry) const
{
	using namespace CollisionTransformerPrivate;

	if (InTransformerContext.bWasCancelled)
	{
		return;
	}

	bool bLoadedFromDDC = false;
	if (InOutBuildEntry.DDCPayload.IsSet())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::Collision::SerializeFromDDC);

		const FSharedBuffer Payload = MoveTemp(InOutBuildEntry.DDCPayload.GetValue());

		FMemoryReaderView Reader(Payload.GetView(), true);
		Reader.SetCustomVersions(GetCollisionPayloadCustomVersions());

		FMeshPartitionCollisionData& CollisionData = *InOutBuildEntry.CollisionData;
		CollisionData.Mesh.Emplace();
		SerializeCollisionPayload(Reader, *CollisionData.Mesh, InOutBuildEntry.PendingPhysicalMaterialPaths);

		if (!Reader.IsError())
		{
			bLoadedFromDDC = true;
		}
		else
		{
			UE_LOGF(LogMegaMeshEditor, Warning, "Failed to deserialize cached collision data %ls; rebuilding.", *LexToString(InBuildKey));
			CollisionData.Mesh.Reset();
			InOutBuildEntry.PendingPhysicalMaterialPaths.Reset();
			InOutBuildEntry.DDCPayload.Reset();
		}
	}

	if (!bLoadedFromDDC)
	{
		Collision::ConvertMeshToCollisionData(*InTransformerUnit.MeshData, *InOutBuildEntry.CollisionData, InSettings);

		if (bInAllowDDCWrite && !InTransformerContext.bWasCancelled && InOutBuildEntry.CollisionData->Mesh.IsSet())
		{
			SaveBuiltCollisionToDDC(InBuildKey, *InOutBuildEntry.CollisionData);
		}
	}
}

void FCollisionTransformer::FinalizeCollisionData(const MeshPartition::FTransformerContext& InTransformerContext, TArray<CollisionTransformerPrivate::FBuildEntry>& InOutBuildEntries) const
{
	using namespace CollisionTransformerPrivate;

	check(IsInGameThread());
	check(InOutBuildEntries.Num() == InTransformerContext.TransformerUnits.Num());

	if (InTransformerContext.bWasCancelled)
	{
		return;
	}

	for (int32 Index = 0; Index < InTransformerContext.TransformerUnits.Num(); ++Index)
	{
		const MeshPartition::FTransformerUnit& TransformerUnit = InTransformerContext.TransformerUnits[Index];

		AActor* Section = MeshPartition::GetSectionChecked(TransformerUnit);

		if (Section == nullptr)
		{
			continue;
		}

		FBuildEntry& BuildEntry = InOutBuildEntries[Index];

		// If the entry comes from ddc, we have to resolve the physical materials since we'll only have the paths.
		if (BuildEntry.DDCPayload.IsSet())
		{
			BuildEntry.CollisionData->PhysicalMaterials = ResolvePhysicalMaterials(BuildEntry.PendingPhysicalMaterialPaths);
		}

		Section->Modify(true);

		MeshPartition::UMeshPartitionCollisionComponent* CollisionComponent = NewObject<MeshPartition::UMeshPartitionCollisionComponent>(Section, MakeUniqueObjectName(Section, MeshPartition::UMeshPartitionCollisionComponent::StaticClass(), TEXT("CollisionComponent")));
		CollisionComponent->OnComponentCreated();

		CollisionComponent->SetCollisionData(BuildEntry.CollisionData, CollisionProfile.Name);
		CollisionComponent->SetupAttachment(Section->GetRootComponent());
		CollisionComponent->SetMobility(EComponentMobility::Static);
		CollisionComponent->SetCollisionProfileName(CollisionProfile.Name);
		CollisionComponent->SetCanEverAffectNavigation(bCanEverAffectNavigation);
		CollisionComponent->SetShouldSkipDirtyNavOnAddOrRemove(bShouldSkipDirtyNavOnAddOrRemove);

		if (MeshPartition::APreviewSection* PreviewSection = Cast<MeshPartition::APreviewSection>(Section))
		{
			PreviewSection->AddCollisionComponent(CollisionComponent);
		}
		else if (MeshPartition::ACompiledSection* CompiledSection = Cast<MeshPartition::ACompiledSection>(Section))
		{
			constexpr bool bAllowAsyncBuild = false;
			CollisionComponent->RebuildIfNeeded(bAllowAsyncBuild);

			CompiledSection->AddCollisionComponent(CollisionComponent);
		}
		else
		{
			ensureMsgf(false, TEXT("This should never happen. Transformers should only be applied on Preview or Compiled sections at the moment."));
		}
	}
}


} // namespace UE::MeshPartition
