// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compute/DataInterfaces/Elements/PCGMeshSpawnerDataInterface.h"

#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGModule.h"
#include "PCGParamData.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/BuiltInKernels/PCGMeshSpawnerAnalysisKernel.h"
#include "Compute/Data/PCGProxyForGPUData.h"
#include "Compute/Data/PCGRawBufferData.h"
#include "Compute/Packing/PCGMeshSpawnerPacking.h"
#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryISKMC.h"
#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryPISMC.h"
#include "Elements/PCGMeshSpawnerKernel.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "MeshSelectors/PCGMeshDescriptorOverrides.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshMaterialOverrideHelper.h"
#include "MeshSelectors/PCGMeshSelectorByAttributeStruct.h"
#include "MeshSelectors/PCGMeshSelectorPrimitiveDataStruct.h"
#include "MeshSelectors/PCGMeshSelectorSimpleStruct.h"
#include "MeshSelectors/PCGMeshSelectorWeightedStruct.h"

#include "SceneDefinitions.h"
#include "SkinnedMeshSceneProxyDesc.h"
#include "Animation/TransformProviderData.h"
#include "Engine/AssetManager.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "EngineDefines.h"
#include "Engine/World.h"
#include "UObject/Class.h"
#include "UObject/UObjectBaseUtility.h"
#include "Materials/MaterialInterface.h"
#include "Rendering/SkeletalMeshRenderData.h"
#if UE_ENABLE_DEBUG_DRAWING
#include "DrawDebugHelpers.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSpawnerDataInterface)

#define LOCTEXT_NAMESPACE "PCGMeshSpawnerDataInterface"

namespace PCGMeshSpawnerDataInterface
{
	static bool IsMeshReadyForSpawning(const FPCGMeshDescriptorWrapperBase& InWrapper)
	{
		const UObject* Mesh = InWrapper.GetMesh().Get();
		if (const UStaticMesh* StaticMesh = Cast<UStaticMesh>(Mesh))
		{
			if (StaticMesh->IsCompiling())
			{
				return false;
			}
		}
		else if (const USkinnedAsset* SkinnedAsset = Cast<USkinnedAsset>(Mesh))
		{
			if (SkinnedAsset->IsCompiling())
			{
				return false;
			}
		}
		else
		{
			return false;
		}

		const UTransformProviderData* TransformProvider = InWrapper.GetTransformProvider().Get();
		return !TransformProvider || !TransformProvider->IsCompiling();
	}

	static const FText CouldNotLoadMeshFormat = LOCTEXT("CouldNotLoadMesh", "Could not load mesh from path '{0}'.");
	static const FText TooManyPrimitivesFormat = LOCTEXT("TooManyPrimitives", "Attempted to emit too many primitive components, terminated after creating '{0}'.");
	static const FText NoMeshEntriesFormat = LOCTEXT("NoMeshEntries", "No mesh entries provided in mesh selector.");
	static const FText NoTemplateDescriptorFormat = LOCTEXT("NoTemplateDescriptor", "The mesh selector has no template descriptor set.");
	static const FText UnsupportedSkinnedMeshLODFormat = LOCTEXT("UnsupportedSkinnedMeshLOD", "Skinned mesh '{0}' cannot use GPU LOD selection because Nanite skinning is unavailable and its LODs have no unified bone map. Enable 'Optimize for Instancing' in the skeletal mesh build settings.");

	/** One mesh a statically known selector can spawn, and its relative likelihood of being picked. */
	struct FWeightedPrimitive
	{
		/** Descriptor the primitive is built from. */
		TInstancedStruct<FPCGMeshDescriptorWrapperBase> DescriptorWrapper;

		/** Relative likelihood of the mesh being picked. */
		int32 Weight = 1;
	};

	/** Collects the meshes InMeshSelector can spawn along with their weights, and returns whether that set is known without looking at the input data. */
	static bool GatherWeightedPrimitives(const TInstancedStruct<FPCGMeshSelectorStructBase>& InMeshSelector, TArray<FWeightedPrimitive>& OutWeightedPrimitives)
	{
		if (const FPCGMeshSelectorWeightedStruct* SelectorWeighted = InMeshSelector.GetPtr<FPCGMeshSelectorWeightedStruct>())
		{
			OutWeightedPrimitives.Reserve(SelectorWeighted->MeshEntries.Num());

			for (const FPCGMeshSelectorWeightedStructEntry& Entry : SelectorWeighted->MeshEntries)
			{
				// Entries that cannot spawn are kept so that they still take their share of the weight, as they do on the CPU.
				FWeightedPrimitive& WeightedPrimitive = OutWeightedPrimitives.Emplace_GetRef();
				WeightedPrimitive.DescriptorWrapper = Entry.Descriptor;
				WeightedPrimitive.Weight = Entry.Weight;
			}

			return true;
		}

		if (const FPCGMeshSelectorSimpleStruct* SelectorSimple = InMeshSelector.GetPtr<FPCGMeshSelectorSimpleStruct>())
		{
			TConstArrayView<FSoftObjectPath> MeshesView = SelectorSimple->Meshes;
			FSoftObjectPath TemplateMesh;
			if (MeshesView.IsEmpty())
			{
				const FPCGMeshDescriptorWrapperBase* TemplateDescriptorPtr = SelectorSimple->TemplateDescriptor.GetPtr<FPCGMeshDescriptorWrapperBase>();
				if (!TemplateDescriptorPtr)
				{
					UE_LOGF(LogPCG, Verbose, "Mesh selector has no descriptor");
					return true;
				}

				TemplateMesh = TemplateDescriptorPtr->GetMeshPath();
				MeshesView = MakeConstArrayView(&TemplateMesh, 1);
			}

			OutWeightedPrimitives.Reserve(MeshesView.Num());

			// Every mesh spawns from the same template descriptor, differing only in which mesh it points at.
			for (const FSoftObjectPath& MeshPath : MeshesView)
			{
				FWeightedPrimitive& WeightedPrimitive = OutWeightedPrimitives.Emplace_GetRef();
				WeightedPrimitive.DescriptorWrapper = SelectorSimple->TemplateDescriptor;

				if (FPCGMeshDescriptorWrapperBase* Wrapper = WeightedPrimitive.DescriptorWrapper.GetMutablePtr<FPCGMeshDescriptorWrapperBase>())
				{
					Wrapper->SetMeshPath(MeshPath);
				}
			}

			return true;
		}

		return false;
	}

	static TAutoConsoleVariable<bool> CVarCreatePrimitivesComponentless(
		TEXT("pcg.RuntimeGeneration.ISM.ComponentlessPrimitives"),
		false,
		TEXT("Uses a component-less path for creating primitives."));

#if UE_ENABLE_DEBUG_DRAWING
	static TAutoConsoleVariable<bool> CVarCullingCellBoundsDebugDraw(
		TEXT("pcg.RuntimeGeneration.ISM.CullingCellBoundsDebugDraw"),
		false,
		TEXT("When true, draws red debug boxes for per-culling-cell world bounds read back from GPU analysis."));
#endif
}

UComputeDataProvider* UPCGMeshSpawnerDataInterface::CreateDataProvider() const
{
	return NewObject<UPCGMeshSpawnerDataProvider>();
}

void UPCGMeshSpawnerDataProvider::Initialize(const UComputeDataInterface* InDataInterface, UObject* InBinding, uint64 InInputMask, uint64 InOutputMask)
{
	Super::Initialize(InDataInterface, InBinding, InInputMask, InOutputMask);

	const UPCGMeshSpawnerSettingsBase* Settings = CastChecked<UPCGMeshSpawnerSettingsBase>(GetProducerKernel()->GetSettings());
	bSpawningByAttribute = !!Settings->MeshSelector.GetPtr<FPCGMeshSelectorByAttributeStruct>();
	bSpawningByPrimitiveData = !!Settings->MeshSelector.GetPtr<FPCGMeshSelectorPrimitiveDataStruct>();

	UPCGDataBinding* Binding = CastChecked<UPCGDataBinding>(InBinding);

	NumCullingCells = Binding->GetMaxNumCullingCells(Settings->GetCullingCellSize());
	CullingCellExtent = static_cast<float>(Settings->GetCullingCellSize());

	NumCullingCellsTotal = NumCullingCells.X * NumCullingCells.Y * NumCullingCells.Z;

	BoundsMin = FVector3f(Binding->GetExecutionSource()->GetExecutionState().GetBounds().Min);
}

bool UPCGMeshSpawnerDataProvider::ReadbackMeshSelectionData(UPCGDataBinding* InBinding)
{
	if (!bSpawningByAttribute && !bSpawningByPrimitiveData)
	{
		// Only by-attribute and primitive data table selection need to do readbacks.
		return true;
	}

	if (AnalysisDataIndex == INDEX_NONE)
	{
		AnalysisDataIndex = GetProducerKernel() ? InBinding->GetFirstInputDataIndex(GetProducerKernel(), PCGMeshSpawnerKernelConstants::InstanceCountsPinLabel) : INDEX_NONE;
	}

	if (AnalysisDataIndex == INDEX_NONE)
	{
		return true;
	}

	// Keep the proxy so numeric primitive IDs can be remapped after readback.
	const UPCGData* CPUData = nullptr;
	return PCGComputeHelpers::GetCPUData(InBinding, InBinding->GetInputDataCollection().TaggedData[AnalysisDataIndex].Data, CPUData);
}

bool UPCGMeshSpawnerDataProvider::ReadbackPrimitiveData(UPCGDataBinding* InBinding)
{
	if (!bSpawningByPrimitiveData)
	{
		return true;
	}

	if (PrimitiveDataIndex == INDEX_NONE)
	{
		PrimitiveDataIndex = GetProducerKernel() ? InBinding->GetFirstInputDataIndex(GetProducerKernel(), PCGMeshSpawnerKernelConstants::PrimitiveTablePinLabel) : INDEX_NONE;
	}

	return PrimitiveDataIndex == INDEX_NONE || InBinding->ReadbackInputDataToCPU(PrimitiveDataIndex);
}

bool UPCGMeshSpawnerDataProvider::ReadbackCullingCellMinMaxPositionData(UPCGDataBinding* InBinding)
{
	if (!bSpawningByAttribute && !bSpawningByPrimitiveData)
	{
		return true;
	}

	if (CullingCellMinMaxPositionDataIndex == INDEX_NONE)
	{
		CullingCellMinMaxPositionDataIndex = GetProducerKernel() ? InBinding->GetFirstInputDataIndex(GetProducerKernel(), PCGMeshSpawnerKernelConstants::CullingCellMinMaxPositionsPinLabel) : INDEX_NONE;
	}

	return CullingCellMinMaxPositionDataIndex == INDEX_NONE || InBinding->ReadbackInputDataToCPU(CullingCellMinMaxPositionDataIndex);
}

bool UPCGMeshSpawnerDataProvider::PerformPreExecuteReadbacks_GameThread(UPCGDataBinding* InBinding)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMeshSpawnerDataProvider::PerformPreExecuteReadbacks_GameThread);
	check(InBinding);

	if (!Super::PerformPreExecuteReadbacks_GameThread(InBinding))
	{
		return false;
	}

	const bool bAnalysisDataReadBack = ReadbackMeshSelectionData(InBinding);
	const bool bPrimitiveDataReadBack = ReadbackPrimitiveData(InBinding);
	const bool bCullingCellMinMaxPositionDataReadBack = ReadbackCullingCellMinMaxPositionData(InBinding);

	if (!bAnalysisDataReadBack || !bPrimitiveDataReadBack || !bCullingCellMinMaxPositionDataReadBack)
	{
		return false;
	}

	const UPCGData* AnalysisInput = InBinding->GetInputDataCollection().TaggedData.IsValidIndex(AnalysisDataIndex) ? InBinding->GetInputDataCollection().TaggedData[AnalysisDataIndex].Data.Get() : nullptr;
	const UPCGData* AnalysisData = nullptr;
	if (!ensure(PCGComputeHelpers::GetCPUData(InBinding, AnalysisInput, AnalysisData)))
	{
		return false;
	}

	// The analysis kernel can run in a separate compute graph element (separate binding), so derive the storage mode from shared inputs and the slot count from the data.
	const UPCGMeshSpawnerSettingsBase* SpawnerSettings = GetProducerKernel() ? Cast<UPCGMeshSpawnerSettingsBase>(GetProducerKernel()->GetSettings()) : nullptr;
	const bool bHashedCells = SpawnerSettings && PCGComputeHelpers::ShouldUseHashedCullingCells(InBinding, SpawnerSettings->GetCullingCellSize());
	int32 NumOccupiedHashSlots = 0;
	int32 NumHashSlots = 0;

	if (const UPCGParamData* AnalysisResultsData = Cast<UPCGParamData>(AnalysisData))
	{
		const UPCGMetadata* AnalysisMetadata = AnalysisResultsData->ConstMetadata();
		check(AnalysisMetadata);

		const FPCGMetadataAttributeBase* AnalysisValueAttributeBase = AnalysisMetadata->GetConstAttribute(PCGAttributeAnalysisKernelConstants::ValueAttributeName);
		const FPCGMetadataAttributeBase* AnalysisCountAttributeBase = AnalysisMetadata->GetConstAttribute(PCGAttributeAnalysisKernelConstants::ValueCountAttributeName);
		const FPCGMetadataAttributeBase* AnalysisCellIdAttributeBase = AnalysisMetadata->GetConstAttribute(PCGMeshSpawnerAnalysisConstants::CellIdAttributeName);

		const bool bCellIdValid = AnalysisCellIdAttributeBase && AnalysisCellIdAttributeBase->GetTypeId() == PCG::Private::MetadataTypes<int32>::Id;

		if (AnalysisValueAttributeBase && AnalysisValueAttributeBase->GetTypeId() == PCG::Private::MetadataTypes<int32>::Id &&
			AnalysisCountAttributeBase && AnalysisCountAttributeBase->GetTypeId() == PCG::Private::MetadataTypes<int32>::Id &&
			(!bHashedCells || bCellIdValid))
		{
			const FPCGMetadataAttribute<int32>* ValueAttribute = static_cast<const FPCGMetadataAttribute<int32>*>(AnalysisValueAttributeBase);
			const FPCGMetadataAttribute<int32>* CountAttribute = static_cast<const FPCGMetadataAttribute<int32>*>(AnalysisCountAttributeBase);
			const FPCGMetadataAttribute<int32>* CellIdAttribute = bCellIdValid ? static_cast<const FPCGMetadataAttribute<int32>*>(AnalysisCellIdAttributeBase) : nullptr;

			const int32 NumElements = AnalysisMetadata->GetItemCountForChild();

			if (bHashedCells)
			{
				// Hashed cells: element index is the hash slot; only occupied slots have counts.
				NumHashSlots = NumElements;

				for (int64 MetadataKey = 0; MetadataKey < NumElements; ++MetadataKey)
				{
					const int32 InstanceCount = CountAttribute->GetValue(MetadataKey);
					if (InstanceCount <= 0)
					{
						continue;
					}

					const int32 PrimitiveId = ValueAttribute->GetValue(MetadataKey);
					const int32 CellId = CellIdAttribute->GetValue(MetadataKey);

					PrimitiveIdToInstanceRanges.FindOrAdd(PrimitiveId).Add(FPCGInstanceRange(InstanceCount, CellId, static_cast<int32>(MetadataKey)));
					++NumOccupiedHashSlots;
				}
			}
			else
			{
				int32 LastPrimitiveId = INDEX_NONE;
				uint32 CellId = 0;
				TArray<FPCGInstanceRange>* CurrentInstanceRanges = nullptr;

				// TODO: Range based get would scale better.
				for (int64 MetadataKey = 0; MetadataKey < NumElements; ++MetadataKey)
				{
					const int32 PrimitiveId = ValueAttribute->GetValue(MetadataKey);
					const int32 InstanceCount = CountAttribute->GetValue(MetadataKey);

					if (LastPrimitiveId != PrimitiveId)
					{
						// Reset cell ID if we encounter a new primitive.
						CellId = 0;

						// Cache pointer to avoid repeated map finds.
						CurrentInstanceRanges = &PrimitiveIdToInstanceRanges.FindOrAdd(PrimitiveId);
					}

					LastPrimitiveId = PrimitiveId;

					if (InstanceCount > 0)
					{
						CurrentInstanceRanges->Add(FPCGInstanceRange(InstanceCount, CellId));
					}

					++CellId;
				}
			}
		}
		else
		{
			UE_LOGF(LogPCG, Warning, "No analysis data received by static mesh spawner kernel, worst case instance allocations will be made.");

			return true;
		}
	}
	else if (const UPCGRawBufferData* RawAnalysisData = Cast<UPCGRawBufferData>(AnalysisData))
	{
		// Hardcoded data format - dense: (primitive ID, instance count) pairs; hashed: (primitive ID, cell id, instance count) triplets indexed by hash slot.
		// This path is not supported for by-attribute spawning, for which the primitive ID is the string key value, because
		// we can't currently remap string keys from upstream compute graph.
		const int32 NumUints = RawAnalysisData->GetNumUint32s();
		const uint32* RawData = RawAnalysisData->GetConstData().GetData();

		if (bHashedCells)
		{
			// Smaller than one triplet = the 2-uint null output emitted when the selector attribute is absent; parses as zero slots.
			ensure(NumUints < PCGMeshSpawnerAnalysisConstants::HashedCounterStride || (NumUints % PCGMeshSpawnerAnalysisConstants::HashedCounterStride) == 0);
			NumHashSlots = NumUints / PCGMeshSpawnerAnalysisConstants::HashedCounterStride;

			for (int32 Slot = 0; Slot < NumHashSlots; ++Slot)
			{
				const uint32* SlotData = RawData + Slot * PCGMeshSpawnerAnalysisConstants::HashedCounterStride;
				const uint32 InstanceCount = SlotData[2];
				if (InstanceCount == 0)
				{
					continue;
				}

				const int32 PrimitiveId = static_cast<int32>(SlotData[0]);
				const int32 CellId = static_cast<int32>(SlotData[1]);

				PrimitiveIdToInstanceRanges.FindOrAdd(PrimitiveId).Add(FPCGInstanceRange(InstanceCount, CellId, Slot));
				++NumOccupiedHashSlots;
			}
		}
		else
		{
			ensure((NumUints % 2) == 0);

			int32 LastPrimitiveId = INDEX_NONE;
			uint32 CellId = 0;
			TArray<FPCGInstanceRange>* CurrentInstanceRanges = nullptr;

			for (const uint32* It = RawData; It < RawData + NumUints; It += 2)
			{
				const int32 PrimitiveId = static_cast<int32>(It[0]);
				const uint32 InstanceCount = It[1];

				if (LastPrimitiveId != PrimitiveId)
				{
					// Reset cell ID if we encounter a new primitive.
					CellId = 0;

					// Cache pointer to avoid repeated map finds.
					CurrentInstanceRanges = &PrimitiveIdToInstanceRanges.FindOrAdd(PrimitiveId);
				}

				LastPrimitiveId = PrimitiveId;

				if (InstanceCount > 0)
				{
					CurrentInstanceRanges->Add(FPCGInstanceRange(InstanceCount, CellId));
				}

				++CellId;
			}
		}
	}

	if (bHashedCells)
	{
		CellHashTableSize = NumHashSlots;

		// Hash slot order is arbitrary and varies run to run; sort so component creation order stays deterministic like the dense scan.
		PrimitiveIdToInstanceRanges.KeySort(TLess<int32>());

		TSharedPtr<FPCGContextHandle> ContextHandle = InBinding->GetContextHandle().Pin();
		PCGComputeHelpers::ReportCellHashTableLoadFactor(ContextHandle ? ContextHandle->GetContext() : nullptr, SpawnerSettings, NumHashSlots, NumOccupiedHashSlots);
	}

	const UPCGData* CullingCellMinMaxPosData = InBinding->GetInputDataCollection().TaggedData.IsValidIndex(CullingCellMinMaxPositionDataIndex) ? InBinding->GetInputDataCollection().TaggedData[CullingCellMinMaxPositionDataIndex].Data.Get() : nullptr;

	if (const UPCGRawBufferData* CullingCellMinMaxPositionData = Cast<UPCGRawBufferData>(CullingCellMinMaxPosData))
	{
		TSharedPtr<FPCGContextHandle> ContextHandle = InBinding->GetContextHandle().Pin();
		FPCGContext* Context = ContextHandle ? ContextHandle->GetContext() : nullptr;

		// Data format: PositionStride uints per counter slot.
		// Dense layout: (BufferPrimitiveIndex * NumCullingCellsTotal + CullingCellIndex) * PositionStride + channel, BufferPrimitiveIndex = AttributeValue in the shader.
		// Hashed layout: StorageSlot * PositionStride + channel.
		const TArray<uint32>& CullingCellData = CullingCellMinMaxPositionData->GetConstData();
		const int32 Stride = PCGMeshSpawnerAnalysisConstants::PositionStride;

		if (ensure(CullingCellData.Num() % Stride == 0) && NumCullingCellsTotal > 0 && Context && Context->ExecutionSource.IsValid())
		{
			const FBox& ExecutionSourceBounds = Context->ExecutionSource->GetExecutionState().GetBounds();
			const double DomainExpandProportion = 0.5;
			const FBox ExpandedBounds = ExecutionSourceBounds.ExpandBy(DomainExpandProportion * ExecutionSourceBounds.GetSize());
			const FVector& ExpandedMin = ExpandedBounds.Min;
			const FVector& ExpandedMax = ExpandedBounds.Max;

			const int32 NumSlotsInBuffer = CullingCellData.Num() / Stride;
			const int32 NumPrimitivesInBuffer = bHashedCells ? 0 : NumSlotsInBuffer / NumCullingCellsTotal;

			if (NumSlotsInBuffer > 0)
			{
				auto AsFloat = [&CullingCellData](int32 Index) { return FGenericPlatformMath::AsFloat(CullingCellData[Index]); };

				for (TPair<int32, TArray<FPCGInstanceRange>>& PrimIdAndRanges : PrimitiveIdToInstanceRanges)
				{
					const int32 BufferPrimitiveIndex = PrimIdAndRanges.Key;
					TArray<FPCGInstanceRange>& InstanceRanges = PrimIdAndRanges.Value;

					if (InstanceRanges.IsEmpty() || (!bHashedCells && !ensure(BufferPrimitiveIndex >= 0 && BufferPrimitiveIndex < NumPrimitivesInBuffer)))
					{
						continue;
					}

					// Per-range world bounds, aligned 1:1 with InstanceRanges.
					TArray<FBox> CullingCellBounds;
					CullingCellBounds.SetNumUninitialized(InstanceRanges.Num());
					FBox PrimitiveBounds(EForceInit::ForceInit);

					for (int32 RangeIndex = 0; RangeIndex < InstanceRanges.Num(); ++RangeIndex)
					{
						FPCGInstanceRange& Range = InstanceRanges[RangeIndex];
						const int32 SlotIndex = bHashedCells ? Range.GetStorageSlot() : BufferPrimitiveIndex * NumCullingCellsTotal + Range.GetCellID();
						if (!ensure(SlotIndex >= 0 && SlotIndex < NumSlotsInBuffer) || (!bHashedCells && !ensure(Range.GetCellID() < NumCullingCellsTotal)))
						{
							CullingCellBounds[RangeIndex] = FBox(EForceInit::ForceInit);
							continue;
						}

						const int32 BaseIndex = Stride * SlotIndex;

						if (Range.GetNumInstances() > 0)
						{
							const float MinInstanceScale = FGenericPlatformMath::AsFloat(~CullingCellData[BaseIndex + 6]);
							const float MaxInstanceScale = AsFloat(BaseIndex + 7);
							if (!FMath::IsFinite(MinInstanceScale) || !FMath::IsFinite(MaxInstanceScale)
								|| MinInstanceScale < 0.0f || MinInstanceScale > MaxInstanceScale)
							{
								// Limit diagnostics across game-thread readbacks without suppressing the setter's ensure.
								static int32 NumInvalidScaleRangeReports = 0;
								constexpr int32 MaxInvalidScaleRangeReports = 8;
								if (NumInvalidScaleRangeReports < MaxInvalidScaleRangeReports)
								{
									++NumInvalidScaleRangeReports;
									UE_LOGF(LogPCG, Warning,
										"Invalid GPU instance scale range [%d/%d]: Min=%.9g Max=%.9g Graph='%ls' Settings='%ls' Analysis='%ls' BoundsData='%ls'.",
										NumInvalidScaleRangeReports, MaxInvalidScaleRangeReports, MinInstanceScale, MaxInstanceScale,
										*GetPathNameSafe(InBinding->GetComputeGraph()), *GetPathNameSafe(SpawnerSettings),
										*GetPathNameSafe(AnalysisData), *GetPathNameSafe(CullingCellMinMaxPositionData));
									UE_LOGF(LogPCG, Warning,
										"Invalid GPU instance scale range layout: Hashed=%d ByAttribute=%d ByPrimitiveData=%d Primitive=%d Range=%d Cell=%d StorageSlot=%d Slot=%d Instances=%u BaseIndex=%d Stride=%d BufferUints=%d BufferSlots=%d HashSlots=%d OccupiedHashSlots=%d Grid=(%d,%d,%d) CellExtent=%.9g.",
										static_cast<int32>(bHashedCells), static_cast<int32>(bSpawningByAttribute), static_cast<int32>(bSpawningByPrimitiveData),
										BufferPrimitiveIndex, RangeIndex, Range.GetCellID(), Range.GetStorageSlot(), SlotIndex, Range.GetNumInstances(),
										BaseIndex, Stride, CullingCellData.Num(), NumSlotsInBuffer, NumHashSlots, NumOccupiedHashSlots,
										NumCullingCells.X, NumCullingCells.Y, NumCullingCells.Z, CullingCellExtent);
									UE_LOGF(LogPCG, Warning,
										"Invalid GPU instance scale range raw slot: InvMinPosition=[%08x,%08x,%08x] MaxPosition=[%08x,%08x,%08x] ComplementedMinScale=%08x MaxScale=%08x. ExecutionBounds=%ls.",
										CullingCellData[BaseIndex + 0], CullingCellData[BaseIndex + 1], CullingCellData[BaseIndex + 2],
										CullingCellData[BaseIndex + 3], CullingCellData[BaseIndex + 4], CullingCellData[BaseIndex + 5],
										CullingCellData[BaseIndex + 6], CullingCellData[BaseIndex + 7], *ExecutionSourceBounds.ToString());
									if (NumInvalidScaleRangeReports == MaxInvalidScaleRangeReports)
									{
										UE_LOGF(LogPCG, Warning, "Further invalid GPU instance scale range diagnostics suppressed for this session.");
									}
								}
							}
							Range.SetMinMaxInstanceScale(FVector2f(MinInstanceScale, MaxInstanceScale));
						}

						FVector CullingCellMin, CullingCellMax;
						// Min components are stored inverted (1.0 - pos) by the shader so it can use AtomicMax against a zero-initialized buffer; undo the inversion here.
						CullingCellMin[0] = FMath::Lerp(ExpandedMin[0], ExpandedMax[0], 1.0 - AsFloat(BaseIndex + 0));
						CullingCellMin[1] = FMath::Lerp(ExpandedMin[1], ExpandedMax[1], 1.0 - AsFloat(BaseIndex + 1));
						CullingCellMin[2] = FMath::Lerp(ExpandedMin[2], ExpandedMax[2], 1.0 - AsFloat(BaseIndex + 2));
						CullingCellMax[0] = FMath::Lerp(ExpandedMin[0], ExpandedMax[0], AsFloat(BaseIndex + 3));
						CullingCellMax[1] = FMath::Lerp(ExpandedMin[1], ExpandedMax[1], AsFloat(BaseIndex + 4));
						CullingCellMax[2] = FMath::Lerp(ExpandedMin[2], ExpandedMax[2], AsFloat(BaseIndex + 5));

						if (CullingCellMin.X <= CullingCellMax.X && CullingCellMin.Y <= CullingCellMax.Y && CullingCellMin.Z <= CullingCellMax.Z)
						{
							FBox& CellBox = CullingCellBounds[RangeIndex];
							CellBox = FBox(CullingCellMin, CullingCellMax);
							PrimitiveBounds += CellBox;
						}
						else
						{
							CullingCellBounds[RangeIndex] = FBox(EForceInit::ForceInit);
						}
					}

					if (PrimitiveBounds.IsValid)
					{
						// Store raw position bounds. Scale expansion is applied later in PrepareForExecute_GameThread once PrimitiveMeshBounds is available.
						PrimitiveIdToWorldBounds.Add(BufferPrimitiveIndex, PrimitiveBounds);

#if UE_ENABLE_DEBUG_DRAWING
						if (PCGMeshSpawnerDataInterface::CVarCullingCellBoundsDebugDraw.GetValueOnGameThread())
						{
							UWorld* World = Context->ExecutionSource->GetExecutionState().GetWorld();
							for (const FBox& CullingCellBox : CullingCellBounds)
							{
								if (CullingCellBox.IsValid)
								{
									DrawDebugBox(World, CullingCellBox.GetCenter(), CullingCellBox.GetExtent(), FColor::Red, /*bPersistentLines=*/false, /*LifeTime=*/3.0f);
								}
							}
						}
#endif

						PrimitiveIdToCullingCellWorldBounds.Add(BufferPrimitiveIndex, MoveTemp(CullingCellBounds));
					}
				}
			}
		}
	}

	return true;
}

void UPCGMeshSpawnerDataProvider::ExpandPrimitiveBoundsByMeshBounds()
{
	for (FPCGPrimitiveSpawnInfo& PrimitiveInfo : PrimitiveInfos)
	{
		const FPCGMeshDescriptorWrapperBase* Wrapper = PrimitiveInfo.DescriptorWrapper.GetPtr<FPCGMeshDescriptorWrapperBase>();
		if (!Wrapper)
		{
			continue;
		}

		const FBox MeshLocalBounds = Wrapper->GetMeshBounds();
		if (!MeshLocalBounds.IsValid)
		{
			continue;
		}

		// Per-axis farthest reach from the pivot (local origin), not from the mesh center.
		// This handles asymmetric meshes (e.g. trees with pivot at base).
		const FVector FarthestFromPivot(
			FMath::Max(FMath::Abs(MeshLocalBounds.Min.X), FMath::Abs(MeshLocalBounds.Max.X)),
			FMath::Max(FMath::Abs(MeshLocalBounds.Min.Y), FMath::Abs(MeshLocalBounds.Max.Y)),
			FMath::Max(FMath::Abs(MeshLocalBounds.Min.Z), FMath::Abs(MeshLocalBounds.Max.Z)));

		// Scale = 1.0: no per-instance scale data is available without a GPU readback pass.
		PrimitiveInfo.WorldBounds = PrimitiveInfo.WorldBounds.ExpandBy(FarthestFromPivot.Size());
	}
}

bool UPCGMeshSpawnerDataProvider::PrepareForExecute_GameThread(UPCGDataBinding* InBinding)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMeshSpawnerDataProvider::PrepareForExecute_GameThread);
	check(InBinding);
	const UPCGMeshSpawnerSettingsBase* Settings = CastChecked<UPCGMeshSpawnerSettingsBase>(GetProducerKernel()->GetSettings());

	if (!Super::PrepareForExecute_GameThread(InBinding))
	{
		return false;
	}

	if (!bRegisteredPrimitives)
	{
		InBinding->AddMeshSpawnerPrimitives(GetProducerKernel(), {});
		bRegisteredPrimitives = true;
	}

	TSharedPtr<FPCGContextHandle> ContextHandle = InBinding->GetContextHandle().Pin();
	FPCGContext* Context = ContextHandle ? ContextHandle->GetContext() : nullptr;
	if (!ensure(Context))
	{
		InBinding->AddCompletedMeshSpawnerKernel(GetProducerKernel());
		return true;
	}

	if (!ensure(Context->ExecutionSource.IsValid()))
	{
		InBinding->AddCompletedMeshSpawnerKernel(GetProducerKernel());
		return true;
	}

	const FPCGMeshSelectorByAttributeStruct* SelectorByAttribute = Settings->MeshSelector.GetPtr<FPCGMeshSelectorByAttributeStruct>();
	const FPCGMeshSelectorPrimitiveDataStruct* SelectorPrimitiveData = Settings->MeshSelector.GetPtr<FPCGMeshSelectorPrimitiveDataStruct>();

	if (SelectorAttributeId == INDEX_NONE && (SelectorByAttribute || SelectorPrimitiveData))
	{
		const FName SelectorName = SelectorByAttribute ? SelectorByAttribute->MeshAttribute.GetAttributeName() : SelectorPrimitiveData->PrimitiveIndexAttribute;

		TArray<EPCGKernelAttributeType, TInlineAllocator<2>> AcceptedTypes = { EPCGKernelAttributeType::Int };
		if (SelectorByAttribute)
		{
			AcceptedTypes.Add(EPCGKernelAttributeType::StringKey);
		}

		ResolveSelectorAttributeId(Context, InBinding, SelectorName, AcceptedTypes);

		if (SelectorAttributeId == INDEX_NONE)
		{
			InBinding->AddCompletedMeshSpawnerKernel(GetProducerKernel());
			return true;
		}

		if (Context->AsyncState.ShouldStop())
		{
			return false;
		}
	}

	// Optional: points without a sequence index simply render the first sequence, so a miss here is not an error.
	if (SequenceIndexAttributeId == INDEX_NONE)
	{
		const UScriptStruct* DescriptorStruct = Settings->GetMeshDescriptorWrapperStruct();
		if (DescriptorStruct && DescriptorStruct->IsChildOf(FPCGSkinnedMeshDescriptorWrapper::StaticStruct()))
		{
			bool bAnyPointsPresent = false;
			SequenceIndexAttributeId = ResolveAttributeId(InBinding, Settings->SequenceIndexAttribute.GetAttributeName(), { EPCGKernelAttributeType::Int }, bAnyPointsPresent);
		}
	}

	if (!bPrimitiveDescriptorsCreated)
	{
		CreatePrimitiveDescriptors(Context, InBinding);

		TArray<FSoftObjectPath> PathsToLoad;
		PathsToLoad.Reserve(PrimitiveInfos.Num());

		for (const FPCGPrimitiveSpawnInfo& PrimitiveInfo : PrimitiveInfos)
		{
			if (const FPCGMeshDescriptorWrapperBase* Wrapper = PrimitiveInfo.DescriptorWrapper.GetPtr<FPCGMeshDescriptorWrapperBase>())
			{
				Wrapper->GetAssetsToLoad(PathsToLoad);
			}
		}

		if (!PathsToLoad.IsEmpty())
		{
			ensure(!LoadHandle);
			LoadHandle = UAssetManager::Get().GetStreamableManager().RequestAsyncLoad(MoveTemp(PathsToLoad));
		}

		bPrimitiveDescriptorsCreated = true;

		if (Context->AsyncState.ShouldStop())
		{
			return false;
		}
	}

	if (!bMeshAssetsLoaded)
	{
		if (LoadHandle && !LoadHandle->HasLoadCompleted())
		{
			return false;
		}

		bool bAnyInvalid = false;

		// User could pass us any soft object path, so verify the assets loaded and are of the type this spawner expects.
		for (const FPCGPrimitiveSpawnInfo& PrimitiveInfo : PrimitiveInfos)
		{
			const FPCGMeshDescriptorWrapperBase* Wrapper = PrimitiveInfo.DescriptorWrapper.GetPtr<FPCGMeshDescriptorWrapperBase>();
			const UObject* Mesh = Wrapper ? Wrapper->GetMesh().Get() : nullptr;
			const UClass* MeshAssetClass = Wrapper ? Wrapper->GetMeshAssetClass() : nullptr;
			if (!Mesh || !MeshAssetClass || !Mesh->IsA(MeshAssetClass))
			{
				UE_LOGF(LogPCG, Error, "Tried to use asset '%ls' as a mesh.", Wrapper ? *Wrapper->GetMeshPath().ToString() : TEXT(""));
				bAnyInvalid = true;
			}
		}

		if (bAnyInvalid)
		{
			PrimitiveInfos.Reset();
		}

		for (const FPCGPrimitiveSpawnInfo& PrimitiveInfo : PrimitiveInfos)
		{
			const FPCGMeshDescriptorWrapperBase* Wrapper = PrimitiveInfo.DescriptorWrapper.GetPtr<FPCGMeshDescriptorWrapperBase>();
			if (Wrapper && !PCGMeshSpawnerDataInterface::IsMeshReadyForSpawning(*Wrapper))
			{
				return false;
			}
		}

		// Sequence counts depend on the transform provider's compiled data.
		PrimitiveAnimationSequenceCounts.Reset(PrimitiveInfos.Num());
		for (const FPCGPrimitiveSpawnInfo& PrimitiveInfo : PrimitiveInfos)
		{
			const FPCGMeshDescriptorWrapperBase* Wrapper = PrimitiveInfo.DescriptorWrapper.GetPtr<FPCGMeshDescriptorWrapperBase>();
			const UTransformProviderData* TransformProvider = Wrapper ? Wrapper->GetTransformProvider().Get() : nullptr;
			const USkinnedAsset* SkinnedAsset = Wrapper ? Cast<USkinnedAsset>(Wrapper->GetMesh().Get()) : nullptr;
			PrimitiveAnimationSequenceCounts.Add(TransformProvider && SkinnedAsset ? TransformProvider->GetUniqueAnimationCount(SkinnedAsset) : 0);
		}

		bMeshAssetsLoaded = true;
	}

	if (!bPrimitivesSetUp)
	{
		// Weighted spawning has no analysis pass, so PrimitiveIdToWorldBounds is never populated.
		// Expand WorldBounds by the mesh's local extents so edge instances aren't incorrectly culled.
		// todo_pcg: Investigate moving weighted spawning to use the analysis kernel.
		if (!bSpawningByAttribute && !bSpawningByPrimitiveData)
		{
			ExpandPrimitiveBoundsByMeshBounds();
		}

		if (!SetupPrimitives(Context, InBinding))
		{
			return false;
		}

		bPrimitivesSetUp = true;

		if (NumPrimitivesSetup > 0)
		{
			if (UPCGComponentBase* SourceComponent = Cast<UPCGComponentBase>(Context->ExecutionSource.Get()))
			{
				SourceComponent->NotifyProceduralInstancesInUse();
			}
		}
		else
		{
			// No component set up means we have no more work to do.
			InBinding->AddCompletedMeshSpawnerKernel(GetProducerKernel());
			return true;
		}

		if (Context->AsyncState.ShouldStop())
		{
			return false;
		}
	}

	// We know the name and type of the selected mesh attribute statically and declared the attribute in GetKernelAttributeKeys,
	// so the attribute ID should be present in the attribute table.
	SelectedMeshAttributeId = InBinding->GetAttributeId(Settings->OutAttributeName, EPCGKernelAttributeType::StringKey);
	ensure(SelectedMeshAttributeId != INDEX_NONE);

	InBinding->AddCompletedMeshSpawnerKernel(GetProducerKernel());
	return true;
}

void UPCGMeshSpawnerDataProvider::Reset()
{
	Super::Reset();

	bSpawningByAttribute = false;
	bSpawningByPrimitiveData = false;
	PrimitiveIdToInstanceRanges.Empty();
	PrimitiveIdToWorldBounds.Empty();
	PrimitiveIdToCullingCellWorldBounds.Empty();
	CullingCellMinMaxPositionDataIndex = INDEX_NONE;
	PrimitiveInfos.Empty();
	CustomPrimitiveData.Reset();
}

void UPCGMeshSpawnerDataProvider::CreatePrimitiveDescriptors(FPCGContext* InContext, UPCGDataBinding* InBinding)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMeshSpawnerDataProvider::CreatePrimitiveDescriptors);
	check(InContext);

	PrimitiveInfos.Empty();

	const UPCGMeshSpawnerSettingsBase* Settings = CastChecked<UPCGMeshSpawnerSettingsBase>(GetProducerKernel()->GetSettings());

	if (!ensure(Settings->GetMeshSelector()))
	{
		return;
	}

	const TSharedPtr<const FPCGDataCollectionDesc> InputDataDesc = InBinding->GetCachedKernelPinDataDesc(GetProducerKernel(), PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true);

	if (!ensure(InputDataDesc))
	{
		return;
	}

	const int32 TotalInputPointCount = InputDataDesc->ComputeTotalElementCount();
	if (TotalInputPointCount == 0)
	{
		return;
	}

	if (TotalInputPointCount >= MAX_INSTANCE_ID)
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, Settings, FText::Format(LOCTEXT("TooManyInstances", "Tried to spawn too many instances ({0}), procedural ISM component creation skipped and instances will not be rendered."), TotalInputPointCount));
		return;
	}

	if (!InContext->ExecutionSource.IsValid())
	{
		return;
	}

	const TOptional<TConstArrayView<FPCGAttributePropertyInputSelector>> AttributeSelectors = Settings->InstancePackerParameters ? Settings->InstancePackerParameters->GetAttributeSelectors() : TOptional<TConstArrayView<FPCGAttributePropertyInputSelector>>();

	if (AttributeSelectors.IsSet())
	{
		ValidateAndComputeCustomFloatPacking(InContext, InputDataDesc, AttributeSelectors.GetValue());
	}

	TArray<PCGMeshSpawnerDataInterface::FWeightedPrimitive> WeightedPrimitives;

	if (const FPCGMeshSelectorByAttributeStruct* SelectorByAttribute = Settings->MeshSelector.GetPtr<FPCGMeshSelectorByAttributeStruct>())
	{
		if (!SelectorByAttribute->TemplateDescriptor.GetPtr<FPCGMeshDescriptorWrapperBase>())
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, PCGMeshSpawnerDataInterface::NoTemplateDescriptorFormat);
			return;
		}

		PrimitiveInfos.Reserve(PrimitiveIdToInstanceRanges.Num());

		for (TPair<int32, TArray<FPCGInstanceRange>>& PrimitiveIdAndInstanceInfo : PrimitiveIdToInstanceRanges)
		{
			uint32 TotalInstanceCount = 0;
			for (const FPCGInstanceRange& InstanceRange : PrimitiveIdAndInstanceInfo.Value)
			{
				TotalInstanceCount += InstanceRange.GetNumInstances();
			}

			if (TotalInstanceCount == 0)
			{
				continue;
			}

			const UPCGData* AnalysisInput = InBinding->GetInputDataCollection().TaggedData[AnalysisDataIndex].Data;
			const int32 GraphStringKey = PCGComputeHelpers::RemapInputStringKey(InBinding, AnalysisInput, PrimitiveIdAndInstanceInfo.Key);
			if (!ensure(InBinding->GetStringTable().IsValidIndex(GraphStringKey)))
			{
				continue;
			}

			const FString& MeshPathString = InBinding->GetStringTable()[GraphStringKey];
			if (MeshPathString.IsEmpty())
			{
				continue;
			}

			if (PrimitiveInfos.Num() >= PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER)
			{
				PCG_KERNEL_VALIDATION_WARN(InContext, Settings,
					FText::Format(PCGMeshSpawnerDataInterface::TooManyPrimitivesFormat, FText::FromString(FString::FromInt(PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER))));

				break;
			}

			PrimitiveIds.Add(PrimitiveIdAndInstanceInfo.Key);

			FPCGPrimitiveSpawnInfo& PrimitiveInfo = PrimitiveInfos.Emplace_GetRef();
			PrimitiveInfo.DescriptorWrapper = SelectorByAttribute->TemplateDescriptor;
			PrimitiveInfo.DescriptorWrapper.GetMutable<FPCGMeshDescriptorWrapperBase>().SetMeshPath(FSoftObjectPath(MeshPathString));

			// Sanity check instance count.
			PrimitiveInfo.NumInstances = ensure(TotalInstanceCount <= static_cast<uint32>(TotalInputPointCount)) ? TotalInstanceCount : static_cast<uint32>(TotalInputPointCount);
			PrimitiveInfo.NumCustomFloats = CustomFloatCount;

			const FBox* FoundWorldBounds = PrimitiveIdToWorldBounds.Find(PrimitiveIdAndInstanceInfo.Key);
			PrimitiveInfo.WorldBounds = FoundWorldBounds ? *FoundWorldBounds : InContext->ExecutionSource->GetExecutionState().GetBounds();

			PrimitiveInfo.InstanceRanges = MoveTemp(PrimitiveIdAndInstanceInfo.Value);
			PrimitiveInfo.CullingCellExtent = CullingCellExtent;
			PrimitiveInfo.NumCullingCells = NumCullingCells;

			if (const TArray<FBox>* FoundCullingCellBounds = PrimitiveIdToCullingCellWorldBounds.Find(PrimitiveIdAndInstanceInfo.Key))
			{
				PrimitiveInfo.CullingCellWorldBounds = *FoundCullingCellBounds;
			}

			// Preserve analysis IDs for culling; mesh paths and output attributes use this graph's string keys.
			PrimitiveStringKeys.Add(GraphStringKey);
		}

		PrimitiveSelectionCDF.SetNumZeroed(PrimitiveInfos.Num());
	}
	else if (const FPCGMeshSelectorPrimitiveDataStruct* SelectorPrimitiveData = Settings->MeshSelector.GetPtr<FPCGMeshSelectorPrimitiveDataStruct>())
	{
		if (PrimitiveIdToInstanceRanges.IsEmpty())
		{
			return;
		}

		const FPCGMeshDescriptorWrapperBase* TemplateWrapper = SelectorPrimitiveData->TemplateDescriptor.GetPtr<FPCGMeshDescriptorWrapperBase>();
		if (!TemplateWrapper)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, PCGMeshSpawnerDataInterface::NoTemplateDescriptorFormat);
			return;
		}

		const bool bIndexValid = InBinding->GetInputDataCollection().TaggedData.IsValidIndex(PrimitiveDataIndex);
		const UPCGParamData* PrimitiveData = bIndexValid ? Cast<UPCGParamData>(InBinding->GetInputDataCollection().TaggedData[PrimitiveDataIndex].Data) : nullptr;
		const UPCGMetadata* PrimitiveMetadata = PrimitiveData ? PrimitiveData->ConstMetadata() : nullptr;
		
		if (!PrimitiveMetadata)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, LOCTEXT("NoPrimitiveData", "No primitive data found, no primitives will spawn."));
			return;
		}

		const FPCGMetadataAttributeBase* MeshAttributeBase = PrimitiveMetadata->GetConstAttribute(SelectorPrimitiveData->MeshAttribute);
		const bool bIsString = MeshAttributeBase && MeshAttributeBase->GetTypeId() == PCG::Private::MetadataTypes<FString>::Id;
		const bool bIsSoftObjectPath = MeshAttributeBase && MeshAttributeBase->GetTypeId() == PCG::Private::MetadataTypes<FSoftObjectPath>::Id;
		if (!MeshAttributeBase || (!bIsString && !bIsSoftObjectPath))
		{
			PCG_KERNEL_VALIDATION_WARN(InContext, Settings,
				FText::Format(LOCTEXT("MeshAttributeInvalid", "Mesh attribute {0} not found in primitive data, or is not of required type Soft Object Path or String."), FText::FromName(SelectorPrimitiveData->MeshAttribute)));
			return;
		}

		const FPCGMetadataAttribute<FString>* MeshAttributeString = bIsString ? static_cast<const FPCGMetadataAttribute<FString>*>(MeshAttributeBase) : nullptr;
		const FPCGMetadataAttribute<FSoftObjectPath>* MeshAttributeSoftObjectPath = bIsSoftObjectPath ? static_cast<const FPCGMetadataAttribute<FSoftObjectPath>*>(MeshAttributeBase) : nullptr;

		FPCGMeshDescriptorOverrides PropertyOverrides;
		PropertyOverrides.Initialize(*TemplateWrapper, SelectorPrimitiveData->PrimitiveOverrideAttributes, PrimitiveData, InContext);

		FPCGMeshMaterialOverrideHelper MaterialOverrideHelper;
		MaterialOverrideHelper.Initialize(*InContext, /*bInByAttributeOverride=*/true, SelectorPrimitiveData->MaterialOverrideAttributes, PrimitiveMetadata);

		const int32 NumPrimitiveDataElements = PrimitiveMetadata->GetItemCountForChild();

		// Pack every table row so the packed data is indexable by row id; rows that spawn nothing keep their slot.
		SelectorPrimitiveData->PackCustomPrimitiveData(PrimitiveData, NumPrimitiveDataElements, CustomPrimitiveData, InContext);

		PrimitiveInfos.Reserve(PrimitiveIdToInstanceRanges.Num());
		PrimitiveIds.Reserve(PrimitiveIdToInstanceRanges.Num());
		PrimitiveStringKeys.Reserve(PrimitiveIdToInstanceRanges.Num());
		
		for (TPair<int32, TArray<FPCGInstanceRange>>& PrimitiveIdAndInstanceInfo : PrimitiveIdToInstanceRanges)
		{
			uint32 TotalInstanceCount = 0;
			for (const FPCGInstanceRange& InstanceRange : PrimitiveIdAndInstanceInfo.Value)
			{
				TotalInstanceCount += InstanceRange.GetNumInstances();
			}

			if (TotalInstanceCount == 0)
			{
				continue;
			}

			TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMeshSpawnerDataProvider::CreatePrimitiveDescriptor);

			const int32 PrimitiveId = PrimitiveIdAndInstanceInfo.Key;
			if (PrimitiveId >= NumPrimitiveDataElements)
			{
				PCG_KERNEL_VALIDATION_WARN(InContext, Settings,
					FText::Format(LOCTEXT("OutOfBoundsPrimitiveIndex", "Primitive index {0} exceeds size of primitive table ({1})."), PrimitiveId, NumPrimitiveDataElements));
				continue;
			}

			const PCGMetadataValueKey ValueKey = MeshAttributeSoftObjectPath ? MeshAttributeSoftObjectPath->GetValueKey(PrimitiveId) : MeshAttributeString->GetValueKey(PrimitiveId);
			const FSoftObjectPath MeshPath = MeshAttributeSoftObjectPath ? MeshAttributeSoftObjectPath->GetValue(ValueKey) : FSoftObjectPath(MeshAttributeString->GetValue(ValueKey));

			if (PrimitiveInfos.Num() >= PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER)
			{
				PCG_KERNEL_VALIDATION_WARN(InContext, Settings,
					FText::Format(PCGMeshSpawnerDataInterface::TooManyPrimitivesFormat, FText::FromString(FString::FromInt(PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER))));

				break;
			}

			PrimitiveIds.Add(PrimitiveId);

			FPCGPrimitiveSpawnInfo& PrimitiveInfo = PrimitiveInfos.Emplace_GetRef();
			PrimitiveInfo.DescriptorWrapper = SelectorPrimitiveData->TemplateDescriptor;

			FPCGMeshDescriptorWrapperBase& Wrapper = PrimitiveInfo.DescriptorWrapper.GetMutable<FPCGMeshDescriptorWrapperBase>();
			Wrapper.SetMeshPath(MeshPath);

			if (MaterialOverrideHelper.OverridesMaterials())
			{
				Wrapper.SetOverrideMaterials(MaterialOverrideHelper.GetMaterialOverrides(PrimitiveId));
			}

			// Applied last so the table's property overrides win over the mesh and material attributes above.
			PropertyOverrides.Apply(Wrapper, PrimitiveId);

			// Sanity check instance count.
			PrimitiveInfo.NumInstances = ensure(TotalInstanceCount <= static_cast<uint32>(TotalInputPointCount)) ? TotalInstanceCount : static_cast<uint32>(TotalInputPointCount);
			PrimitiveInfo.NumCustomFloats = CustomFloatCount;

			const FBox* FoundWorldBounds = PrimitiveIdToWorldBounds.Find(PrimitiveIdAndInstanceInfo.Key);
			PrimitiveInfo.WorldBounds = FoundWorldBounds ? *FoundWorldBounds : InContext->ExecutionSource->GetExecutionState().GetBounds();

			PrimitiveInfo.InstanceRanges = PrimitiveIdAndInstanceInfo.Value;
			PrimitiveInfo.CullingCellExtent = CullingCellExtent;
			PrimitiveInfo.NumCullingCells = NumCullingCells;
			PrimitiveInfo.CustomPrimitiveDataIndex = PrimitiveId;

			if (const TArray<FBox>* FoundCullingCellBounds = PrimitiveIdToCullingCellWorldBounds.Find(PrimitiveIdAndInstanceInfo.Key))
			{
				PrimitiveInfo.CullingCellWorldBounds = *FoundCullingCellBounds;
			}

			// Look up the mesh path string key value.
			PrimitiveStringKeys.Add(InBinding->GetStringTable().IndexOfByKey(MeshPath));
		}

		PrimitiveSelectionCDF.SetNumZeroed(PrimitiveInfos.Num());
	}
	else if (PCGMeshSpawnerDataInterface::GatherWeightedPrimitives(Settings->MeshSelector, WeightedPrimitives))
	{
		if (WeightedPrimitives.IsEmpty())
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, PCGMeshSpawnerDataInterface::NoMeshEntriesFormat);
			return;
		}

		float CumulativeWeight = 0.0f;

		float TotalWeight = 0.0f;
		for (const PCGMeshSpawnerDataInterface::FWeightedPrimitive& WeightedPrimitive : WeightedPrimitives)
		{
			TotalWeight += WeightedPrimitive.Weight;
		}

		if (TotalWeight < UE_SMALL_NUMBER)
		{
			return;
		}

		PrimitiveSelectionCDF.Reserve(WeightedPrimitives.Num());

		PrimitiveInfos.Reserve(WeightedPrimitives.Num());

		for (const PCGMeshSpawnerDataInterface::FWeightedPrimitive& WeightedPrimitive : WeightedPrimitives)
		{
			const FPCGMeshDescriptorWrapperBase* EntryWrapper = WeightedPrimitive.DescriptorWrapper.GetPtr<FPCGMeshDescriptorWrapperBase>();
			if (!EntryWrapper || EntryWrapper->GetMeshPath().IsNull())
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, FText::Format(PCGMeshSpawnerDataInterface::CouldNotLoadMeshFormat, FText::FromString(EntryWrapper ? EntryWrapper->GetMeshPath().ToString() : FString())));
				continue;
			}

			const float Weight = float(WeightedPrimitive.Weight) / TotalWeight;

			if (Weight < UE_SMALL_NUMBER)
			{
				continue;
			}

			if (PrimitiveInfos.Num() >= PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER)
			{
				PCG_KERNEL_VALIDATION_WARN(InContext, Settings,
					FText::Format(PCGMeshSpawnerDataInterface::TooManyPrimitivesFormat, FText::FromString(FString::FromInt(PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER))));

				break;
			}

			CumulativeWeight += Weight;
			PrimitiveSelectionCDF.Add(CumulativeWeight);

			// For weighted spawning, primitive ID is the string key value.
			const int32 StringKeyValue = InBinding->GetStringTable().IndexOfByKey(EntryWrapper->GetMeshPath().ToString());
			PrimitiveIds.Add(StringKeyValue);
			PrimitiveStringKeys.Add(StringKeyValue);

			int32 InstanceCount = FMath::CeilToInt(TotalInputPointCount * Weight);

			if (WeightedPrimitives.Num() > 1)
			{
				// Since we'll be selecting meshes based on random draws using the point random seeds which we don't have on CPU,
				// we may pick more or less than the expected number of instances for each mesh. Use binomial variance to calculate
				// the overallocation that gives 99.7% confidence (3 sigma).
				const double Variance = double(TotalInputPointCount) * Weight * (1.0f - Weight);
				const double Sigma = FMath::Sqrt(Variance);
				const uint32 AdditionalAllocation = FMath::CeilToInt(3.0f * Sigma);

				// Useful for debugging instance counts.
				//UE_LOGF(LogPCG, Warning, "Over allocation, N = %d, P = %.2f, NP = %d, 3sig = %f, Extra = %d (%.2f%%), Calculated = %d, Final = %d", TotalInputPointCount, Weight, InstanceCount, float(3.0f * Sigma), AdditionalAllocation, float(AdditionalAllocation) / TotalInputPointCount, InstanceCount + AdditionalAllocation, FMath::Min(InstanceCount + AdditionalAllocation, TotalInputPointCount));

				InstanceCount += AdditionalAllocation;
			}

			FPCGPrimitiveSpawnInfo& PrimitiveInfo = PrimitiveInfos.Emplace_GetRef();
			PrimitiveInfo.DescriptorWrapper = WeightedPrimitive.DescriptorWrapper;
			PrimitiveInfo.NumInstances = static_cast<uint32>(FMath::Min(InstanceCount, TotalInputPointCount));
			PrimitiveInfo.NumCustomFloats = CustomFloatCount;

			const FBox* FoundWorldBounds = PrimitiveIdToWorldBounds.Find(StringKeyValue);
			PrimitiveInfo.WorldBounds = FoundWorldBounds ? *FoundWorldBounds : InContext->ExecutionSource->GetExecutionState().GetBounds();

			PrimitiveInfo.InstanceRanges.Emplace(PrimitiveInfo.NumInstances);
			PrimitiveInfo.CullingCellExtent = CullingCellExtent;
			PrimitiveInfo.NumCullingCells = NumCullingCells;
		}
	}

	FPCGSpawnerPrimitives& Primitives = InBinding->FindOrAddMeshSpawnerPrimitives(GetProducerKernel());
	Primitives.NumCustomFloats = CustomFloatCount;
	Primitives.AttributeIdOffsetStrides = AttributeIdOffsetStrides;
	Primitives.SelectorAttributeId = SelectorAttributeId;
	Primitives.SelectionCDF = PrimitiveSelectionCDF;
	Primitives.PrimitiveMeshBounds = PrimitiveMeshBounds;

	// Hashed culling cells: build the per-slot (count, cumulative offset) table for the instance writer. CellHashTableSize was derived from the analysis readback.
	if (CellHashTableSize > 0)
	{
		Primitives.CellHashTableSize = CellHashTableSize;
		Primitives.SlotInstanceParams.SetNumZeroed(CellHashTableSize);

		uint32 CumulativeInstanceCount = 0;
		for (const FPCGPrimitiveSpawnInfo& PrimitiveInfo : PrimitiveInfos)
		{
			for (const FPCGInstanceRange& Range : PrimitiveInfo.InstanceRanges)
			{
				if (ensure(Primitives.SlotInstanceParams.IsValidIndex(Range.GetStorageSlot())))
				{
					Primitives.SlotInstanceParams[Range.GetStorageSlot()] = FUintVector2(Range.GetNumInstances(), CumulativeInstanceCount);
				}

				CumulativeInstanceCount += Range.GetNumInstances();
			}
		}
	}

#if !NO_LOGGING
	for (const FPCGPrimitiveSpawnInfo& PrimitiveInfo : PrimitiveInfos)
	{
		const FPCGMeshDescriptorWrapperBase* Wrapper = PrimitiveInfo.DescriptorWrapper.GetPtr<FPCGMeshDescriptorWrapperBase>();
		UE_LOGF(LogPCG, Verbose, "Spawning %u instance(s) of '%ls'.", PrimitiveInfo.NumInstances, Wrapper ? *Wrapper->GetMeshPath().ToString() : TEXT(""));
	}
#endif

	// Useful for debugging instance counts.
	//UE_LOGF(LogPCG, Log, "Input points %d, total instance count %d (+ %.2f%%)", TotalInputPointCount, Primitives.NumInstancesAllPrimitives, (float(Primitives.NumInstancesAllPrimitives - TotalInputPointCount) / TotalInputPointCount) * 100.0f);
}

bool UPCGMeshSpawnerDataProvider::SetupPrimitives(FPCGContext* InContext, UPCGDataBinding* InBinding)
{
	FPCGSpawnerPrimitives* Primitives = InBinding->FindMeshSpawnerPrimitives(GetProducerKernel());
	if (!Primitives)
	{
		return true;
	}

	const UPCGMeshSpawnerSettingsBase* Settings = CastChecked<UPCGMeshSpawnerSettingsBase>(GetProducerKernel()->GetSettings());

	TSharedPtr<IPCGPrimitiveFactoryISMBase> Factory;

	if (!Primitives->PrimitiveFactory)
	{
		// If we have no descriptors, we can early out. Only checked when the primitive factory is not initialized,
		// as we're moving the descritors into the factory (which will emtpy PrimitiveDescriptors)
		if (PrimitiveInfos.IsEmpty())
		{
			return true;
		}

		// Ensure meshes are compiled, required to prevent ensure when a partially built mesh is accessed later in FastGeo code.
		bool bAnySkinned = false;

		for (const FPCGPrimitiveSpawnInfo& PrimitiveInfo : PrimitiveInfos)
		{
			const FPCGMeshDescriptorWrapperBase* Wrapper = PrimitiveInfo.DescriptorWrapper.GetPtr<FPCGMeshDescriptorWrapperBase>();
			if (ensure(Wrapper) && !PCGMeshSpawnerDataInterface::IsMeshReadyForSpawning(*Wrapper))
			{
				return false;
			}

			const FPCGSkinnedMeshDescriptorWrapper* SkinnedWrapper = PrimitiveInfo.DescriptorWrapper.GetPtr<FPCGSkinnedMeshDescriptorWrapper>();
			bAnySkinned |= SkinnedWrapper != nullptr;
			if (!SkinnedWrapper || SkinnedWrapper->Descriptor.bRenderStatic)
			{
				continue;
			}

			USkinnedAsset* SkinnedAsset = SkinnedWrapper->Descriptor.SkinnedAsset.Get();
			const FSkeletalMeshRenderData* RenderData = SkinnedAsset->GetResourceForRendering();
			if (!RenderData || RenderData->LODRenderData.Num() <= 1 || RenderData->HasUnifiedBoneMap())
			{
				continue;
			}

			const UWorld* World = InContext->ExecutionSource->GetExecutionState().GetWorld();
			FSkinnedMeshSceneProxyDesc MeshDesc;
			MeshDesc.SkinnedAsset = SkinnedAsset;
			MeshDesc.Scene = World ? World->Scene : nullptr;
			if (!MeshDesc.ShouldNaniteSkin())
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, FText::Format(PCGMeshSpawnerDataInterface::UnsupportedSkinnedMeshLODFormat, FText::FromString(SkinnedAsset->GetPathName())));
				return true;
			}
		}

		// FastGeo has no skinned equivalent, so the componentless path stays static-only.
		const bool bCreateComponentless = !bAnySkinned
			&& PCGMeshSpawnerDataInterface::CVarCreatePrimitivesComponentless.GetValueOnGameThread()
			&& PCGPrimitiveFactoryHelpers::GetFastGeoPrimitiveFactory()
			&& InContext->ExecutionSource.IsValid()
			&& InContext->ExecutionSource->GetExecutionState().GetWorld();

		if (bCreateComponentless)
		{
			Factory = PCGPrimitiveFactoryHelpers::GetFastGeoPrimitiveFactory();
		}
		else if (bAnySkinned)
		{
			Factory = MakeShared<FPCGPrimitiveFactoryISKMC>();
		}
		else
		{
			Factory = MakeShared<FPCGPrimitiveFactoryPISMC>();
		}

		Primitives->PrimitiveFactory = Factory;

		IPCGPrimitiveFactoryISMBase::FParameters Params;
		Params.PrimitiveSpawnInfos = MoveTemp(PrimitiveInfos);
		Params.CustomPrimitiveData = MoveTemp(CustomPrimitiveData);
		AActor* SettingsTargetActor = Settings->GetTargetActor();
		Params.TargetActor = SettingsTargetActor ? SettingsTargetActor : InContext->GetTypedExecutionTarget<AActor>();

		Factory->Initialize(MoveTemp(Params));
	}
	else
	{
		Factory = StaticCastSharedPtr<IPCGPrimitiveFactoryISMBase>(Primitives->PrimitiveFactory);
	}

	if (!Factory->Create(InContext))
	{
		// Not finished, continue next tick.
		return false;
	}

	const int32 NumPrimitives = Factory->GetNumPrimitives();

	if (Settings->bApplyMeshBoundsToPoints)
	{
		PrimitiveMeshBounds.Reserve(PrimitiveMeshBounds.Num() + NumPrimitives);
		for (int32 PrimitiveIndex = 0; PrimitiveIndex < NumPrimitives; ++PrimitiveIndex)
		{
			PrimitiveMeshBounds.Add(Factory->GetMeshBounds(PrimitiveIndex));
		}
	}

	NumPrimitivesSetup = NumPrimitives;

	return true;
}

#undef LOCTEXT_NAMESPACE
