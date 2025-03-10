// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Array.h"
#include "Math/IntPoint.h"
#include "Math/UnrealMathSSE.h"
#include "Misc/AssertionMacros.h"
#include "MuR/Layout.h"
#include "MuR/Mesh.h"
#include "MuR/MeshPrivate.h"
#include "MuR/MeshBufferSet.h"
#include "MuR/MutableMath.h"
#include "MuR/Operations.h"
#include "MuR/ParametersPrivate.h"
#include "MuR/Platform.h"
#include "MuR/Ptr.h"
#include "MuR/RefCounted.h"
#include "MuR/System.h"
#include "MuT/AST.h"
#include "MuT/ASTOpConditional.h"
#include "MuT/ASTOpConstantResource.h"
#include "MuT/ASTOpMeshApplyPose.h"
#include "MuT/ASTOpMeshApplyShape.h"
#include "MuT/ASTOpMeshBindShape.h"
#include "MuT/ASTOpMeshClipDeform.h"
#include "MuT/ASTOpMeshClipMorphPlane.h"
#include "MuT/ASTOpMeshClipWithMesh.h"
#include "MuT/ASTOpMeshExtractLayoutBlocks.h"
#include "MuT/ASTOpMeshFormat.h"
#include "MuT/ASTOpMeshMorphReshape.h"
#include "MuT/ASTOpMeshTransform.h"
#include "MuT/ASTOpMeshDifference.h"
#include "MuT/ASTOpMeshMorph.h"
#include "MuT/ASTOpMeshAddTags.h"
#include "MuT/ASTOpSwitch.h"
#include "MuT/ASTOpReferenceResource.h"
#include "MuT/CodeGenerator.h"
#include "MuT/CodeGenerator_FirstPass.h"
#include "MuT/CompilerPrivate.h"
#include "MuT/ErrorLog.h"
#include "MuT/NodeImageProject.h"
#include "MuT/NodeLayout.h"
#include "MuT/NodeMesh.h"
#include "MuT/NodeMeshApplyPose.h"
#include "MuT/NodeMeshClipDeform.h"
#include "MuT/NodeMeshClipMorphPlane.h"
#include "MuT/NodeMeshClipWithMesh.h"
#include "MuT/NodeMeshConstant.h"
#include "MuT/NodeMeshFormat.h"
#include "MuT/NodeMeshFragment.h"
#include "MuT/NodeMeshMakeMorph.h"
#include "MuT/NodeMeshMorph.h"
#include "MuT/NodeMeshReshape.h"
#include "MuT/NodeMeshSwitch.h"
#include "MuT/NodeMeshTable.h"
#include "MuT/NodeMeshTransform.h"
#include "MuT/NodeMeshVariation.h"
#include "MuT/NodeMeshParameter.h"
#include "MuT/NodeScalar.h"
#include "MuT/Table.h"
#include "MuT/TablePrivate.h"


namespace mu
{
	class Node;

	template<typename T>
	struct TArray2D
	{
		int32 SizeX = 0;
		int32 SizeY = 0;
		TArray<T> Data;

		void Init(const T& Value, int32 InSizeX, int32 InSizeY)
		{
			SizeX = InSizeX;
			SizeY = InSizeY;
			Data.Init(Value, SizeX*SizeY );
		}

		inline const T& Get(int32 X, int32 Y) const
		{
			check(X >= 0 && X < SizeX);
			check(Y >= 0 && Y < SizeY);
			return Data[SizeX * Y + X];
		}

		inline void Set(int32 X, int32 Y, const T& Value)
		{
			check(X >= 0 && X < SizeX);
			check(Y >= 0 && Y < SizeY);
			Data[SizeX * Y + X] = Value;
		}

	};

    //---------------------------------------------------------------------------------------------
	void CodeGenerator::PrepareMeshForLayout( const FGeneratedLayout& GeneratedLayout,
		TSharedPtr<FMesh> Mesh,
		int32 LayoutChannel,
		const void* ErrorContext,
		const FMeshGenerationStaticOptions& StaticMeshOptions,
		const FMeshGenerationDynamicOptions& DynamicMeshOptions,
		bool bUseAbsoluteBlockIds
		) const
	{
		// This can run in any thread.

		MUTABLE_CPUPROFILER_SCOPE(PrepareMeshForLayout);

		if (Mesh->GetVertexCount() == 0)
		{
			return;
		}

		// The layout must have block ids.
		check(GeneratedLayout.Layout->Blocks.IsEmpty() || GeneratedLayout.Layout->Blocks[0].Id != FLayoutBlock::InvalidBlockId);

		// 
		TSharedPtr<const FLayout> Layout = GeneratedLayout.Layout;
		Mesh->AddLayout(Layout);

		const int32 NumVertices = Mesh->GetVertexCount();
		const int32 NumBlocks = Layout->GetBlockCount();

		// Find block ids for each block in the grid. Calculate a grid size that contains all blocks
		FIntPoint LayoutGrid = Layout->GetGridSize();
		FIntPoint WorkingGrid = LayoutGrid;
		for (const FSourceLayoutBlock& Block: GeneratedLayout.Source->Blocks)
		{
			WorkingGrid.X = FMath::Max(WorkingGrid.X, Block.Min.X + Block.Size.X );
			WorkingGrid.Y = FMath::Max(WorkingGrid.Y, Block.Min.Y + Block.Size.Y );
		}


		TArray2D<int32> GridBlockBlockId;
		GridBlockBlockId.Init(MAX_uint16, WorkingGrid.X, WorkingGrid.Y);

		// 
		TArray<box<FVector2f>> BlockRects;
		BlockRects.SetNumUninitialized(NumBlocks);

		// Create an array of block index per cell
		TArray<int32> OverlappingBlocks;
		for (int32 BlockIndex = 0; BlockIndex < NumBlocks; ++BlockIndex)
		{
			bool bBlockHasMask = GeneratedLayout.Source->Blocks[BlockIndex].Mask != nullptr;

			// Fill the block rect
			FIntVector2 Min = Layout->Blocks[BlockIndex].Min;
			FIntVector2 Size = Layout->Blocks[BlockIndex].Size;

			box<FVector2f>& BlockRect = BlockRects[BlockIndex];
			BlockRect.min[0] = float(Min.X) / float(LayoutGrid.X);
			BlockRect.min[1] = float(Min.Y) / float(LayoutGrid.Y);
			BlockRect.size[0] = float(Size.X) / float(LayoutGrid.X);
			BlockRect.size[1] = float(Size.Y) / float(LayoutGrid.Y);

			// Fill the block index per cell array
			// Ignore the block in this stage if it has a mask, because blocks with masks will very likely overlap other blocks
			if (!bBlockHasMask)
			{
				for (uint16 Y = Min.Y; Y < Min.Y + Size.Y; ++Y)
				{
					for (uint16 X = Min.X; X < Min.X + Size.X; ++X)
					{
						if (GridBlockBlockId.Get(X,Y) == MAX_uint16)
						{
							GridBlockBlockId.Set(X,Y, BlockIndex);
						}
						else
						{
							OverlappingBlocks.AddUnique(BlockIndex);
						}
					}
				}
			}
		}


		// Notify Overlapping layout blocks
		if (!OverlappingBlocks.IsEmpty())
		{
			FString Msg = FString::Printf(TEXT("Source mesh has %d layout block overlapping in LOD %d"), OverlappingBlocks.Num() + 1, StaticMeshOptions.LODIndex );
			ErrorLog->Add(Msg, ELMT_WARNING, ErrorContext);
		}

		// Get the information about the texture coordinates channel
		int32 TexCoordsBufferIndex = -1;
		int32 TexCoordsChannelIndex = -1;
		Mesh->GetVertexBuffers().FindChannel(EMeshBufferSemantic::TexCoords, LayoutChannel, &TexCoordsBufferIndex, &TexCoordsChannelIndex);


		if (TexCoordsBufferIndex<0 || TexCoordsChannelIndex<0)
		{
			// This is actually fine when using shared materials across LODs
			FString Msg = FString::Printf(TEXT("LOD %d : Trying to generate layout for missing UV channel %d. No layout blocks generated."), StaticMeshOptions.LODIndex, LayoutChannel);
			ErrorLog->Add(Msg, ELMT_INFO, ErrorContext);
			return;
		}

		check(TexCoordsBufferIndex >= 0);
		check(TexCoordsChannelIndex >= 0);

		const FMeshBufferChannel& TexCoordsChannel = Mesh->VertexBuffers.Buffers[TexCoordsBufferIndex].Channels[TexCoordsChannelIndex];
		check(TexCoordsChannel.Semantic == EMeshBufferSemantic::TexCoords);

		uint8* TexCoordData = Mesh->GetVertexBuffers().GetBufferData(TexCoordsBufferIndex);
		int32 elemSize = Mesh->GetVertexBuffers().GetElementSize(TexCoordsBufferIndex);
		int32 channelOffset = TexCoordsChannel.Offset;
		TexCoordData += channelOffset;

		// Get a copy of the UVs as FVector2f to work with them. 
		TArray<FVector2f> TexCoords;
		{
			TexCoords.SetNumUninitialized(NumVertices);

			bool bNonNormalizedUVs = false;
			const bool bIsOverlayLayout = GeneratedLayout.Layout->GetLayoutPackingStrategy() == mu::EPackStrategy::Overlay;

			const uint8* pVertices = TexCoordData;
			for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
			{
				FVector2f& UV = TexCoords[VertexIndex];
				if (TexCoordsChannel.Format == EMeshBufferFormat::Float32)
				{
					UV = *((FVector2f*)pVertices);
				}
				else if (TexCoordsChannel.Format == EMeshBufferFormat::Float16)
				{
					const FFloat16* pUV = reinterpret_cast<const FFloat16*>(pVertices);
					UV = FVector2f(float(pUV[0]), float(pUV[1]));
				}

				// Check that UVs are normalized. If not, clamp the values and throw a warning.
				if (DynamicMeshOptions.bNormalizeUVs && !bIsOverlayLayout
					&& (UV[0] < 0.f || UV[0] > 1.f || UV[1] < 0.f || UV[1] > 1.f))
				{
					UV[0] = FMath::Clamp(UV[0], 0.f, 1.f);
					UV[1] = FMath::Clamp(UV[1], 0.f, 1.f);
					bNonNormalizedUVs = true;
				}

				pVertices += elemSize;
			}

			// Mutable does not support non-normalized UVs
			if (bNonNormalizedUVs && !bIsOverlayLayout)
			{
				FString Msg = FString::Printf(TEXT("Source mesh has non-normalized UVs in LOD %d"), StaticMeshOptions.LODIndex);
				ErrorLog->Add(Msg, ELMT_WARNING, ErrorContext);
			}
		}


		const int32 NumTriangles = Mesh->GetIndexCount() / 3;
		TArray<FTriangleInfo> Triangles;

		// Vertices mapped to unique vertex index
		TArray<int32> CollapsedVertices;

		// Vertex to face map used to speed up connectivity building
		TMultiMap<int32, uint32> VertexToFaceMap;

		// Find Unique Vertices
		if (DynamicMeshOptions.bClampUVIslands)
		{
			VertexToFaceMap.Reserve(NumVertices);
			Triangles.SetNumUninitialized(NumTriangles);

			MeshCreateCollapsedVertexMap(Mesh.Get(), CollapsedVertices);
		}

		TArray<int32> ConflictiveTriangles;

		const uint32 MaxGridX = DynamicMeshOptions.bNormalizeUVs ? MAX_uint32 : WorkingGrid.X - 1;
		const uint32 MaxGridY = DynamicMeshOptions.bNormalizeUVs ? MAX_uint32 : WorkingGrid.Y - 1;

		// Allocate the per-vertex layout block data
		TArray<uint16> LayoutData;
		constexpr uint16 NullBlockId = MAX_uint16 - 1;
		LayoutData.Init(NullBlockId, NumVertices);

		UntypedMeshBufferIteratorConst ItIndices(Mesh->GetIndexBuffers(), EMeshBufferSemantic::VertexIndex);
		for (int32 TriangleIndex = 0;  TriangleIndex < NumTriangles; ++TriangleIndex)
		{
			uint32 Index0 = ItIndices.GetAsUINT32();
			++ItIndices;
			uint32 Index1 = ItIndices.GetAsUINT32();
			++ItIndices;
			uint32 Index2 = ItIndices.GetAsUINT32();
			++ItIndices;

			auto AssignOneVertex = 
				[LayoutGrid, MaxGridX, MaxGridY, NumBlocks, Layout, &GeneratedLayout, &GridBlockBlockId, &TexCoords, &LayoutData]
				(int32 VertexIndex)
				{
					uint16& BlockIndex = LayoutData[VertexIndex];

					// Was it previously assigned?
					if (BlockIndex != NullBlockId)
					{
						return BlockIndex;
					}

					FVector2f UV = TexCoords[VertexIndex];

					int32 VertexWorkingGridX = FMath::Clamp(LayoutGrid.X * UV[0], 0, LayoutGrid.X - 1);
					int32 VertexWorkingGridY = FMath::Clamp(LayoutGrid.Y * UV[1], 0, LayoutGrid.Y - 1);

					// First: Assign the vertices to masked blocks in order
					for (int32 CandidateBlockIndex = 0; CandidateBlockIndex < NumBlocks; ++CandidateBlockIndex)
					{
						const mu::FImage* Mask = GeneratedLayout.Source->Blocks[CandidateBlockIndex].Mask.Get();
						if (Mask)
						{
							// First discard with block limits.
							FIntVector2 Min = Layout->Blocks[CandidateBlockIndex].Min;
							FIntVector2 Size = Layout->Blocks[CandidateBlockIndex].Size;

							bool bInBlock = 
								(VertexWorkingGridX >= Min.X && VertexWorkingGridX < Min.X + Size.X)
								&&
								(VertexWorkingGridY >= Min.Y && VertexWorkingGridY < Min.Y + Size.Y);

							if (bInBlock)
							{
								// TODO: This always clamps the UVs
								FVector2f SampleUV;
								SampleUV.X = FMath::Fmod(UV.X, 1.0);
								SampleUV.Y = FMath::Fmod(UV.Y, 1.0);

								FVector4f MaskValue = Mask->Sample(SampleUV);
								if (MaskValue.X > 0.5f)
								{
									BlockIndex = CandidateBlockIndex;
									break;
								}
							}
						}
					}

					// Second: Assign to non-masked blocks if not assigned yet
					if (BlockIndex == NullBlockId)
					{
						uint32 ClampedX = FMath::Min<uint32>(MaxGridX, FMath::Max<uint32>(0, VertexWorkingGridX));
						uint32 ClampedY = FMath::Min<uint32>(MaxGridY, FMath::Max<uint32>(0, VertexWorkingGridY));
						BlockIndex = GridBlockBlockId.Get(ClampedX, ClampedY);
					}
					return BlockIndex;
				};

			const uint16 BlockIndexV0 = AssignOneVertex(Index0);
			const uint16 BlockIndexV1 = AssignOneVertex(Index1);
			const uint16 BlockIndexV2 = AssignOneVertex(Index2);

			if (DynamicMeshOptions.bClampUVIslands)
			{
				if (BlockIndexV0 != BlockIndexV1 || BlockIndexV0 != BlockIndexV2)
				{
					ConflictiveTriangles.Add(TriangleIndex);
				}

				FTriangleInfo& Triangle = Triangles[TriangleIndex];

				Triangle.Indices[0] = Index0;
				Triangle.Indices[1] = Index1;
				Triangle.Indices[2] = Index2;
				Triangle.CollapsedIndices[0] = CollapsedVertices[Index0];
				Triangle.CollapsedIndices[1] = CollapsedVertices[Index1];
				Triangle.CollapsedIndices[2] = CollapsedVertices[Index2];

				Triangle.BlockIndices[0] = BlockIndexV0;
				Triangle.BlockIndices[1] = BlockIndexV1;
				Triangle.BlockIndices[2] = BlockIndexV2;
				Triangle.bUVsFixed = false;

				VertexToFaceMap.Add(Triangle.CollapsedIndices[0], TriangleIndex);
				VertexToFaceMap.Add(Triangle.CollapsedIndices[1], TriangleIndex);
				VertexToFaceMap.Add(Triangle.CollapsedIndices[2], TriangleIndex);
			}
		}

		// Clamp UV islands to the predominant block of each island. Will only happen if bClampUVIslands is true.
		for (int32 ConflictiveTriangleIndex : ConflictiveTriangles)
		{
			FTriangleInfo& Triangle = Triangles[ConflictiveTriangleIndex];

			// Skip the ones that have been fixed already
			if (Triangle.bUVsFixed)
			{
				continue;
			}

			// Find triangles from the same UV Island
			TArray<uint32> TriangleIndices;
			GetUVIsland(Triangles, ConflictiveTriangleIndex, TriangleIndices, TexCoords, VertexToFaceMap);

			// Get predominant BlockId != MAX_uint16
			TArray<uint32> NumVerticesPerBlock;
			NumVerticesPerBlock.SetNumZeroed(NumBlocks);

			for (int32 TriangleIndex : TriangleIndices)
			{
				FTriangleInfo& OtherTriangle = Triangles[TriangleIndex];
				for (int32 VertexIndex = 0; VertexIndex < 3; ++VertexIndex)
				{
					const uint16& BlockIndex = OtherTriangle.BlockIndices[VertexIndex];
					if (BlockIndex != MAX_uint16)
					{
						NumVerticesPerBlock[BlockIndex]++;
					}
				}
			}

			uint16 BlockIndex = 0;
			uint32 CurrentMaxVertices = 0;
			for (int32 Index = 0; Index < NumBlocks; ++Index)
			{
				if (NumVerticesPerBlock[Index] > CurrentMaxVertices)
				{
					BlockIndex = Index;
					CurrentMaxVertices = NumVerticesPerBlock[Index];
				}
			}

			// Get the limits of the predominant block rect
			const FLayoutBlock& LayoutBlock = Layout->Blocks[BlockIndex];

			const float SmallNumber = 0.000001;
			const float MinX = ((float)LayoutBlock.Min.X) / (float)LayoutGrid.X + SmallNumber;
			const float MinY = ((float)LayoutBlock.Min.Y) / (float)LayoutGrid.Y + SmallNumber;
			const float MaxX = (((float)LayoutBlock.Size.X + LayoutBlock.Min.X) / (float)LayoutGrid.X) - 2 * SmallNumber;
			const float MaxY = (((float)LayoutBlock.Size.Y + LayoutBlock.Min.Y) / (float)LayoutGrid.Y) - 2 * SmallNumber;

			// Iterate triangles and clamp the UVs
			for (int32 TriangleIndex : TriangleIndices)
			{
				FTriangleInfo& OtherTriangle = Triangles[TriangleIndex];

				for (int8 VertexIndex = 0; VertexIndex < 3; ++VertexIndex)
				{
					if (OtherTriangle.BlockIndices[VertexIndex] == BlockIndex)
					{
						continue;
					}

					OtherTriangle.BlockIndices[VertexIndex] = BlockIndex;

					// Clamp UVs to the block they are assigned to
					const int32 UVIndex = OtherTriangle.Indices[VertexIndex];
					FVector2f& UV = TexCoords[UVIndex];
					UV[0] = FMath::Clamp(UV[0], MinX, MaxX);
					UV[1] = FMath::Clamp(UV[1], MinY, MaxY);
					LayoutData[UVIndex] = BlockIndex;
				}

				OtherTriangle.bUVsFixed = true;
			}
		}

		// Warn about vertices without a block id
		check(StaticMeshOptions.LODIndex>=0);
		int32 FirstLODToIgnoreWarnings = GeneratedLayout.Source->FirstLODToIgnoreWarnings;
		if (FirstLODToIgnoreWarnings == -1 || StaticMeshOptions.LODIndex < FirstLODToIgnoreWarnings)
		{
			TArray<float> UnassignedUVs;
			UnassignedUVs.Reserve(NumVertices / 100);

			const FVector2f* UVs = TexCoords.GetData();
			for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
			{
				if (LayoutData[VertexIndex] == MAX_uint16)
				{
					UnassignedUVs.Add((*(UVs + VertexIndex))[0]);
					UnassignedUVs.Add((*(UVs + VertexIndex))[1]);
				}
			}

			if (!UnassignedUVs.IsEmpty())
			{
				FString Msg = FString::Printf(TEXT("Source mesh has %d vertices not assigned to any layout block in LOD %d"), UnassignedUVs.Num(), StaticMeshOptions.LODIndex);

				ErrorLogMessageAttachedDataView AttachedDataView;
				AttachedDataView.UnassignedUVs = UnassignedUVs.GetData();
				AttachedDataView.UnassignedUVsSize = UnassignedUVs.Num();

				ErrorLog->Add(Msg, AttachedDataView, ELMT_WARNING, ErrorContext);
			}
		}

		// Create the layout block vertex buffer
		uint8* LayoutBufferPtr = nullptr;
		{
			const int32 LayoutBufferIndex = Mesh->GetVertexBuffers().GetBufferCount();
			Mesh->GetVertexBuffers().SetBufferCount(LayoutBufferIndex + 1);

			// TODO
			check(Layout->GetBlockCount() < MAX_uint16);
			const EMeshBufferSemantic LayoutSemantic = EMeshBufferSemantic::LayoutBlock;
			const int32 LayoutSemanticIndex = int32(LayoutChannel);
			const EMeshBufferFormat LayoutFormat = bUseAbsoluteBlockIds ? EMeshBufferFormat::UInt64 : EMeshBufferFormat::UInt16;
			const int32 LayoutComponents = 1;
			const int32 LayoutOffset = 0;
			int32 ElementSize = bUseAbsoluteBlockIds ? sizeof(uint64) : sizeof(uint16);
			Mesh->GetVertexBuffers().SetBuffer
			(
				LayoutBufferIndex,
				ElementSize,
				1,
				&LayoutSemantic, &LayoutSemanticIndex,
				&LayoutFormat, &LayoutComponents,
				&LayoutOffset
			);
			LayoutBufferPtr = Mesh->GetVertexBuffers().GetBufferData(LayoutBufferIndex);
		}

		// Copy UVs back to the mesh
		{
			uint8* pVertices = TexCoordData;
			FVector2f* UVs = TexCoords.GetData();

			for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
			{
				FVector2f& UV = TexCoords[VertexIndex];

				uint16 LayoutBlockIndex = LayoutData[VertexIndex];
				if (Layout->Blocks.IsValidIndex(LayoutBlockIndex))
				{
					uint64 LayoutBlockId = Layout->Blocks[LayoutBlockIndex].Id;

					UV = BlockRects[LayoutBlockIndex].Homogenize(UV);

					// Replace block index by the actual id of the block
					if (bUseAbsoluteBlockIds)
					{
						uint64* Ptr = reinterpret_cast<uint64*>(LayoutBufferPtr) + VertexIndex;
						*Ptr = LayoutBlockId;
					}
					else
					{
						uint16* Ptr = reinterpret_cast<uint16*>(LayoutBufferPtr) + VertexIndex;
						*Ptr = uint16(LayoutBlockId & 0xffff);
					}
				}
				else
				{
					// Map vertices without block
					if (bUseAbsoluteBlockIds)
					{
						uint64* Ptr = reinterpret_cast<uint64*>(LayoutBufferPtr) + VertexIndex;
						*Ptr = DynamicMeshOptions.bEnsureAllVerticesHaveLayoutBlock ? 0 : std::numeric_limits<uint64>::max();
					}
					else
					{
						uint16* Ptr = reinterpret_cast<uint16*>(LayoutBufferPtr) + VertexIndex;
						*Ptr = DynamicMeshOptions.bEnsureAllVerticesHaveLayoutBlock ? 0 : std::numeric_limits<uint16>::max();
					}
				}

				// Copy UVs
				if (TexCoordsChannel.Format == EMeshBufferFormat::Float32)
				{
					FVector2f* pUV = reinterpret_cast<FVector2f*>(pVertices);
					*pUV = UV;
				}
				else if (TexCoordsChannel.Format == EMeshBufferFormat::Float16)
				{
					FFloat16* pUV = reinterpret_cast<FFloat16*>(pVertices);
					pUV[0] = FFloat16(UV[0]);
					pUV[1] = FFloat16(UV[1]);
				}

				pVertices += elemSize;
			}
		}
	}
	

    //---------------------------------------------------------------------------------------------
	FMeshTask CodeGenerator::GenerateMesh(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const Ptr<const NodeMesh>& InUntypedNode)
    {
        if (!InUntypedNode)
        {
            return UE::Tasks::MakeCompletedTask<FMeshGenerationResult>(FMeshGenerationResult());
        }

		const NodeMesh* Node = InUntypedNode.get();

        // Generate for each different type of node
		FMeshTask Result;
		switch (Node->GetType()->Type)
		{
		case Node::EType::MeshConstant: Result = GenerateMesh_Constant(StaticOptions, InOptions, static_cast<const NodeMeshConstant*>(Node)); break;
		case Node::EType::MeshFormat: Result = GenerateMesh_Format(StaticOptions, InOptions, static_cast<const NodeMeshFormat*>(Node)); break;
		case Node::EType::MeshMorph: Result = GenerateMesh_Morph(StaticOptions, InOptions, static_cast<const NodeMeshMorph*>(Node)); break;
		case Node::EType::MeshMakeMorph: Result = GenerateMesh_MakeMorph(StaticOptions, InOptions, static_cast<const NodeMeshMakeMorph*>(Node)); break;
		case Node::EType::MeshFragment: Result = GenerateMesh_Fragment(StaticOptions, InOptions, static_cast<const NodeMeshFragment*>(Node)); break;
		case Node::EType::MeshSwitch: Result = GenerateMesh_Switch(StaticOptions, InOptions, static_cast<const NodeMeshSwitch*>(Node)); break;
		case Node::EType::MeshTransform: Result = GenerateMesh_Transform(StaticOptions, InOptions, static_cast<const NodeMeshTransform*>(Node)); break;
		case Node::EType::MeshClipMorphPlane: Result = GenerateMesh_ClipMorphPlane(StaticOptions, InOptions, static_cast<const NodeMeshClipMorphPlane*>(Node)); break;
		case Node::EType::MeshClipWithMesh: Result = GenerateMesh_ClipWithMesh(StaticOptions, InOptions, static_cast<const NodeMeshClipWithMesh*>(Node)); break;
		case Node::EType::MeshApplyPose: Result = GenerateMesh_ApplyPose(StaticOptions, InOptions, static_cast<const NodeMeshApplyPose*>(Node)); break;
		case Node::EType::MeshVariation: Result = GenerateMesh_Variation(StaticOptions, InOptions, static_cast<const NodeMeshVariation*>(Node)); break;
		case Node::EType::MeshTable: Result = GenerateMesh_Table(StaticOptions, InOptions, static_cast<const NodeMeshTable*>(Node)); break;
		case Node::EType::MeshReshape: Result = GenerateMesh_Reshape(StaticOptions, InOptions, static_cast<const NodeMeshReshape*>(Node)); break;
		case Node::EType::MeshClipDeform: Result = GenerateMesh_ClipDeform(StaticOptions, InOptions, static_cast<const NodeMeshClipDeform*>(Node)); break;
		case Node::EType::MeshParameter: Result = GenerateMesh_Parameter(StaticOptions, InOptions, static_cast<const NodeMeshParameter*>(Node)); break;
		default: check(false);
		}

		return Result;
    }


	FMeshTask CodeGenerator::GenerateMesh_Morph( const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshMorph* Node )
    {
		Ptr<ASTOp> FactorOp;

        // Factor
        if (Node->Factor )
        {
			FScalarGenerationResult ParamResult;
			GenerateScalar(ParamResult, StaticOptions, Node->Factor.get());
			FactorOp = ParamResult.op;
        }
        else
        {
            // This argument is required
			FactorOp = GenerateMissingScalarCode(TEXT("Morph factor"), 0.5f, Node->GetMessageContext());
        }

		TArray<UE::Tasks::FTask, TInlineAllocator<4>> Requisites;

        // Base
		FMeshTask BaseTask;
        if (Node->Base )
        {
			BaseTask = GenerateMesh(StaticOptions, InOptions, Node->Base );
			Requisites.Add(BaseTask);
        }
        else
        {
            // This argument is required
            ErrorLog->Add( "Mesh morph base node is not set.", ELMT_ERROR, Node->GetMessageContext());
			return UE::Tasks::MakeCompletedTask<FMeshGenerationResult>();
        }        

		if (!Node->Morph)
		{
			return BaseTask;
		}

		FMeshTask TargetTask;
        {
			FMeshGenerationStaticOptions TargetStaticOptions = StaticOptions;
			TargetStaticOptions.ActiveTags.Empty();
			FMeshOptionsTask TargetOptionsTask = UE::Tasks::Launch( TEXT("MutableMorphOptions"),
				[BaseTask, InOptions]() mutable
				{
					FMeshGenerationDynamicOptions TargetOptions = InOptions.GetResult();
					TargetOptions.bLayouts = false;

					// We need to override the layouts with the layouts that were generated for the base to make
					// sure that we get the correct mesh when generating the target
					FMeshGenerationResult BaseResult = BaseTask.GetResult();
					TargetOptions.OverrideLayouts = BaseResult.GeneratedLayouts;

					return TargetOptions;
				},
				UE::Tasks::Prerequisites( BaseTask, InOptions )
				);

			TargetTask = GenerateMesh(TargetStaticOptions, TargetOptionsTask, Node->Morph);
        }

		return UE::Tasks::Launch(TEXT("MutableMorph"),
			[BaseTask, TargetTask, Node, FactorOp]() mutable
			{
				FMeshGenerationResult BaseResult = BaseTask.GetResult();
				FMeshGenerationResult TargetResult = TargetTask.GetResult();

				Ptr<ASTOpMeshMorph> OpMorph = new ASTOpMeshMorph();
				OpMorph->Factor = FactorOp;
				OpMorph->Base = BaseTask.GetResult().MeshOp;
				OpMorph->Target = TargetTask.GetResult().MeshOp;

				const bool bReshapeEnabled = Node->bReshapeSkeleton || Node->bReshapePhysicsVolumes;

				Ptr<ASTOpMeshMorphReshape> OpMorphReshape;
				if (bReshapeEnabled)
				{
					Ptr<ASTOpMeshBindShape> OpBind = new ASTOpMeshBindShape();
					Ptr<ASTOpMeshApplyShape> OpApply = new ASTOpMeshApplyShape();

					// Setting bReshapeVertices to false the bind op will remove all mesh members except 
					// PhysicsBodies and the Skeleton.
					OpBind->bReshapeVertices = false;
					OpBind->bApplyLaplacian = false;
					OpBind->bRecomputeNormals = false;
					OpBind->bReshapeSkeleton = Node->bReshapeSkeleton;
					OpBind->BonesToDeform = Node->BonesToDeform;
					OpBind->bReshapePhysicsVolumes = Node->bReshapePhysicsVolumes;
					OpBind->PhysicsToDeform = Node->PhysicsToDeform;
					OpBind->BindingMethod = static_cast<uint32>(EShapeBindingMethod::ReshapeClosestProject);

					OpBind->Mesh = BaseResult.MeshOp;
					OpBind->Shape = BaseResult.MeshOp;

					OpApply->bReshapeVertices = OpBind->bReshapeVertices;
					OpApply->bRecomputeNormals = OpBind->bRecomputeNormals;
					OpApply->bReshapeSkeleton = OpBind->bReshapeSkeleton;
					OpApply->bReshapePhysicsVolumes = OpBind->bReshapePhysicsVolumes;

					OpApply->Mesh = OpBind;
					OpApply->Shape = OpMorph;

					OpMorphReshape = new ASTOpMeshMorphReshape();
					OpMorphReshape->Morph = OpMorph;
					OpMorphReshape->Reshape = OpApply;
				}

				FMeshGenerationResult Result;
				if (OpMorphReshape)
				{
					Result.MeshOp = OpMorphReshape;
				}
				else
				{
					Result.MeshOp = OpMorph;
				}

				Result.BaseMeshOp = BaseResult.BaseMeshOp;
				Result.GeneratedLayouts = BaseResult.GeneratedLayouts;

				return Result;
			},
			UE::Tasks::Prerequisites(BaseTask, TargetTask)
		);
	}


	FMeshTask CodeGenerator::GenerateMesh_MakeMorph(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshMakeMorph* Node )
    {
		if (!Node->Base)
		{
			// This argument is required
			ErrorLog->Add("Mesh make morph base node is not set.", ELMT_ERROR, Node->GetMessageContext());
			return UE::Tasks::MakeCompletedTask<FMeshGenerationResult>();
		}

		if (!Node->Target)
		{
			// This argument is required
			ErrorLog->Add("Mesh make morph target node is not set.", ELMT_ERROR, Node->GetMessageContext());
			return UE::Tasks::MakeCompletedTask<FMeshGenerationResult>();
		}

        // Base
		FMeshTask BaseTask;
        {
			FMeshOptionsTask BaseOptionsTask = UE::Tasks::Launch(TEXT("MutableMorphBaseOptions"),
				[InOptions]() mutable
				{
					FMeshGenerationDynamicOptions Result = InOptions.GetResult();
					Result.bLayouts = false;
					return Result;
				},
				InOptions
			);

			FMeshGenerationStaticOptions BaseStaticOptions = StaticOptions;
			BaseTask = GenerateMesh(BaseStaticOptions, BaseOptionsTask, Node->Base );
        }

        // Target
		FMeshTask TargetTask;
		{
			FMeshGenerationStaticOptions TargetStaticOptions = StaticOptions;
			TargetStaticOptions.ActiveTags.Empty();

			FMeshOptionsTask TargetOptionsTask = UE::Tasks::Launch(TEXT("MutableMorphTargetOptions"),
				[InOptions]() mutable
				{
					FMeshGenerationDynamicOptions Result = InOptions.GetResult();
					Result.bLayouts = false;
					Result.OverrideLayouts.Empty();
					return Result;
				},
				InOptions
			);

			TargetTask = GenerateMesh(TargetStaticOptions, TargetOptionsTask, Node->Target );
        }

		return UE::Tasks::Launch(TEXT("MutableMakeMorph"),
			[BaseTask, TargetTask, Node]() mutable
			{
				Ptr<ASTOpMeshDifference> op = new ASTOpMeshDifference();

				// \todo Texcoords are broken?
				op->bIgnoreTextureCoords = true;

				// UE only has position and normal morph data, optimize for this case if indicated. 
				if (Node->bOnlyPositionAndNormal)
				{
					op->Channels = { {static_cast<uint8>(EMeshBufferSemantic::Position), 0}, {static_cast<uint8>(EMeshBufferSemantic::Normal), 0} };
				}

				FMeshGenerationResult BaseResult = BaseTask.GetResult();
				op->Base = BaseResult.MeshOp;

				FMeshGenerationResult TargetResult = TargetTask.GetResult();
				op->Target = TargetResult.MeshOp;

				FMeshGenerationResult Result;
				Result.MeshOp = op;
				Result.BaseMeshOp = BaseResult.BaseMeshOp;
				Result.GeneratedLayouts = BaseResult.GeneratedLayouts;
				return Result;
			},
			UE::Tasks::Prerequisites(BaseTask, TargetTask)
			);
	}


	FMeshTask CodeGenerator::GenerateMesh_Fragment(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshFragment* Node )
    {
		if (!Node->SourceMesh)
		{
			// This argument is required
			ErrorLog->Add("Mesh fragment source is not set.", ELMT_ERROR, Node->GetMessageContext());
			return UE::Tasks::MakeCompletedTask<FMeshGenerationResult>();
		}

		TSharedPtr<const FLayout> Layout;
		if (Node->Layout)
		{
			// Generate the layout with blocks to extract
			Layout = GenerateLayout(Node->Layout, 0);
		}

		FMeshTask SourceTask;
		{
			FMeshOptionsTask SourceOptionsTask = UE::Tasks::Launch(TEXT("MutableMeshFragmentOptions"),
				[InOptions, Layout, Node]() mutable
				{
					FMeshGenerationDynamicOptions Result = InOptions.GetResult();
					Result.bLayouts = true;
					Result.bEnsureAllVerticesHaveLayoutBlock = false;
					if (Layout)
					{
						Result.OverrideLayouts.Empty();
						Result.OverrideLayouts.Add({ Layout, Node->Layout });
					}
					return Result;
				},
				InOptions
			);

			SourceTask = GenerateMesh(StaticOptions, SourceOptionsTask, Node->SourceMesh);
		}

		return UE::Tasks::Launch(TEXT("MutableMeshFragment"),
			[SourceTask, Node]() mutable
			{
				FMeshGenerationResult SourceResult = SourceTask.GetResult();

				Ptr<ASTOpMeshExtractLayoutBlocks> op = new ASTOpMeshExtractLayoutBlocks();
				op->LayoutIndex = (uint16)Node->LayoutIndex;
				op->Source = SourceResult.MeshOp;

				FMeshGenerationResult Result;
				Result.MeshOp = op;
				Result.BaseMeshOp = SourceResult.BaseMeshOp;
				Result.GeneratedLayouts = SourceResult.GeneratedLayouts;
				return Result;
			},
			UE::Tasks::Prerequisites(SourceTask)
		);
	}


	FMeshTask CodeGenerator::GenerateMesh_Switch(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshSwitch* Node )
    {
        if (Node->Options.Num() == 0)
        {
            // No options in the switch!
            // TODO
			return UE::Tasks::MakeCompletedTask<FMeshGenerationResult>();
		}

		Ptr<ASTOp> Variable;
        if (Node->Parameter )
        {
			FScalarGenerationResult ParamResult;
			GenerateScalar(ParamResult, StaticOptions, Node->Parameter.get());
			Variable = ParamResult.op;
		}
        else
        {
            // This argument is required
			Variable = GenerateMissingScalarCode(TEXT("Switch variable"), 0.0f, Node->GetMessageContext());
        }

		Ptr<ASTOpSwitch> SwitchOp = new ASTOpSwitch();
		SwitchOp->type = EOpType::ME_SWITCH;
		SwitchOp->variable = Variable;

        // Options
		bool bFirstValidConnectionFound = false;
		FMeshOptionsTask CurrentTargetOptions = InOptions;
		TArray<FMeshTask> OptionTasks;
		TArray<int16> OptionIndices;
		OptionTasks.Reserve(Node->Options.Num());
		OptionIndices.Reserve(Node->Options.Num());
		for ( int32 OptionIndex=0; OptionIndex< Node->Options.Num(); ++OptionIndex)
        {
            if (Node->Options[OptionIndex] )
            {								
				FMeshTask BranchTask = GenerateMesh(StaticOptions, CurrentTargetOptions, Node->Options[OptionIndex] );
				OptionTasks.Emplace(BranchTask);
				OptionIndices.Emplace(int16(OptionIndex));

				// Take the layouts from the first non-null connection.
				if (!bFirstValidConnectionFound)
				{
					bFirstValidConnectionFound = true;
				}

				// Separated in case the logic for bFirstValidConnectionFound gets more complex.
				if (bFirstValidConnectionFound)
				{
					CurrentTargetOptions = UE::Tasks::Launch(TEXT("MutableMeshSwitchOptions"),
						[InOptions, BranchTask]() mutable
						{
							FMeshGenerationDynamicOptions Result = InOptions.GetResult();
							Result.OverrideLayouts = BranchTask.GetResult().GeneratedLayouts;
							return Result;
						},
						UE::Tasks::Prerequisites(InOptions, BranchTask)
					);
				}
			}
        }

		return UE::Tasks::Launch(TEXT("MutableMeshSwitch"),
			[SwitchOp, OptionTasks, OptionIndices]() mutable
			{
				FMeshGenerationResult Result;

				bool bFirstValidConnectionFound = false;
				for (int32 ValidOptionIndex = 0; ValidOptionIndex < OptionIndices.Num(); ++ValidOptionIndex)
				{
					FMeshGenerationResult BranchResult = OptionTasks[ValidOptionIndex].GetResult();
					if (!bFirstValidConnectionFound)
					{
						bFirstValidConnectionFound = true;
						Result = BranchResult;
					}

					Ptr<ASTOp> Branch = BranchResult.MeshOp;
					SwitchOp->cases.Emplace(OptionIndices[ValidOptionIndex], SwitchOp, Branch);
				}

				Result.MeshOp = SwitchOp;
				return Result;
			},
			OptionTasks
		);
    }


	FMeshTask CodeGenerator::GenerateMesh_Table(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshTable* TableNode)
	{
		Ptr<NodeMeshSwitch> SwitchNode;
		GenerateTableSwitchNode<NodeMeshTable, ETableColumnType::Mesh, NodeMesh, NodeMeshSwitch>(*TableNode, SwitchNode,
			[this] (const NodeMeshTable& node, int32 colIndex, int32 row, FErrorLog* pErrorLog) -> Ptr<NodeMesh>
			{
				const FTableValue& Cell = node.Table->GetPrivate()->Rows[row].Values[colIndex];
				TSharedPtr<mu::FMesh> pMesh = Cell.Mesh;
				
				if (!pMesh)
				{
					return nullptr;
				}

				Ptr<NodeMeshConstant> CellNode = new NodeMeshConstant();
				CellNode->Value = pMesh;

				// TODO Take into account layout strategy
				CellNode->Layouts = node.Layouts;

				CellNode->SetMessageContext(Cell.ErrorContext);
				CellNode->SourceDataDescriptor = node.SourceDataDescriptor;

				// Combine the SourceId of the node with the RowId to generate one shared between all resources from this row.
				// Hash collisions are allowed, since it is used to group resources, not to differentiate them.
				const uint32 RowId = node.Table->GetPrivate()->Rows[row].Id;
				CellNode->SourceDataDescriptor.SourceId = HashCombine(node.SourceDataDescriptor.SourceId, RowId);

				return CellNode;
			});

		return GenerateMesh(StaticOptions, InOptions, SwitchNode);
	}


	FMeshTask CodeGenerator::GenerateMesh_Variation(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshVariation* Node )
    {
		bool bFirstValidConnectionFound = false;
		FMeshOptionsTask VariationOptionsTask = InOptions;

		FMeshTask DefaultTask = UE::Tasks::MakeCompletedTask<FMeshGenerationResult>();

        // Default case
        if (Node->DefaultMesh )
        {
			DefaultTask = GenerateMesh(StaticOptions, InOptions, Node->DefaultMesh );
			bFirstValidConnectionFound = true;

			VariationOptionsTask = UE::Tasks::Launch(TEXT("MutableMeshVariationDefaultOptions"),
				[InOptions, DefaultTask]() mutable
				{
					FMeshGenerationDynamicOptions Result = InOptions.GetResult();
					Result.OverrideLayouts = DefaultTask.GetResult().GeneratedLayouts;
					return Result;
				},
				UE::Tasks::Prerequisites(InOptions, DefaultTask)
			);
        }

        // Process variations in reverse order, since conditionals are built bottom-up.
		TArray<FMeshTask> ReverseVariations;
		TArray<int32> ReverseVariationsIndices;
		ReverseVariations.Reserve(Node->Variations.Num());
		ReverseVariationsIndices.Reserve(Node->Variations.Num());

        for ( int32 VariationIndex = Node->Variations.Num()-1; VariationIndex >= 0; --VariationIndex)
        {
            int32 tagIndex = -1;
            const FString& tag = Node->Variations[VariationIndex].Tag;
            for ( int32 i = 0; i < FirstPass.Tags.Num(); ++i )
            {
                if ( FirstPass.Tags[i].Tag==tag)
                {
                    tagIndex = i;
                }
            }

            if ( tagIndex < 0 )
            {
                ErrorLog->Add( 
					FString::Printf(TEXT("Unknown tag found in mesh variation [%s]."), *tag),
					ELMT_WARNING,
					Node->GetMessageContext(),
					ELMSB_UNKNOWN_TAG
				);
                continue;
            }

            Ptr<ASTOp> variationMeshOp;
            if ( Node->Variations[VariationIndex].Mesh )
            {         
				FMeshTask BranchTask = GenerateMesh(StaticOptions, VariationOptionsTask, Node->Variations[VariationIndex].Mesh );

				ReverseVariations.Add(BranchTask);

                if ( !bFirstValidConnectionFound)
                {
					bFirstValidConnectionFound = true;

					VariationOptionsTask = UE::Tasks::Launch(TEXT("MutableMeshVariationOptions"),
						[InOptions, BranchTask]() mutable
						{
							FMeshGenerationDynamicOptions Result = InOptions.GetResult();
							Result.OverrideLayouts = BranchTask.GetResult().GeneratedLayouts;
							return Result;
						},
						UE::Tasks::Prerequisites(VariationOptionsTask, BranchTask)
					);
				}
            }
			else
			{

				ReverseVariations.Add(UE::Tasks::MakeCompletedTask<FMeshGenerationResult>());
			}
		
			ReverseVariationsIndices.Add(tagIndex);
		}
		
		TArray<UE::Tasks::FTask> Requisites;
		Requisites.Reserve(ReverseVariations.Num()+2);
		Requisites.Add(DefaultTask);
		Requisites.Append(ReverseVariations);

		return UE::Tasks::Launch(TEXT("MutableMeshVariation"),
			[this, Node, DefaultTask, ReverseVariations, ReverseVariationsIndices]() mutable
			{
				FMeshGenerationResult Result;
				Ptr<ASTOp> CurrentMeshOp;

				bool bFirstValidConnectionFound = false;

				// Default case
				if (Node->DefaultMesh)
				{
					Result = DefaultTask.GetResult();
					CurrentMeshOp = Result.MeshOp;
					bFirstValidConnectionFound = true;
				}

				for (int32 ReverseVariationIndex = 0; ReverseVariationIndex<ReverseVariations.Num(); ++ReverseVariationIndex)
				{
					int32 tagIndex = ReverseVariationsIndices[ReverseVariationIndex];

					FMeshGenerationResult VariationResult = ReverseVariations[ReverseVariationIndex].GetResult();

					Ptr<ASTOpConditional> Conditional = new ASTOpConditional;
					Conditional->type = EOpType::ME_CONDITIONAL;
					Conditional->no = CurrentMeshOp;
					Conditional->yes = VariationResult.MeshOp;
					Conditional->condition = FirstPass.Tags[tagIndex].GenericCondition;

					CurrentMeshOp = Conditional;
				}

				Result.MeshOp = CurrentMeshOp;
				return Result;
			},
			Requisites
		);

    }


	FMeshTask CodeGenerator::GenerateMesh_Constant(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshConstant* Node )
    {
		MUTABLE_CPUPROFILER_SCOPE(GenerateMesh_Constant);

		TSharedPtr<FMesh> Mesh = Node->Value;

		// True passthrough?
		if (Mesh && Mesh->IsReference() && !Mesh->IsForceLoad())
		{
			Ptr<ASTOpReferenceResource> ReferenceOp = new ASTOpReferenceResource();
			ReferenceOp->Type = EOpType::ME_REFERENCE;
			ReferenceOp->ID = Mesh->GetReferencedMesh();
			ReferenceOp->bForceLoad = false;

			FMeshGenerationResult Result;
			Result.BaseMeshOp = ReferenceOp;
			Result.MeshOp = ReferenceOp;

			// We won't be able to do anything with the passthrough mesh at compile time.
			//check(InOptions.OverrideLayouts.IsEmpty());
			return UE::Tasks::MakeCompletedTask<FMeshGenerationResult>(Result);
		}

        Ptr<ASTOpConstantResource> ConstantOp = new ASTOpConstantResource();
		ConstantOp->Type = EOpType::ME_CONSTANT;
		ConstantOp->SourceDataDescriptor = Node->SourceDataDescriptor;

		FMeshGenerationResult Result;
		Result.BaseMeshOp = ConstantOp;
		Result.MeshOp = ConstantOp;

		if (!Mesh)
		{
			// This data is required
			TSharedPtr<FMesh> EmptyMesh = MakeShared<FMesh>();
			ConstantOp->SetValue(EmptyMesh, CompilerOptions->OptimisationOptions.DiskCacheContext);
			EmptyMesh->MeshIDPrefix = ConstantOp->GetValueHash();

			// Log an error message
			ErrorLog->Add("Constant mesh not set.", ELMT_WARNING, Node->GetMessageContext());

			return UE::Tasks::MakeCompletedTask<FMeshGenerationResult>(Result);
		}

		TArray<UE::Tasks::FTask, TInlineAllocator<4>> Requisites;
		Requisites.Emplace(InOptions);

		TSharedPtr< TSharedPtr<FMesh> > ResolveMesh = MakeShared<TSharedPtr<FMesh>>();

		// Compile-time reference? Add task to resolve as requisite.
		if (Mesh->IsReference() && Mesh->IsForceLoad())
		{
			uint32 MeshID = Mesh->GetReferencedMesh();

			bool bRunImmediatlyIfPossible = IsInGameThread();
			FString Morph = Mesh->GetReferencedMorph();
			UE::Tasks::FTask ReferenceCompletion = CompilerOptions->OptimisationOptions.ReferencedMeshResourceProvider(MeshID, Morph, ResolveMesh, bRunImmediatlyIfPossible);
			Requisites.Emplace(ReferenceCompletion);
		}
		else
		{
			*ResolveMesh = Mesh;
		}

		// This task does the necessary processing of the mesh when it is available
		Ptr<const NodeMeshConstant> NodeCopy = Node;
		FMeshTask MeshProcessingTask = GenerateMeshConstantPipe.Launch( TEXT("MutableGenerateMeshConstant"),
			[ReferenceMesh=Mesh,ResolveMesh,Result,ConstantOp, StaticOptions, InOptions, NodeCopy,
			// This is read-only
			//CompilerOptions=this->CompilerOptions,
			this
			// This is read-write so it is protected with a mutex.
			//&GenerateMeshConstantState = this->GenerateMeshConstantState
			]() mutable
			{
				TSharedPtr<FMesh> Mesh = *ResolveMesh;

				if (!Mesh)
				{
					return FMeshGenerationResult();
				}

				// Separate the tags from the mesh
				TArray<FString> Tags = ReferenceMesh->Tags;
				if (!Mesh->Tags.IsEmpty())
				{
					Tags.Append(Mesh->Tags);
					TSharedPtr<FMesh> TaglessMesh = CloneOrTakeOver(Mesh);
					TaglessMesh->Tags.SetNum(0, EAllowShrinking::No);
					Mesh = TaglessMesh;
				}

				for (uint64 StreamedResource : ReferenceMesh->StreamedResources)
				{
					Mesh->StreamedResources.AddUnique(StreamedResource);
				}

				FMeshGenerationDynamicOptions Options = InOptions.GetResult();
				bool bIsOverridingLayouts = !Options.OverrideLayouts.IsEmpty();

				// Find out if we can (or have to) reuse a mesh that we have already generated.
				FGenerateMeshConstantState::FGeneratedConstantMesh DuplicateOf;
				uint32 ThisMeshHash = HashCombineFast(GetTypeHash(Mesh->GetVertexCount()), GetTypeHash(Mesh->GetIndexCount()));
				TSharedPtr<FMesh> ClonedMesh;
				{
					TArray<FGenerateMeshConstantState::FGeneratedConstantMesh>& CachedCandidates = GenerateMeshConstantState.GeneratedConstantMeshes.FindOrAdd(ThisMeshHash, {});
					for (const FGenerateMeshConstantState::FGeneratedConstantMesh& Candidate : CachedCandidates)
					{
						bool bCompareLayouts = Options.bLayouts && !bIsOverridingLayouts;

						if (Candidate.Mesh->IsSimilar(*Mesh, bCompareLayouts))
						{
							// If it is similar and we are overriding the layouts, we must compare the layouts of the candidate with the ones
							// we are using to override.
							if (bIsOverridingLayouts)
							{
								if (Candidate.Mesh->GetLayoutCount() != Options.OverrideLayouts.Num())
								{
									continue;
								}

								bool bLayoutsAreEqual = true;
								for (int32 l = 0; l < Candidate.Mesh->GetLayoutCount(); ++l)
								{
									bLayoutsAreEqual = (*Candidate.Mesh->GetLayout(l) == *Options.OverrideLayouts[l].Layout);
									if (!bLayoutsAreEqual)
									{
										break;
									}
								}

								if (!bLayoutsAreEqual)
								{
									continue;
								}
							}

							DuplicateOf = Candidate;
							break;
						}
					}

					if (!DuplicateOf.Mesh)
					{
						// We need to clone the mesh in the node because we will modify it.
						ClonedMesh = Mesh->Clone();
						ClonedMesh->EnsureSurfaceData();

						ConstantOp->SetValue(ClonedMesh, CompilerOptions->OptimisationOptions.DiskCacheContext);

						// Add the unique vertex ID prefix in all cases, since it is free memory-wise
						uint32 MeshIDPrefix = uint32(ConstantOp->GetValueHash());
						{
							// Ensure the ID group is unique
							bool bValid = false;
							do
							{
								bool bAlreadyPresent = false;
								GenerateMeshConstantState.UniqueVertexIDGroups.FindOrAdd(MeshIDPrefix, &bAlreadyPresent);
								bValid = !bAlreadyPresent && MeshIDPrefix != 0;
								if (!bValid)
								{
									++MeshIDPrefix;
								}
							} while (bValid);

							ClonedMesh->MeshIDPrefix = MeshIDPrefix;
						}

						// Add the constant data
						FGenerateMeshConstantState::FGeneratedConstantMesh MeshEntry;
						MeshEntry.Mesh = ClonedMesh;
						MeshEntry.LastMeshOp = ConstantOp;
						CachedCandidates.Add(MeshEntry);
					}
				}

				Ptr<ASTOp> LastMeshOp = ConstantOp;

				if (DuplicateOf.Mesh)
				{
					// Make sure the source layouts of the mesh are mapped to the layouts of the duplicated mesh.
					if (Options.bLayouts)
					{
						if (bIsOverridingLayouts)
						{
							Result.GeneratedLayouts = Options.OverrideLayouts;
						}
						else
						{
							for (int32 l = 0; l < DuplicateOf.Mesh->GetLayoutCount(); ++l)
							{
								TSharedPtr<const FLayout> DuplicatedLayout = DuplicateOf.Mesh->GetLayout(l);
								Result.GeneratedLayouts.Add({ DuplicatedLayout,0 });
							}
						}
					}

					LastMeshOp = DuplicateOf.LastMeshOp;
					ConstantOp = nullptr;
				}
				else
				{
					if (Options.bLayouts)
					{
						if (!bIsOverridingLayouts)
						{
							// Apply whatever transform is necessary for every layout
							for (int32 LayoutIndex = 0; LayoutIndex < NodeCopy->Layouts.Num(); ++LayoutIndex)
							{
								Ptr<NodeLayout> LayoutNode = NodeCopy->Layouts[LayoutIndex];
								if (!LayoutNode)
								{
									continue;
								}

								FGeneratedLayout GeneratedData;
								GeneratedData.Source = LayoutNode;
								GeneratedData.Layout = this->GenerateLayout(LayoutNode, ClonedMesh->MeshIDPrefix);
								const void* Context = Options.OverrideContext.Get(NodeCopy->GetMessageContext());

								bool bUseAbsoluteBlockIds = false;
								this->PrepareMeshForLayout(GeneratedData, ClonedMesh, LayoutIndex, Context, StaticOptions, Options, bUseAbsoluteBlockIds);

								Result.GeneratedLayouts.Add(GeneratedData);
							}
						}
						else
						{
							// We need to apply the transform of the layouts used to override
							for (int32 LayoutIndex = 0; LayoutIndex < Options.OverrideLayouts.Num(); ++LayoutIndex)
							{
								const FGeneratedLayout& OverrideData = Options.OverrideLayouts[LayoutIndex];
								TSharedPtr<const FLayout> GeneratedLayout = OverrideData.Layout;
								const void* Context = Options.OverrideContext.Get(NodeCopy->GetMessageContext());

								// In this case we need the layout block ids to use the ids in the parent layout, and not be prefixed with
								// the current mesh id prefix. For this reason we need them to be absolute.
								bool bUseAbsoluteBlockIds = true;
								this->PrepareMeshForLayout(OverrideData, ClonedMesh, LayoutIndex, Context, StaticOptions, Options, bUseAbsoluteBlockIds);

								Result.GeneratedLayouts.Add(OverrideData);
							}
						}
					}
				}

				Result.BaseMeshOp = LastMeshOp;

				// Add the tags operation
				if (Tags.Num())
				{
					Ptr<ASTOpMeshAddTags> AddTagsOp = new ASTOpMeshAddTags;
					AddTagsOp->Source = LastMeshOp;
					AddTagsOp->Tags = Tags;
					LastMeshOp = AddTagsOp;
				}

				Result.MeshOp = LastMeshOp;

				return Result;
			},
			Requisites);


		// Apply the modifier for the pre-normal operations stage.
		TArray<FirstPassGenerator::FModifier> Modifiers;
		constexpr bool bModifiersForBeforeOperations = true;
		this->GetModifiersFor(StaticOptions.ComponentId, StaticOptions.ActiveTags, bModifiersForBeforeOperations, Modifiers);

		// This task does the necessary processing of the mesh when it is available
		FMeshTask ApplyModifiersTask = ApplyMeshModifiers(Modifiers, StaticOptions, InOptions, MeshProcessingTask, INDEX_NONE, Node->GetMessageContext(), Node);

		return ApplyModifiersTask;
    }


	FMeshTask CodeGenerator::GenerateMesh_Format(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshFormat* Node )
    {
		if (!Node->Source)
		{
			// Put something there
			return GenerateMesh(StaticOptions, InOptions, new NodeMeshConstant());
		}

 		FMeshTask BaseTask = GenerateMesh(StaticOptions, InOptions, Node->Source);

		return UE::Tasks::Launch(TEXT("MutableMeshFormat"),
			[Node, BaseTask, CompilerOptions=CompilerOptions]() mutable
			{
				Ptr<ASTOpMeshFormat> op = new ASTOpMeshFormat();

				FMeshGenerationResult baseResult = BaseTask.GetResult();
				op->Source = baseResult.MeshOp;
				op->Flags = 0;

				TSharedPtr<FMesh> FormatMesh = MakeShared<FMesh>();

				if (Node->VertexBuffers.GetBufferCount())
				{
					op->Flags |= OP::MeshFormatArgs::Vertex;
					FormatMesh->VertexBuffers = Node->VertexBuffers;
				}

				if (Node->IndexBuffers.GetBufferCount())
				{
					op->Flags |= OP::MeshFormatArgs::Index;
					FormatMesh->IndexBuffers = Node->IndexBuffers;
				}

				if (Node->bOptimizeBuffers)
				{
					op->Flags |= OP::MeshFormatArgs::OptimizeBuffers;
				}

				Ptr<ASTOpConstantResource> cop = new ASTOpConstantResource();
				cop->Type = EOpType::ME_CONSTANT;
				cop->SetValue(FormatMesh, CompilerOptions->OptimisationOptions.DiskCacheContext);
				if (baseResult.BaseMeshOp)
				{
					cop->SourceDataDescriptor = baseResult.BaseMeshOp->GetSourceDataDescriptor();
				}
				op->Format = cop;

				FMeshGenerationResult Result;
				Result.MeshOp = op;
				Result.BaseMeshOp = baseResult.BaseMeshOp;
				Result.GeneratedLayouts = baseResult.GeneratedLayouts;

				return Result;
			},
			BaseTask
		);
    }


	FMeshTask CodeGenerator::GenerateMesh_Transform(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshTransform* Node )
    {
		if (!Node->Source)
		{
			// This argument is required
			ErrorLog->Add("Mesh transform base node is not set.", ELMT_ERROR, Node->GetMessageContext());
			return UE::Tasks::MakeCompletedTask<FMeshGenerationResult>();
		}

		FMeshTask SourceTask = GenerateMesh(StaticOptions, InOptions, Node->Source);

		Ptr<const NodeMeshTransform> NodeCopy = Node;
		return UE::Tasks::Launch(TEXT("MutableMeshTransform"),
			[NodeCopy, SourceTask, CompilerOptions = CompilerOptions]() mutable
			{
				FMeshGenerationResult SourceResult = SourceTask.GetResult();

				Ptr<ASTOpMeshTransform> TransformOp = new ASTOpMeshTransform();
				TransformOp->source = SourceResult.MeshOp;
				TransformOp->matrix = NodeCopy->Transform;

				FMeshGenerationResult Result = SourceResult;
				Result.MeshOp = TransformOp;
				return Result;
			},
			SourceTask
		);
     }


	FMeshTask CodeGenerator::GenerateMesh_ClipMorphPlane(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshClipMorphPlane* ClipNode )
    {
		if (!ClipNode->Source)
		{
			// This argument is required
			ErrorLog->Add("Mesh transform base node is not set.", ELMT_ERROR, ClipNode->GetMessageContext());
			return UE::Tasks::MakeCompletedTask<FMeshGenerationResult>();
		}

		FMeshTask SourceTask = GenerateMesh(StaticOptions, InOptions, ClipNode->Source);

		return UE::Tasks::Launch(TEXT("MutableMeshClipMorphPlane"),
			[ClipNode, SourceTask, CompilerOptions = CompilerOptions]() mutable
			{
				FMeshGenerationResult SourceResult = SourceTask.GetResult();

				Ptr<ASTOpMeshClipMorphPlane> op = new ASTOpMeshClipMorphPlane();

				op->FaceCullStrategy = ClipNode->Parameters.FaceCullStrategy;
				op->Source = SourceResult.MeshOp;

				// Morph to an ellipse
				{
					op->MorphShape.type = uint8(FShape::Type::Ellipse);
					op->MorphShape.position = ClipNode->Parameters.Origin;
					op->MorphShape.up = ClipNode->Parameters.Normal;
					op->MorphShape.size = FVector3f(ClipNode->Parameters.Radius1, ClipNode->Parameters.Radius2, ClipNode->Parameters.Rotation); // TODO: Move rotation to ellipse rotation reference base instead of passing it directly

					// Generate a "side" vector.
					// \todo: make generic and move to the vector class
					{
						// Generate vector perpendicular to normal for ellipse rotation reference base
						FVector3f aux_base(0.f, 1.f, 0.f);

						if (fabs(FVector3f::DotProduct(ClipNode->Parameters.Normal, aux_base)) > 0.95f)
						{
							aux_base = FVector3f(0.f, 0.f, 1.f);
						}

						op->MorphShape.side = FVector3f::CrossProduct(ClipNode->Parameters.Normal, aux_base);
					}
				}

				// Selection by shape
				op->VertexSelectionType = ClipNode->Parameters.VertexSelectionType;
				if (op->VertexSelectionType == EClipVertexSelectionType::Shape)
				{
					op->SelectionShape.type = uint8(FShape::Type::AABox);
					op->SelectionShape.position = ClipNode->Parameters.SelectionBoxOrigin;
					op->SelectionShape.size = ClipNode->Parameters.SelectionBoxRadius;
				}
				else if (op->VertexSelectionType == EClipVertexSelectionType::BoneHierarchy)
				{
					// Selection by bone hierarchy?
					op->VertexSelectionBone = ClipNode->Parameters.VertexSelectionBone;
					op->VertexSelectionBoneMaxRadius = ClipNode->Parameters.MaxEffectRadius;
				}

				// FParameters
				op->Dist = ClipNode->Parameters.DistanceToPlane;
				op->Factor = ClipNode->Parameters.LinearityFactor;

				FMeshGenerationResult Result = SourceResult;
				Result.MeshOp = op;

				return Result;
			},
			SourceTask
		);
    }


	FMeshTask CodeGenerator::GenerateMesh_ClipWithMesh(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshClipWithMesh* ClipNode)
    {
		if (!ClipNode->Source)
		{
			// This argument is required
			ErrorLog->Add("Mesh clip-with-mesh source node is not set.", ELMT_ERROR, ClipNode->GetMessageContext());
			return UE::Tasks::MakeCompletedTask<FMeshGenerationResult>();
		}

		FMeshTask SourceTask = GenerateMesh(StaticOptions, InOptions, ClipNode->Source);

		if (!ClipNode->ClipMesh)
		{
			// This argument is required
			ErrorLog->Add("Mesh clip-with-mesh clipping mesh node is not set.", ELMT_ERROR, ClipNode->GetMessageContext());
			return SourceTask;
		}

		FMeshGenerationStaticOptions StaticClipOptions = StaticOptions;
		StaticClipOptions.ActiveTags.Empty();
		FMeshOptionsTask ClipOptionsTask = UE::Tasks::Launch(TEXT("MutableMeshClipWithMeshClipOptions"),
			[InOptions]() mutable
			{
				FMeshGenerationDynamicOptions Result = InOptions.GetResult();
				Result.bLayouts = false;
				Result.OverrideLayouts.Empty();
				return Result;
			},
			InOptions
		);
		FMeshTask ClipTask = GenerateMesh(StaticClipOptions, ClipOptionsTask, ClipNode->ClipMesh);

		return UE::Tasks::Launch(TEXT("MutableMeshClipWithMesh"),
			[ClipNode, SourceTask, ClipTask]() mutable
			{
				FMeshGenerationResult SourceResult = SourceTask.GetResult();
				FMeshGenerationResult ClipResult = ClipTask.GetResult();

				Ptr<ASTOpMeshClipWithMesh> op = new ASTOpMeshClipWithMesh;

				// Base
				op->Source = SourceResult.MeshOp;
				op->ClipMesh = ClipResult.MeshOp;

				FMeshGenerationResult Result = SourceResult;
				Result.MeshOp = op;

				return Result;
			},
			UE::Tasks::Prerequisites( SourceTask, ClipTask )
		);
    }


	FMeshTask CodeGenerator::GenerateMesh_ClipDeform(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshClipDeform* ClipDeform)
	{
		if (!ClipDeform->BaseMesh)
		{
			// This argument is required
			ErrorLog->Add("Mesh Clip Deform base mesh node is not set.", ELMT_ERROR, ClipDeform->GetMessageContext());
			return UE::Tasks::MakeCompletedTask<FMeshGenerationResult>();
		}

		// Base Mesh
		FMeshTask BaseTask = GenerateMesh(StaticOptions, InOptions, ClipDeform->BaseMesh);

		if (!ClipDeform->ClipShape)
		{
			return BaseTask;
		}

		FMeshGenerationStaticOptions StaticClipOptions = StaticOptions;
		StaticClipOptions.ActiveTags.Empty();
		FMeshOptionsTask ClipOptionsTask = UE::Tasks::Launch(TEXT("MutableMeshClipDeformOptions"),
			[InOptions]() mutable
			{
				FMeshGenerationDynamicOptions Result = InOptions.GetResult();
				Result.bLayouts = false;
				Result.OverrideLayouts.Empty();
				return Result;
			},
			InOptions
		);
		FMeshTask ShapeTask = GenerateMesh(StaticClipOptions, ClipOptionsTask, ClipDeform->ClipShape);

		return UE::Tasks::Launch(TEXT("MutableMeshClipDeform"),
			[BaseTask, ShapeTask]() mutable
			{
				FMeshGenerationResult BaseResult = BaseTask.GetResult();
				FMeshGenerationResult ShapeResult = ShapeTask.GetResult();

				const Ptr<ASTOpMeshBindShape> OpBind = new ASTOpMeshBindShape();
				const Ptr<ASTOpMeshClipDeform> OpClipDeform = new ASTOpMeshClipDeform();
				OpBind->Mesh = BaseResult.MeshOp;
				OpBind->Shape = ShapeResult.MeshOp;
				OpClipDeform->ClipShape = ShapeResult.MeshOp;
				OpClipDeform->Mesh = OpBind;

				FMeshGenerationResult Result = BaseResult;
				Result.MeshOp = OpClipDeform;

				return Result;
			},
			UE::Tasks::Prerequisites(BaseTask, ShapeTask)
		);
	}

	
	FMeshTask CodeGenerator::GenerateMesh_ApplyPose(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshApplyPose* Node )
    {
		if (!Node->Base)
		{
			// This argument is required
			ErrorLog->Add("Mesh apply-pose base node is not set.", ELMT_ERROR, Node->GetMessageContext());
			return UE::Tasks::MakeCompletedTask<FMeshGenerationResult>();
		}

		// Base Mesh
		FMeshTask BaseTask = GenerateMesh(StaticOptions, InOptions, Node->Base);

		if (!Node->Pose)
		{
			ErrorLog->Add("Mesh apply-pose pose node is not set.", ELMT_ERROR, Node->GetMessageContext());
			return BaseTask;
		}

		FMeshGenerationStaticOptions StaticPoseOptions = StaticOptions;
		StaticPoseOptions.ActiveTags.Empty();
		FMeshOptionsTask PoseOptionsTask = UE::Tasks::Launch(TEXT("MutableMeshApplyPoseOptions"),
			[InOptions]() mutable
			{
				FMeshGenerationDynamicOptions Result = InOptions.GetResult();
				Result.bLayouts = false;
				Result.OverrideLayouts.Empty();
				return Result;
			},
			InOptions
		);
		FMeshTask PoseTask = GenerateMesh(StaticPoseOptions, PoseOptionsTask, Node->Pose);

		return UE::Tasks::Launch(TEXT("MutableMeshApplyPose"),
			[BaseTask, PoseTask]() mutable
			{
				FMeshGenerationResult BaseResult = BaseTask.GetResult();
				FMeshGenerationResult PoseResult = PoseTask.GetResult();

				Ptr<ASTOpMeshApplyPose> op = new ASTOpMeshApplyPose();
				op->Base = BaseResult.MeshOp;
				op->Pose = PoseResult.MeshOp;

				FMeshGenerationResult Result = BaseResult;
				Result.MeshOp = op;

				return Result;
			},
			UE::Tasks::Prerequisites(BaseTask, PoseTask)
		);
    }


	FMeshTask CodeGenerator::GenerateMesh_Reshape(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshReshape* Node)
	{
		if (!Node->BaseMesh)
		{
			// This argument is required
			ErrorLog->Add("Mesh reshape base node is not set.", ELMT_ERROR, Node->GetMessageContext());
			return UE::Tasks::MakeCompletedTask<FMeshGenerationResult>();
		}

		// Base Mesh
		FMeshTask BaseTask = GenerateMesh(StaticOptions, InOptions, Node->BaseMesh);

		if (!Node->BaseShape || !Node->TargetShape)
		{
			return BaseTask;
		}


		FMeshGenerationStaticOptions StaticShapeOptions = StaticOptions;
		StaticShapeOptions.ActiveTags.Empty();
		FMeshOptionsTask ShapeOptionsTask = UE::Tasks::Launch(TEXT("MutableMeshApplyPoseOptions"),
			[InOptions]() mutable
			{
				FMeshGenerationDynamicOptions Result = InOptions.GetResult();
				Result.bLayouts = false;
				Result.OverrideLayouts.Empty();
				return Result;
			},
			InOptions
		);
		FMeshTask BaseShapeTask = GenerateMesh(StaticShapeOptions, ShapeOptionsTask, Node->BaseShape);
		FMeshTask TargetShapeTask = GenerateMesh(StaticShapeOptions, ShapeOptionsTask, Node->TargetShape);

		return UE::Tasks::Launch(TEXT("MutableMeshApplyPose"),
			[BaseTask, BaseShapeTask, TargetShapeTask, Node]() mutable
			{
				FMeshGenerationResult BaseResult = BaseTask.GetResult();
				FMeshGenerationResult BaseShapeResult = BaseShapeTask.GetResult();
				FMeshGenerationResult TargetShapeResult = TargetShapeTask.GetResult();

				Ptr<ASTOpMeshBindShape> OpBind = new ASTOpMeshBindShape();
				Ptr<ASTOpMeshApplyShape> OpApply = new ASTOpMeshApplyShape();

				OpBind->bReshapeSkeleton = Node->bReshapeSkeleton;
				OpBind->BonesToDeform = Node->BonesToDeform;
				OpBind->bReshapePhysicsVolumes = Node->bReshapePhysicsVolumes;
				OpBind->PhysicsToDeform = Node->PhysicsToDeform;
				OpBind->bReshapeVertices = Node->bReshapeVertices;
				OpBind->bRecomputeNormals = Node->bRecomputeNormals;
				OpBind->bApplyLaplacian = Node->bApplyLaplacian;
				OpBind->BindingMethod = static_cast<uint32>(EShapeBindingMethod::ReshapeClosestProject);

				OpBind->RChannelUsage = Node->ColorRChannelUsage;
				OpBind->GChannelUsage = Node->ColorGChannelUsage;
				OpBind->BChannelUsage = Node->ColorBChannelUsage;
				OpBind->AChannelUsage = Node->ColorAChannelUsage;

				OpApply->bReshapeVertices = OpBind->bReshapeVertices;
				OpApply->bRecomputeNormals = OpBind->bRecomputeNormals;
				OpApply->bReshapeSkeleton = OpBind->bReshapeSkeleton;
				OpApply->bApplyLaplacian = OpBind->bApplyLaplacian;
				OpApply->bReshapePhysicsVolumes = OpBind->bReshapePhysicsVolumes;

				// Base Mesh
				OpBind->Mesh = BaseResult.MeshOp;
				OpBind->Shape = BaseShapeResult.MeshOp;

				OpApply->Mesh = OpBind;
				OpApply->Shape = TargetShapeResult.MeshOp;

				FMeshGenerationResult Result = BaseResult;
				Result.MeshOp = OpApply;

				return Result;
			},
			UE::Tasks::Prerequisites(BaseTask, BaseShapeTask, TargetShapeTask)
		);
	}


	FMeshTask CodeGenerator::GenerateMesh_Parameter(const FMeshGenerationStaticOptions& StaticOptions, FMeshOptionsTask InOptions, const NodeMeshParameter* Node)
	{
		// Local pipe because we call GenerateRange in there.
		FMeshTask MeshParamTask = this->LocalPipe.Launch(TEXT("MutableMeshParameter"),
			[InOptions, Node, StaticOptions, this]() mutable
			{
				Ptr<ASTOpParameter> Op;
				{
					UE::TUniqueLock Lock(FirstPass.ParameterNodes.Mutex);

					Ptr<ASTOpParameter> Found;					
					TArray<Ptr<ASTOpParameter>>& ArrayFound = FirstPass.ParameterNodes.MeshParametersCache.FindOrAdd(Node);
					if (ArrayFound.IsValidIndex(StaticOptions.LODIndex))
					{
						Found = ArrayFound[StaticOptions.LODIndex];
					}

					if (Found)
					{
						check(Found->Type == EOpType::ME_PARAMETER);

						FMeshGenerationResult Result;
						Result.BaseMeshOp = Found;
						Result.MeshOp = Found;
						// Rest of the parameters?
						//Result.LayoutOps ...
						// ... maybe a special cache for these parameters?
						return Result;
					}

					FParameterDesc param;
					param.Name = Node->Name;
					bool bParseOk = FGuid::Parse(Node->UID, param.UID);
					check(bParseOk);
					param.Type = EParameterType::Mesh;
					param.DefaultValue.Set<FParamAssetType>(Node->DefaultValue);

					Op = new ASTOpParameter();
					Op->Type = EOpType::ME_PARAMETER;
					Op->Parameter = param;
					Op->LODIndex = StaticOptions.LODIndex;
					Op->SectionIndex = Node->SectionIndex;

					if (!ArrayFound.IsValidIndex(StaticOptions.LODIndex))
					{
						ArrayFound.SetNumZeroed(StaticOptions.LODIndex+1);
					}

					ArrayFound[StaticOptions.LODIndex] = Op;
				}

				int32 LODIndex = StaticOptions.LODIndex;

				FMeshGenerationDynamicOptions DynamicOptions = InOptions.GetResult();

				// Generate the code for the ranges
				for (int32 RangeIndex = 0; RangeIndex < Node->Ranges.Num(); ++RangeIndex)
				{
					FRangeGenerationResult RangeResult;
					GenerateRange(RangeResult, StaticOptions, Node->Ranges[RangeIndex]);
					Op->Ranges.Emplace(Op.get(), RangeResult.sizeOp, RangeResult.rangeName, RangeResult.rangeUID);
				}

				FMeshGenerationResult Result;
				Result.MeshOp = Op;
				// Rest of the parameters?
				//Result.LayoutOps ...

				return Result;
			},
			InOptions
		);

		return MeshParamTask;
	}

}
