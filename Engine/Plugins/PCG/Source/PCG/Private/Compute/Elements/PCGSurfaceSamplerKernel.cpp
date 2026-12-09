// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compute/Elements/PCGSurfaceSamplerKernel.h"

#include "PCGContext.h"
#include "PCGEdge.h"
#include "PCGGraphExecutionStateInterface.h"
#include "PCGModule.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGPointPropertiesTraits.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGDataDescription.h"
#include "Compute/PCGKernelParamsCache.h"
#include "Compute/DataInterfaces/Elements/PCGSurfaceSamplerDataInterface.h"
#include "Data/PCGIntersectionData.h"
#include "Data/PCGLandscapeData.h"
#include "Data/PCGSurfaceData.h"
#include "Data/PCGVolumeData.h"
#include "Elements/PCGSurfaceSampler.h"
#include "Graph/PCGGPUGraphCompilationContext.h"
#include "Helpers/PCGHelpers.h"

#include "BodySetupEnums.h"
#include "Components/BrushComponent.h"
#include "GameFramework/Volume.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/BoxElem.h"
#include "PhysicsEngine/ConvexElem.h"
#include "ShaderCompilerCore.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSurfaceSamplerKernel)

#define LOCTEXT_NAMESPACE "PCGSurfaceSamplerKernel"

namespace PCGSurfaceSamplerKernelHelpers
{
	bool AccumulateBoundingShape(const UPCGSpatialData* InSpatialData, UPCGSurfaceSamplerKernel::FBoundingShape& OutShape)
	{
		if (!InSpatialData)
		{
			return false;
		}

		// Recursively process both sides of an intersection, including nested intersections.
		if (const UPCGIntersectionData* Intersection = Cast<UPCGIntersectionData>(InSpatialData))
		{
			return AccumulateBoundingShape(Intersection->A, OutShape) && AccumulateBoundingShape(Intersection->B, OutShape);
		}

		// Reject non-VolumeData, subclasses can define arbitrary sampling behavior that the GPU box-containment check cannot reproduce.
		if (InSpatialData->GetClass() != UPCGVolumeData::StaticClass())
		{
			return false;
		}

		const UPCGVolumeData* VolumeData = CastChecked<UPCGVolumeData>(InSpatialData);
		const AVolume* Volume = VolumeData->GetVolumeActor().Get();
		if (!Volume)
		{
			return true;
		}

		// A previous intersection branch already supplied a box. The GPU only supports one box containment check.
		if (OutShape.bCheckBoxContainment)
		{
			return false;
		}

		UBrushComponent* Brush = Volume->GetBrushComponent();
		const UBodySetup* BodySetup = Brush ? Brush->GetBodySetup() : nullptr;
		// The GPU box check cannot reproduce complex collision or multiple collision shapes.
		if (!BodySetup || BodySetup->GetCollisionTraceFlag() == CTF_UseComplexAsSimple || BodySetup->AggGeom.GetElementCount() != 1)
		{
			return false;
		}

		FTransform ElementTransform = FTransform::Identity;
		const FKAggregateGeom& Geometry = BodySetup->AggGeom;
		if (Geometry.ConvexElems.Num() == 1)
		{
			// Brush volumes can store boxes as convex hulls. Accept only hulls that exactly fill their local AABB.
			const FKConvexElem& Convex = Geometry.ConvexElems[0];
			if (Convex.VertexData.Num() < 8)
			{
				return false;
			}

			OutShape.BoxLocalBounds = FBox(Convex.VertexData);
			if (!OutShape.BoxLocalBounds.IsValid)
			{
				return false;
			}

			// A convex hull equals its local AABB only if all eight corners belong to the hull.
			uint32 CornerMask = 0;
			for (const FVector& Vertex : Convex.VertexData)
			{
				uint32 CornerIndex = 0;
				bool bIsCorner = true;
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					if (Vertex[Axis] == OutShape.BoxLocalBounds.Max[Axis])
					{
						CornerIndex |= 1u << Axis;
					}
					else if (Vertex[Axis] != OutShape.BoxLocalBounds.Min[Axis])
					{
						bIsCorner = false;
						break;
					}
				}

				if (bIsCorner)
				{
					CornerMask |= 1u << CornerIndex;
				}
			}

			if (CornerMask != 0xffu)
			{
				return false;
			}

			ElementTransform = Convex.GetTransform();
		}
		else if (Geometry.BoxElems.Num() == 1)
		{
			// Box elements directly provide the bounds and transform needed for containment.
			const FKBoxElem& Box = Geometry.BoxElems[0];
			// Match the collision system's treatment of nonuniformly scaled box elements.
			const FKBoxElem ScaledBox = Box.GetFinalScaled(Brush->GetComponentScale(), FTransform::Identity);
			const FVector Extent = FVector(ScaledBox.X, ScaledBox.Y, ScaledBox.Z) * 0.5;
			OutShape.BoxLocalBounds = FBox(-Extent, Extent);
			ElementTransform = ScaledBox.GetTransform();
		}
		else
		{
			// Other collision shapes cannot be represented by the GPU box check.
			return false;
		}

		const FVector Size = OutShape.BoxLocalBounds.GetSize();
		const FVector Scale = Brush->GetComponentScale() * ElementTransform.GetScale3D();
		if (!ElementTransform.IsValid() || !Brush->GetComponentTransform().IsValid() || Size.GetMin() <= 0.0 || Scale.GetAbsMin() < UE_KINDA_SMALL_NUMBER)
		{
			return false;
		}

		const FMatrix BrushToWorld = Geometry.BoxElems.IsEmpty() ? Brush->GetComponentTransform().ToMatrixWithScale() : Brush->GetComponentTransform().ToMatrixNoScale();
		OutShape.WorldToBox = (ElementTransform.ToMatrixWithScale() * BrushToWorld).Inverse();
		OutShape.bCheckBoxContainment = true;
		return true;
	}
}

UPCGSurfaceSamplerKernel::FBoundingShape UPCGSurfaceSamplerKernel::FBoundingShape::Create(const UPCGSpatialData* InSpatialData)
{
	FBoundingShape Shape;
	if (!PCGSurfaceSamplerKernelHelpers::AccumulateBoundingShape(InSpatialData, Shape))
	{
		return FBoundingShape();
	}

	Shape.WorldClipBounds = InSpatialData->GetBounds();
	return Shape;
}

bool UPCGSurfaceSamplerKernel::BuildSamplerData(const UPCGDataBinding* InBinding, PCGSurfaceSampler::FSurfaceSamplerData& OutSamplerData, FBoundingShape& OutBoundingShape) const
{
	OutBoundingShape = FBoundingShape();

	if (!InBinding)
	{
		return false;
	}

	const TArray<int32> DataIndices = InBinding->GetPinInputDataIndices(this, PCGSurfaceSamplerConstants::SurfaceLabel);
	if (DataIndices.Num() != 1)
	{
		return false;
	}

	const FPCGDataCollection& InputCollection = InBinding->GetInputDataCollection();
	if (!InputCollection.TaggedData.IsValidIndex(DataIndices[0]))
	{
		return false;
	}

	// Only landscapes can be sampled from a compute shader today, all other surfaces must run on the CPU.
	const UPCGSurfaceData* SurfaceData = Cast<UPCGLandscapeData>(InputCollection.TaggedData[DataIndices[0]].Data);
	if (!SurfaceData)
	{
		return false;
	}

	const UPCGSurfaceSamplerSettings* Settings = Cast<UPCGSurfaceSamplerSettings>(GetSettings());
	const FPCGKernelParams* KernelParams = InBinding->GetCachedKernelParams(this);

	if (!Settings || !KernelParams)
	{
		return false;
	}

	PCGSurfaceSampler::FSurfaceSamplerParams& Params = OutSamplerData.Params;
	Params.bUseLegacyGridCreationMethod = Settings->bUseLegacyGridCreationMethod;
	Params.PointsPerSquaredMeter = KernelParams->GetValueFloat(GET_MEMBER_NAME_CHECKED(UPCGSurfaceSamplerSettings, PointsPerSquaredMeter));
	Params.PointExtents = KernelParams->GetValueVector(GET_MEMBER_NAME_CHECKED(UPCGSurfaceSamplerSettings, PointExtents));
	Params.Looseness = KernelParams->GetValueFloat(GET_MEMBER_NAME_CHECKED(UPCGSurfaceSamplerSettings, Looseness));
#if WITH_EDITORONLY_DATA
	Params.bKeepZeroDensityPoints = Settings->bKeepZeroDensityPoints;
#endif

	// Initialize the bounding shape when sampling in bounded mode.
	if (!KernelParams->GetValueBool(GET_MEMBER_NAME_CHECKED(UPCGSurfaceSamplerSettings, bUnbounded)))
	{
		if (const IPCGGraphExecutionSource* ExecutionSource = InBinding->GetExecutionSource())
		{
			OutBoundingShape = FBoundingShape::Create(Cast<UPCGSpatialData>(ExecutionSource->GetExecutionState().GetSelfData()));
		}

		if (!OutBoundingShape.WorldClipBounds.IsValid)
		{
			return false;
		}
	}

	// Mirrors the bounds resolution in FPCGSurfaceSamplerElement::PrepareDataInternal so that both backends walk the same grid.
	FBox EffectiveGridBounds = SurfaceData->GetLocalBounds();

	if (EffectiveGridBounds.IsValid)
	{
		EffectiveGridBounds = EffectiveGridBounds.TransformBy(SurfaceData->GetTransform());
		if (OutBoundingShape.WorldClipBounds.IsValid)
		{
			EffectiveGridBounds = PCGHelpers::OverlapBounds(EffectiveGridBounds, OutBoundingShape.WorldClipBounds);
		}
	}
	else if (SurfaceData->IsBounded())
	{
		EffectiveGridBounds = SurfaceData->GetBounds();

		if (OutBoundingShape.WorldClipBounds.IsValid)
		{
			EffectiveGridBounds = PCGHelpers::OverlapBounds(EffectiveGridBounds, OutBoundingShape.WorldClipBounds);
		}
	}
	else
	{
		EffectiveGridBounds = OutBoundingShape.WorldClipBounds;
	}

	// A null context keeps the sampler from logging against the compute graph element. Any user facing issue is reported from IsKernelDataValid instead.
	return OutSamplerData.Initialize(/*Context=*/nullptr, EffectiveGridBounds, SurfaceData->GetTransform());
}

bool UPCGSurfaceSamplerKernel::IsKernelDataValid(const UPCGDataBinding* InBinding, FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGSurfaceSamplerKernel::IsKernelDataValid);

	if (!Super::IsKernelDataValid(InBinding, InContext))
	{
		return false;
	}

	if (!InBinding)
	{
		return true;
	}

	const UPCGSettings* Settings = GetSettings();
	const FPCGKernelParams* KernelParams = InBinding->GetCachedKernelParams(this);
	if (KernelParams && !KernelParams->GetValueBool(GET_MEMBER_NAME_CHECKED(UPCGSurfaceSamplerSettings, bUnbounded)))
	{
		const IPCGGraphExecutionSource* ExecutionSource = InBinding->GetExecutionSource();
		FBoundingShape BoundingShape;
		if (ExecutionSource)
		{
			BoundingShape = FBoundingShape::Create(Cast<UPCGSpatialData>(ExecutionSource->GetExecutionState().GetSelfData()));
		}

		if (!BoundingShape.WorldClipBounds.IsValid)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, LOCTEXT("UnsupportedBoundingShape", "GPU Surface Sampler only supports box volumes. Use a box volume, enable Unbounded, or execute on the CPU."));
			return false;
		}
	}

	const TArray<int32> DataIndices = InBinding->GetPinInputDataIndices(this, PCGSurfaceSamplerConstants::SurfaceLabel);
	const FPCGDataCollection& InputCollection = InBinding->GetInputDataCollection();

	if (DataIndices.Num() > 1)
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, Settings, LOCTEXT("TooManySurfaces", "Only a single surface can be sampled when executing on the GPU."));
		return false;
	}

	if (DataIndices.Num() == 1 && InputCollection.TaggedData.IsValidIndex(DataIndices[0]))
	{
		const UPCGData* Data = InputCollection.TaggedData[DataIndices[0]].Data;
		const UPCGLandscapeData* LandscapeData = Cast<UPCGLandscapeData>(Data);

		if (!LandscapeData)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, LOCTEXT("UnsupportedSurface", "Only landscape surfaces can be sampled when executing on the GPU."));
			return false;
		}

		if (LandscapeData->IsUsingMetadata())
		{
			UE_LOGF(LogPCG, Verbose, "Surface Sampler: Landscape layer weights are not written when executing on the GPU.");
		}
	}

	const TSharedPtr<const FPCGDataCollectionDesc> OutputDesc = InBinding->GetCachedKernelPinDataDesc(this, PCGPinConstants::DefaultOutputLabel, /*bIsInput=*/false);

	if (OutputDesc && PCGComputeHelpers::IsBufferSizeTooLarge(PCGComputeHelpers::ComputeSizeBytes(OutputDesc), /*bInLogError=*/false))
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, Settings, LOCTEXT("TooManyPoints", "Tried to generate too many points. Reduce Points Per Squared Meter or the sampling bounds."));
		return false;
	}

	return true;
}

TSharedPtr<const FPCGDataCollectionDesc> UPCGSurfaceSamplerKernel::ComputeOutputBindingDataDesc(FName InOutputPinLabel, UPCGDataBinding* InBinding) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGSurfaceSamplerKernel::ComputeOutputBindingDataDesc);
	check(InBinding);

	if (!ensure(InOutputPinLabel == PCGPinConstants::DefaultOutputLabel))
	{
		return nullptr;
	}

	TSharedPtr<FPCGDataCollectionDesc> OutDesc = FPCGDataCollectionDesc::MakeShared();

	PCGSurfaceSampler::FSurfaceSamplerData SamplerData;
	FBoundingShape BoundingShape;

	if (!BuildSamplerData(InBinding, SamplerData, BoundingShape))
	{
		// Nothing to sample. Emitting no data mirrors the empty output the CPU element produces in this case.
		return OutDesc;
	}

	FPCGDataDesc& DataDesc = OutDesc->GetDataDescriptionsMutable().Emplace_GetRef(EPCGDataType::Point, SamplerData.CellCount);
	DataDesc.AllocateProperties(EPCGPointNativeProperties::Transform | EPCGPointNativeProperties::Density | EPCGPointNativeProperties::Seed);

	// Forward the tags of the sampled surface.
	const TArray<int32> DataIndices = InBinding->GetPinInputDataIndices(this, PCGSurfaceSamplerConstants::SurfaceLabel);
	const FPCGDataCollection& InputCollection = InBinding->GetInputDataCollection();

	if (!DataIndices.IsEmpty() && InputCollection.TaggedData.IsValidIndex(DataIndices[0]))
	{
		const TArray<FString>& StringTable = InBinding->GetStringTable();

		for (const FString& Tag : InputCollection.TaggedData[DataIndices[0]].Tags)
		{
			const int32 StringKey = StringTable.IndexOfByKey(Tag);

			if (StringKey != INDEX_NONE)
			{
				DataDesc.AddUniqueTagStringKey(StringKey);
			}
		}
	}

	return OutDesc;
}

int UPCGSurfaceSamplerKernel::ComputeThreadCount(const UPCGDataBinding* InBinding) const
{
	const TSharedPtr<const FPCGDataCollectionDesc> OutputDesc = InBinding->GetCachedKernelPinDataDesc(this, PCGPinConstants::DefaultOutputLabel, /*bIsInput=*/false);
	return ensure(OutputDesc) ? OutputDesc->ComputeTotalElementCount() : 0;
}

#if WITH_EDITOR
void UPCGSurfaceSamplerKernel::CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalInputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	TObjectPtr<UPCGSurfaceSamplerDataInterface> NodeDI = InOutContext.NewObject_AnyThread<UPCGSurfaceSamplerDataInterface>(InObjectOuter);
	NodeDI->SetProducerKernel(this);

	OutDataInterfaces.Add(NodeDI);
}

bool UPCGSurfaceSamplerKernel::PerformStaticValidation()
{
	bool bValid = Super::PerformStaticValidation();

	const UPCGNode* Node = GetNode();
	if (!Node)
	{
		return bValid;
	}

	const UPCGPin* BoundingShapePin = Node->GetInputPin(PCGSurfaceSamplerConstants::BoundingShapeLabel);

	// BoundingShape pin is rejected because we don't support arbitrary shapes on the GPU.
	if (BoundingShapePin && BoundingShapePin->IsConnected())
	{
		AddStaticLogEntry(LOCTEXT("BoundingShapeUnsupported", "The Bounding Shape input is not supported when executing on the GPU. Disconnect it and either enable Unbounded or rely on the actor bounds."), EPCGKernelLogVerbosity::Error);
		bValid = false;
	}

	if (const UPCGPin* SurfacePin = Node->GetInputPin(PCGSurfaceSamplerConstants::SurfaceLabel))
	{
		for (const UPCGEdge* Edge : SurfacePin->Edges)
		{
			const UPCGPin* UpstreamPin = Edge ? Edge->InputPin.Get() : nullptr;

			// Reject pins which don't carry a Landscape.
			if (UpstreamPin && !UpstreamPin->Properties.AllowedTypes.Intersects(EPCGDataType::Landscape))
			{
				AddStaticLogEntry(LOCTEXT("NonLandscapeSurface", "Only landscape surfaces can be sampled when executing on the GPU."), EPCGKernelLogVerbosity::Error);
				bValid = false;
				break;
			}
		}
	}

	return bValid;
}
#endif // WITH_EDITOR

void UPCGSurfaceSamplerKernel::GetInputPins(TArray<FPCGPinProperties>& OutPins) const
{
	OutPins.Emplace(PCGSurfaceSamplerConstants::SurfaceLabel, EPCGDataType::Landscape);
}

void UPCGSurfaceSamplerKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point);
}

#undef LOCTEXT_NAMESPACE
