// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionJointOptimizedLatticeTransformer.h"

#include "MaterialCache/MaterialCache.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionDerivedDataUtils.h"
#include "MeshPartitionEditorModule.h"
#include "MeshPartitionHashUtils.h"
#include "MeshPartitionPreviewSection.h"
#include "RenderCooker/MaterialCacheFieldBake.h"

#include "Engine/CollisionProfile.h"
#include "HAL/IConsoleManager.h"
#include "Hash/Blake3.h"
#include "Serialization/LargeMemoryWriter.h"
#include "Serialization/MemoryReader.h"

namespace UE::MeshPartition
{
	extern TAutoConsoleVariable<int32> CVarMeshPartition_PreviewSectionUVQuality;
}

static constexpr int32 GPreviewUVQualityPreview = 1;

struct UE::MeshPartition::JointOptimizedLatticeTransformerPrivate::FBuildEntry
{
	/** Mesh carrying the lattice UVs */
	TSharedPtr<const FMeshData> Mesh;

	/** Field baked beside the mesh */
	TSharedPtr<const FMaterialCacheFieldBakedData> Field;

	/** Channel textures rasterized in the lattice UV space */
	TOptional<FSectionChannels> Channels;
};

static const UE::MeshPartition::FDerivedDataChannel& GetLatticeDataChannel()
{
	static const UE::MeshPartition::FDerivedDataChannel Channel{
		UE::DerivedData::FCacheBucket(TEXT("MeshPartitionJointOptimizedLatticeTransformer")),
		UE::DerivedData::FValueId::FromName("BuiltMeshPartitionJointOptimizedLatticeData"),
		UE::FSharedString(TEXT("MeshPartitionJointOptimizedLatticeTransformer")) };

	return Channel;
}

static FBlake3Hash ComputeLatticeBuildKey(const UE::MeshPartition::FChannelCollectionUVLayoutOptions& InOptions, const UE::MeshPartition::FMeshData& InMeshData)
{
	using namespace UE::MeshPartition;

	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::JointOptimizedLattice::ComputeLatticeBuildKey);

	FBlake3 Hasher;

	static const FGuid LatticeBuildVersionKey(TEXT("5c1f7a2e-9d44-4b0b-a6e3-2f8d1c7b9e05"));
	AppendHashPODType(Hasher, LatticeBuildVersionKey);
	AppendHashPODType(Hasher, FMeshData::GetVersionKey());
	AppendHashPODType(Hasher, FMaterialCacheFieldBakedData::GetVersionKey());

	AppendHash(Hasher, InOptions);

	AppendHash(Hasher, InMeshData);

	return Hasher.Finalize();
}

static void SaveLatticeToDDC(const FBlake3Hash& InBuildKey, const UE::MeshPartition::FMeshData& InMeshData, const FMaterialCacheFieldBakedData* InField)
{
	using namespace UE::MeshPartition;

	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::JointOptimizedLattice::SaveLatticeToDDC);

	FLargeMemoryWriter Ar(0, true);

	// Const casts are safe here because we are using a writer archive
	const_cast<FMeshData&>(InMeshData).Serialize(Ar);

	bool bHasField = InField != nullptr;
	Ar << bHasField;
	if (bHasField)
	{
		const_cast<FMaterialCacheFieldBakedData*>(InField)->Serialize(Ar);
	}

	SaveDerivedDataPayload(GetLatticeDataChannel(), InBuildKey, MakeMemoryView(Ar.GetData(), Ar.TotalSize()));
}

static bool LoadLatticeFromDDC(const FBlake3Hash& InBuildKey, UE::MeshPartition::JointOptimizedLatticeTransformerPrivate::FBuildEntry& OutBuildEntry)
{
	using namespace UE::MeshPartition;

	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::JointOptimizedLattice::LoadLatticeFromDDC);

	const TOptional<FSharedBuffer> Payload = TryGetDerivedDataPayload(GetLatticeDataChannel(), InBuildKey);
	if (!Payload.IsSet())
	{
		return false;
	}

	FMemoryReaderView Reader(Payload->GetView(), true);

	TSharedRef<FMeshData> Mesh = MakeShared<FMeshData>();
	Mesh->Serialize(Reader);

	bool bHasField = false;
	Reader << bHasField;
	if (bHasField)
	{
		TSharedRef<FMaterialCacheFieldBakedData> Field = MakeShared<FMaterialCacheFieldBakedData>();
		Field->Serialize(Reader);
		OutBuildEntry.Field = Field;
	}

	if (Reader.IsError())
	{
		UE_LOGF(LogMegaMeshEditor, Warning, "Failed to deserialize cached joint optimized lattice %ls; rebuilding.", *LexToString(InBuildKey));
		OutBuildEntry.Field.Reset();
		return false;
	}

	OutBuildEntry.Mesh = Mesh;

	return true;
}

static void ApplyToPreviewSection(UE::MeshPartition::APreviewSection& InSection, const UE::MeshPartition::JointOptimizedLatticeTransformerPrivate::FBuildEntry& InBuildEntry, UMaterialCacheField* InField, const float InMaterialCacheTexelSize)
{
	using namespace UE::MeshPartition;

	InSection.SetMaterialCacheField(InField);
	InSection.SetPreviewMesh(InBuildEntry.Mesh.ToSharedRef(), UCollisionProfile::BlockAll_ProfileName, false);

	if (!InBuildEntry.Channels.IsSet())
	{
		return;
	}

	const FSectionChannels& Channels = InBuildEntry.Channels.GetValue();
	InSection.SetChannelTexture(Channels.Texture.Get());
	InSection.SetChannelData(Channels.Table, Channels.TexcoordMetrics);

	if (Channels.Mesh.IsSet())
	{
		InSection.SetChannelGenerationMesh(Channels.Mesh.GetValue());
	}

	if (Channels.Domain.AreaUV > 0)
	{
		const double WorldAreaPerUVArea = Channels.Domain.Area3D / Channels.Domain.AreaUV;

		InSection.SetMaterialCacheResolution(GetMaterialCacheTileCount(WorldAreaPerUVArea, InMaterialCacheTexelSize), static_cast<float>(FMath::Sqrt(WorldAreaPerUVArea)));
		InSection.RecreateMaterialCacheTextures();
	}
}

static void ApplyToCompiledSection(UE::MeshPartition::ACompiledSection& InSection, const UE::MeshPartition::JointOptimizedLatticeTransformerPrivate::FBuildEntry& InBuildEntry, UMaterialCacheField* InField, const UE::MeshPartition::FChannelMap& InChannelMap, const float InMaterialCacheTexelSize)
{
	using namespace UE::MeshPartition;

	InSection.SetMaterialCacheField(InField);

	// The channel texture is built for this section alone, so it is always safe to outer it there
	if (InBuildEntry.Channels.IsSet())
	{
		ApplyChannels(&InSection, InBuildEntry.Channels.GetValue(), InChannelMap, InMaterialCacheTexelSize, true);
	}
}

void UE::MeshPartition::FJointOptimizedLatticeTransformer::Initialize(const MeshPartition::UMeshPartitionDefinition* InDefinition, const MeshPartition::FCommonBuildVariant& InVariant, const MeshPartition::ETransformerMode InMode)
{
	if (!ensure(InDefinition != nullptr))
	{
		return;
	}

	LayoutOptions = FChannelCollectionUVLayoutOptions::GetFromDefinition(InDefinition);
	PreviewQuality = (CVarMeshPartition_PreviewSectionUVQuality.GetValueOnGameThread() == GPreviewUVQualityPreview) ? EChannelUVUnwrapQuality::Preview : EChannelUVUnwrapQuality::Full;
	ChannelMap = InDefinition->GetChannelMap();
	ChannelTextureGroup = InDefinition->GetChannelTextureGroup();
	ChannelMaxSupersampleResolution = InDefinition->GetChannelMaxSupersampleResolution();
	bChannelSeamErasure = InDefinition->GetChannelSeamErasure();
	MaterialCacheTexelSize = InDefinition->GetMaterialCacheTexelSize();
	bBuildChannelResources = InVariant.bBuildChannelResources;

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	bDefinitionUsesLattice = (LayoutOptions.UVLayoutMethod == EChannelCollectionUVLayoutMethod::VolumeEncoded) && LayoutOptions.Volumetric.bJointOptimizedLattice;
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
}

UE::Tasks::FTask UE::MeshPartition::FJointOptimizedLatticeTransformer::Launch(MeshPartition::FTransformerContext& InTransformerContext) const
{
	using namespace JointOptimizedLatticeTransformerPrivate;

	// Nothing to refine?
	if (!bDefinitionUsesLattice)
	{
		return {};
	}

	const int32 UnitCount = InTransformerContext.TransformerUnits.Num();

	// Outlives this call, the tasks own it
	TSharedRef<TArray<FBuildEntry>> BuildEntries = MakeShared<TArray<FBuildEntry>>();
	BuildEntries->SetNum(UnitCount);

	TArray<UE::Tasks::FTask> BuildTasks;
	BuildTasks.Reserve(UnitCount);

	for (int32 UnitIndex = 0; UnitIndex < UnitCount; ++UnitIndex)
	{
		BuildTasks.Add(UE::Tasks::Launch(TEXT("FJointOptimizedLatticeTransformer::BuildUnit"),
			[this, &InTransformerContext, UnitIndex, BuildEntries]()
			{
				BuildUnit(InTransformerContext, UnitIndex, (*BuildEntries)[UnitIndex]);
			}));
	}

	// Swaps the unit meshes before the pipeline releases the next transformer
	return UE::Tasks::Launch(TEXT("FJointOptimizedLatticeTransformer::ApplyUnits"),
		[this, &InTransformerContext, BuildEntries]()
		{
			ApplyUnits(InTransformerContext, *BuildEntries);
		},
		UE::Tasks::Prerequisites(BuildTasks),
		UE::Tasks::ETaskPriority::Normal,
		UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri);
}

void UE::MeshPartition::FJointOptimizedLatticeTransformer::BuildUnit(const MeshPartition::FTransformerContext& InTransformerContext, const int32 InUnitIndex, JointOptimizedLatticeTransformerPrivate::FBuildEntry& InOutBuildEntry) const
{
	using namespace JointOptimizedLatticeTransformerPrivate;

	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::FJointOptimizedLatticeTransformer::BuildUnit);

	if (InTransformerContext.bWasCancelled)
	{
		return;
	}

	const MeshPartition::FTransformerUnit& TransformerUnit = InTransformerContext.TransformerUnits[InUnitIndex];

	if (!ensureMsgf(TransformerUnit.MeshData != nullptr, TEXT("Cannot get MeshData")) || (TransformerUnit.MeshData->TriangleCount() == 0))
	{
		return;
	}

	// Compiled sections are saved to disk, so their channel texels are read back and their unwrap is full quality
	const bool bIsPreviewSection = TransformerUnit.Section.Get() && TransformerUnit.Section->IsA<MeshPartition::APreviewSection>();

	FChannelCollectionUVLayoutOptions Options = LayoutOptions;
	Options.UVQuality = bIsPreviewSection ? PreviewQuality : EChannelUVUnwrapQuality::Full;

	const bool bAllowDDCRead = IsMeshPartitionDerivedDataReadEnabled();
	const bool bAllowDDCWrite = IsMeshPartitionDerivedDataWriteEnabled();
	const FBlake3Hash BuildKey = (bAllowDDCRead || bAllowDDCWrite) ? ComputeLatticeBuildKey(Options, *TransformerUnit.MeshData) : FBlake3Hash();

	const bool bLoadedFromDDC = bAllowDDCRead && LoadLatticeFromDDC(BuildKey, InOutBuildEntry);

	if (!bLoadedFromDDC)
	{
		TSharedRef<FMeshData> Mesh = MakeShared<FMeshData>();
		Mesh->Copy(*TransformerUnit.MeshData);

		FChannelTextureRenderer::CreateSectionUVLayout(*Mesh, Options, FTransform::Identity, &InOutBuildEntry.Field, true);
		InOutBuildEntry.Mesh = Mesh;

		if (bAllowDDCWrite && !InTransformerContext.bWasCancelled)
		{
			SaveLatticeToDDC(BuildKey, *Mesh, InOutBuildEntry.Field.Get());
		}
	}

	// Without a field the solve fell back to the projection the section already carries
	if (!InOutBuildEntry.Field.IsValid())
	{
		InOutBuildEntry.Mesh.Reset();
		return;
	}

	if (bBuildChannelResources && !InTransformerContext.bWasCancelled)
	{
		UObject* const Owner = nullptr;
		UE::Tasks::TTask<FSectionChannels> RenderChannels = FChannelTextureRenderer::BuildTextureForSection(*InOutBuildEntry.Mesh, Owner, !bIsPreviewSection, ChannelMap, LayoutOptions.TexelSize, ChannelTextureGroup, ChannelMaxSupersampleResolution, bChannelSeamErasure);
		InOutBuildEntry.Channels = MoveTemp(RenderChannels.GetResult());
	}
}

void UE::MeshPartition::FJointOptimizedLatticeTransformer::ApplyUnits(MeshPartition::FTransformerContext& InTransformerContext, TArray<JointOptimizedLatticeTransformerPrivate::FBuildEntry>& InOutBuildEntries) const
{
	using namespace JointOptimizedLatticeTransformerPrivate;

	check(IsInGameThread());
	check(InOutBuildEntries.Num() == InTransformerContext.TransformerUnits.Num());

	if (InTransformerContext.bWasCancelled)
	{
		return;
	}

	for (int32 UnitIndex = 0; UnitIndex < InTransformerContext.TransformerUnits.Num(); ++UnitIndex)
	{
		MeshPartition::FTransformerUnit& TransformerUnit = InTransformerContext.TransformerUnits[UnitIndex];
		const FBuildEntry& BuildEntry = InOutBuildEntries[UnitIndex];

		if (!BuildEntry.Mesh.IsValid())
		{
			continue;
		}

		AActor* Section = MeshPartition::ResolveSection(TransformerUnit);

		if (Section == nullptr)
		{
			continue;
		}

		UMaterialCacheField* Field = NewObject<UMaterialCacheField>(Section);
		SetMaterialCacheFieldFromBake(*Field, *BuildEntry.Field);

		if (MeshPartition::APreviewSection* PreviewSection = Cast<MeshPartition::APreviewSection>(Section))
		{
			ApplyToPreviewSection(*PreviewSection, BuildEntry, Field, MaterialCacheTexelSize);
		}
		else if (MeshPartition::ACompiledSection* CompiledSection = Cast<MeshPartition::ACompiledSection>(Section))
		{
			ApplyToCompiledSection(*CompiledSection, BuildEntry, Field, ChannelMap, MaterialCacheTexelSize);
		}
		else
		{
			ensureMsgf(false, TEXT("This should never happen. Transformers should only be applied on Preview or Compiled sections at the moment."));
			continue;
		}

		TransformerUnit.MeshData = BuildEntry.Mesh;
	}
}
