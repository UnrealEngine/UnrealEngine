// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphDefinitions.h"
#include "RenderGraphResources.h"
#include "RHIResources.h"
#include "SceneRenderingAllocator.h"

class FSkeletalMeshLODRenderData;

namespace UE::SkinningCache::RecomputeTangents
{
	enum class EMode : uint8
	{
		Off = 0,
		AllSections = 1,
		FlaggedSections = 2,
	};

	struct FConfig
	{
		EMode Mode = EMode::Off;
		bool bIsDuplicateMergingEnabled = false;

		bool operator==(const FConfig& Other) const = default;
	};

	/** r.Skinning.Cache.RecomputeTangents and r.Skinning.Cache.RecomputeTangents.UseDuplicatedVertices. */
	FConfig ReadConfig();

	struct FSection
	{
		FRHIShaderResourceView* DuplicatedVertices = nullptr;
		FRHIShaderResourceView* DuplicatedVertexRanges = nullptr;

		uint32 FirstIndex = 0;
		uint32 NumTriangles = 0;
		uint32 FirstVertex = 0;
		uint32 NumVertices = 0;

		uint8 ColorMaskChannel = 0;
		bool bIsFlagged = false;
		bool bHasDuplicatedVertices = false;
	};

	bool IsSectionRecomputed(EMode Mode, const FSection& Section);

	/**
	 * A LOD's recompute inputs. Sections stay empty when the LOD has no index or texture coordinate views (it keeps skinned tangents).
	 * Colors is null without a vertex color per vertex.
	 */
	struct FSource
	{
		TArray<FSection> Sections;

		FRHIShaderResourceView* Indices = nullptr;
		FRHIShaderResourceView* TexCoords = nullptr;
		FRHIShaderResourceView* Colors = nullptr;

		uint32 NumVertices = 0;
		uint32 NumTriangles = 0;
		uint32 NumTexCoords = 0;
	};

	FSource MakeSource(const FSkeletalMeshLODRenderData& LODData);

	/** A LOD's adjacency. Buffer and View are set once its build passes are added. */
	struct FAdjacency : public FRefCountedObject
	{
		TRefCountPtr<FRDGPooledBuffer> Buffer;
		FShaderResourceViewRHIRef View;
	};

	using FAdjacencyRef = TRefCountPtr<const FAdjacency>;

	/** Recomputes the tangents of one section of the entries a slot write range skins. */
	struct FGatherDispatch
	{
		FAdjacencyRef Adjacency;
		FRHIShaderResourceView* Indices = nullptr;
		FRHIShaderResourceView* TexCoords = nullptr;
		FRHIShaderResourceView* Colors = nullptr;
		FRHIShaderResourceView* SourceTangents = nullptr;
		FSection Section;

		uint32 FirstSlotWrite = 0;
		uint32 NumSlotWrites = 0;
		uint32 NumVertices = 0;
		uint32 NumPoseBytes = 0;
		uint32 NumTexCoords = 0;

		bool bHasHighPrecisionTangents = false;
		bool bIsMergingDuplicates = false;
	};

	/**
	 * Recomputes, in one pass, the tangents of the skinned (not held) entries of every dispatch from their current positions,
	 * after the passes that wrote Output. BuiltAdjacencies are the adjacency buffers built by this graph.
	 */
	void AddGatherPass(
		FRDGBuilder& GraphBuilder,
		ERDGPassFlags PassFlags,
		const TArray<FGatherDispatch, SceneRenderingAllocator>& GatherDispatches,
		TConstArrayView<FRDGBufferRef> BuiltAdjacencies,
		FRDGBufferRef SlotWrites,
		FRDGBufferRef Output);

	/** Adjacency layout in 32-bit words: NumVertices + 1 offsets into the triangle lists, then each vertex's triangles in ascending order. */
	uint32 GetNumAdjacencyWords(uint32 NumVertices, uint32 NumTriangles);

	/**
	 * Builds the adjacency of a 16 or 32-bit index view into a new typed uint buffer.
	 * A vertex repeated in a degenerate triangle lists the triangle once; triangles with an out-of-range index are skipped.
	 */
	FRDGBufferRef AddBuildAdjacencyPasses(
		FRDGBuilder& GraphBuilder,
		FRHIShaderResourceView* Indices,
		uint32 NumVertices,
		uint32 NumTriangles);
}
