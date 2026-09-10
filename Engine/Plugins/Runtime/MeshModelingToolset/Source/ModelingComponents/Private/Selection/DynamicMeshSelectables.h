// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "RenderGraphResources.h"
#include "Selections/GeometrySelection.h"
#include "Templates/Function.h"
#include "Templates/RefCounting.h"
#include "Templates/SharedPointer.h"
#include "Templates/TypeHash.h"
#include "Templates/UniquePtr.h"

class FRDGBuilder;
struct FDynamicMeshChangeInfo;

PREDECLARE_GEOMETRY(class FDynamicMesh3);

namespace UE::Geometry
{

class FDynamicMeshSelectables;

bool IsDeformationOnlyChange(const FDynamicMeshChangeInfo& ChangeInfo);

DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDynamicMeshSelectablesChanged,
	const FDynamicMeshChangeInfo&, FDynamicMeshSelectables&);

struct FDynamicMeshSelectableModeData
{
	EGeometryTopologyType SelectionTopologyType = EGeometryTopologyType::Triangle;
	EGeometryElementType SelectionElementType = EGeometryElementType::Vertex;

	int32 NumSelectables = 0;
	int32 NumRenderables = 0;
	uint32 NumMeshVertsPerRenderable = 0;

	TArray<uint32> VertexIDPerRenderableVertex;
	TArray<uint32> SelectablePerRenderable;
	TArray<int32> SelectablePerMeshID;
};

class FDynamicMeshSelectableModeRenderData
{
public:
	explicit FDynamicMeshSelectableModeRenderData(const FDynamicMeshSelectableModeData& ModeData)
		: SelectionTopologyType(ModeData.SelectionTopologyType)
		, SelectionElementType(ModeData.SelectionElementType)
		, NumSelectables(ModeData.NumSelectables)
		, NumRenderables(ModeData.NumRenderables)
		, NumMeshVertsPerRenderable(ModeData.NumMeshVertsPerRenderable)
	{
	}

	const EGeometryTopologyType SelectionTopologyType;
	const EGeometryElementType SelectionElementType;
	const int32 NumSelectables;
	const int32 NumRenderables;
	const uint32 NumMeshVertsPerRenderable;

	bool IsValid() const
	{
		return NumRenderables > 0 && PositionPerRenderableVertex.IsValid();
	}

	void UploadModeData_RenderThread(
		FRDGBuilder& GraphBuilder, TConstArrayView<uint32> InVertexIDPerRenderableVertex,
		TConstArrayView<uint32> InSelectablePerRenderable);

	void DerivePositions_RenderThread(FRDGBuilder& GraphBuilder, FRDGBufferRef PositionPerVertexID);

	FRDGBufferRef RegisterPositionPerRenderableVertex_RenderThread(FRDGBuilder& GraphBuilder) const;

	FRDGBufferRef RegisterSelectablePerRenderable_RenderThread(FRDGBuilder& GraphBuilder) const;

private:
	TRefCountPtr<FRDGPooledBuffer> VertexIDPerRenderableVertex;
	TRefCountPtr<FRDGPooledBuffer> SelectablePerRenderable;
	TRefCountPtr<FRDGPooledBuffer> PositionPerRenderableVertex;
};

using FDynamicMeshSelectableModeRenderDataRef = TSharedRef<FDynamicMeshSelectableModeRenderData, ESPMode::ThreadSafe>;
using FDynamicMeshSelectableModeRenderDataPtr = TSharedPtr<FDynamicMeshSelectableModeRenderData, ESPMode::ThreadSafe>;

struct FDynamicMeshSelectableBitMaskGPU
{
	FDynamicMeshSelectableBitMaskGPU(
		EGeometryTopologyType InTopologyType, EGeometryElementType InElementType, int32 InNumSelectables)
		: SelectionTopologyType(InTopologyType)
		, SelectionElementType(InElementType)
		, NumSelectables(InNumSelectables)
	{
	}

	const EGeometryTopologyType SelectionTopologyType;
	const EGeometryElementType SelectionElementType;
	const int32 NumSelectables;

	int32 NumWords() const
	{
		return FMath::Max(1, FMath::DivideAndRoundUp(NumSelectables, 32));
	}

	FRDGBufferRef AllocateForFill_RenderThread(FRDGBuilder& GraphBuilder);

	FRDGBufferRef Register_RenderThread(FRDGBuilder& GraphBuilder) const;

private:
	TRefCountPtr<FRDGPooledBuffer> Buffer;
};

using FDynamicMeshSelectableBitMaskGPURef = TSharedRef<FDynamicMeshSelectableBitMaskGPU, ESPMode::ThreadSafe>;
using FDynamicMeshSelectableBitMaskGPUPtr = TSharedPtr<FDynamicMeshSelectableBitMaskGPU, ESPMode::ThreadSafe>;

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

	explicit FDynamicMeshSelectables(TUniqueFunction<const FDynamicMesh3*()> InGetMeshFunc);
	FDynamicMeshSelectables(const FDynamicMeshSelectables&) = delete;
	FDynamicMeshSelectables& operator=(const FDynamicMeshSelectables&) = delete;

	void HandleMeshChanged(const FDynamicMeshChangeInfo& ChangeInfo);

	FOnDynamicMeshSelectablesChanged& OnChanged()
	{
		return Changed;
	}

	void UploadPositions();

	FDynamicMeshSelectableModeRenderDataRef GetModeRenderData(const FSelectionMode& Mode);

	FDynamicMeshSelectableBitMaskGPURef MakeMask(const FGeometrySelection& Selection);

private:
	static FDynamicMeshSelectableModeData BuildTriangleVertexModeData(const FDynamicMesh3& Mesh);
	static TArray<uint32> BuildMaskWords(
		const FDynamicMeshSelectableModeData& ModeData, const FGeometrySelection& Selection, int32 NumWords);

	const FDynamicMeshSelectableModeData& BuildModeData(const FSelectionMode& Mode);
	TArray<float> BuildPositionPerVertexID() const;

	TUniqueFunction<const FDynamicMesh3*()> GetMeshFunc;
	TMap<FSelectionMode, TUniquePtr<FDynamicMeshSelectableModeData>> ModeDatas;
	TMap<FSelectionMode, FDynamicMeshSelectableModeRenderDataRef> ModeRenderDatas;
	FOnDynamicMeshSelectablesChanged Changed;
};

} // namespace UE::Geometry
