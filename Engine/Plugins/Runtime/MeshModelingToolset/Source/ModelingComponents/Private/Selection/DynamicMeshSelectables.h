// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "RenderGraphFwd.h"
#include "RenderGraphResources.h"
#include "Selections/GeometrySelection.h"
#include "Templates/Function.h"
#include "Templates/RefCounting.h"
#include "Templates/SharedPointer.h"
#include "Templates/TypeHash.h"
#include "Templates/UniquePtr.h"

class FRDGBuilder;
class FSceneView;
struct FDynamicMeshChangeInfo;

PREDECLARE_GEOMETRY(class FDynamicMesh3);
PREDECLARE_GEOMETRY(class FGroupTopology);

namespace UE::Geometry
{

class FDynamicMeshSelectables;
struct FDynamicMeshSelectableOverlayInputs;
struct FDynamicMeshSelectableVisibilityInputs;
struct FDynamicMeshSelectionVisibilityBuffer;

using FDynamicMeshSelectableOverlayLayers = TArray<FRDGTextureRef, TInlineAllocator<2>>;

bool IsDeformationOnlyChange(const FDynamicMeshChangeInfo& ChangeInfo);

DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDynamicMeshSelectablesChanged,
	const FDynamicMeshChangeInfo&, FDynamicMeshSelectables&);

struct FDynamicMeshSelectableModeData
{
	struct FRenderData
	{
		explicit FRenderData(int32 InNumSelectables)
			: NumSelectables(InNumSelectables)
		{
		}

		const int32 NumSelectables;

		TRefCountPtr<FRDGPooledBuffer> TrianglePositions;

		TFunction<void(
			FRDGBuilder&, const FDynamicMeshSelectableVisibilityInputs&,
			const FDynamicMeshSelectionVisibilityBuffer&, FRDGBufferRef)> AddSelectableVisibilityPassesFunc;
		TFunction<FDynamicMeshSelectableOverlayLayers(
			FRDGBuilder&, const FSceneView&, const FDynamicMeshSelectableOverlayInputs&)> AddOverlayPassesFunc;
	};

	using FRenderDataRef = TSharedRef<FRenderData, ESPMode::ThreadSafe>;
	using FRenderDataPtr = TSharedPtr<FRenderData, ESPMode::ThreadSafe>;

	explicit FDynamicMeshSelectableModeData(int32 InNumSelectables)
		: NumSelectables(InNumSelectables)
		, RenderData(MakeShared<FRenderData, ESPMode::ThreadSafe>(InNumSelectables))
	{
	}

	const int32 NumSelectables;

	const FRenderDataRef RenderData;
};

struct FDynamicMeshSelectableBitMaskGPU
{
	explicit FDynamicMeshSelectableBitMaskGPU(int32 InWordCount)
		: WordCount(InWordCount)
	{
	}

	int32 NumWords() const
	{
		return WordCount;
	}

	FRDGBufferRef AllocateForFill_RenderThread(FRDGBuilder& GraphBuilder);

	FRDGBufferRef Register_RenderThread(FRDGBuilder& GraphBuilder) const;

private:
	const int32 WordCount;

	TRefCountPtr<FRDGPooledBuffer> Buffer;
};

using FDynamicMeshSelectableBitMaskGPURef = TSharedRef<FDynamicMeshSelectableBitMaskGPU, ESPMode::ThreadSafe>;
using FDynamicMeshSelectableBitMaskGPUPtr = TSharedPtr<FDynamicMeshSelectableBitMaskGPU, ESPMode::ThreadSafe>;

struct FDynamicMeshSelectableSoftWeightsGPU
{
	explicit FDynamicMeshSelectableSoftWeightsGPU(int32 InMaxVertexID)
		: MaxVertexID(InMaxVertexID)
	{
	}

	int32 GetMaxVertexID() const
	{
		return MaxVertexID;
	}

	FRDGBufferRef AllocateForFill_RenderThread(FRDGBuilder& GraphBuilder);

	FRDGBufferRef Register_RenderThread(FRDGBuilder& GraphBuilder) const;

private:
	const int32 MaxVertexID;

	TRefCountPtr<FRDGPooledBuffer> Buffer;
};

using FDynamicMeshSelectableSoftWeightsGPURef = TSharedRef<FDynamicMeshSelectableSoftWeightsGPU, ESPMode::ThreadSafe>;
using FDynamicMeshSelectableSoftWeightsGPUPtr = TSharedPtr<FDynamicMeshSelectableSoftWeightsGPU, ESPMode::ThreadSafe>;

class FDynamicMeshSelectables
{
public:
	struct FSelectionMode
	{
		EGeometryTopologyType TopologyType = EGeometryTopologyType::Triangle;
		EGeometryElementType ElementType = EGeometryElementType::Vertex;

		FSelectionMode() = default;

		FSelectionMode(EGeometryTopologyType InTopologyType, EGeometryElementType InElementType)
			: TopologyType(InTopologyType)
			, ElementType(InElementType)
		{
		}

		explicit FSelectionMode(const FGeometrySelection& Selection)
			: TopologyType(Selection.TopologyType)
			, ElementType(Selection.ElementType)
		{
		}

		bool operator==(const FSelectionMode& Other) const
		{
			return TopologyType == Other.TopologyType && ElementType == Other.ElementType;
		}

		bool operator!=(const FSelectionMode& Other) const
		{
			return (*this == Other) == false;
		}

		friend uint32 GetTypeHash(const FSelectionMode& Mode)
		{
			return HashCombine(::GetTypeHash((uint8)Mode.TopologyType), ::GetTypeHash((uint8)Mode.ElementType));
		}
	};

	static bool IsGPUSupported();
	static bool IsModeSupported(const FSelectionMode& Mode);

	FDynamicMeshSelectables(
		TUniqueFunction<const FDynamicMesh3*()> InGetMeshFunc,
		TUniqueFunction<const FGroupTopology*()> InGetGroupTopologyFunc);
	FDynamicMeshSelectables(const FDynamicMeshSelectables&) = delete;
	FDynamicMeshSelectables& operator=(const FDynamicMeshSelectables&) = delete;

	void HandleMeshChanged(const FDynamicMeshChangeInfo& ChangeInfo);

	FOnDynamicMeshSelectablesChanged& OnChanged()
	{
		return Changed;
	}

	const FDynamicMeshSelectableModeData& GetOrBuildModeData(const FSelectionMode& Mode);

	FDynamicMeshSelectableBitMaskGPURef MakeMask(const FGeometrySelection& Selection);

	FDynamicMeshSelectableSoftWeightsGPURef MakeSoftWeights(const FGeometrySelection& Selection);

private:
	struct FMeshData
	{
		class FRenderData
		{
		public:
			void UploadTopology_RenderThread(FRDGBuilder& GraphBuilder, TConstArrayView<uint32> MeshVertexIDs);
			void UploadPositions_RenderThread(FRDGBuilder& GraphBuilder, TConstArrayView<float> Positions);

			FRDGBufferRef RegisterPositions_RenderThread(FRDGBuilder& GraphBuilder) const;

			TRefCountPtr<FRDGPooledBuffer> PositionPerVertexID;

			TRefCountPtr<FRDGPooledBuffer> MeshIndexBuffer;
			TRefCountPtr<FRDGPooledBuffer> VertexPositionsPerTriangleCorner;

			TRefCountPtr<FRDGPooledBuffer> VertexIDPerSelectableVertex;
			TRefCountPtr<FRDGPooledBuffer> VertexPositionsPerSelectableVertex;

			TRefCountPtr<FRDGPooledBuffer> VertexIDPairPerSelectableEdge;
			TRefCountPtr<FRDGPooledBuffer> VertexPositionsPerSelectableEdge;

			TRefCountPtr<FRDGPooledBuffer> VertexIDPerSelectablePolygroupCorner;
			TRefCountPtr<FRDGPooledBuffer> VertexPositionsPerSelectablePolygroupCorner;

			TRefCountPtr<FRDGPooledBuffer> VertexIDPairPerPolygroupEdgeSegment;
			TRefCountPtr<FRDGPooledBuffer> VertexPositionsPerPolygroupEdgeSegment;

			TRefCountPtr<FRDGPooledBuffer> SelectableVertexPerPoint;
			TRefCountPtr<FRDGPooledBuffer> SelectableVertexPairPerSelectableEdge;

			TRefCountPtr<FRDGPooledBuffer> SelectableEdgePerLine;
			TRefCountPtr<FRDGPooledBuffer> SelectableEdgePerTriangleEdge;

			TRefCountPtr<FRDGPooledBuffer> SelectableFacePerTriangle;
			TRefCountPtr<FRDGPooledBuffer> SelectableFacePairPerSelectableEdge;

			TRefCountPtr<FRDGPooledBuffer> SelectablePolygroupCornerPerPoint;
			TRefCountPtr<FRDGPooledBuffer> SelectablePolygroupCornerPairPerPolygroupEdgeSegment;

			TRefCountPtr<FRDGPooledBuffer> SelectablePolygroupEdgePerSegment;
			TRefCountPtr<FRDGPooledBuffer> PolygroupEdgeSegmentPerTriangleEdge;

			TRefCountPtr<FRDGPooledBuffer> SelectablePolygroupFacePerTriangle;
			TRefCountPtr<FRDGPooledBuffer> SelectablePolygroupFacePairPerPolygroupEdgeSegment;
		};

		using FRenderDataRef = TSharedRef<FRenderData, ESPMode::ThreadSafe>;
		using FRenderDataPtr = TSharedPtr<FRenderData, ESPMode::ThreadSafe>;

		TArray<int32> SelectableVertexPerMeshID;
		TArray<int32> SelectableEdgePerMeshID;
		TArray<int32> SelectableFacePerMeshID;

		TArray<int32> SelectablePerCornerID;
		TArray<int32> SelectablePerGroupEdgeID;

		TMap<int32, int32> GroupIDToSelectable;

		TMap<FSelectionMode, TUniquePtr<FDynamicMeshSelectableModeData>> ModeDatas;

		FRenderDataPtr RenderData;

		int32 ConvertGeoSelectionIDToSelectable(
			const FSelectionMode& Mode, FGeoSelectionID SelectionIdentifier, const FDynamicMesh3* Mesh) const;
	};

	TUniquePtr<FDynamicMeshSelectableModeData> BuildTriangleVertexModeData(const FDynamicMesh3& Mesh);
	TUniquePtr<FDynamicMeshSelectableModeData> BuildTriangleEdgeModeData(const FDynamicMesh3& Mesh);
	TUniquePtr<FDynamicMeshSelectableModeData> BuildTriangleFaceModeData(const FDynamicMesh3& Mesh);

	TUniquePtr<FDynamicMeshSelectableModeData> BuildPolygroupVertexModeData(const FDynamicMesh3& Mesh, const FGroupTopology& Topology);
	TUniquePtr<FDynamicMeshSelectableModeData> BuildPolygroupEdgeModeData(const FDynamicMesh3& Mesh, const FGroupTopology& Topology);
	TUniquePtr<FDynamicMeshSelectableModeData> BuildPolygroupFaceModeData(const FDynamicMesh3& Mesh, const FGroupTopology& Topology);

	void UploadPositions();

	FMeshData::FRenderDataRef GetOrBuildMeshRenderData();

	TArray<float> BuildPositionPerVertexID() const;

	TUniqueFunction<const FDynamicMesh3*()> GetMeshFunc;
	TUniqueFunction<const FGroupTopology*()> GetGroupTopologyFunc;

	FMeshData MeshData;

	FOnDynamicMeshSelectablesChanged Changed;
};

} // namespace UE::Geometry
