// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshDescriptionReduction.h"

#include "BoneWeights.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "HAL/UnrealMemory.h"
#include "Math/Matrix.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "MeshAttributeArray.h"
#include "MeshBuild.h"
#include "MeshDescription.h"
#include "MeshElementContainer.h"
#include "MeshElementRemappings.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SkeletalMeshAttributes.h"
#include "SkeletalMeshOperations.h"
#include "SkeletalMeshReductionPlugin.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "Templates/Function.h"

namespace SkeletalSimplifier
{
	namespace Private
	{
		/** The largest UV magnitude given to the simplifier. UV channels that exceed it are scaled down to fit. */
		constexpr float MaxUVMagnitude = 1024.0f;

		/** Read access to the attributes the simplifier vertices are built from. */
		struct FSourceAttributes
		{
			explicit FSourceAttributes(const FMeshDescription& MeshDescription)
			{
				const FSkeletalMeshConstAttributes Attributes(MeshDescription);
				Positions = Attributes.GetVertexPositions();
				Normals = Attributes.GetVertexInstanceNormals();
				Tangents = Attributes.GetVertexInstanceTangents();
				BinormalSigns = Attributes.GetVertexInstanceBinormalSigns();
				Colors = Attributes.GetVertexInstanceColors();
				UVs = Attributes.GetVertexInstanceUVs();
				SkinWeights = Attributes.GetVertexSkinWeights();
			}

			bool HasTangentSpace() const
			{
				return Normals.IsValid() && Tangents.IsValid() && BinormalSigns.IsValid();
			}

			int32 GetNumUVChannels() const
			{
				return UVs.IsValid() ? UVs.GetNumChannels() : 0;
			}

			/**
			* Whether two vertex instances of the same vertex can share a simplifier vertex. They can when the mesh build makes one
			* render vertex of them, which is what keeps the vertex limits of the reduction settings in terms of render vertices.
			*/
			bool CanShareSimplifierVertex(const FVertexInstanceID VertexInstanceA, const FVertexInstanceID VertexInstanceB, const FOverlappingThresholds& Thresholds) const
			{
				const FVector3f& NormalA = Normals[VertexInstanceA];
				const FVector3f& NormalB = Normals[VertexInstanceB];
				const FVector3f& TangentA = Tangents[VertexInstanceA];
				const FVector3f& TangentB = Tangents[VertexInstanceB];
				if (!NormalsEqual(NormalA, NormalB, Thresholds) || !NormalsEqual(TangentA, TangentB, Thresholds))
				{
					return false;
				}

				const FVector3f BinormalA = FVector3f::CrossProduct(NormalA, TangentA) * BinormalSigns[VertexInstanceA];
				const FVector3f BinormalB = FVector3f::CrossProduct(NormalB, TangentB) * BinormalSigns[VertexInstanceB];
				if (!NormalsEqual(BinormalA, BinormalB, Thresholds))
				{
					return false;
				}

				if (Colors.IsValid() && !Colors[VertexInstanceA].Equals(Colors[VertexInstanceB]))
				{
					return false;
				}

				// Every channel is compared, including those the simplifier does not see, so that a seam in any of them survives.
				for (int32 UVChannel = 0, NumUVChannels = GetNumUVChannels(); UVChannel < NumUVChannels; ++UVChannel)
				{
					if (!UVsEqual(UVs.Get(VertexInstanceA, UVChannel), UVs.Get(VertexInstanceB, UVChannel), Thresholds))
					{
						return false;
					}
				}

				return true;
			}

			TVertexAttributesConstRef<FVector3f> Positions;
			TVertexInstanceAttributesConstRef<FVector3f> Normals;
			TVertexInstanceAttributesConstRef<FVector3f> Tangents;
			TVertexInstanceAttributesConstRef<float> BinormalSigns;
			TVertexInstanceAttributesConstRef<FVector4f> Colors;
			TVertexInstanceAttributesConstRef<FVector2f> UVs;
			FSkinWeightsVertexAttributesConstRef SkinWeights;
		};

		/**
		* Blend the bone matrices by the skin weights of a vertex. A bone without a matrix counts as identity, so that
		* its share of the vertex stays in the reference pose instead of pulling the vertex towards the origin.
		*/
		FMatrix MakeSkinningMatrix(const FVertexBoneWeightsConst& BoneWeights, TConstArrayView<FMatrix> BoneMatrices)
		{
			float TotalWeight = 0.0f;
			for (const UE::AnimationCore::FBoneWeight BoneWeight : BoneWeights)
			{
				TotalWeight += BoneWeight.GetWeight();
			}

			FMatrix BlendedMatrix(ForceInitToZero);
			bool bHasValidInfluence = false;
			if (TotalWeight > UE_SMALL_NUMBER)
			{
				for (const UE::AnimationCore::FBoneWeight BoneWeight : BoneWeights)
				{
					const int32 BoneIndex = BoneWeight.GetBoneIndex();
					if (BoneWeight.GetRawWeight() > 0)
					{
						const bool bHasMatrix = BoneMatrices.IsValidIndex(BoneIndex);
						BlendedMatrix += (bHasMatrix ? BoneMatrices[BoneIndex] : FMatrix::Identity) * (BoneWeight.GetWeight() / TotalWeight);
						bHasValidInfluence |= bHasMatrix;
					}
				}
			}

			return bHasValidInfluence ? BlendedMatrix : FMatrix::Identity;
		}

		/**
		* Get what to divide the UVs of a channel by to bring them within MaxUVMagnitude.
		* It is a power of two, so that scaling loses no precision, and the simplifier computes UVs linearly from the ones
		* it is given, so that multiplying its UVs by the scale again gives what it would have computed from unscaled UVs.
		*/
		float GetUVChannelScale(const FSourceAttributes& Source, TConstArrayView<FVertexInstanceID> VertexInstanceIDs, const int32 UVChannel)
		{
			float MaxMagnitude = 0.0f;
			for (const FVertexInstanceID VertexInstanceID : VertexInstanceIDs)
			{
				const FVector2f TexCoord = Source.UVs.Get(VertexInstanceID, UVChannel);
				// No scale brings a UV that is not finite within range.
				if (FMath::IsFinite(TexCoord.X))
				{
					MaxMagnitude = FMath::Max(MaxMagnitude, FMath::Abs(TexCoord.X));
				}
				if (FMath::IsFinite(TexCoord.Y))
				{
					MaxMagnitude = FMath::Max(MaxMagnitude, FMath::Abs(TexCoord.Y));
				}
			}

			float Scale = 1.0f;
			while (MaxMagnitude > MaxUVMagnitude * Scale)
			{
				Scale *= 2.0f;
			}
			return Scale;
		}

		/**
		* Bring a normal into the pose of a skinning matrix. Unlike a tangent, a normal has to stay perpendicular to the
		* surface, which under non-uniform scale or shear takes the inverse transpose of the matrix. The cofactors of the
		* matrix are that up to the determinant, whose sign keeps the normal on its side of a mirrored surface.
		* @return the normal in the pose, of unit length. Zero if the normal is zero or the matrix flattens it away.
		*/
		FVector3f TransformNormal(const FMatrix& SkinningMatrix, const FVector3f& Normal)
		{
			const double Side = (SkinningMatrix.RotDeterminant() < 0.0) ? -1.0 : 1.0;
			const FVector PosedNormal = FVector(SkinningMatrix.TransposeAdjoint().TransformVector(FVector(Normal))) * Side;

			// The cofactors go by the square of the scale, so a small scale leaves too short a normal to normalize as floats.
			return FVector3f(PosedNormal.GetSafeNormal(TNumericLimits<double>::Min()));
		}

		/**
		* Fill in a simplifier vertex from a vertex instance.
		* @param UVChannelScales - what to divide the UVs of each channel given to the simplifier by, as made by GetUVChannelScale.
		* @param SkinningMatrix - the pose to bring the vertex into, as made by MakeSkinningMatrix for VertexID. Null to leave it in the reference pose.
		* @return false if the vertex instance had an unusable tangent space that was replaced by a default one.
		*/
		bool MakeSimplifierVertex(
			const FSourceAttributes& Source,
			const FVertexID VertexID,
			const FVertexInstanceID VertexInstanceID,
			const FPolygonGroupID PolygonGroupID,
			const int32 SimplifierVertexIndex,
			TConstArrayView<float> UVChannelScales,
			const FMatrix* SkinningMatrix,
			MeshVertType& OutVertex)
		{
			const FVertexBoneWeightsConst BoneWeights = Source.SkinWeights.Get(VertexID);

			FVector3f Position = Source.Positions[VertexID];
			FVector3f TangentX = Source.Tangents[VertexInstanceID];
			FVector3f TangentZ = Source.Normals[VertexInstanceID];
			FVector3f TangentY = FVector3f::CrossProduct(TangentZ, TangentX).GetSafeNormal() * Source.BinormalSigns[VertexInstanceID];

			const bool bHasValidTangentSpace = !(TangentX.ContainsNaN() || TangentY.ContainsNaN() || TangentZ.ContainsNaN());
			if (!bHasValidTangentSpace)
			{
				TangentX = FVector3f::XAxisVector;
				TangentY = FVector3f::YAxisVector;
				TangentZ = FVector3f::ZAxisVector;
			}

			if (SkinningMatrix != nullptr)
			{
				Position = FVector3f(FVector(SkinningMatrix->TransformPosition(FVector(Position))));
				if (bHasValidTangentSpace)
				{
					TangentX = FVector3f(FVector(SkinningMatrix->TransformVector(FVector(TangentX))));
					TangentY = FVector3f(FVector(SkinningMatrix->TransformVector(FVector(TangentY))));
					TangentZ = TransformNormal(*SkinningMatrix, TangentZ);
				}
			}

			OutVertex.ClosestSrcVertIndex = SimplifierVertexIndex;
			OutVertex.MaterialIndex = static_cast<uint32>(PolygonGroupID.GetValue());
			OutVertex.Position = Position;

			MeshVertType::BasicAttrContainerType& BasicAttributes = OutVertex.BasicAttributes;
			BasicAttributes.Normal = TangentZ.GetSafeNormal();
			BasicAttributes.Tangent = TangentX.GetSafeNormal();
			BasicAttributes.BiTangent = TangentY.GetSafeNormal();
			BasicAttributes.Color = Source.Colors.IsValid() ? FLinearColor(Source.Colors[VertexInstanceID]) : FLinearColor::White;

			constexpr int32 MaxNumTexCoords = MeshVertType::BasicAttrContainerType::NumUVs;
			for (int32 TexCoordIndex = 0; TexCoordIndex < MaxNumTexCoords; ++TexCoordIndex)
			{
				FVector2f TexCoord = FVector2f::ZeroVector;
				if (TexCoordIndex < UVChannelScales.Num())
				{
					TexCoord = Source.UVs.Get(VertexInstanceID, TexCoordIndex) / UVChannelScales[TexCoordIndex];
					// Only UVs that are not finite are still out of range.
					TexCoord.X = FMath::Clamp(TexCoord.X, -MaxUVMagnitude, MaxUVMagnitude);
					TexCoord.Y = FMath::Clamp(TexCoord.Y, -MaxUVMagnitude, MaxUVMagnitude);
				}
				BasicAttributes.TexCoords[TexCoordIndex] = TexCoord;
			}

			for (const UE::AnimationCore::FBoneWeight BoneWeight : BoneWeights)
			{
				// Bones left unset are treated as having zero weight by the sparse container.
				if (BoneWeight.GetRawWeight() > 0)
				{
					OutVertex.SparseBones.SetElement(static_cast<int32>(BoneWeight.GetBoneIndex()), static_cast<double>(BoneWeight.GetWeight()));
				}
			}

			// Orthonormalizes the tangent space and orders the bones by weight, as the simplifier expects.
			OutVertex.Correct(BoneWeights.Num());

			return bHasValidTangentSpace;
		}

		bool ConvertWithValidTangentSpace(
			const FMeshDescription& MeshDescription,
			const FMeshDescriptionConversionSettings& Settings,
			const FString& MeshName,
			FSkinnedSkeletalMesh& OutSkinnedMesh,
			FMeshDescriptionVertexMap& OutVertexMap)
		{
			const FSourceAttributes Source(MeshDescription);

			TBitArray<> ExcludedPolygonGroups(false, MeshDescription.PolygonGroups().GetArraySize());
			for (const FPolygonGroupID PolygonGroupID : Settings.ExcludedPolygonGroups)
			{
				if (MeshDescription.IsPolygonGroupValid(PolygonGroupID))
				{
					ExcludedPolygonGroups[PolygonGroupID.GetValue()] = true;
				}
			}

			const int32 NumTexCoords = FMath::Min<int32>(Source.GetNumUVChannels(), MeshVertType::BasicAttrContainerType::NumUVs);

			TArray<uint32> Indices;
			Indices.Reserve(MeshDescription.Triangles().Num() * 3);

			// The simplifier vertices made from each vertex, as a linked list through NextVertexOfSameVertexID.
			TArray<int32> FirstVertexOfVertexID;
			FirstVertexOfVertexID.Init(INDEX_NONE, MeshDescription.Vertices().GetArraySize());
			TArray<int32> NextVertexOfSameVertexID;

			// Only exceeded when vertex instances are shared between polygon groups.
			const int32 ExpectedNumVertices = MeshDescription.VertexInstances().Num();
			OutVertexMap.VertexIDs.Reserve(ExpectedNumVertices);
			OutVertexMap.VertexInstanceIDs.Reserve(ExpectedNumVertices);
			OutVertexMap.PolygonGroupIndices.Reserve(ExpectedNumVertices);
			OutVertexMap.TriangleIDs.Reserve(MeshDescription.Triangles().Num());
			NextVertexOfSameVertexID.Reserve(ExpectedNumVertices);

			for (const FTriangleID TriangleID : MeshDescription.Triangles().GetElementIDs())
			{
				const FPolygonGroupID PolygonGroupID = MeshDescription.GetTrianglePolygonGroup(TriangleID);
				if (ExcludedPolygonGroups[PolygonGroupID.GetValue()])
				{
					continue;
				}

				OutVertexMap.TriangleIDs.Add(TriangleID);

				for (const FVertexInstanceID VertexInstanceID : MeshDescription.GetTriangleVertexInstances(TriangleID))
				{
					const FVertexID VertexID = MeshDescription.GetVertexInstanceVertex(VertexInstanceID);

					int32 VertexIndex = FirstVertexOfVertexID[VertexID.GetValue()];
					while (VertexIndex != INDEX_NONE)
					{
						// A vertex instance can be used by triangles in different polygon groups, but a simplifier vertex only has one material.
						if (OutVertexMap.PolygonGroupIndices[VertexIndex] == PolygonGroupID.GetValue() &&
							(OutVertexMap.VertexInstanceIDs[VertexIndex] == VertexInstanceID ||
							 Source.CanShareSimplifierVertex(OutVertexMap.VertexInstanceIDs[VertexIndex], VertexInstanceID, Settings.OverlappingThresholds)))
						{
							break;
						}
						VertexIndex = NextVertexOfSameVertexID[VertexIndex];
					}

					if (VertexIndex == INDEX_NONE)
					{
						VertexIndex = OutVertexMap.VertexIDs.Add(VertexID);
						OutVertexMap.VertexInstanceIDs.Add(VertexInstanceID);
						OutVertexMap.PolygonGroupIndices.Add(PolygonGroupID.GetValue());

						NextVertexOfSameVertexID.Add(FirstVertexOfVertexID[VertexID.GetValue()]);
						FirstVertexOfVertexID[VertexID.GetValue()] = VertexIndex;
					}

					Indices.Add(static_cast<uint32>(VertexIndex));
				}
			}

			if (Indices.IsEmpty())
			{
				return false;
			}

			OutSkinnedMesh.Resize(Indices.Num() / 3, OutVertexMap.VertexIDs.Num());
			OutSkinnedMesh.SetTexCoordCount(NumTexCoords);
			OutVertexMap.UVChannelScales.Reset(NumTexCoords);
			for (int32 UVChannel = 0; UVChannel < NumTexCoords; ++UVChannel)
			{
				OutVertexMap.UVChannelScales.Add(GetUVChannelScale(Source, OutVertexMap.VertexInstanceIDs, UVChannel));
			}
			for (int32 Index = 0; Index < Indices.Num(); ++Index)
			{
				OutSkinnedMesh.IndexBuffer[Index] = Indices[Index];
			}

			// The vertices are made in place, as copying one allocates for its bones, and by source vertex, as the simplifier vertices made from one share a skinning matrix.
			const bool bIsPosed = !Settings.BoneTransforms.IsEmpty();
			int32 NumInvalidTangentSpaces = 0;
			for (int32 VertexIDValue = 0; VertexIDValue < FirstVertexOfVertexID.Num(); ++VertexIDValue)
			{
				int32 VertexIndex = FirstVertexOfVertexID[VertexIDValue];
				if (VertexIndex == INDEX_NONE)
				{
					continue;
				}

				const FVertexID VertexID(VertexIDValue);
				const FMatrix SkinningMatrix = bIsPosed ? MakeSkinningMatrix(Source.SkinWeights.Get(VertexID), Settings.BoneTransforms) : FMatrix::Identity;
				for (; VertexIndex != INDEX_NONE; VertexIndex = NextVertexOfSameVertexID[VertexIndex])
				{
					const FPolygonGroupID PolygonGroupID(OutVertexMap.PolygonGroupIndices[VertexIndex]);
					if (!MakeSimplifierVertex(Source, VertexID, OutVertexMap.VertexInstanceIDs[VertexIndex], PolygonGroupID, VertexIndex, OutVertexMap.UVChannelScales,
						bIsPosed ? &SkinningMatrix : nullptr, OutSkinnedMesh.VertexBuffer[VertexIndex]))
					{
						++NumInvalidTangentSpaces;
					}
				}
			}

			if (NumInvalidTangentSpaces > 0)
			{
				UE_LOGF(LogSkeletalMeshReduction, Warning, "There were NaNs in the Tangent Space of %d source model vertices. %ls", NumInvalidTangentSpaces, *MeshName);
			}

			return true;
		}
	}

	bool ConvertMeshDescriptionToSkinnedSkeletalMesh(
		const FMeshDescription& MeshDescription,
		const FMeshDescriptionConversionSettings& Settings,
		const FString& MeshName,
		FSkinnedSkeletalMesh& OutSkinnedMesh,
		FMeshDescriptionVertexMap& OutVertexMap)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkeletalSimplifier::ConvertMeshDescriptionToSkinnedSkeletalMesh);

		OutSkinnedMesh.Empty();
		OutVertexMap.Reset();

		const Private::FSourceAttributes Source(MeshDescription);
		if (!Source.Positions.IsValid())
		{
			UE_LOGF(LogSkeletalMeshReduction, Warning, "Cannot reduce a mesh description that has no vertex positions. %ls", *MeshName);
			return false;
		}
		if (!Source.SkinWeights.IsValid())
		{
			UE_LOGF(LogSkeletalMeshReduction, Warning, "Cannot reduce a mesh description that has no skin weights. %ls", *MeshName);
			return false;
		}

		bool bHasInvalidNormals = true;
		bool bHasInvalidTangents = true;
		if (Source.HasTangentSpace())
		{
			if (Settings.bRepairInvalidNormalsAndTangents)
			{
				FStaticMeshOperations::HasInvalidVertexInstanceNormalsOrTangents(MeshDescription, bHasInvalidNormals, bHasInvalidTangents);
			}
			else
			{
				bHasInvalidNormals = false;
				bHasInvalidTangents = false;
			}
		}

		if (!bHasInvalidNormals && !bHasInvalidTangents)
		{
			return Private::ConvertWithValidTangentSpace(MeshDescription, Settings, MeshName, OutSkinnedMesh, OutVertexMap);
		}

		FMeshDescription RepairedMeshDescription = MeshDescription;

		// Computing normals and tangents compacts a mesh description that has gaps between its elements, which renumbers them. It is
		// compacted here instead, to know how to get from the elements of the copy back to those of the mesh description given by the caller.
		FElementIDRemappings Remappings;
		const bool bWasCompacted = RepairedMeshDescription.NeedsCompact();
		FMeshDescriptionConversionSettings RepairedSettings = Settings;
		TArray<FPolygonGroupID> RepairedExcludedPolygonGroups;
		if (bWasCompacted)
		{
			RepairedMeshDescription.Compact(Remappings);

			RepairedExcludedPolygonGroups.Reserve(Settings.ExcludedPolygonGroups.Num());
			for (const FPolygonGroupID PolygonGroupID : Settings.ExcludedPolygonGroups)
			{
				if (MeshDescription.IsPolygonGroupValid(PolygonGroupID))
				{
					RepairedExcludedPolygonGroups.Add(Remappings.GetRemappedPolygonGroupID(PolygonGroupID));
				}
			}
			RepairedSettings.ExcludedPolygonGroups = RepairedExcludedPolygonGroups;
		}

		FStaticMeshAttributes RepairedAttributes(RepairedMeshDescription);
		RepairedAttributes.Register(/*bKeepExistingAttribute*/ true);
		RepairedAttributes.RegisterTriangleNormalAndTangentAttributes();
		FStaticMeshOperations::ComputeTriangleTangentsAndNormals(RepairedMeshDescription);
		FStaticMeshOperations::RecomputeNormalsAndTangentsIfNeeded(RepairedMeshDescription, EComputeNTBsFlags::UseMikkTSpace);

		if (!Private::ConvertWithValidTangentSpace(RepairedMeshDescription, RepairedSettings, MeshName, OutSkinnedMesh, OutVertexMap))
		{
			return false;
		}

		if (bWasCompacted)
		{
			const auto MakeSourceIndexLookup = [](const TSparseArray<int32>& NewIndexLookup)
			{
				TArray<int32> SourceIndexLookup;
				SourceIndexLookup.Init(INDEX_NONE, NewIndexLookup.Num());
				for (TSparseArray<int32>::TConstIterator It(NewIndexLookup); It; ++It)
				{
					SourceIndexLookup[*It] = It.GetIndex();
				}
				return SourceIndexLookup;
			};

			const TArray<int32> SourceVertexIndices = MakeSourceIndexLookup(Remappings.NewVertexIndexLookup);
			const TArray<int32> SourceVertexInstanceIndices = MakeSourceIndexLookup(Remappings.NewVertexInstanceIndexLookup);
			const TArray<int32> SourceTriangleIndices = MakeSourceIndexLookup(Remappings.NewTriangleIndexLookup);
			const TArray<int32> SourcePolygonGroupIndices = MakeSourceIndexLookup(Remappings.NewPolygonGroupIndexLookup);

			for (int32 VertexIndex = 0; VertexIndex < OutVertexMap.VertexIDs.Num(); ++VertexIndex)
			{
				OutVertexMap.VertexIDs[VertexIndex] = FVertexID(SourceVertexIndices[OutVertexMap.VertexIDs[VertexIndex].GetValue()]);
				OutVertexMap.VertexInstanceIDs[VertexIndex] = FVertexInstanceID(SourceVertexInstanceIndices[OutVertexMap.VertexInstanceIDs[VertexIndex].GetValue()]);

				const int32 SourcePolygonGroupIndex = SourcePolygonGroupIndices[OutVertexMap.PolygonGroupIndices[VertexIndex]];
				OutVertexMap.PolygonGroupIndices[VertexIndex] = SourcePolygonGroupIndex;
				OutSkinnedMesh.VertexBuffer[VertexIndex].MaterialIndex = static_cast<uint32>(SourcePolygonGroupIndex);
			}
			for (FTriangleID& TriangleID : OutVertexMap.TriangleIDs)
			{
				TriangleID = FTriangleID(SourceTriangleIndices[TriangleID.GetValue()]);
			}
		}

		return true;
	}
}

namespace SkeletalSimplifier
{
	namespace Private
	{
		enum class ECollapseReplayLevel : uint8
		{
			/** Every vertex sharing the collapsed position gets the combined value. For data stored per vertex. */
			PositionGroup,

			/** Only the two vertices of each collapsed pair get their combined value. For data stored per vertex instance. */
			Wedge
		};

		/**
		* Apply the recorded collapses, in order, to a value held for each vertex given to the simplifier.
		* Combine is called as Combine(Value0, Value1, Alpha) and returns the value at Alpha between the two.
		*/
		template <typename ValueType, typename CombineType>
		void ReplayCollapses(const FCollapseLog& CollapseLog, const ECollapseReplayLevel Level, TArrayView<ValueType> Values, const CombineType& Combine)
		{
			TArray<ValueType, TInlineAllocator<8>> CombinedValues;

			const TConstArrayView<FCollapseLog::FVertexPair> AllVertexPairs = MakeConstArrayView(CollapseLog.VertexPairs);
			for (const FCollapseLog::FEdgeCollapse& EdgeCollapse : CollapseLog.EdgeCollapses)
			{
				const TConstArrayView<FCollapseLog::FVertexPair> VertexPairs = AllVertexPairs.Mid(EdgeCollapse.FirstVertexPairIndex, EdgeCollapse.NumVertexPairs);
				if (Level == ECollapseReplayLevel::PositionGroup)
				{
					const ValueType Combined = Combine(Values[EdgeCollapse.Vertex0Index], Values[EdgeCollapse.Vertex1Index], EdgeCollapse.Alpha);
					for (const FCollapseLog::FVertexPair& VertexPair : VertexPairs)
					{
						if (VertexPair.Vertex0Index != INDEX_NONE)
						{
							Values[VertexPair.Vertex0Index] = Combined;
						}
						if (VertexPair.Vertex1Index != INDEX_NONE)
						{
							Values[VertexPair.Vertex1Index] = Combined;
						}
					}
				}
				else
				{
					// Pairs of one collapse can share a vertex, where a seam ends at the edge. Every pair is combined from the
					// values of before the collapse, as the simplifier does, so none are written until all are combined.
					CombinedValues.Reset();
					for (const FCollapseLog::FVertexPair& VertexPair : VertexPairs)
					{
						if (VertexPair.Vertex0Index != INDEX_NONE && VertexPair.Vertex1Index != INDEX_NONE)
						{
							CombinedValues.Add(Combine(Values[VertexPair.Vertex0Index], Values[VertexPair.Vertex1Index], EdgeCollapse.Alpha));
						}
					}

					int32 CombinedIndex = 0;
					for (const FCollapseLog::FVertexPair& VertexPair : VertexPairs)
					{
						if (VertexPair.Vertex0Index != INDEX_NONE && VertexPair.Vertex1Index != INDEX_NONE)
						{
							Values[VertexPair.Vertex0Index] = CombinedValues[CombinedIndex];
							Values[VertexPair.Vertex1Index] = CombinedValues[CombinedIndex];
							++CombinedIndex;
						}
					}
				}
			}
		}

		/** Attribute types that are interpolated across a collapse. All other types take the value of the nearer end. */
		template <typename AttributeType> struct TIsBlendableAttribute { static constexpr bool Value = false; };
		template <> struct TIsBlendableAttribute<float> { static constexpr bool Value = true; };
		template <> struct TIsBlendableAttribute<FVector2f> { static constexpr bool Value = true; };
		template <> struct TIsBlendableAttribute<FVector3f> { static constexpr bool Value = true; };
		template <> struct TIsBlendableAttribute<FVector4f> { static constexpr bool Value = true; };

		/**
		* For each vertex given to the simplifier, the vertex whose value it ends up with when every collapse takes the value of the nearer end.
		*/
		TArray<int32> MakeNearestSourceVertIndices(const FCollapseLog& CollapseLog, const ECollapseReplayLevel Level, const int32 NumSourceVerts)
		{
			TArray<int32> NearestSourceVertIndices;
			NearestSourceVertIndices.Reserve(NumSourceVerts);
			for (int32 VertIndex = 0; VertIndex < NumSourceVerts; ++VertIndex)
			{
				NearestSourceVertIndices.Add(VertIndex);
			}

			ReplayCollapses(CollapseLog, Level, MakeArrayView(NearestSourceVertIndices),
				[](const int32 VertIndex0, const int32 VertIndex1, const float Alpha)
				{
					return (Alpha < 0.5f) ? VertIndex0 : VertIndex1;
				});

			return NearestSourceVertIndices;
		}

		int32 FindPositionGroup(TArray<int32>& PositionGroups, int32 VertIndex)
		{
			while (PositionGroups[VertIndex] != VertIndex)
			{
				PositionGroups[VertIndex] = PositionGroups[PositionGroups[VertIndex]];
				VertIndex = PositionGroups[VertIndex];
			}
			return VertIndex;
		}

		void MergePositionGroups(TArray<int32>& PositionGroups, const int32 VertIndexA, const int32 VertIndexB)
		{
			const int32 GroupA = FindPositionGroup(PositionGroups, VertIndexA);
			const int32 GroupB = FindPositionGroup(PositionGroups, VertIndexB);
			if (GroupA != GroupB)
			{
				PositionGroups[GroupB] = GroupA;
			}
		}

		/**
		* Partition the vertices given to the simplifier into those that end up as one vertex of the output: the ones made
		* from the same source vertex, and the ones brought together by a collapse. Use FindPositionGroup to get the group of a vertex.
		*/
		TArray<int32> MakePositionGroups(const FSimplifiedMeshDescription& SimplifiedMesh, const int32 SourceVertexArraySize)
		{
			const TArray<FVertexID>& SourceVertexIDs = SimplifiedMesh.SourceVertexMap.VertexIDs;

			TArray<int32> PositionGroups;
			PositionGroups.Reserve(SourceVertexIDs.Num());
			for (int32 VertIndex = 0; VertIndex < SourceVertexIDs.Num(); ++VertIndex)
			{
				PositionGroups.Add(VertIndex);
			}

			TArray<int32> FirstVertOfVertexID;
			FirstVertOfVertexID.Init(INDEX_NONE, SourceVertexArraySize);
			for (int32 VertIndex = 0; VertIndex < SourceVertexIDs.Num(); ++VertIndex)
			{
				int32& FirstVert = FirstVertOfVertexID[SourceVertexIDs[VertIndex].GetValue()];
				if (FirstVert == INDEX_NONE)
				{
					FirstVert = VertIndex;
				}
				else
				{
					MergePositionGroups(PositionGroups, FirstVert, VertIndex);
				}
			}

			const FCollapseLog& CollapseLog = SimplifiedMesh.CollapseLog;
			const TConstArrayView<FCollapseLog::FVertexPair> AllVertexPairs = MakeConstArrayView(CollapseLog.VertexPairs);
			for (const FCollapseLog::FEdgeCollapse& EdgeCollapse : CollapseLog.EdgeCollapses)
			{
				MergePositionGroups(PositionGroups, EdgeCollapse.Vertex0Index, EdgeCollapse.Vertex1Index);
				for (const FCollapseLog::FVertexPair& VertexPair : AllVertexPairs.Mid(EdgeCollapse.FirstVertexPairIndex, EdgeCollapse.NumVertexPairs))
				{
					if (VertexPair.Vertex0Index != INDEX_NONE)
					{
						MergePositionGroups(PositionGroups, EdgeCollapse.Vertex0Index, VertexPair.Vertex0Index);
					}
					if (VertexPair.Vertex1Index != INDEX_NONE)
					{
						MergePositionGroups(PositionGroups, EdgeCollapse.Vertex0Index, VertexPair.Vertex1Index);
					}
				}
			}

			return PositionGroups;
		}

		/** The most floats a vertex has in one replay of FBlendedChannelBatch. Bounds the memory a replay takes and keeps what a collapse touches of a vertex small. */
		constexpr int32 MaxBlendedFloatsPerVert = 32;

		/**
		* Apply the recorded collapses, in order, to NumFloatsPerVert floats held for each vertex given to the simplifier,
		* interpolating each float across a collapse.
		*/
		void ReplayCollapsesBlended(const FCollapseLog& CollapseLog, const ECollapseReplayLevel Level, TArrayView<float> Values, const int32 NumFloatsPerVert)
		{
			check(NumFloatsPerVert <= MaxBlendedFloatsPerVert);

			float* const AllValues = Values.GetData();
			const auto GetVertValues = [AllValues, NumFloatsPerVert](const int32 VertIndex)
			{
				return AllValues + VertIndex * NumFloatsPerVert;
			};

			const auto Combine = [NumFloatsPerVert](const float* Values0, const float* Values1, const float Alpha, float* OutCombined)
			{
				for (int32 FloatIndex = 0; FloatIndex < NumFloatsPerVert; ++FloatIndex)
				{
					OutCombined[FloatIndex] = Values0[FloatIndex] + (Values1[FloatIndex] - Values0[FloatIndex]) * Alpha;
				}
			};
			const SIZE_T NumBytesPerVert = NumFloatsPerVert * sizeof(float);

			float Combined[MaxBlendedFloatsPerVert] = {};

			// The combined values of every pair of a collapse, NumFloatsPerVert floats each.
			TArray<float> CombinedOfPairs;

			const TConstArrayView<FCollapseLog::FVertexPair> AllVertexPairs = MakeConstArrayView(CollapseLog.VertexPairs);
			for (const FCollapseLog::FEdgeCollapse& EdgeCollapse : CollapseLog.EdgeCollapses)
			{
				const TConstArrayView<FCollapseLog::FVertexPair> VertexPairs = AllVertexPairs.Mid(EdgeCollapse.FirstVertexPairIndex, EdgeCollapse.NumVertexPairs);
				if (Level == ECollapseReplayLevel::PositionGroup)
				{
					Combine(GetVertValues(EdgeCollapse.Vertex0Index), GetVertValues(EdgeCollapse.Vertex1Index), EdgeCollapse.Alpha, Combined);
					for (const FCollapseLog::FVertexPair& VertexPair : VertexPairs)
					{
						if (VertexPair.Vertex0Index != INDEX_NONE)
						{
							FMemory::Memcpy(GetVertValues(VertexPair.Vertex0Index), Combined, NumBytesPerVert);
						}
						if (VertexPair.Vertex1Index != INDEX_NONE)
						{
							FMemory::Memcpy(GetVertValues(VertexPair.Vertex1Index), Combined, NumBytesPerVert);
						}
					}
				}
				else
				{
					// As in ReplayCollapses, no pair is written until every pair is combined, since pairs can share a vertex.
					CombinedOfPairs.SetNumUninitialized(VertexPairs.Num() * NumFloatsPerVert, EAllowShrinking::No);
					for (int32 PairIndex = 0; PairIndex < VertexPairs.Num(); ++PairIndex)
					{
						const FCollapseLog::FVertexPair& VertexPair = VertexPairs[PairIndex];
						if (VertexPair.Vertex0Index != INDEX_NONE && VertexPair.Vertex1Index != INDEX_NONE)
						{
							Combine(GetVertValues(VertexPair.Vertex0Index), GetVertValues(VertexPair.Vertex1Index), EdgeCollapse.Alpha, &CombinedOfPairs[PairIndex * NumFloatsPerVert]);
						}
					}

					for (int32 PairIndex = 0; PairIndex < VertexPairs.Num(); ++PairIndex)
					{
						const FCollapseLog::FVertexPair& VertexPair = VertexPairs[PairIndex];
						if (VertexPair.Vertex0Index != INDEX_NONE && VertexPair.Vertex1Index != INDEX_NONE)
						{
							FMemory::Memcpy(GetVertValues(VertexPair.Vertex0Index), &CombinedOfPairs[PairIndex * NumFloatsPerVert], NumBytesPerVert);
							FMemory::Memcpy(GetVertValues(VertexPair.Vertex1Index), &CombinedOfPairs[PairIndex * NumFloatsPerVert], NumBytesPerVert);
						}
					}
				}
			}
		}

		/**
		* Interpolates attribute channels across the recorded collapses, several at a time. Walking the collapse log is what
		* costs, so the channels are laid out side by side for each vertex given to the simplifier and share a walk.
		* Nothing is written to a channel until the batch it is in is flushed, so Flush must be called after the last Add.
		*/
		class FBlendedChannelBatch
		{
		public:
			/** Writes the floats of a channel for every vertex given to the simplifier. Values is where those of the first vertex go, and Stride the number of floats from one vertex to the next. */
			using FGather = TFunction<void(float* Values, int32 Stride)>;

			/** Reads back what FGather wrote, once the collapses have been applied to it. */
			using FScatter = TFunction<void(const float* Values, int32 Stride)>;

			FBlendedChannelBatch(const FCollapseLog& InCollapseLog, const ECollapseReplayLevel InLevel, const int32 InNumSourceVerts)
				: CollapseLog(InCollapseLog)
				, Level(InLevel)
				, NumSourceVerts(InNumSourceVerts)
			{
			}

			void Add(const int32 NumFloats, FGather Gather, FScatter Scatter)
			{
				if (NumFloatsPerVert + NumFloats > MaxBlendedFloatsPerVert)
				{
					Flush();
				}
				Channels.Add({ NumFloatsPerVert, MoveTemp(Gather), MoveTemp(Scatter) });
				NumFloatsPerVert += NumFloats;
			}

			void Flush()
			{
				if (Channels.IsEmpty())
				{
					return;
				}

				Values.SetNumUninitialized(NumSourceVerts * NumFloatsPerVert, EAllowShrinking::No);
				for (const FChannel& Channel : Channels)
				{
					Channel.Gather(Values.GetData() + Channel.FirstFloatIndex, NumFloatsPerVert);
				}

				ReplayCollapsesBlended(CollapseLog, Level, MakeArrayView(Values), NumFloatsPerVert);

				for (const FChannel& Channel : Channels)
				{
					Channel.Scatter(Values.GetData() + Channel.FirstFloatIndex, NumFloatsPerVert);
				}

				Channels.Reset();
				NumFloatsPerVert = 0;
			}

		private:
			struct FChannel
			{
				int32 FirstFloatIndex = 0;
				FGather Gather;
				FScatter Scatter;
			};

			const FCollapseLog& CollapseLog;
			ECollapseReplayLevel Level;
			int32 NumSourceVerts;

			TArray<FChannel> Channels;
			int32 NumFloatsPerVert = 0;
			TArray<float> Values;
		};

		/**
		* Transfers the attributes of one element type from the source mesh description to the output.
		* Meant to be given to TAttributesSet::ForEach on the attributes of the output.
		*/
		template <typename ElementIDType>
		struct TAttributeTransfer
		{
			const FSimplifiedMeshDescription& SimplifiedMesh;
			const TAttributesSet<ElementIDType>& SourceAttributes;

			/** The source element of each vertex given to the simplifier. */
			TConstArrayView<ElementIDType> SourceElementIDs;

			/** The output element of each vertex of the simplified mesh. */
			TConstArrayView<ElementIDType> OutputElementIDs;

			/** As made by MakeNearestSourceVertIndices for the level the element type is replayed at. */
			TConstArrayView<int32> NearestSourceVertIndices;

			/** Attributes that are filled in by other means. */
			TConstArrayView<FName> SkippedAttributes;

			/** Takes the channels that are interpolated. They are only filled in once it is flushed. */
			FBlendedChannelBatch& BlendedChannels;

			bool ShouldTransfer(const FName AttributeName) const
			{
				return !SkippedAttributes.Contains(AttributeName) && !FSkeletalMeshAttributes::IsSkinWeightAttribute(AttributeName);
			}

			ElementIDType GetNearestSourceElementID(const int32 OutputVertIndex) const
			{
				return SourceElementIDs[NearestSourceVertIndices[SimplifiedMesh.SourceVertIndices[OutputVertIndex]]];
			}

			template <typename AttributeType>
			void operator()(const FName AttributeName, TMeshAttributesRef<ElementIDType, AttributeType> Dest) const
			{
				if (!ShouldTransfer(AttributeName))
				{
					return;
				}

				const TMeshAttributesConstRef<ElementIDType, AttributeType> Source = SourceAttributes.template GetAttributesRef<AttributeType>(AttributeName);
				if (!Source.IsValid())
				{
					return;
				}

				for (int32 Channel = 0, NumChannels = FMath::Min(Source.GetNumChannels(), Dest.GetNumChannels()); Channel < NumChannels; ++Channel)
				{
					if constexpr (TIsBlendableAttribute<AttributeType>::Value)
					{
						static_assert(sizeof(AttributeType) % sizeof(float) == 0, "Blendable attributes are made of floats alone.");
						BlendedChannels.Add(sizeof(AttributeType) / sizeof(float),
							[Source, Channel, SourceElementIDs = SourceElementIDs](float* Values, const int32 Stride)
							{
								for (const ElementIDType SourceElementID : SourceElementIDs)
								{
									const AttributeType Value = Source.Get(SourceElementID, Channel);
									FMemory::Memcpy(Values, &Value, sizeof(AttributeType));
									Values += Stride;
								}
							},
							[Dest, Channel, OutputElementIDs = OutputElementIDs, SourceVertIndices = MakeConstArrayView(SimplifiedMesh.SourceVertIndices)](const float* Values, const int32 Stride)
							{
								for (int32 OutputVertIndex = 0; OutputVertIndex < OutputElementIDs.Num(); ++OutputVertIndex)
								{
									AttributeType Value;
									FMemory::Memcpy(&Value, Values + SourceVertIndices[OutputVertIndex] * Stride, sizeof(AttributeType));
									Dest.Set(OutputElementIDs[OutputVertIndex], Channel, Value);
								}
							});
					}
					else
					{
						for (int32 OutputVertIndex = 0; OutputVertIndex < OutputElementIDs.Num(); ++OutputVertIndex)
						{
							Dest.Set(OutputElementIDs[OutputVertIndex], Channel, Source.Get(GetNearestSourceElementID(OutputVertIndex), Channel));
						}
					}
				}
			}

			template <typename AttributeType>
			void operator()(const FName AttributeName, TMeshAttributesRef<ElementIDType, TArrayView<AttributeType>> Dest) const
			{
				if (!ShouldTransfer(AttributeName))
				{
					return;
				}

				const TMeshAttributesConstRef<ElementIDType, TArrayView<const AttributeType>> Source = SourceAttributes.template GetAttributesRef<TArrayView<AttributeType>>(AttributeName);
				if (!Source.IsValid() || Source.GetExtent() != Dest.GetExtent())
				{
					return;
				}

				for (int32 Channel = 0, NumChannels = FMath::Min(Source.GetNumChannels(), Dest.GetNumChannels()); Channel < NumChannels; ++Channel)
				{
					for (int32 OutputVertIndex = 0; OutputVertIndex < OutputElementIDs.Num(); ++OutputVertIndex)
					{
						Dest.Set(OutputElementIDs[OutputVertIndex], Channel, Source.Get(GetNearestSourceElementID(OutputVertIndex), Channel));
					}
				}
			}

			template <typename AttributeType>
			void operator()(const FName AttributeName, TMeshAttributesRef<ElementIDType, TArrayAttribute<AttributeType>> Dest) const
			{
				if (!ShouldTransfer(AttributeName))
				{
					return;
				}

				const TMeshAttributesConstRef<ElementIDType, TArrayAttribute<const AttributeType>> Source = SourceAttributes.template GetAttributesRef<TArrayAttribute<AttributeType>>(AttributeName);
				if (!Source.IsValid())
				{
					return;
				}

				for (int32 Channel = 0, NumChannels = FMath::Min(Source.GetNumChannels(), Dest.GetNumChannels()); Channel < NumChannels; ++Channel)
				{
					for (int32 OutputVertIndex = 0; OutputVertIndex < OutputElementIDs.Num(); ++OutputVertIndex)
					{
						Dest.Set(OutputElementIDs[OutputVertIndex], Channel, Source.Get(GetNearestSourceElementID(OutputVertIndex), Channel));
					}
				}
			}
		};

		/**
		* Copies the attributes of one element type from elements of the source mesh description to elements of the output.
		* Meant to be given to TAttributesSet::ForEach on the attributes of the output.
		*/
		template <typename ElementIDType>
		struct TAttributeCopy
		{
			const TAttributesSet<ElementIDType>& SourceAttributes;

			/** The source element to copy to each of OutputElementIDs. */
			TConstArrayView<ElementIDType> SourceElementIDs;
			TConstArrayView<ElementIDType> OutputElementIDs;

			/** Attributes that are filled in by other means. */
			TConstArrayView<FName> SkippedAttributes;

			template <typename SourceRefType, typename DestRefType>
			void Copy(const SourceRefType& Source, const DestRefType& Dest) const
			{
				for (int32 Channel = 0, NumChannels = FMath::Min(Source.GetNumChannels(), Dest.GetNumChannels()); Channel < NumChannels; ++Channel)
				{
					for (int32 ElementIndex = 0; ElementIndex < OutputElementIDs.Num(); ++ElementIndex)
					{
						Dest.Set(OutputElementIDs[ElementIndex], Channel, Source.Get(SourceElementIDs[ElementIndex], Channel));
					}
				}
			}

			template <typename AttributeType>
			void operator()(const FName AttributeName, TMeshAttributesRef<ElementIDType, AttributeType> Dest) const
			{
				const TMeshAttributesConstRef<ElementIDType, AttributeType> Source = SourceAttributes.template GetAttributesRef<AttributeType>(AttributeName);
				if (!SkippedAttributes.Contains(AttributeName) && Source.IsValid())
				{
					Copy(Source, Dest);
				}
			}

			template <typename AttributeType>
			void operator()(const FName AttributeName, TMeshAttributesRef<ElementIDType, TArrayView<AttributeType>> Dest) const
			{
				const TMeshAttributesConstRef<ElementIDType, TArrayView<const AttributeType>> Source = SourceAttributes.template GetAttributesRef<TArrayView<AttributeType>>(AttributeName);
				if (!SkippedAttributes.Contains(AttributeName) && Source.IsValid() && Source.GetExtent() == Dest.GetExtent())
				{
					Copy(Source, Dest);
				}
			}

			template <typename AttributeType>
			void operator()(const FName AttributeName, TMeshAttributesRef<ElementIDType, TArrayAttribute<AttributeType>> Dest) const
			{
				const TMeshAttributesConstRef<ElementIDType, TArrayAttribute<const AttributeType>> Source = SourceAttributes.template GetAttributesRef<TArrayAttribute<AttributeType>>(AttributeName);
				if (!SkippedAttributes.Contains(AttributeName) && Source.IsValid())
				{
					Copy(Source, Dest);
				}
			}
		};

		/**
		* Registers the attributes of one element type of the source on the output, with the same channels, default value
		* and flags, but without their values. Meant to be given to TAttributesSet::ForEach on the attributes of the source.
		*/
		template <typename ElementIDType>
		struct TAttributeRegistration
		{
			TAttributesSet<ElementIDType>& OutAttributes;

			/** Cleared when an attribute of the source could not be registered. */
			bool& bOutRegisteredAll;

			template <typename AttributeType>
			void operator()(const FName AttributeName, TMeshAttributesRef<ElementIDType, const AttributeType> Source) const
			{
				OutAttributes.template RegisterAttribute<AttributeType>(AttributeName, Source.GetNumChannels(), Source.GetDefaultValue(), Source.GetFlags());
			}

			template <typename AttributeType>
			void operator()(const FName AttributeName, TMeshAttributesRef<ElementIDType, TArrayAttribute<const AttributeType>> Source) const
			{
				OutAttributes.template RegisterAttribute<AttributeType[]>(AttributeName, Source.GetNumChannels(), Source.GetDefaultValue(), Source.GetFlags());
			}

			template <typename AttributeType>
			void operator()(const FName AttributeName, TMeshAttributesRef<ElementIDType, TArrayView<const AttributeType>> Source) const
			{
				// Registering an array attribute takes its extent at compile time, so only those every mesh description starts out with can be matched.
				const TMeshAttributesRef<ElementIDType, TArrayView<AttributeType>> Dest = OutAttributes.template GetAttributesRef<TArrayView<AttributeType>>(AttributeName);
				if (Dest.IsValid() && Dest.GetExtent() == Source.GetExtent())
				{
					Dest.SetNumChannels(Source.GetNumChannels());
				}
				else
				{
					bOutRegisteredAll = false;
				}
			}
		};

		/**
		* Make a mesh description that has every attribute, the polygon groups, the bones and any other kind of element of the source,
		* but none of its vertices, vertex instances, UVs, edges, triangles and polygons.
		*/
		void MakeMeshDescriptionWithoutGeometry(const FMeshDescription& Source, FMeshDescription& OutMeshDescription)
		{
			OutMeshDescription = FMeshDescription();
			if (OutMeshDescription.GetNumUVElementChannels() != Source.GetNumUVElementChannels())
			{
				OutMeshDescription.SetNumUVChannels(Source.GetNumUVElementChannels());
			}

			// The attributes are registered afresh, as copying the source to then empty it copies every value it holds, morph targets included.
			bool bRegisteredAll = true;
			Source.VertexAttributes().ForEach(TAttributeRegistration<FVertexID>{ OutMeshDescription.VertexAttributes(), bRegisteredAll });
			Source.VertexInstanceAttributes().ForEach(TAttributeRegistration<FVertexInstanceID>{ OutMeshDescription.VertexInstanceAttributes(), bRegisteredAll });
			Source.EdgeAttributes().ForEach(TAttributeRegistration<FEdgeID>{ OutMeshDescription.EdgeAttributes(), bRegisteredAll });
			Source.TriangleAttributes().ForEach(TAttributeRegistration<FTriangleID>{ OutMeshDescription.TriangleAttributes(), bRegisteredAll });
			Source.PolygonAttributes().ForEach(TAttributeRegistration<FPolygonID>{ OutMeshDescription.PolygonAttributes(), bRegisteredAll });
			for (int32 UVChannel = 0; UVChannel < Source.GetNumUVElementChannels(); ++UVChannel)
			{
				Source.UVAttributes(UVChannel).ForEach(TAttributeRegistration<FUVID>{ OutMeshDescription.UVAttributes(UVChannel), bRegisteredAll });
			}

			if (!bRegisteredAll)
			{
				OutMeshDescription = Source;
				OutMeshDescription.Vertices().Reset();
				OutMeshDescription.VertexInstances().Reset();
				OutMeshDescription.Edges().Reset();
				OutMeshDescription.Triangles().Reset();
				OutMeshDescription.Polygons().Reset();
				for (int32 UVChannel = 0; UVChannel < OutMeshDescription.GetNumUVElementChannels(); ++UVChannel)
				{
					OutMeshDescription.UVs(UVChannel).Reset();
				}
				OutMeshDescription.ResetIndexers();
				return;
			}

			OutMeshDescription.PolygonGroups() = Source.PolygonGroups();
			for (const TPair<FName, FMeshElementTypeWrapper>& SourceElements : Source.GetElements())
			{
				if (!OutMeshDescription.GetElements().Contains(SourceElements.Key))
				{
					OutMeshDescription.GetElements().Add(SourceElements.Key, SourceElements.Value);
				}
			}
		}

		struct FInfluence
		{
			int32 BoneIndex = INDEX_NONE;
			float Weight = 0.0f;
		};

		/** The influences of a vertex, ordered by bone index so that two sets can be blended in a single pass. */
		using FInfluenceArray = TArray<FInfluence, TInlineAllocator<8>>;

		/** Bound on the influences carried through the replay, to keep heavily collapsed vertices from accumulating every bone near them. */
		constexpr int32 MaxBlendedInfluences = 2 * UE::AnimationCore::MaxInlineBoneWeightCount;

		FInfluenceArray MakeInfluences(const FVertexBoneWeightsConst& BoneWeights)
		{
			FInfluenceArray Influences;
			for (const UE::AnimationCore::FBoneWeight BoneWeight : BoneWeights)
			{
				if (BoneWeight.GetRawWeight() > 0)
				{
					Influences.Add({ static_cast<int32>(BoneWeight.GetBoneIndex()), BoneWeight.GetWeight() });
				}
			}
			Influences.Sort([](const FInfluence& A, const FInfluence& B) { return A.BoneIndex < B.BoneIndex; });
			return Influences;
		}

		FInfluenceArray MakeInfluences(const MeshVertType::BoneContainer& SparseBones)
		{
			FInfluenceArray Influences;
			for (const TPair<int32, double>& BoneAndWeight : SparseBones.GetData())
			{
				if (BoneAndWeight.Value > 0.0)
				{
					Influences.Add({ BoneAndWeight.Key, static_cast<float>(BoneAndWeight.Value) });
				}
			}
			Influences.Sort([](const FInfluence& A, const FInfluence& B) { return A.BoneIndex < B.BoneIndex; });
			return Influences;
		}

		FInfluenceArray BlendInfluences(const FInfluenceArray& Influences0, const FInfluenceArray& Influences1, const float Alpha)
		{
			FInfluenceArray Blended;
			const auto AddInfluence = [&Blended](const int32 BoneIndex, const float Weight)
			{
				if (Weight > 0.0f)
				{
					Blended.Add({ BoneIndex, Weight });
				}
			};

			int32 Index0 = 0;
			int32 Index1 = 0;
			while (Index0 < Influences0.Num() || Index1 < Influences1.Num())
			{
				const bool bHas0 = Index0 < Influences0.Num();
				const bool bHas1 = Index1 < Influences1.Num();
				if (bHas0 && (!bHas1 || Influences0[Index0].BoneIndex < Influences1[Index1].BoneIndex))
				{
					AddInfluence(Influences0[Index0].BoneIndex, Influences0[Index0].Weight * (1.0f - Alpha));
					++Index0;
				}
				else if (bHas1 && (!bHas0 || Influences1[Index1].BoneIndex < Influences0[Index0].BoneIndex))
				{
					AddInfluence(Influences1[Index1].BoneIndex, Influences1[Index1].Weight * Alpha);
					++Index1;
				}
				else
				{
					AddInfluence(Influences0[Index0].BoneIndex, FMath::Lerp(Influences0[Index0].Weight, Influences1[Index1].Weight, Alpha));
					++Index0;
					++Index1;
				}
			}

			if (Blended.Num() > MaxBlendedInfluences)
			{
				Blended.Sort([](const FInfluence& A, const FInfluence& B) { return A.Weight > B.Weight; });
				Blended.SetNum(MaxBlendedInfluences);
				Blended.Sort([](const FInfluence& A, const FInfluence& B) { return A.BoneIndex < B.BoneIndex; });
			}

			return Blended;
		}

		void SetInfluences(
			FSkinWeightsVertexAttributesRef SkinWeights,
			const FVertexID VertexID,
			const FInfluenceArray& Influences,
			const UE::AnimationCore::FBoneWeightsSettings& BoneWeightsSettings)
		{
			TArray<UE::AnimationCore::FBoneWeight, TInlineAllocator<MaxBlendedInfluences>> BoneWeights;
			for (const FInfluence& Influence : Influences)
			{
				BoneWeights.Add(UE::AnimationCore::FBoneWeight(static_cast<FBoneIndexType>(Influence.BoneIndex), Influence.Weight));
			}
			SkinWeights.Set(VertexID, BoneWeights, BoneWeightsSettings);
		}

		/** Deltas shorter than this are stored as no delta at all. */
		constexpr float MinMorphDeltaLength = UE_KINDA_SMALL_NUMBER;

		FVector3f FinalizeMorphDelta(const FVector3f& Delta, const FMatrix* SkinningMatrix)
		{
			const FVector3f PosedDelta = (SkinningMatrix != nullptr) ? FVector3f(FVector(SkinningMatrix->TransformVector(FVector(Delta)))) : Delta;
			return (PosedDelta.SizeSquared() < FMath::Square(MinMorphDeltaLength)) ? FVector3f::ZeroVector : PosedDelta;
		}

		/**
		* As FinalizeMorphDelta, for the delta of a normal. A normal is not posed like a position, see TransformNormal, so
		* neither is its delta: the morphed normal is posed, and the delta is what takes the posed normal there.
		* @param PosedNormal - the normal the delta is added to, already in the pose of the skinning matrix.
		*/
		FVector3f FinalizeMorphNormalDelta(const FVector3f& Delta, const FVector3f& PosedNormal, const FMatrix* SkinningMatrix)
		{
			if (SkinningMatrix == nullptr || Delta.SizeSquared() < FMath::Square(MinMorphDeltaLength))
			{
				return FinalizeMorphDelta(Delta, nullptr);
			}

			// The transpose undoes what TransformNormal does, up to length, unless the matrix flattens the mesh. Then there
			// is no normal to get back, nor a pose for one, and the delta is posed like that of a position.
			const FVector3f Normal(FVector(SkinningMatrix->GetTransposed().TransformVector(FVector(PosedNormal))).GetSafeNormal(TNumericLimits<double>::Min()));
			if (Normal.IsZero())
			{
				return FinalizeMorphDelta(Delta, SkinningMatrix);
			}

			const FVector3f MorphedNormal = Normal + Delta;
			const float MorphedLength = MorphedNormal.Size();
			const FVector3f PosedMorphedDirection = TransformNormal(*SkinningMatrix, MorphedNormal);
			if (PosedMorphedDirection.IsZero() && MorphedLength > UE_SMALL_NUMBER)
			{
				return FinalizeMorphDelta(Delta, SkinningMatrix);
			}

			// A morphed normal need not be of unit length, so it keeps the length it has.
			return FinalizeMorphDelta(PosedMorphedDirection * MorphedLength - PosedNormal, nullptr);
		}
	}

	void BuildSimplifiedMeshDescription(
		const FMeshDescription& SourceMeshDescription,
		const FSimplifiedMeshDescription& SimplifiedMesh,
		const FMeshDescriptionOutputSettings& Settings,
		FMeshDescription& OutMeshDescription)
	{
		using namespace Private;

		TRACE_CPUPROFILER_EVENT_SCOPE(SkeletalSimplifier::BuildSimplifiedMeshDescription);

		const FSkinnedSkeletalMesh& Mesh = SimplifiedMesh.Mesh;
		const FMeshDescriptionVertexMap& SourceVertexMap = SimplifiedMesh.SourceVertexMap;
		const FCollapseLog& CollapseLog = SimplifiedMesh.CollapseLog;
		const int32 NumOutputVerts = Mesh.NumVertices();
		const int32 NumSourceVerts = SourceVertexMap.VertexIDs.Num();
		check(SimplifiedMesh.SourceVertIndices.Num() == NumOutputVerts);

		MakeMeshDescriptionWithoutGeometry(SourceMeshDescription, OutMeshDescription);

		FSkeletalMeshAttributes OutAttributes(OutMeshDescription);
		OutAttributes.Register(/*bKeepExistingAttribute*/ true);

		// Neither can be kept meaningful once the vertices have been merged.
		OutAttributes.UnregisterImportPointIndexAttribute();
		if (OutAttributes.HasSourceGeometryParts())
		{
			OutAttributes.SourceGeometryParts().Reset();
		}

		TVertexAttributesRef<FVector3f> OutPositions = OutAttributes.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector3f> OutNormals = OutAttributes.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector3f> OutTangents = OutAttributes.GetVertexInstanceTangents();
		TVertexInstanceAttributesRef<float> OutBinormalSigns = OutAttributes.GetVertexInstanceBinormalSigns();
		TVertexInstanceAttributesRef<FVector4f> OutColors = OutAttributes.GetVertexInstanceColors();
		TVertexInstanceAttributesRef<FVector2f> OutUVs = OutAttributes.GetVertexInstanceUVs();

		TArray<int32> PositionGroups = MakePositionGroups(SimplifiedMesh, SourceMeshDescription.Vertices().GetArraySize());
		TArray<FVertexID> VertexIDOfPositionGroup;
		VertexIDOfPositionGroup.Init(FVertexID(INDEX_NONE), NumSourceVerts);

		TArray<FVertexID> OutputVertexIDs;
		TArray<FVertexInstanceID> OutputVertexInstanceIDs;
		OutputVertexIDs.Reserve(NumOutputVerts);
		OutputVertexInstanceIDs.Reserve(NumOutputVerts);
		OutMeshDescription.ReserveNewVertexInstances(NumOutputVerts);

		for (int32 OutputVertIndex = 0; OutputVertIndex < NumOutputVerts; ++OutputVertIndex)
		{
			const MeshVertType& Vertex = Mesh.VertexBuffer[OutputVertIndex];
			const MeshVertType::BasicAttrContainerType& BasicAttributes = Vertex.BasicAttributes;

			FVertexID& VertexID = VertexIDOfPositionGroup[FindPositionGroup(PositionGroups, SimplifiedMesh.SourceVertIndices[OutputVertIndex])];
			if (VertexID.GetValue() == INDEX_NONE)
			{
				VertexID = OutMeshDescription.CreateVertex();
				OutPositions[VertexID] = Vertex.Position;
			}

			const FVertexInstanceID VertexInstanceID = OutMeshDescription.CreateVertexInstance(VertexID);
			OutNormals[VertexInstanceID] = BasicAttributes.Normal;
			OutTangents[VertexInstanceID] = BasicAttributes.Tangent;
			const float BinormalDirection = FVector3f::DotProduct(FVector3f::CrossProduct(BasicAttributes.Normal, BasicAttributes.Tangent), BasicAttributes.BiTangent);
			OutBinormalSigns[VertexInstanceID] = (BinormalDirection < 0.0f) ? -1.0f : 1.0f;
			if (OutColors.IsValid())
			{
				OutColors[VertexInstanceID] = FVector4f(BasicAttributes.Color);
			}

			OutputVertexIDs.Add(VertexID);
			OutputVertexInstanceIDs.Add(VertexInstanceID);
		}

		const int32 NumTriangles = Mesh.NumIndices() / 3;
		check(SimplifiedMesh.SourceTriIndices.Num() == NumTriangles);

		// The triangles made, and the source triangle that each is what is left of.
		TArray<FTriangleID> OutputTriangleIDs;
		TArray<FTriangleID> SourceTriangleIDs;
		OutputTriangleIDs.Reserve(NumTriangles);
		SourceTriangleIDs.Reserve(NumTriangles);

		OutMeshDescription.ReserveNewTriangles(NumTriangles);
		OutMeshDescription.ReserveNewPolygons(NumTriangles);
		for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
		{
			const uint32* TriangleIndices = &Mesh.IndexBuffer[TriangleIndex * 3];
			const FVertexID TriangleVertexIDs[3] = { OutputVertexIDs[TriangleIndices[0]], OutputVertexIDs[TriangleIndices[1]], OutputVertexIDs[TriangleIndices[2]] };
			if (TriangleVertexIDs[0] == TriangleVertexIDs[1] || TriangleVertexIDs[1] == TriangleVertexIDs[2] || TriangleVertexIDs[2] == TriangleVertexIDs[0])
			{
				continue;
			}

			const FVertexInstanceID TriangleVertexInstanceIDs[3] = { OutputVertexInstanceIDs[TriangleIndices[0]], OutputVertexInstanceIDs[TriangleIndices[1]], OutputVertexInstanceIDs[TriangleIndices[2]] };
			const FPolygonGroupID PolygonGroupID(static_cast<int32>(Mesh.VertexBuffer[TriangleIndices[0]].MaterialIndex));
			const FPolygonID PolygonID = OutMeshDescription.CreatePolygon(PolygonGroupID, TriangleVertexInstanceIDs);

			OutputTriangleIDs.Add(OutMeshDescription.GetPolygonTriangles(PolygonID)[0]);
			SourceTriangleIDs.Add(SourceVertexMap.TriangleIDs[SimplifiedMesh.SourceTriIndices[TriangleIndex]]);
		}

		// The source triangle of each triangle made, by the value of its ID.
		TArray<FTriangleID> SourceTriangleIDOfTriangle;
		SourceTriangleIDOfTriangle.Init(FTriangleID(INDEX_NONE), OutMeshDescription.Triangles().GetArraySize());
		for (int32 TriangleIndex = 0; TriangleIndex < OutputTriangleIDs.Num(); ++TriangleIndex)
		{
			SourceTriangleIDOfTriangle[OutputTriangleIDs[TriangleIndex].GetValue()] = SourceTriangleIDs[TriangleIndex];
		}

		// Triangles that were one polygon in the source are made one polygon again, as far as the ones left of it still have a single
		// perimeter between them. Nothing to do for a source without such polygons, which has as many polygons as triangles.
		if (SourceMeshDescription.Polygons().Num() < SourceMeshDescription.Triangles().Num())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SkeletalSimplifier::MakePolygons);

			static const FName SourcePolygonAttributeName("SkeletalSimplifierSourcePolygon");
			TTriangleAttributesRef<int32> SourcePolygons = OutMeshDescription.TriangleAttributes().RegisterAttribute<int32>(SourcePolygonAttributeName, 1, INDEX_NONE, EMeshAttributeFlags::Transient);
			for (int32 TriangleIndex = 0; TriangleIndex < OutputTriangleIDs.Num(); ++TriangleIndex)
			{
				SourcePolygons[OutputTriangleIDs[TriangleIndex]] = SourceMeshDescription.GetTrianglePolygon(SourceTriangleIDs[TriangleIndex]).GetValue();
			}

			// This makes the polygons anew, and keeps the triangles.
			OutMeshDescription.PolygonizeMesh(SourcePolygonAttributeName);
			OutMeshDescription.TriangleAttributes().UnregisterAttribute(SourcePolygonAttributeName);
		}

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SkeletalSimplifier::TransferTriangleAndPolygonAttributes);

			// What ties a triangle of the output to the rest of it, and what is computed from it once it is complete.
			const FName SkippedTriangleAttributes[] = {
				MeshAttribute::Triangle::VertexInstanceIndex, MeshAttribute::Triangle::PolygonIndex, MeshAttribute::Triangle::EdgeIndex,
				MeshAttribute::Triangle::VertexIndex, MeshAttribute::Triangle::UVIndex, MeshAttribute::Triangle::PolygonGroupIndex,
				MeshAttribute::Triangle::Normal, MeshAttribute::Triangle::Tangent, MeshAttribute::Triangle::Binormal };
			OutMeshDescription.TriangleAttributes().ForEach(TAttributeCopy<FTriangleID>{
				SourceMeshDescription.TriangleAttributes(), SourceTriangleIDs, OutputTriangleIDs, SkippedTriangleAttributes });

			// Every triangle of a polygon is what is left of the same source polygon.
			TArray<FPolygonID> OutputPolygonIDs;
			TArray<FPolygonID> SourcePolygonIDs;
			OutputPolygonIDs.Reserve(OutMeshDescription.Polygons().Num());
			SourcePolygonIDs.Reserve(OutMeshDescription.Polygons().Num());
			for (const FPolygonID PolygonID : OutMeshDescription.Polygons().GetElementIDs())
			{
				const FTriangleID SourceTriangleID = SourceTriangleIDOfTriangle[OutMeshDescription.GetPolygonTriangles(PolygonID)[0].GetValue()];
				OutputPolygonIDs.Add(PolygonID);
				SourcePolygonIDs.Add(SourceMeshDescription.GetTrianglePolygon(SourceTriangleID));
			}

			const FName SkippedPolygonAttributes[] = { MeshAttribute::Polygon::PolygonGroupIndex };
			OutMeshDescription.PolygonAttributes().ForEach(TAttributeCopy<FPolygonID>{
				SourceMeshDescription.PolygonAttributes(), SourcePolygonIDs, OutputPolygonIDs, SkippedPolygonAttributes });
		}

		TArray<FPolygonGroupID> EmptyPolygonGroupIDs;
		for (const FPolygonGroupID PolygonGroupID : OutMeshDescription.PolygonGroups().GetElementIDs())
		{
			if (OutMeshDescription.GetNumPolygonGroupPolygons(PolygonGroupID) == 0)
			{
				EmptyPolygonGroupIDs.Add(PolygonGroupID);
			}
		}
		for (const FPolygonGroupID PolygonGroupID : EmptyPolygonGroupIDs)
		{
			OutMeshDescription.DeletePolygonGroup(PolygonGroupID);
		}

		// Everything the simplifier does not carry itself, which includes the morph target deltas.
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SkeletalSimplifier::TransferVertexAttributes);
			const TArray<int32> NearestSourceVertIndices = MakeNearestSourceVertIndices(CollapseLog, ECollapseReplayLevel::PositionGroup, NumSourceVerts);
			const FName SkippedAttributes[] = { MeshAttribute::Vertex::Position };
			FBlendedChannelBatch BlendedChannels(CollapseLog, ECollapseReplayLevel::PositionGroup, NumSourceVerts);
			OutMeshDescription.VertexAttributes().ForEach(TAttributeTransfer<FVertexID>{
				SimplifiedMesh, SourceMeshDescription.VertexAttributes(),
				SourceVertexMap.VertexIDs, OutputVertexIDs, NearestSourceVertIndices, SkippedAttributes, BlendedChannels });
			BlendedChannels.Flush();
		}
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SkeletalSimplifier::TransferVertexInstanceAttributes);
			const TArray<int32> NearestSourceVertIndices = MakeNearestSourceVertIndices(CollapseLog, ECollapseReplayLevel::Wedge, NumSourceVerts);
			// The vertex index is what ties a vertex instance of the output to its vertex, so the one of the source must not replace it.
			const FName SkippedAttributes[] = {
				MeshAttribute::VertexInstance::VertexIndex,
				MeshAttribute::VertexInstance::Normal, MeshAttribute::VertexInstance::Tangent,
				MeshAttribute::VertexInstance::BinormalSign, MeshAttribute::VertexInstance::Color };
			FBlendedChannelBatch BlendedChannels(CollapseLog, ECollapseReplayLevel::Wedge, NumSourceVerts);
			OutMeshDescription.VertexInstanceAttributes().ForEach(TAttributeTransfer<FVertexInstanceID>{
				SimplifiedMesh, SourceMeshDescription.VertexInstanceAttributes(),
				SourceVertexMap.VertexInstanceIDs, OutputVertexInstanceIDs, NearestSourceVertIndices, SkippedAttributes, BlendedChannels });
			BlendedChannels.Flush();
		}

		// The UV channels the simplifier optimized, and the ones to copy from the nearest source vertex, replace the ones transferred above.
		if (OutUVs.IsValid())
		{
			const TVertexInstanceAttributesConstRef<FVector2f> SourceUVs = FStaticMeshConstAttributes(SourceMeshDescription).GetVertexInstanceUVs();
			const int32 NumCopyableUVChannels = SourceUVs.IsValid() ? FMath::Min(SourceUVs.GetNumChannels(), OutUVs.GetNumChannels()) : 0;
			TBitArray<> NearestVertexUVChannels(false, OutUVs.GetNumChannels());
			for (const int32 UVChannel : Settings.NearestVertexUVChannels)
			{
				if (UVChannel >= 0 && UVChannel < NumCopyableUVChannels)
				{
					NearestVertexUVChannels[UVChannel] = true;
				}
			}

			const int32 NumSimplifiedUVChannels = FMath::Min3(Mesh.TexCoordCount(), OutUVs.GetNumChannels(), SourceVertexMap.UVChannelScales.Num());
			for (int32 OutputVertIndex = 0; OutputVertIndex < NumOutputVerts; ++OutputVertIndex)
			{
				for (int32 UVChannel = 0; UVChannel < NumSimplifiedUVChannels; ++UVChannel)
				{
					if (!NearestVertexUVChannels[UVChannel])
					{
						const FVector2f TexCoord = Mesh.VertexBuffer[OutputVertIndex].BasicAttributes.TexCoords[UVChannel] * SourceVertexMap.UVChannelScales[UVChannel];
						OutUVs.Set(OutputVertexInstanceIDs[OutputVertIndex], UVChannel, TexCoord);
					}
				}
			}

			if (NearestVertexUVChannels.Contains(true))
			{
				const TArray<int32> NearestSourceVertIndices = MakeNearestSourceVertIndices(CollapseLog, ECollapseReplayLevel::Wedge, NumSourceVerts);
				for (int32 OutputVertIndex = 0; OutputVertIndex < NumOutputVerts; ++OutputVertIndex)
				{
					const FVertexInstanceID SourceVertexInstanceID = SourceVertexMap.VertexInstanceIDs[NearestSourceVertIndices[SimplifiedMesh.SourceVertIndices[OutputVertIndex]]];
					for (TConstSetBitIterator<> UVChannelIt(NearestVertexUVChannels); UVChannelIt; ++UVChannelIt)
					{
						OutUVs.Set(OutputVertexInstanceIDs[OutputVertIndex], UVChannelIt.GetIndex(), SourceUVs.Get(SourceVertexInstanceID, UVChannelIt.GetIndex()));
					}
				}
			}
		}

		UE::AnimationCore::FBoneWeightsSettings BoneWeightsSettings;
		BoneWeightsSettings.SetMaxWeightCount(FMath::Clamp(Settings.MaxBonesPerVertex, 1, UE::AnimationCore::MaxInlineBoneWeightCount));

		const FSkeletalMeshConstAttributes SourceAttributes(SourceMeshDescription);
		for (const FName ProfileName : SourceAttributes.GetSkinWeightProfileNames())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SkeletalSimplifier::TransferSkinWeights);
			const FSkinWeightsVertexAttributesConstRef SourceSkinWeights = SourceAttributes.GetVertexSkinWeights(ProfileName);
			FSkinWeightsVertexAttributesRef OutSkinWeights = OutAttributes.GetVertexSkinWeights(ProfileName);
			if (!SourceSkinWeights.IsValid() || !OutSkinWeights.IsValid())
			{
				continue;
			}

			if (Settings.bInterpolateInfluences)
			{
				TArray<FInfluenceArray> Influences;
				Influences.Reserve(NumSourceVerts);
				for (const FVertexID SourceVertexID : SourceVertexMap.VertexIDs)
				{
					Influences.Add(MakeInfluences(SourceSkinWeights.Get(SourceVertexID)));
				}

				ReplayCollapses(CollapseLog, ECollapseReplayLevel::PositionGroup, MakeArrayView(Influences), &BlendInfluences);

				for (int32 OutputVertIndex = 0; OutputVertIndex < NumOutputVerts; ++OutputVertIndex)
				{
					SetInfluences(OutSkinWeights, OutputVertexIDs[OutputVertIndex], Influences[SimplifiedMesh.SourceVertIndices[OutputVertIndex]], BoneWeightsSettings);
				}
			}
			else if (ProfileName == FSkeletalMeshAttributes::DefaultSkinWeightProfileName)
			{
				for (int32 OutputVertIndex = 0; OutputVertIndex < NumOutputVerts; ++OutputVertIndex)
				{
					SetInfluences(OutSkinWeights, OutputVertexIDs[OutputVertIndex], MakeInfluences(Mesh.VertexBuffer[OutputVertIndex].SparseBones), BoneWeightsSettings);
				}
			}
			else
			{
				// The same source vertex the simplifier copied the default weights from.
				for (int32 OutputVertIndex = 0; OutputVertIndex < NumOutputVerts; ++OutputVertIndex)
				{
					const int32 ClosestSourceVertIndex = Mesh.VertexBuffer[OutputVertIndex].ClosestSrcVertIndex;
					const int32 SourceVertIndex = SourceVertexMap.VertexIDs.IsValidIndex(ClosestSourceVertIndex) ? ClosestSourceVertIndex : SimplifiedMesh.SourceVertIndices[OutputVertIndex];
					SetInfluences(OutSkinWeights, OutputVertexIDs[OutputVertIndex], MakeInfluences(SourceSkinWeights.Get(SourceVertexMap.VertexIDs[SourceVertIndex])), BoneWeightsSettings);
				}
			}
		}

		// The morph deltas were transferred as they are in the reference pose. Bring them into the pose the mesh was simplified in.
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SkeletalSimplifier::PoseMorphTargetDeltas);
			TArray<FMatrix> SkinningMatrices;
			if (!Settings.BoneTransforms.IsEmpty())
			{
				const FSkinWeightsVertexAttributesConstRef OutDefaultSkinWeights(OutAttributes.GetVertexSkinWeights());
				SkinningMatrices.Init(FMatrix::Identity, OutMeshDescription.Vertices().GetArraySize());
				if (OutDefaultSkinWeights.IsValid())
				{
					for (const FVertexID VertexID : OutMeshDescription.Vertices().GetElementIDs())
					{
						SkinningMatrices[VertexID.GetValue()] = MakeSkinningMatrix(OutDefaultSkinWeights.Get(VertexID), Settings.BoneTransforms);
					}
				}
			}

			const auto GetSkinningMatrix = [&SkinningMatrices](const FVertexID VertexID) -> const FMatrix*
			{
				return SkinningMatrices.IsEmpty() ? nullptr : &SkinningMatrices[VertexID.GetValue()];
			};

			for (const FName MorphTargetName : OutAttributes.GetMorphTargetNames())
			{
				TVertexAttributesRef<FVector3f> PositionDeltas = OutAttributes.GetVertexMorphPositionDelta(MorphTargetName);
				if (PositionDeltas.IsValid())
				{
					for (const FVertexID VertexID : OutMeshDescription.Vertices().GetElementIDs())
					{
						PositionDeltas[VertexID] = FinalizeMorphDelta(PositionDeltas[VertexID], GetSkinningMatrix(VertexID));
					}
				}

				TVertexInstanceAttributesRef<FVector3f> NormalDeltas = OutAttributes.GetVertexInstanceMorphNormalDelta(MorphTargetName);
				if (NormalDeltas.IsValid())
				{
					const TVertexInstanceAttributesConstRef<FVector3f> PosedNormals = OutAttributes.GetVertexInstanceNormals();
					for (const FVertexInstanceID VertexInstanceID : OutMeshDescription.VertexInstances().GetElementIDs())
					{
						NormalDeltas[VertexInstanceID] = FinalizeMorphNormalDelta(NormalDeltas[VertexInstanceID], PosedNormals[VertexInstanceID], GetSkinningMatrix(OutMeshDescription.GetVertexInstanceVertex(VertexInstanceID)));
					}
				}
			}
		}

		if (!Settings.BonesToRemove.IsEmpty())
		{
			FSkeletalMeshOperations::RemoveBones(OutMeshDescription, Settings.BonesToRemove, BoneWeightsSettings);
		}

		FStaticMeshOperations::DetermineEdgeHardnessesFromVertexInstanceNormals(OutMeshDescription);
		if (OutMeshDescription.TriangleAttributes().HasAttribute(MeshAttribute::Triangle::Normal))
		{
			FStaticMeshOperations::ComputeTriangleTangentsAndNormals(OutMeshDescription);
		}
	}
}
