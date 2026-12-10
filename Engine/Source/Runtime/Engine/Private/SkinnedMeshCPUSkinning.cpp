// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkinnedMeshCPUSkinning.h"

#include "Animation/MorphTarget.h"
#include "ClothingSystemRuntimeTypes.h"
#include "EngineStats.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkeletalMeshVertexBuffer.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "SkeletalMeshTypes.h"
#include "SkeletalRender.h"
#include "SkeletalRenderPublic.h"

MSVC_PRAGMA(warning(push))
MSVC_PRAGMA(warning(disable : 4730)) //mixing _m64 and floating point expressions may result in incorrect code

namespace UE::SkinnedMesh
{
namespace
{
	constexpr int32 Influence0 = 0;
	constexpr int32 Influence1 = 1;
	constexpr int32 Influence2 = 2;
	constexpr int32 Influence3 = 3;
	constexpr int32 Influence4 = 4;
	constexpr int32 Influence5 = 5;
	constexpr int32 Influence6 = 6;
	constexpr int32 Influence7 = 7;
	constexpr int32 Influence8 = 8;
	constexpr int32 Influence9 = 9;
	constexpr int32 Influence10 = 10;
	constexpr int32 Influence11 = 11;

	constexpr int32 FixedVertexIndex = 0xFFFF;

	const VectorRegister VectorUnitW = DECLARE_VECTOR_REGISTER(0.f, 0.f, 0.f, 1.f);

	/** Temporary state for one active morph target while blending */
	struct FMorphEvalInfo
	{
		/** The index into the morph weight list */
		int32						WeightIndex = INDEX_NONE;

		/** An iterator into the list of morph target deltas, depending on build, this can either be the raw
		 *  vertex deltas or the compressed ones, generated at cook time. */
		FMorphTargetDeltaIterator	VertexDeltaIterator;
	};

	/**
	 * Init set of info structs to hold temporary state while blending morph targets in.
	 * @return							number of active morphs that are valid
	 */
	uint32 InitMorphEvalInfos(const FMorphTargetWeightMap& InActiveMorphTargets, TConstArrayView<float> MorphTargetWeights, int32 LODIndex, TArray<FMorphEvalInfo>& OutEvalInfos)
	{
		uint32 NumValidMorphTargets=0;

		const float MorphTargetMaxBlendWeight = UE::SkeletalRender::Settings::GetMorphTargetMaxBlendWeight();

		for(const TTuple<const UMorphTarget*, int32>& MorphItem: InActiveMorphTargets)
		{
			FMorphEvalInfo NewInfo;
			const UMorphTarget* MorphTarget = MorphItem.Key;
			const int32 WeightIndex = MorphItem.Value;

			const float ActiveMorphAbsVertexWeight = FMath::Abs(MorphTargetWeights[WeightIndex]);

			if( MorphTarget != nullptr &&
				ActiveMorphAbsVertexWeight >= MinMorphTargetBlendWeight &&
				ActiveMorphAbsVertexWeight <= MorphTargetMaxBlendWeight &&
				MorphItem.Key->HasDataForLOD(LODIndex) )
			{
				// start at the first vertex since they affect base mesh verts in ascending order
				NewInfo.WeightIndex = WeightIndex;
				NewInfo.VertexDeltaIterator = MorphTarget->GetDeltaIteratorForLOD(LODIndex);

				NumValidMorphTargets++;
			}

			OutEvalInfos.Add(NewInfo);
		}

		return NumValidMorphTargets;
	}

	/**
	 * Derive the tangent using the new normal and the base tangent vectors for a vertex
	 */
	template<typename VertexType>
	FORCEINLINE void RebuildMorphedTangentBasis( VertexType& DestVertex )
	{
		// orthonormalize the new normal against the base tangent vector (assuming these are normalized)
		FVector Tangent = DestVertex.TangentX.ToFVector();
		FVector Normal = DestVertex.TangentZ.ToFVector();
		Tangent = Tangent - ((Tangent | Normal) * Normal);
		Tangent.Normalize();
		DestVertex.TangentX = Tangent;
	}

	/**
	 * Blends the source vertex with all the active morph targets.
	 */
	template<typename VertexType>
	FORCEINLINE void BlendMorphTargets( VertexType& MorphedVertex, const VertexType& SrcVertex, int32 CurBaseVertIdx, int32 LODIndex, TArray<FMorphEvalInfo>& EvalInfos, TConstArrayView<float> MorphWeights )
	{
		MorphedVertex = SrcVertex;
		FMorphNormalBlend NormalBlend;

		for( int32 MorphIdx=0; MorphIdx < EvalInfos.Num(); MorphIdx++ )
		{
			FMorphEvalInfo& Info = EvalInfos[MorphIdx];

			if (!Info.VertexDeltaIterator.AtEnd() && Info.VertexDeltaIterator->SourceIdx == CurBaseVertIdx)
			{
				const float Weight = MorphWeights[Info.WeightIndex];
				MorphedVertex.Position += Info.VertexDeltaIterator->PositionDelta * Weight;
				NormalBlend.Add(Info.VertexDeltaIterator->TangentZDelta, Weight);
				++Info.VertexDeltaIterator;
			}
		}

		const bool bHasNormalDeltas = NormalBlend.AbsWeightSum > 0.0f;
		if (bHasNormalDeltas)
		{
			// The packed normal's assignment overwrites W.
			const int8 TangentZW = SrcVertex.TangentZ.Vector.W;
			MorphedVertex.TangentZ = NormalBlend.Resolve(SrcVertex.TangentZ.ToFVector3f());
			MorphedVertex.TangentZ.Vector.W = TangentZW;
		}

		RebuildMorphedTangentBasis( MorphedVertex );
	}

	FORCEINLINE FVector GetSimulatedClothPosition(const FClothSimulData& InClothSimData, int32 InIndex)
	{
		if (InClothSimData.Positions.IsValidIndex(InIndex))
		{
			return FVector(InClothSimData.Transform.TransformPosition((FVector)InClothSimData.Positions[InIndex]));
		}

		return FVector::ZeroVector;
	}

	FORCEINLINE FVector GetSimulatedClothNormal(const FClothSimulData& InClothSimData, int32 InIndex)
	{
		if (InClothSimData.Normals.IsValidIndex(InIndex))
		{
			return FVector(InClothSimData.Transform.TransformVector((FVector)InClothSimData.Normals[InIndex]));
		}

		return FVector(0, 0, 1);
	}

	// Interpolate the position and tangent endpoints on the source triangle, offset along its normals
	FORCEINLINE void ComputeClothingPositions(const FMeshToMeshVertData& InClothVertData, const FClothSimulData& InClothSimData, const FVector& InWorldScaleAbs, FVector& OutPosition, FVector& OutNormalPosition, FVector& OutTangentPosition)
	{
		const FVector A = GetSimulatedClothPosition(InClothSimData, InClothVertData.SourceMeshVertIndices[0]);
		const FVector B = GetSimulatedClothPosition(InClothSimData, InClothVertData.SourceMeshVertIndices[1]);
		const FVector C = GetSimulatedClothPosition(InClothSimData, InClothVertData.SourceMeshVertIndices[2]);

		const FVector NA = GetSimulatedClothNormal(InClothSimData, InClothVertData.SourceMeshVertIndices[0]);
		const FVector NB = GetSimulatedClothNormal(InClothSimData, InClothVertData.SourceMeshVertIndices[1]);
		const FVector NC = GetSimulatedClothNormal(InClothSimData, InClothVertData.SourceMeshVertIndices[2]);

		OutPosition = InClothVertData.PositionBaryCoordsAndDist.X * (A + NA * InClothVertData.PositionBaryCoordsAndDist.W * InWorldScaleAbs.X) +
			InClothVertData.PositionBaryCoordsAndDist.Y * (B + NB * InClothVertData.PositionBaryCoordsAndDist.W * InWorldScaleAbs.Y) +
			InClothVertData.PositionBaryCoordsAndDist.Z * (C + NC * InClothVertData.PositionBaryCoordsAndDist.W * InWorldScaleAbs.Z);

		OutNormalPosition = InClothVertData.NormalBaryCoordsAndDist.X * (A + NA * InClothVertData.NormalBaryCoordsAndDist.W * InWorldScaleAbs.X)
								+ InClothVertData.NormalBaryCoordsAndDist.Y * (B + NB * InClothVertData.NormalBaryCoordsAndDist.W * InWorldScaleAbs.Y)
								+ InClothVertData.NormalBaryCoordsAndDist.Z * (C + NC * InClothVertData.NormalBaryCoordsAndDist.W * InWorldScaleAbs.Z);

		OutTangentPosition = InClothVertData.TangentBaryCoordsAndDist.X * (A + NA * InClothVertData.TangentBaryCoordsAndDist.W * InWorldScaleAbs.X)
								+ InClothVertData.TangentBaryCoordsAndDist.Y * (B + NB * InClothVertData.TangentBaryCoordsAndDist.W * InWorldScaleAbs.Y)
								+ InClothVertData.TangentBaryCoordsAndDist.Z * (C + NC * InClothVertData.TangentBaryCoordsAndDist.W * InWorldScaleAbs.Z);
	}

	template<typename VertexType, int32 NumberOfUVs>
	void SkinSectionVertices(
		FFinalSkinVertex*& DestVertex,
		TArray<FMorphEvalInfo>& MorphEvalInfos,
		TConstArrayView<float> MorphWeights,
		const FSkelMeshRenderSection& Section,
		const FSkeletalMeshLODRenderData &LOD,
		const FSkinWeightVertexBuffer& WeightBuffer,
		int32 VertexBufferBaseIndex,
		uint32 NumValidMorphs,
		int32 &CurBaseVertIdx,
		int32 LODIndex,
		const FMatrix44f* RESTRICT ReferenceToLocal,
		const FClothSimulData* ClothSimData,
		TConstArrayView<FMeshToMeshVertData> ClothMapping,
		float ClothBlendWeight,
		const FMatrix& WorldToLocal,
		const FVector& WorldScaleAbs )
	{
		static constexpr VectorRegister VECTOR_INV_65535 = MakeVectorRegisterDoubleConstant(1.0 / 65535, 1.0 / 65535, 1.0 / 65535, 1.0 / 65535);

		// Scratch vertex for morph blending
		VertexType  VertexCopy;

		const FBoneIndexType* BoneMap = Section.BoneMap.GetData();
		FPlatformMisc::Prefetch( BoneMap );
		FPlatformMisc::Prefetch( BoneMap, PLATFORM_CACHE_LINE_SIZE );

		const int32 MaxSectionBoneInfluences = WeightBuffer.GetMaxBoneInfluences();
		const int32 NumSoftVertices = Section.GetNumVertices();
		if (NumSoftVertices > 0)
		{
			const int32 NumClothInfluencesPerVertex = ClothMapping.Num() / NumSoftVertices;
			INC_DWORD_STAT_BY(STAT_CPUSkinVertices,NumSoftVertices);
			for(int32 VertexIndex = VertexBufferBaseIndex;VertexIndex < NumSoftVertices;VertexIndex++,DestVertex++)
			{
				const int32 VertexBufferIndex = Section.GetVertexBufferIndex() + VertexIndex;

				VertexType SrcSoftVertex;
				const FVector& VertexPosition = (FVector)LOD.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(VertexBufferIndex);
				FPlatformMisc::Prefetch(&VertexPosition, PLATFORM_CACHE_LINE_SIZE);	// Prefetch next vertices

				SrcSoftVertex.Position = (FVector3f)VertexPosition;
				SrcSoftVertex.TangentX = LOD.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentX(VertexBufferIndex);
				SrcSoftVertex.TangentZ = LOD.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(VertexBufferIndex);
				for (uint32 j = 0; j < VertexType::NumTexCoords; j++)
				{
					SrcSoftVertex.UVs[j] = LOD.StaticVertexBuffers.StaticMeshVertexBuffer.GetVertexUV_Typed<VertexType::StaticMeshVertexUVType>(VertexBufferIndex, j);
				}

				VertexType* MorphedVertex = &SrcSoftVertex;

				FSkinWeightInfo SrcWeights = WeightBuffer.GetVertexSkinWeights(VertexBufferIndex);

				if( NumValidMorphs )
				{
					MorphedVertex = &VertexCopy;
					BlendMorphTargets<VertexType>( *MorphedVertex, SrcSoftVertex, CurBaseVertIdx, LODIndex, MorphEvalInfos, MorphWeights);
				}

				const FMeshToMeshVertData* ClothVertData = nullptr;
				if (NumClothInfluencesPerVertex > 0)
				{
					ClothVertData = &ClothMapping[VertexIndex * NumClothInfluencesPerVertex];
					FPlatformMisc::Prefetch(ClothVertData, PLATFORM_CACHE_LINE_SIZE);	// Prefetch next cloth vertex
				}

				const FBoneIndexType* RESTRICT BoneIndices = SrcWeights.InfluenceBones;
				const uint16* RESTRICT BoneWeights = SrcWeights.InfluenceWeights;

				const VectorRegister SrcNormals[3] =
				{
					VectorLoadFloat3_W1(&MorphedVertex->Position),
					Unpack3(&MorphedVertex->TangentX.Vector.Packed),
					Unpack4(&MorphedVertex->TangentZ.Vector.Packed)
				};
				VectorRegister DstNormals[3];
				VectorRegister Weights = VectorMultiply( VectorLoadURGBA16N(BoneWeights), VECTOR_INV_65535 );
				VectorRegister ExtraWeights = MakeVectorRegister(0.f, 0.f, 0.f, 0.f);
				VectorRegister ExtraWeights2 = MakeVectorRegister(0.f, 0.f, 0.f, 0.f);
				if (MaxSectionBoneInfluences > 4)
				{
					ExtraWeights = VectorMultiply( VectorLoadURGBA16N(&BoneWeights[MAX_INFLUENCES_PER_STREAM]), VECTOR_INV_65535 );
				}

				if (MaxSectionBoneInfluences > 8)
				{
					ExtraWeights2 = VectorMultiply(VectorLoadURGBA16N(&BoneWeights[EXTRA_BONE_INFLUENCES]), VECTOR_INV_65535);
				}

				VectorResetFloatRegisters(); // Need to call this to be able to use regular floating point registers again after Unpack and VectorLoadByte4.

				const FMatrix44f BoneMatrix0 = ReferenceToLocal[BoneMap[BoneIndices[Influence0]]];
				VectorRegister Weight0 = VectorReplicate( Weights, Influence0 );
				VectorRegister M00	= VectorMultiply( VectorLoadAligned( &BoneMatrix0.M[0][0] ), Weight0 );
				VectorRegister M10	= VectorMultiply( VectorLoadAligned( &BoneMatrix0.M[1][0] ), Weight0 );
				VectorRegister M20	= VectorMultiply( VectorLoadAligned( &BoneMatrix0.M[2][0] ), Weight0 );
				VectorRegister M30	= VectorMultiply( VectorLoadAligned( &BoneMatrix0.M[3][0] ), Weight0 );

				if (MaxSectionBoneInfluences > 1 )
				{
					const FMatrix44f BoneMatrix1 = ReferenceToLocal[BoneMap[BoneIndices[Influence1]]];
					VectorRegister Weight1 = VectorReplicate( Weights, Influence1 );
					M00	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix1.M[0][0] ), Weight1, M00 );
					M10	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix1.M[1][0] ), Weight1, M10 );
					M20	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix1.M[2][0] ), Weight1, M20 );
					M30	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix1.M[3][0] ), Weight1, M30 );

					if (MaxSectionBoneInfluences > 2 )
					{
						const FMatrix44f BoneMatrix2 = ReferenceToLocal[BoneMap[BoneIndices[Influence2]]];
						VectorRegister Weight2 = VectorReplicate( Weights, Influence2 );
						M00	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix2.M[0][0] ), Weight2, M00 );
						M10	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix2.M[1][0] ), Weight2, M10 );
						M20	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix2.M[2][0] ), Weight2, M20 );
						M30	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix2.M[3][0] ), Weight2, M30 );

						if (MaxSectionBoneInfluences > 3 )
						{
							const FMatrix44f BoneMatrix3 = ReferenceToLocal[BoneMap[BoneIndices[Influence3]]];
							VectorRegister Weight3 = VectorReplicate( Weights, Influence3 );
							M00	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix3.M[0][0] ), Weight3, M00 );
							M10	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix3.M[1][0] ), Weight3, M10 );
							M20	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix3.M[2][0] ), Weight3, M20 );
							M30	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix3.M[3][0] ), Weight3, M30 );
						}

						if (MaxSectionBoneInfluences > 4)
						{
							const FMatrix44f BoneMatrix4 = ReferenceToLocal[BoneMap[BoneIndices[Influence4]]];
							VectorRegister Weight4 = VectorReplicate( ExtraWeights, Influence4 - Influence4 );
							M00	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix4.M[0][0] ), Weight4, M00 );
							M10	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix4.M[1][0] ), Weight4, M10 );
							M20	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix4.M[2][0] ), Weight4, M20 );
							M30	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix4.M[3][0] ), Weight4, M30 );

							if (MaxSectionBoneInfluences > 5)
							{
								const FMatrix44f BoneMatrix5 = ReferenceToLocal[BoneMap[BoneIndices[Influence5]]];
								VectorRegister Weight5 = VectorReplicate( ExtraWeights, Influence5 - Influence4 );
								M00	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix5.M[0][0] ), Weight5, M00 );
								M10	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix5.M[1][0] ), Weight5, M10 );
								M20	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix5.M[2][0] ), Weight5, M20 );
								M30	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix5.M[3][0] ), Weight5, M30 );

								if (MaxSectionBoneInfluences > 6)
								{
									const FMatrix44f BoneMatrix6 = ReferenceToLocal[BoneMap[BoneIndices[Influence6]]];
									VectorRegister Weight6 = VectorReplicate( ExtraWeights, Influence6 - Influence4 );
									M00	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix6.M[0][0] ), Weight6, M00 );
									M10	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix6.M[1][0] ), Weight6, M10 );
									M20	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix6.M[2][0] ), Weight6, M20 );
									M30	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix6.M[3][0] ), Weight6, M30 );

									if (MaxSectionBoneInfluences > 7)
									{
										const FMatrix44f BoneMatrix7 = ReferenceToLocal[BoneMap[BoneIndices[Influence7]]];
										VectorRegister Weight7 = VectorReplicate( ExtraWeights, Influence7 - Influence4 );
										M00	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix7.M[0][0] ), Weight7, M00 );
										M10	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix7.M[1][0] ), Weight7, M10 );
										M20	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix7.M[2][0] ), Weight7, M20 );
										M30	= VectorMultiplyAdd( VectorLoadAligned( &BoneMatrix7.M[3][0] ), Weight7, M30 );

										if (MaxSectionBoneInfluences > 8)
										{
											const FMatrix44f BoneMatrix8 = ReferenceToLocal[BoneMap[BoneIndices[Influence8]]];
											VectorRegister Weight8 = VectorReplicate( ExtraWeights2, Influence8 - Influence8 );
											M00 = VectorMultiplyAdd(VectorLoadAligned( &BoneMatrix8.M[0][0]), Weight8, M00 );
											M10 = VectorMultiplyAdd(VectorLoadAligned( &BoneMatrix8.M[1][0]), Weight8, M10 );
											M20 = VectorMultiplyAdd(VectorLoadAligned( &BoneMatrix8.M[2][0]), Weight8, M20 );
											M30 = VectorMultiplyAdd(VectorLoadAligned( &BoneMatrix8.M[3][0]), Weight8, M30 );

											if (MaxSectionBoneInfluences > 9)
											{
												const FMatrix44f BoneMatrix9 = ReferenceToLocal[BoneMap[BoneIndices[Influence9]]];
												VectorRegister Weight9 = VectorReplicate(ExtraWeights2, Influence9 - Influence8);
												M00 = VectorMultiplyAdd(VectorLoadAligned(&BoneMatrix9.M[0][0]), Weight9, M00);
												M10 = VectorMultiplyAdd(VectorLoadAligned(&BoneMatrix9.M[1][0]), Weight9, M10);
												M20 = VectorMultiplyAdd(VectorLoadAligned(&BoneMatrix9.M[2][0]), Weight9, M20);
												M30 = VectorMultiplyAdd(VectorLoadAligned(&BoneMatrix9.M[3][0]), Weight9, M30);

												if (MaxSectionBoneInfluences > 10)
												{
													const FMatrix44f BoneMatrix10 = ReferenceToLocal[BoneMap[BoneIndices[Influence10]]];
													VectorRegister Weight10 = VectorReplicate(ExtraWeights2, Influence10 - Influence8);
													M00 = VectorMultiplyAdd(VectorLoadAligned(&BoneMatrix10.M[0][0]), Weight10, M00);
													M10 = VectorMultiplyAdd(VectorLoadAligned(&BoneMatrix10.M[1][0]), Weight10, M10);
													M20 = VectorMultiplyAdd(VectorLoadAligned(&BoneMatrix10.M[2][0]), Weight10, M20);
													M30 = VectorMultiplyAdd(VectorLoadAligned(&BoneMatrix10.M[3][0]), Weight10, M30);

													if (MaxSectionBoneInfluences > 11)
													{
														const FMatrix44f BoneMatrix11 = ReferenceToLocal[BoneMap[BoneIndices[Influence11]]];
														VectorRegister Weight11 = VectorReplicate(ExtraWeights2, Influence11 - Influence8);
														M00 = VectorMultiplyAdd(VectorLoadAligned(&BoneMatrix11.M[0][0]), Weight11, M00);
														M10 = VectorMultiplyAdd(VectorLoadAligned(&BoneMatrix11.M[1][0]), Weight11, M10);
														M20 = VectorMultiplyAdd(VectorLoadAligned(&BoneMatrix11.M[2][0]), Weight11, M20);
														M30 = VectorMultiplyAdd(VectorLoadAligned(&BoneMatrix11.M[3][0]), Weight11, M30);
													}
												}
											}
										}
									}
								}
							}
						}
					}
				}

				VectorRegister N_xxxx = VectorReplicate( SrcNormals[0], 0 );
				VectorRegister N_yyyy = VectorReplicate( SrcNormals[0], 1 );
				VectorRegister N_zzzz = VectorReplicate( SrcNormals[0], 2 );
				DstNormals[0] = VectorMultiplyAdd( N_xxxx, M00, VectorMultiplyAdd( N_yyyy, M10, VectorMultiplyAdd( N_zzzz, M20, M30 ) ) );

				DstNormals[1] = VectorZero();
				N_xxxx = VectorReplicate( SrcNormals[1], 0 );
				N_yyyy = VectorReplicate( SrcNormals[1], 1 );
				N_zzzz = VectorReplicate( SrcNormals[1], 2 );
				DstNormals[1] = VectorNormalize(VectorMultiplyAdd( N_xxxx, M00, VectorMultiplyAdd( N_yyyy, M10, VectorMultiply( N_zzzz, M20 ) ) ));

				N_xxxx = VectorReplicate( SrcNormals[2], 0 );
				N_yyyy = VectorReplicate( SrcNormals[2], 1 );
				N_zzzz = VectorReplicate( SrcNormals[2], 2 );
				DstNormals[2] = VectorZero();
				DstNormals[2] = VectorNormalize(VectorMultiplyAdd( N_xxxx, M00, VectorMultiplyAdd( N_yyyy, M10, VectorMultiply( N_zzzz, M20 ) ) ));

				// carry over the W component (sign of basis determinant)
				DstNormals[2] = VectorMultiplyAdd( VectorUnitW, SrcNormals[2], DstNormals[2] );

				VectorStoreFloat3( DstNormals[0], &DestVertex->Position );
				Pack3( DstNormals[1], &DestVertex->TangentX.Vector.Packed );
				Pack4( DstNormals[2], &DestVertex->TangentZ.Vector.Packed );
				VectorResetFloatRegisters(); // Need to call this to be able to use regular floating point registers again after Pack().

				// Apply cloth. This code has been adapted from GpuSkinVertexFactory.usf
				if (ClothVertData && (NumClothInfluencesPerVertex > 1 || ClothVertData->SourceMeshVertIndices[3] < FixedVertexIndex))  // Multiple influences test their fixed flags individually
				{
					// Simulated position and tangent endpoints (in world space)
					FVector SimulatedPositionWorld;
					FVector NormalPositionWorld;
					FVector TangentPositionWorld;
					float VertexBlend = 0.0f;
					if (NumClothInfluencesPerVertex == 1)
					{
						ComputeClothingPositions(*ClothVertData, *ClothSimData, WorldScaleAbs, SimulatedPositionWorld, NormalPositionWorld, TangentPositionWorld);
						VertexBlend = ClothBlendWeight * (1.0f - (ClothVertData->SourceMeshVertIndices[3] / 65535.0f));
					}
					else
					{
						// Weighted average over the influences that are not fixed
						SimulatedPositionWorld = FVector::ZeroVector;
						NormalPositionWorld = FVector::ZeroVector;
						TangentPositionWorld = FVector::ZeroVector;
						float SumWeights = 0.0f;
						float SumClothBlendWeights = 0.0f;
						for (int32 InfluenceIndex = 0; InfluenceIndex < NumClothInfluencesPerVertex; ++InfluenceIndex)
						{
							const FMeshToMeshVertData& Influence = ClothVertData[InfluenceIndex];
							if (Influence.SourceMeshVertIndices[3] < FixedVertexIndex)
							{
								FVector InfluencePosition;
								FVector InfluenceNormalPosition;
								FVector InfluenceTangentPosition;
								ComputeClothingPositions(Influence, *ClothSimData, WorldScaleAbs, InfluencePosition, InfluenceNormalPosition, InfluenceTangentPosition);
								SumWeights += Influence.Weight;
								SumClothBlendWeights += 1.0f - (Influence.SourceMeshVertIndices[3] / 65535.0f);
								SimulatedPositionWorld += Influence.Weight * InfluencePosition;
								NormalPositionWorld += Influence.Weight * InfluenceNormalPosition;
								TangentPositionWorld += Influence.Weight * InfluenceTangentPosition;
							}
						}

						if (SumWeights > UE_KINDA_SMALL_NUMBER)
						{
							const float InvSumWeights = 1.0f / SumWeights;
							SimulatedPositionWorld *= InvSumWeights;
							NormalPositionWorld *= InvSumWeights;
							TangentPositionWorld *= InvSumWeights;
							VertexBlend = ClothBlendWeight * SumClothBlendWeights / (float)NumClothInfluencesPerVertex;
						}
					}

					if (VertexBlend > 0.0f)
					{
						// transform back to local space
						const FVector3f SimulatedPosition = (FVector4f)WorldToLocal.TransformPosition(SimulatedPositionWorld);
						const FVector SimulatedTangentXDirection = (TangentPositionWorld - SimulatedPositionWorld).GetSafeNormal();
						const FVector SimulatedTangentZDirection = (NormalPositionWorld - SimulatedPositionWorld).GetSafeNormal();

						DestVertex->Position = FMath::Lerp(DestVertex->Position, SimulatedPosition, VertexBlend);

						// Collapsed endpoints have no direction: the vertex keeps its skinned tangents.
						const bool bHasSimulatedTangents = !SimulatedTangentXDirection.IsZero() && !SimulatedTangentZDirection.IsZero();
						if (bHasSimulatedTangents)
						{
							const FVector TangentX = WorldToLocal.TransformVector(SimulatedTangentXDirection);
							const FVector TangentZ = WorldToLocal.TransformVector(SimulatedTangentZDirection);
							const FVector SkinnedTangentX = DestVertex->TangentX.ToFVector();
							const FVector4 SkinnedTangentZ = DestVertex->TangentZ.ToFVector4();
							DestVertex->TangentX = (TangentX * VertexBlend) + (SkinnedTangentX * (1.0f - VertexBlend));
							DestVertex->TangentZ = FVector4((TangentZ * VertexBlend) + (SkinnedTangentZ * (1.0f - VertexBlend)), SkinnedTangentZ.W);
						}
					}
				}

				for (int32 UVIndex = 0; UVIndex < NumberOfUVs; ++UVIndex)
				{
					DestVertex->TextureCoordinates[UVIndex] = FVector2D(LOD.StaticVertexBuffers.StaticMeshVertexBuffer.GetVertexUV(Section.GetVertexBufferIndex() + VertexIndex, UVIndex));
				}

				CurBaseVertIdx++;
			}
		}
	}

	template<typename VertexType, int32 NumberOfUVs>
	void SkinLODVertices(const FCPUSkinningInputs& Inputs, FFinalSkinVertex* DestVertex)
	{
		const FSkeletalMeshLODRenderData& LOD = Inputs.RenderData.LODRenderData[Inputs.LODIndex];
		const FMatrix44f* ReferenceToLocal = Inputs.ReferenceToLocal.GetData();

		uint32 StatusRegister = VectorGetControlRegister();
		VectorSetControlRegister( StatusRegister | VECTOR_ROUND_TOWARD_ZERO );

		TArray<FMorphEvalInfo> MorphEvalInfos;
		uint32 NumValidMorphs = InitMorphEvalInfos(Inputs.ActiveMorphTargets, Inputs.MorphTargetWeights, Inputs.LODIndex, MorphEvalInfos);

		for ( uint32 MatrixIndex=0; MatrixIndex < (uint32)LOD.RequiredBones.Num(); MatrixIndex+=2 )
		{
			FPlatformMisc::Prefetch( ReferenceToLocal + MatrixIndex );
		}

		int32 CurBaseVertIdx = 0;

		int32 VertexBufferBaseIndex=0;

		const FCPUSkinningCloth* Cloth = Inputs.Cloth && Inputs.Cloth->BlendWeight > 0.0f ? Inputs.Cloth.GetPtrOrNull() : nullptr;
		const float ClothBlendWeight = Cloth ? Cloth->BlendWeight : 0.0f;
		const FMatrix ClothWorldToLocal = Cloth ? Cloth->WorldToLocal : FMatrix::Identity;
		const FVector WorldScaleAbs = Cloth ? Cloth->WorldScale.GetAbs() : FVector::OneVector;  // World scale can't be used mirrored to calculate the clothing positions and tangents since the cloth normals are then reversed

		for(int32 SectionIndex= 0;SectionIndex< LOD.RenderSections.Num();SectionIndex++)
		{
			const FSkelMeshRenderSection& Section = LOD.RenderSections[SectionIndex];

			const FClothSimulData* SimulatedCloth = Cloth && Section.HasClothingData() ? Cloth->SimulationData.Find(Section.CorrespondClothAssetIndex) : nullptr;
			const int32 ClothLODBias = SimulatedCloth ? Inputs.LODIndex - SimulatedCloth->LODIndex : INDEX_NONE;

			// As the renderer: without simulated positions, normals that match them, and a mapping from the simulated LOD, the section stays bone skinned.
			const bool bHasClothMapping = SimulatedCloth
				&& SimulatedCloth->LODIndex != INDEX_NONE
				&& Section.ClothMappingDataLODs.IsValidIndex(ClothLODBias)
				&& !Section.ClothMappingDataLODs[ClothLODBias].IsEmpty()
				&& !SimulatedCloth->Positions.IsEmpty()
				&& SimulatedCloth->Positions.Num() == SimulatedCloth->Normals.Num();
			const FClothSimulData* ClothSimData = bHasClothMapping ? SimulatedCloth : nullptr;
			const TConstArrayView<FMeshToMeshVertData> ClothMapping = bHasClothMapping ? TConstArrayView<FMeshToMeshVertData>(Section.ClothMappingDataLODs[ClothLODBias]) : TConstArrayView<FMeshToMeshVertData>();

			SkinSectionVertices<VertexType, NumberOfUVs>(DestVertex, MorphEvalInfos, Inputs.MorphTargetWeights, Section, LOD, Inputs.Weights, VertexBufferBaseIndex, NumValidMorphs, CurBaseVertIdx, Inputs.LODIndex, ReferenceToLocal, ClothSimData, ClothMapping, ClothBlendWeight, ClothWorldToLocal, WorldScaleAbs);
		}

		VectorSetControlRegister( StatusRegister );
	}

	template<template<uint32> class VertexType>
	void SkinLODVerticesForUVCount(const FCPUSkinningInputs& Inputs, uint32 NumUVs, FFinalSkinVertex* DestVertex)
	{
		switch (NumUVs)
		{
		case 1:
			SkinLODVertices<VertexType<1>, 1>(Inputs, DestVertex);
			break;
		case 2:
			SkinLODVertices<VertexType<2>, 2>(Inputs, DestVertex);
			break;
		case 3:
			SkinLODVertices<VertexType<3>, 3>(Inputs, DestVertex);
			break;
		case 4:
			SkinLODVertices<VertexType<4>, 4>(Inputs, DestVertex);
			break;
		default:
			checkf(false, TEXT("Invalid number of UV sets.  Must be between 1 and 4"));
			break;
		}
	}
} // namespace

void SkinVertices(const FCPUSkinningInputs& Inputs, TArray<FFinalSkinVertex>& OutVertices)
{
	check(Inputs.RenderData.LODRenderData.IsValidIndex(Inputs.LODIndex));

	const FSkeletalMeshLODRenderData& LOD = Inputs.RenderData.LODRenderData[Inputs.LODIndex];
	const FStaticMeshVertexBuffer& StaticMeshVertexBuffer = LOD.StaticVertexBuffers.StaticMeshVertexBuffer;

	const int32 NumVertices = LOD.GetNumVertices();
	OutVertices.Reset();

	const bool bHasCPUVertexData = GIsEditor || StaticMeshVertexBuffer.GetAllowCPUAccess();
	if (NumVertices == 0 || !bHasCPUVertexData)
	{
		return;
	}

	OutVertices.AddZeroed(NumVertices);

	const uint32 NumUVs = StaticMeshVertexBuffer.GetNumTexCoords();
	if (StaticMeshVertexBuffer.GetUseFullPrecisionUVs())
	{
		SkinLODVerticesForUVCount<TGPUSkinVertexFloat32Uvs>(Inputs, NumUVs, OutVertices.GetData());
	}
	else
	{
		SkinLODVerticesForUVCount<TGPUSkinVertexFloat16Uvs>(Inputs, NumUVs, OutVertices.GetData());
	}
}
} // namespace UE::SkinnedMesh

MSVC_PRAGMA(warning(pop))
