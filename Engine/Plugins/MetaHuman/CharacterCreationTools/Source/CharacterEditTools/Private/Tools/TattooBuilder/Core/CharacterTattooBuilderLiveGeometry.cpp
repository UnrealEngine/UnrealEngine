// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Core/CharacterTattooBuilderLiveGeometry.h"

#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Hash/CityHash.h"
#include "Math/IntVector.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "UObject/WeakObjectPtr.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderLiveGeometry"

DEFINE_LOG_CATEGORY_STATIC(LogCharacterTattooBuilderLiveGeometry, Log, All);

namespace UE::CharacterEditTools::Tattoo
{
	namespace LiveGeometryPrivate
	{
		/** UV0 of the live mesh must equal the data's within this, per component (fast path: the stored order). */
		constexpr float IdentityUVTolerance = 1e-3f;
		/** UV0 candidates of the remap (live UVs are quantised by up to 2.44e-4; 1e-3 is not unique on the face). Grid cell = tolerance. */
		constexpr float MatchUVTolerance = 5e-4f;
		constexpr int32 SharedEdge = -2;

		/** The material a render section draws with (LODMaterialMap override, else the section's own), like the surface geometry builder. */
		int32 GetSectionMaterial(TNotNull<const USkeletalMesh*> InMesh, int32 InLOD, int32 InSectionIndex, const FSkelMeshRenderSection& InSection)
		{
			const FSkeletalMeshLODInfo* Info = InMesh->GetLODInfo(InLOD);
			return Info && Info->LODMaterialMap.IsValidIndex(InSectionIndex) && Info->LODMaterialMap[InSectionIndex] != INDEX_NONE
				? Info->LODMaterialMap[InSectionIndex]
				: InSection.MaterialIndex;
		}

		/** Triangle key invariant under rotation, winding kept: the smallest corner first. */
		FIntVector TriangleKey(int32 InA, int32 InB, int32 InC)
		{
			if (InA <= InB && InA <= InC)
			{
				return FIntVector(InA, InB, InC);
			}
			if (InB <= InA && InB <= InC)
			{
				return FIntVector(InB, InC, InA);
			}
			return FIntVector(InC, InA, InB);
		}

		uint64 EdgeKey(int32 InFrom, int32 InTo)
		{
			return (uint64(uint32(InFrom)) << 32) | uint64(uint32(InTo));
		}

		uint64 CellKey(int64 InX, int64 InY)
		{
			return (uint64(uint32(int32(InX))) << 32) | uint64(uint32(int32(InY)));
		}

		bool UVWithin(const FVector2f& InA, const FVector2f& InB, float InTolerance)
		{
			return FMath::Abs(InA.X - InB.X) <= InTolerance && FMath::Abs(InA.Y - InB.Y) <= InTolerance;
		}

		uint64 HashBinding(const FCharacterTattooBuilderRenderBinding& InBinding)
		{
			const uint64 Vertices = CityHash64(reinterpret_cast<const char*>(InBinding.RenderVertexOfVertex.GetData()), InBinding.RenderVertexOfVertex.Num() * sizeof(int32));
			const uint64 Triangles = CityHash64(reinterpret_cast<const char*>(InBinding.RenderTriangleOfTriangle.GetData()), InBinding.RenderTriangleOfTriangle.Num() * sizeof(int32));
			const uint64 Key = CityHash128to64(Uint128_64(Vertices, Triangles));
			return Key ? Key : 1;
		}

		using FCopyKey = TPair<FVector3f, FVector2f>;

		using FCandidateList = TArray<int32, TInlineAllocator<2>>;
		using FCandidateLists = TArray<FCandidateList>;

		bool AssignCandidate(int32 InVertex, int32 InRender, TArray<int32>& InOutMap, TArray<int32>& InOutOwner, FCandidateLists& InOutCandidates)
		{
			if (InOutOwner[InRender] != INDEX_NONE && InOutOwner[InRender] != InVertex)
			{
				return false;
			}
			InOutMap[InVertex] = InRender;
			InOutCandidates[InVertex].Reset();
			InOutCandidates[InVertex].Add(InRender);
			InOutOwner[InRender] = InVertex;
			return true;
		}

		/** Propagates topology constraints, optionally starting from one bounded candidate seed. */
		bool TryResolveCandidateMap(const FCandidateLists& InInitialCandidates, const TBitArray<>& InBoundVertices, const TArray<int32>& InIndices,
			const TMap<uint64, int32>& InOpposite, const TMap<FIntVector, int32>& InLiveTriangles, const TArray<int32>& InNextSameTriangle,
			int32 InNumRenderVertices, int32 InSeedVertex, int32 InSeedRender, TArray<int32>& OutMap, FCandidateLists& OutCandidates, int32& OutRounds,
			int32& OutConflicts)
		{
			const int32 NumVertices = InInitialCandidates.Num();
			const int32 NumTriangles = InIndices.Num() / 3;
			OutMap.Init(INDEX_NONE, NumVertices);
			OutCandidates = InInitialCandidates;
			TArray<int32> Owner;
			Owner.Init(INDEX_NONE, InNumRenderVertices);
			OutRounds = 0;
			OutConflicts = 0;

			for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
			{
				if (InBoundVertices[Vertex] && OutCandidates[Vertex].Num() == 1
					&& !AssignCandidate(Vertex, OutCandidates[Vertex][0], OutMap, Owner, OutCandidates))
				{
					++OutConflicts;
				}
			}
			if (OutConflicts > 0)
			{
				return false;
			}
			if (InSeedVertex != INDEX_NONE
				&& (!InBoundVertices[InSeedVertex] || !OutCandidates[InSeedVertex].Contains(InSeedRender)
					|| !AssignCandidate(InSeedVertex, InSeedRender, OutMap, Owner, OutCandidates)))
			{
				return false;
			}

			bool bChanged = true;
			while (bChanged)
			{
				bChanged = false;
				++OutRounds;
				for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
				{
					for (int32 Corner = 0; Corner < 3; ++Corner)
					{
						const int32 A = InIndices[Triangle * 3 + Corner];
						const int32 B = InIndices[Triangle * 3 + (Corner + 1) % 3];
						const int32 C = InIndices[Triangle * 3 + (Corner + 2) % 3];
						if (OutMap[C] != INDEX_NONE || OutCandidates[C].IsEmpty())
						{
							continue;
						}

						if (OutMap[A] != INDEX_NONE && OutMap[B] != INDEX_NONE)
						{
							const int32* Third = InOpposite.Find(EdgeKey(OutMap[A], OutMap[B]));
							if (!Third || *Third == SharedEdge)
							{
								continue;
							}
							if (OutCandidates[C].Contains(*Third) && AssignCandidate(C, *Third, OutMap, Owner, OutCandidates))
							{
								bChanged = true;
							}
							else
							{
								OutCandidates[C].Reset();
								bChanged = true;
							}
							continue;
						}

						// One known corner plus winding can determine both remaining corners if only one candidate pair fits.
						if (OutMap[A] == INDEX_NONE || OutMap[B] != INDEX_NONE || OutMap[C] != INDEX_NONE)
						{
							continue;
						}
						int32 MatchingB = INDEX_NONE;
						int32 MatchingC = INDEX_NONE;
						bool bUniquePair = true;
						for (const int32 CandidateB : OutCandidates[B])
						{
							if (Owner[CandidateB] != INDEX_NONE)
							{
								continue;
							}
							const int32* Third = InOpposite.Find(EdgeKey(OutMap[A], CandidateB));
							if (!Third || *Third == SharedEdge || *Third == CandidateB || !OutCandidates[C].Contains(*Third) || Owner[*Third] != INDEX_NONE)
							{
								continue;
							}
							if (MatchingB != INDEX_NONE && (MatchingB != CandidateB || MatchingC != *Third))
							{
								bUniquePair = false;
								break;
							}
							MatchingB = CandidateB;
							MatchingC = *Third;
						}
						if (bUniquePair && MatchingB != INDEX_NONE && MatchingB != MatchingC)
						{
							const bool bAssignedB = AssignCandidate(B, MatchingB, OutMap, Owner, OutCandidates);
							const bool bAssignedC = bAssignedB && AssignCandidate(C, MatchingC, OutMap, Owner, OutCandidates);
							bChanged |= bAssignedB && bAssignedC;
						}
					}
				}

				// Enforce one-to-one ownership before the next topology pass.
				for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
				{
					if (!InBoundVertices[Vertex] || OutMap[Vertex] != INDEX_NONE || OutCandidates[Vertex].Num() < 2)
					{
						continue;
					}
					for (int32 CandidateIndex = OutCandidates[Vertex].Num() - 1; CandidateIndex >= 0; --CandidateIndex)
					{
						const int32 Render = OutCandidates[Vertex][CandidateIndex];
						if (Owner[Render] != INDEX_NONE && Owner[Render] != Vertex)
						{
							OutCandidates[Vertex].RemoveAt(CandidateIndex, 1, EAllowShrinking::No);
							bChanged = true;
						}
					}
					if (OutCandidates[Vertex].Num() == 1)
					{
						if (!AssignCandidate(Vertex, OutCandidates[Vertex][0], OutMap, Owner, OutCandidates))
						{
							++OutConflicts;
							return false;
						}
						bChanged = true;
					}
				}
			}

			for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
			{
				if (InBoundVertices[Vertex] && OutMap[Vertex] == INDEX_NONE)
				{
					return false;
				}
			}

			TBitArray<> Used(false, NumTriangles);
			for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
			{
				const int32 A = OutMap[InIndices[Triangle * 3]];
				const int32 B = OutMap[InIndices[Triangle * 3 + 1]];
				const int32 C = OutMap[InIndices[Triangle * 3 + 2]];
				const int32* Head = InLiveTriangles.Find(TriangleKey(A, B, C));
				int32 Live = Head ? *Head : INDEX_NONE;
				while (Live != INDEX_NONE && Used[Live])
				{
					Live = InNextSameTriangle[Live];
				}
				if (Live == INDEX_NONE)
				{
					return false;
				}
				Used[Live] = true;
			}
			return true;
		}

		/**
		 * The mesh build can split one source vertex into render copies with the same position and UV0 (a hard normal edge: the
		 * generated Fort face has 2 more render vertices than its DNA). Corners on a copy are redirected to the copy the corners
		 * reach first; capture averages the copies' normals (AverageWeldedNormals). Normals are not part of the key: the copies of a
		 * hard edge differ in normal by definition. False (corners untouched) without CPU positions/UV0 or with an out-of-range corner.
		 */
		bool WeldSplitVertices(const FSkeletalMeshLODRenderData& InLOD, TArray<int32>& InOutCorners)
		{
			const FPositionVertexBuffer& PositionBuffer = InLOD.StaticVertexBuffers.PositionVertexBuffer;
			const FStaticMeshVertexBuffer& VertexBuffer = InLOD.StaticVertexBuffers.StaticMeshVertexBuffer;
			const int32 NumRenderVertices = static_cast<int32>(PositionBuffer.GetNumVertices());
			if (!PositionBuffer.GetVertexData() || !VertexBuffer.GetAllowCPUAccess() || !VertexBuffer.GetTexCoordData() || VertexBuffer.GetNumTexCoords() == 0
				|| VertexBuffer.GetNumVertices() != PositionBuffer.GetNumVertices())
			{
				return false;
			}
			for (const int32 Corner : InOutCorners)
			{
				if (Corner < 0 || Corner >= NumRenderVertices)
				{
					return false;
				}
			}
			TMap<FCopyKey, int32> FirstCopy;
			TMap<int32, int32> CopyOf;
			for (int32& Corner : InOutCorners)
			{
				if (const int32* Known = CopyOf.Find(Corner))
				{
					Corner = *Known;
					continue;
				}
				const int32 First = FirstCopy.FindOrAdd(FCopyKey(PositionBuffer.VertexPosition(Corner), VertexBuffer.GetVertexUV(Corner, 0)), Corner);
				CopyOf.Add(Corner, First);
				Corner = First;
			}
			return true;
		}

		/**
		 * A welded binding maps each data vertex to the first of its render copies, so InOutNormals hold that copy's normal. Replaces
		 * it with the normalized sum over every render copy (same position and UV0): a hard edge gets one smooth normal, like the data's
		 * single vertex, instead of whichever side the corners reached first. Only called for welded bindings (rare), so the full
		 * render vertex scan is acceptable.
		 */
		void AverageWeldedNormals(const FSkeletalMeshLODRenderData& InLOD, const FCharacterTattooBuilderRenderBinding& InBinding, TArray<FVector3f>& InOutNormals)
		{
			const FPositionVertexBuffer& PositionBuffer = InLOD.StaticVertexBuffers.PositionVertexBuffer;
			const FStaticMeshVertexBuffer& VertexBuffer = InLOD.StaticVertexBuffers.StaticMeshVertexBuffer;
			if (!VertexBuffer.GetTexCoordData() || VertexBuffer.GetNumTexCoords() == 0)
			{
				return;
			}

			TMap<FCopyKey, FVector3f> SumOfCopy;
			SumOfCopy.Reserve(InBinding.RenderVertexOfVertex.Num());
			for (const int32 RenderVertex : InBinding.RenderVertexOfVertex)
			{
				SumOfCopy.Add(FCopyKey(PositionBuffer.VertexPosition(RenderVertex), VertexBuffer.GetVertexUV(RenderVertex, 0)), FVector3f::ZeroVector);
			}
			const uint32 NumRenderVertices = PositionBuffer.GetNumVertices();
			for (uint32 RenderVertex = 0; RenderVertex < NumRenderVertices; ++RenderVertex)
			{
				if (FVector3f* Sum = SumOfCopy.Find(FCopyKey(PositionBuffer.VertexPosition(RenderVertex), VertexBuffer.GetVertexUV(RenderVertex, 0))))
				{
					const FVector4f TangentZ = VertexBuffer.VertexTangentZ(RenderVertex);
					*Sum += FVector3f(TangentZ.X, TangentZ.Y, TangentZ.Z);
				}
			}
			for (int32 Vertex = 0; Vertex < InOutNormals.Num(); ++Vertex)
			{
				const int32 RenderVertex = InBinding.RenderVertexOfVertex[Vertex];
				const FVector3f Sum = SumOfCopy.FindChecked(FCopyKey(PositionBuffer.VertexPosition(RenderVertex), VertexBuffer.GetVertexUV(RenderVertex, 0)));
				// Opposite normals cancel out: keep the captured copy's normal then.
				if (Sum.SizeSquared() > UE_KINDA_SMALL_NUMBER)
				{
					InOutNormals[Vertex] = Sum.GetUnsafeNormal();
				}
			}
		}

		/**
		 * The surface data's own copies (same position and UV0, kept apart by the source mesh): OutRepresentative[Vertex] is the copy
		 * its triangles reach first, so a live section whose copies are welded binds every copy to one render vertex. Returns the
		 * number of distinct vertices.
		 */
		int32 FindDataCopies(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, TArray<int32>& OutRepresentative)
		{
			const int32 NumVertices = InData->UV0s.Num();
			OutRepresentative.Init(INDEX_NONE, NumVertices);
			TMap<FCopyKey, int32> FirstCopy;
			FirstCopy.Reserve(NumVertices);
			for (const int32 Vertex : InData->Indices)
			{
				if (OutRepresentative[Vertex] == INDEX_NONE)
				{
					OutRepresentative[Vertex] = FirstCopy.FindOrAdd(FCopyKey(InData->Positions[Vertex], InData->UV0s[Vertex]), Vertex);
				}
			}
			int32 NumDistinct = FirstCopy.Num();
			for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
			{
				if (OutRepresentative[Vertex] == INDEX_NONE)
				{
					OutRepresentative[Vertex] = Vertex;
					++NumDistinct;
				}
			}
			return NumDistinct;
		}

		/**
		 * Live section of InData on InMesh: UV0 of every render vertex, the section corners (split copies welded with bInWeldCopies)
		 * and triangle ids. False with OutError.
		 */
		bool ReadSection(TNotNull<const USkeletalMesh*> InMesh, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, bool bInNeedUVs, bool bInWeldCopies,
			TArray<FVector2f>& OutUV0s, TArray<int32>& OutCorners, TArray<int32>& OutTriangleIds, bool& bOutHasIndices, FText& OutError)
		{
			const FText MeshName = FText::FromString(InMesh->GetPathName());
			bOutHasIndices = false;
			if (InMesh->IsCompiling())
			{
				OutError = FText::Format(LOCTEXT("Compiling", "'{0}' is still compiling; live geometry is captured after it finishes."), MeshName);
				return false;
			}
			const FSkeletalMeshRenderData* RenderData = InMesh->GetResourceForRendering();
			if (!RenderData || !RenderData->LODRenderData.IsValidIndex(InData->LOD))
			{
				OutError = FText::Format(LOCTEXT("NoLOD", "'{0}' has no render data for LOD {1}."), MeshName, InData->LOD);
				return false;
			}
			const FSkeletalMeshLODRenderData& LOD = RenderData->LODRenderData[InData->LOD];
			const FPositionVertexBuffer& PositionBuffer = LOD.StaticVertexBuffers.PositionVertexBuffer;
			const FStaticMeshVertexBuffer& VertexBuffer = LOD.StaticVertexBuffers.StaticMeshVertexBuffer;
			const int32 NumRenderVertices = static_cast<int32>(PositionBuffer.GetNumVertices());
			if (bInNeedUVs)
			{
				if (NumRenderVertices == 0 || !VertexBuffer.GetAllowCPUAccess() || !VertexBuffer.GetTexCoordData()
					|| VertexBuffer.GetNumVertices() != PositionBuffer.GetNumVertices() || VertexBuffer.GetNumTexCoords() == 0)
				{
					OutError = FText::Format(LOCTEXT("NoCPUGeometry", "No CPU geometry for live capture ('{0}' LOD {1} keeps no CPU vertex data)."), MeshName, InData->LOD);
					return false;
				}
				OutUV0s.SetNumUninitialized(NumRenderVertices);
				for (int32 Vertex = 0; Vertex < NumRenderVertices; ++Vertex)
				{
					OutUV0s[Vertex] = VertexBuffer.GetVertexUV(Vertex, 0);
				}
			}

			OutCorners.Reset();
			OutTriangleIds.Reset();
			const FRawStaticIndexBuffer16or32Interface* IndexBuffer = LOD.MultiSizeIndexContainer.IsIndexBufferValid() ? LOD.MultiSizeIndexContainer.GetIndexBuffer() : nullptr;
			if (!IndexBuffer || IndexBuffer->Num() <= 0 || IndexBuffer->GetResourceDataSize() <= 0)
			{
				return true;
			}
			bOutHasIndices = true;
			const int32 NumIndices = IndexBuffer->Num();
			for (int32 SectionIndex = 0; SectionIndex < LOD.RenderSections.Num(); ++SectionIndex)
			{
				const FSkelMeshRenderSection& Section = LOD.RenderSections[SectionIndex];
				if (GetSectionMaterial(InMesh, InData->LOD, SectionIndex, Section) != InData->MaterialSection)
				{
					continue;
				}
				const int64 End = int64(Section.BaseIndex) + int64(Section.NumTriangles) * 3;
				if (End > NumIndices)
				{
					OutError = FText::Format(LOCTEXT("SectionRange", "Render section {1} of '{0}' runs past the index buffer. The topology differs."), MeshName, SectionIndex);
					return false;
				}
				for (int64 Offset = Section.BaseIndex; Offset < End; ++Offset)
				{
					OutCorners.Add(static_cast<int32>(IndexBuffer->Get(static_cast<uint32>(Offset))));
					if ((Offset - Section.BaseIndex) % 3 == 0)
					{
						OutTriangleIds.Add(static_cast<int32>(Offset / 3));
					}
				}
			}
			if (bInWeldCopies && !WeldSplitVertices(LOD, OutCorners))
			{
				OutError = FText::Format(LOCTEXT("NoWeld", "'{0}' LOD {1} keeps no CPU positions to weld its split render vertices."), MeshName, InData->LOD);
				return false;
			}
			return true;
		}

		/** The surface data has the arrays a binding needs. */
		bool HasBindableGeometry(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, FText& OutError)
		{
			const int32 NumVertices = InData->UV0s.Num();
			bool bValid = InData->HasGeometry() && NumVertices > 0 && InData->Positions.Num() == NumVertices && InData->Indices.Num() % 3 == 0;
			for (int32 Index = 0; bValid && Index < InData->Indices.Num(); ++Index)
			{
				bValid = InData->Indices[Index] >= 0 && InData->Indices[Index] < NumVertices;
			}
			if (!bValid)
			{
				OutError = FText::Format(LOCTEXT("NoDataGeometry", "The surface data '{0}' has no skin geometry to match a live mesh against."),
					FText::FromString(InData->GetPathName()));
			}
			return bValid;
		}

		struct FCacheEntry
		{
			TWeakObjectPtr<const USkeletalMesh> Mesh;
			const FSkeletalMeshRenderData* RenderData = nullptr;
			TWeakObjectPtr<const UCharacterTattooBuilderSurfaceData> Data;
			FString TopologyRevision;
			TSharedPtr<const FCharacterTattooBuilderRenderBinding> Binding;
		};

		TArray<FCacheEntry>& GetCache()
		{
			static TArray<FCacheEntry> Cache;
			return Cache;
		}
	}

	bool ResolveRenderBinding(TConstArrayView<FVector2f> InRenderUV0s, TConstArrayView<int32> InCorners, TConstArrayView<int32> InRenderTriangleIds,
		TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, const FText& InMeshName, FCharacterTattooBuilderRenderBinding& OutBinding, FText& OutError)
	{
		using namespace LiveGeometryPrivate;

		OutBinding = FCharacterTattooBuilderRenderBinding();
		if (!HasBindableGeometry(InData, OutError))
		{
			return false;
		}
		const FText Material = FText::AsNumber(InData->MaterialSection);
		const int32 NumVertices = InData->UV0s.Num();
		const int32 NumTriangles = InData->Indices.Num() / 3;
		const int32 NumRenderVertices = InRenderUV0s.Num();
		if (InCorners.Num() != InData->Indices.Num() || InRenderTriangleIds.Num() * 3 != InCorners.Num())
		{
			OutError = FText::Format(LOCTEXT("IndexCount", "'{0}' material {1} draws {2} indices; the surface data has {3}. The topology differs."),
				InMeshName, Material, InCorners.Num(), InData->Indices.Num());
			return false;
		}

		// Vertices the live section uses.
		TBitArray<> SectionUsesVertex(false, NumRenderVertices);
		TArray<int32> SectionVertices;
		SectionVertices.Reserve(NumVertices);
		for (const int32 Corner : InCorners)
		{
			if (Corner < 0 || Corner >= NumRenderVertices)
			{
				OutError = FText::Format(LOCTEXT("VertexRange", "'{0}' has {1} render vertices; the section needs vertex {2}. The topology differs."),
					InMeshName, NumRenderVertices, Corner);
				return false;
			}
			if (!SectionUsesVertex[Corner])
			{
				SectionUsesVertex[Corner] = true;
				SectionVertices.Add(Corner);
			}
		}
		// A section with welded copies (FindDataCopies) binds each of the data's copies to one render vertex.
		TArray<int32> Indices(InData->Indices);
		TArray<int32> Representative;
		if (SectionVertices.Num() != NumVertices)
		{
			const int32 NumDistinct = FindDataCopies(InData, Representative);
			if (SectionVertices.Num() != NumDistinct)
			{
				OutError = FText::Format(LOCTEXT("VertexCount", "'{0}' material {1} uses {2} render vertices; the surface data has {3}. The topology differs."),
					InMeshName, Material, SectionVertices.Num(), NumVertices);
				return false;
			}
			for (int32& Index : Indices)
			{
				Index = Representative[Index];
			}
		}
		TBitArray<> BoundVertices(true, NumVertices);
		if (!Representative.IsEmpty())
		{
			for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
			{
				BoundVertices[Vertex] = Representative[Vertex] == Vertex;
			}
		}

		// Fast path: the stored order, corner for corner, UV0 within 1e-3.
		const TArray<int32>& Stored = InData->RenderVertexIndices;
		if (Representative.IsEmpty() && Stored.Num() == NumVertices)
		{
			bool bSame = true;
			for (int32 Vertex = 0; bSame && Vertex < NumVertices; ++Vertex)
			{
				bSame = Stored[Vertex] >= 0 && Stored[Vertex] < NumRenderVertices && SectionUsesVertex[Stored[Vertex]]
					&& UVWithin(InRenderUV0s[Stored[Vertex]], InData->UV0s[Vertex], IdentityUVTolerance);
			}
			for (int32 Corner = 0; bSame && Corner < InCorners.Num(); ++Corner)
			{
				bSame = Stored[InData->Indices[Corner]] == InCorners[Corner];
			}
			if (bSame)
			{
				OutBinding.RenderVertexOfVertex = Stored;
				OutBinding.RenderTriangleOfTriangle = TArray<int32>(InRenderTriangleIds);
				OutBinding.bIdentity = InData->TriangleIds.Num() != NumTriangles || InData->TriangleIds == OutBinding.RenderTriangleOfTriangle;
				OutBinding.NumRemappedVertices = 0;
				OutBinding.Key = HashBinding(OutBinding);
				OutError = FText::GetEmpty();
				return true;
			}
		}

		// Remap: UV0 candidates from a hash grid (cell = tolerance, 3x3 neighbourhood).
		const float Cell = MatchUVTolerance;
		TMap<uint64, int32> CellHead;
		CellHead.Reserve(SectionVertices.Num());
		TArray<int32> NextInCell;
		NextInCell.Init(INDEX_NONE, NumRenderVertices);
		for (const int32 Render : SectionVertices)
		{
			const FVector2f& UV = InRenderUV0s[Render];
			int32& Head = CellHead.FindOrAdd(CellKey(FMath::FloorToInt64(UV.X / Cell), FMath::FloorToInt64(UV.Y / Cell)), INDEX_NONE);
			NextInCell[Render] = Head;
			Head = Render;
		}
		FCandidateLists InitialCandidates;
		InitialCandidates.SetNum(NumVertices);
		for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			if (!BoundVertices[Vertex])
			{
				continue;
			}
			const FVector2f& UV = InData->UV0s[Vertex];
			const int64 X = FMath::FloorToInt64(UV.X / Cell);
			const int64 Y = FMath::FloorToInt64(UV.Y / Cell);
			for (int64 DY = -1; DY <= 1; ++DY)
			{
				for (int64 DX = -1; DX <= 1; ++DX)
				{
					const int32* Head = CellHead.Find(CellKey(X + DX, Y + DY));
					for (int32 Render = Head ? *Head : INDEX_NONE; Render != INDEX_NONE; Render = NextInCell[Render])
					{
						if (UVWithin(InRenderUV0s[Render], UV, MatchUVTolerance))
						{
							InitialCandidates[Vertex].Add(Render);
						}
					}
				}
			}
		}

		// Live directed edge -> opposite corner (winding kept); an edge used twice in one direction (non-manifold) constrains nothing.
		TMap<uint64, int32> Opposite;
		Opposite.Reserve(InCorners.Num());
		for (int32 Triangle = 0; Triangle * 3 < InCorners.Num(); ++Triangle)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const uint64 Key = EdgeKey(InCorners[Triangle * 3 + Corner], InCorners[Triangle * 3 + (Corner + 1) % 3]);
				const int32 Third = InCorners[Triangle * 3 + (Corner + 2) % 3];
				if (int32* Found = Opposite.Find(Key))
				{
					*Found = *Found == Third ? Third : SharedEdge;
				}
				else
				{
					Opposite.Add(Key, Third);
				}
			}
		}

		// Index live triangles once so each propagation attempt can verify its complete mapping before accepting a seed.
		TMap<FIntVector, int32> LiveTriangle;
		LiveTriangle.Reserve(NumTriangles);
		TArray<int32> NextSameTriangle;
		NextSameTriangle.Init(INDEX_NONE, NumTriangles);
		for (int32 Triangle = NumTriangles - 1; Triangle >= 0; --Triangle)
		{
			int32& Head = LiveTriangle.FindOrAdd(TriangleKey(InCorners[Triangle * 3], InCorners[Triangle * 3 + 1], InCorners[Triangle * 3 + 2]), INDEX_NONE);
			NextSameTriangle[Triangle] = Head;
			Head = Triangle;
		}

		TArray<int32> Map;
		FCandidateLists Candidates;
		int32 Rounds = 0;
		int32 NumConflicts = 0;
		bool bResolved = TryResolveCandidateMap(InitialCandidates, BoundVertices, Indices, Opposite, LiveTriangle, NextSameTriangle,
			NumRenderVertices, INDEX_NONE, INDEX_NONE, Map, Candidates, Rounds, NumConflicts);
		if (!bResolved)
		{
			int32 SeedVertex = INDEX_NONE;
			int32 FewestCandidates = MAX_int32;
			for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
			{
				if (BoundVertices[Vertex] && Map[Vertex] == INDEX_NONE && Candidates[Vertex].Num() > 1
					&& Candidates[Vertex].Num() < FewestCandidates)
				{
					SeedVertex = Vertex;
					FewestCandidates = Candidates[Vertex].Num();
				}
			}

			// A seed propagates through topology without branching; the first complete mapping wins. Vertices stay ambiguous only while
			// their UV0s agree within MatchUVTolerance, so two complete mappings can only swap such vertices: outputs agree to within that
			// tolerance (about 2 texels at 4K), and fully stacked UV islands write the same texels either way. Refusing instead would drop
			// live geometry for the whole mesh. A seed with more candidates than MaxSeedAttempts is refused as ambiguous rather than tested
			// partially, which bounds the search to MaxSeedAttempts propagations.
			constexpr int32 MaxSeedAttempts = 64;
			if (SeedVertex != INDEX_NONE && Candidates[SeedVertex].Num() <= MaxSeedAttempts)
			{
				for (int32 Attempt = 0; Attempt < Candidates[SeedVertex].Num(); ++Attempt)
				{
					TArray<int32> TrialMap;
					FCandidateLists TrialCandidates;
					int32 TrialRounds = 0;
					int32 TrialConflicts = 0;
					if (TryResolveCandidateMap(InitialCandidates, BoundVertices, Indices, Opposite, LiveTriangle, NextSameTriangle,
						NumRenderVertices, SeedVertex, Candidates[SeedVertex][Attempt], TrialMap, TrialCandidates, TrialRounds, TrialConflicts))
					{
						Map = MoveTemp(TrialMap);
						Candidates = MoveTemp(TrialCandidates);
						Rounds = TrialRounds;
						NumConflicts = TrialConflicts;
						bResolved = true;
						break;
					}
				}
			}
		}

		if (!bResolved)
		{
			int32 NumUnmatched = 0;
			int32 NumAmbiguous = 0;
			for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
			{
				if (BoundVertices[Vertex] && Map[Vertex] == INDEX_NONE)
				{
					NumUnmatched += Candidates[Vertex].IsEmpty() ? 1 : 0;
					NumAmbiguous += Candidates[Vertex].IsEmpty() ? 0 : 1;
				}
			}
			if (NumUnmatched + NumAmbiguous + NumConflicts == 0)
			{
				NumConflicts = 1;
			}
			OutError = FText::Format(LOCTEXT("NoBinding", "'{0}' material {1}: no one-to-one UV0/topology match with the surface data ({2} unmatched, {3} ambiguous vertices). The topology differs."),
				InMeshName, Material, NumUnmatched + NumConflicts, NumAmbiguous);
			return false;
		}

		TBitArray<> Used(false, NumTriangles);
		OutBinding.RenderTriangleOfTriangle.SetNumUninitialized(NumTriangles);
		for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
		{
			const int32 A = Map[Indices[Triangle * 3]];
			const int32 B = Map[Indices[Triangle * 3 + 1]];
			const int32 C = Map[Indices[Triangle * 3 + 2]];
			const int32* Head = LiveTriangle.Find(TriangleKey(A, B, C));
			int32 Live = Head ? *Head : INDEX_NONE;
			while (Live != INDEX_NONE && Used[Live])
			{
				Live = NextSameTriangle[Live];
			}
			if (Live == INDEX_NONE)
			{
				OutBinding = FCharacterTattooBuilderRenderBinding();
				OutError = FText::Format(LOCTEXT("TriangleMissing", "'{0}' material {1}: surface triangle {2} (render vertices {3}, {4}, {5}) is not in the live section with its winding. The topology differs."),
					InMeshName, Material, Triangle, A, B, C);
				return false;
			}
			Used[Live] = true;
			OutBinding.RenderTriangleOfTriangle[Triangle] = InRenderTriangleIds[Live];
		}

		for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			if (!BoundVertices[Vertex])
			{
				Map[Vertex] = Map[Representative[Vertex]];
			}
		}
		OutBinding.RenderVertexOfVertex = MoveTemp(Map);
		for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			OutBinding.NumRemappedVertices += Stored.Num() == NumVertices && Stored[Vertex] == OutBinding.RenderVertexOfVertex[Vertex] ? 0 : 1;
		}
		OutBinding.bIdentity = OutBinding.NumRemappedVertices == 0 && InData->TriangleIds == OutBinding.RenderTriangleOfTriangle;
		OutBinding.Key = HashBinding(OutBinding);
		UE_LOGF(LogCharacterTattooBuilderLiveGeometry, Verbose, "Render binding of '%ls' on '%ls': %d of %d vertices remapped in %d rounds",
			*InData->GetPathName(), *InMeshName.ToString(), OutBinding.NumRemappedVertices, NumVertices, Rounds);
		OutError = FText::GetEmpty();
		return true;
	}

	bool ResolveRenderBinding(TNotNull<const USkeletalMesh*> InMesh, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, FCharacterTattooBuilderRenderBinding& OutBinding,
		FText& OutError)
	{
		using namespace LiveGeometryPrivate;

		OutBinding = FCharacterTattooBuilderRenderBinding();
		if (!HasBindableGeometry(InData, OutError))
		{
			return false;
		}
		TArray<FVector2f> UV0s;
		TArray<int32> Corners;
		TArray<int32> TriangleIds;
		bool bHasIndices = false;
		if (!ReadSection(InMesh, InData, /*bInNeedUVs*/ true, /*bInWeldCopies*/ false, UV0s, Corners, TriangleIds, bHasIndices, OutError))
		{
			return false;
		}
		const FText MeshName = FText::FromString(InMesh->GetPathName());
		if (bHasIndices)
		{
			if (ResolveRenderBinding(UV0s, Corners, TriangleIds, InData, MeshName, OutBinding, OutError))
			{
				return true;
			}
			TArray<int32> WeldedCorners;
			TArray<int32> WeldedTriangleIds;
			FText WeldError;
			FCharacterTattooBuilderRenderBinding Welded;
			if (!ReadSection(InMesh, InData, /*bInNeedUVs*/ false, /*bInWeldCopies*/ true, UV0s, WeldedCorners, WeldedTriangleIds, bHasIndices, WeldError)
				|| WeldedCorners == Corners || !ResolveRenderBinding(UV0s, WeldedCorners, WeldedTriangleIds, InData, MeshName, Welded, WeldError))
			{
				// The error of the section as drawn.
				return false;
			}
			OutBinding = MoveTemp(Welded);
			OutBinding.bWeldedCopies = true;
			OutError = FText::GetEmpty();
			UE_LOGF(LogCharacterTattooBuilderLiveGeometry, Verbose, "Render binding of '%ls' on '%ls': bound with the section's split render vertices welded",
				*InData->GetPathName(), *MeshName.ToString());
			return true;
		}

		// No CPU indices (cooked without CPU access): only the stored order can be checked, by vertex range and UV0. Logged once per mesh.
		static TSet<FString> Reported;
		bool bAlreadyReported = false;
		Reported.Add(InMesh->GetPathName(), &bAlreadyReported);
		if (!bAlreadyReported)
		{
			UE_LOGF(LogCharacterTattooBuilderLiveGeometry, Warning, "Live geometry of '%ls' LOD %d: no CPU index data, so the triangle list can't be compared with '%ls'; only the stored vertex order and UV0 are checked.",
				*InMesh->GetPathName(), InData->LOD, *InData->GetPathName());
		}
		const int32 NumVertices = InData->UV0s.Num();
		if (InData->RenderVertexIndices.Num() != NumVertices)
		{
			OutError = FText::Format(LOCTEXT("NoDataGeometry", "The surface data '{0}' has no skin geometry to match a live mesh against."), FText::FromString(InData->GetPathName()));
			return false;
		}
		for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			const int32 RenderVertex = InData->RenderVertexIndices[Vertex];
			if (!UV0s.IsValidIndex(RenderVertex))
			{
				OutError = FText::Format(LOCTEXT("StoredVertexRange", "'{0}' has {1} render vertices; the surface data needs vertex {2}. The topology differs."),
					MeshName, UV0s.Num(), RenderVertex);
				return false;
			}
			if (!UVWithin(UV0s[RenderVertex], InData->UV0s[Vertex], IdentityUVTolerance))
			{
				const FVector2f& UV = UV0s[RenderVertex];
				const FVector2f& Expected = InData->UV0s[Vertex];
				OutError = FText::Format(LOCTEXT("UVDiffers", "UV0 of '{0}' render vertex {1} is ({2}, {3}); the surface data has ({4}, {5}). The topology differs."),
					MeshName, RenderVertex, FText::AsNumber(UV.X), FText::AsNumber(UV.Y), FText::AsNumber(Expected.X), FText::AsNumber(Expected.Y));
				return false;
			}
		}
		OutBinding.RenderVertexOfVertex = InData->RenderVertexIndices;
		OutBinding.RenderTriangleOfTriangle = InData->TriangleIds;
		OutBinding.bIdentity = true;
		OutBinding.Key = HashBinding(OutBinding);
		OutError = FText::GetEmpty();
		return true;
	}

	TSharedPtr<const FCharacterTattooBuilderRenderBinding> FindOrResolveRenderBinding(TNotNull<const USkeletalMesh*> InMesh,
		TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, FText& OutError)
	{
		using namespace LiveGeometryPrivate;
		check(IsInGameThread());

		TArray<FCacheEntry>& Cache = GetCache();
		const FSkeletalMeshRenderData* RenderData = InMesh->IsCompiling() ? nullptr : InMesh->GetResourceForRendering();
		for (int32 Index = 0; Index < Cache.Num(); ++Index)
		{
			FCacheEntry& Entry = Cache[Index];
			if (Entry.Mesh.Get() != InMesh || Entry.Data.Get() != InData || Entry.RenderData != RenderData || Entry.TopologyRevision != InData->TopologyRevision)
			{
				continue;
			}
			// The render data may have been rebuilt at the same address: the cached order must still draw the live index buffer.
			TArray<FVector2f> NoUVs;
			TArray<int32> Corners;
			TArray<int32> TriangleIds;
			bool bHasIndices = false;
			FText Error;
			bool bValid = ReadSection(InMesh, InData, /*bInNeedUVs*/ false, Entry.Binding->bWeldedCopies, NoUVs, Corners, TriangleIds, bHasIndices, Error);
			if (bValid && bHasIndices)
			{
				const FCharacterTattooBuilderRenderBinding& Binding = *Entry.Binding;
				const int32 NumTriangles = InData->Indices.Num() / 3;
				bValid = Corners.Num() == InData->Indices.Num() && TriangleIds.Num() == NumTriangles && Binding.RenderTriangleOfTriangle.Num() == NumTriangles;
				TMap<int32, int32> SectionTriangleOfId;
				SectionTriangleOfId.Reserve(TriangleIds.Num());
				for (int32 Triangle = 0; bValid && Triangle < TriangleIds.Num(); ++Triangle)
				{
					SectionTriangleOfId.Add(TriangleIds[Triangle], Triangle);
				}
				for (int32 Triangle = 0; bValid && Triangle < NumTriangles; ++Triangle)
				{
					const int32* Live = SectionTriangleOfId.Find(Binding.RenderTriangleOfTriangle[Triangle]);
					bValid = Live && TriangleKey(Binding.RenderVertexOfVertex[InData->Indices[Triangle * 3]], Binding.RenderVertexOfVertex[InData->Indices[Triangle * 3 + 1]],
						Binding.RenderVertexOfVertex[InData->Indices[Triangle * 3 + 2]]) == TriangleKey(Corners[*Live * 3], Corners[*Live * 3 + 1], Corners[*Live * 3 + 2]);
				}
			}
			if (bValid)
			{
				OutError = FText::GetEmpty();
				return Entry.Binding;
			}
			Cache.RemoveAtSwap(Index);
			break;
		}

		TSharedPtr<FCharacterTattooBuilderRenderBinding> Binding = MakeShared<FCharacterTattooBuilderRenderBinding>();
		if (!ResolveRenderBinding(InMesh, InData, *Binding, OutError))
		{
			return nullptr;
		}
		// A binding for an older render-data generation cannot be reused and retains large vertex/triangle maps.
		Cache.RemoveAllSwap([InMesh, InData](const FCacheEntry& InEntry)
		{
			return !InEntry.Mesh.IsValid() || !InEntry.Data.IsValid() || (InEntry.Mesh.Get() == InMesh && InEntry.Data.Get() == InData);
		});
		FCacheEntry& Entry = Cache.AddDefaulted_GetRef();
		Entry.Mesh = InMesh;
		Entry.RenderData = RenderData;
		Entry.Data = InData;
		Entry.TopologyRevision = InData->TopologyRevision;
		Entry.Binding = Binding;
		return Binding;
	}

	void ForgetRenderBindings(const USkeletalMesh* InMesh)
	{
		check(IsInGameThread());
		LiveGeometryPrivate::GetCache().RemoveAllSwap([InMesh](const LiveGeometryPrivate::FCacheEntry& InEntry)
		{
			return !InMesh || !InEntry.Mesh.IsValid() || !InEntry.Data.IsValid() || InEntry.Mesh.Get() == InMesh;
		});
	}

	bool CaptureLiveGeometry(TNotNull<const USkeletalMesh*> InMesh, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, const FCharacterTattooBuilderRenderBinding& InBinding,
		TArray<FVector3f>& OutPositions, TArray<FVector3f>& OutNormals, FText& OutError)
	{
		OutPositions.Reset();
		OutNormals.Reset();
		const FText MeshName = FText::FromString(InMesh->GetPathName());
		const int32 NumVertices = InData->Positions.Num();
		if (!InData->HasGeometry() || InBinding.RenderVertexOfVertex.Num() != NumVertices)
		{
			OutError = FText::Format(LOCTEXT("NoDataGeometry", "The surface data '{0}' has no skin geometry to match a live mesh against."),
				FText::FromString(InData->GetPathName()));
			return false;
		}
		const FSkeletalMeshRenderData* RenderData = InMesh->IsCompiling() ? nullptr : InMesh->GetResourceForRendering();
		if (!RenderData || !RenderData->LODRenderData.IsValidIndex(InData->LOD))
		{
			OutError = FText::Format(LOCTEXT("NoLOD", "'{0}' has no render data for LOD {1}."), MeshName, InData->LOD);
			return false;
		}
		const FSkeletalMeshLODRenderData& LOD = RenderData->LODRenderData[InData->LOD];
		const FPositionVertexBuffer& PositionBuffer = LOD.StaticVertexBuffers.PositionVertexBuffer;
		const FStaticMeshVertexBuffer& VertexBuffer = LOD.StaticVertexBuffers.StaticMeshVertexBuffer;
		const int32 NumRenderVertices = static_cast<int32>(PositionBuffer.GetNumVertices());
		if (NumRenderVertices == 0 || !PositionBuffer.GetVertexData() || !VertexBuffer.GetAllowCPUAccess() || !VertexBuffer.GetTangentData() || VertexBuffer.GetNumVertices() != PositionBuffer.GetNumVertices())
		{
			OutError = FText::Format(LOCTEXT("NoCPUGeometry", "No CPU geometry for live capture ('{0}' LOD {1} keeps no CPU vertex data)."), MeshName, InData->LOD);
			return false;
		}

		OutPositions.Reserve(NumVertices);
		OutNormals.Reserve(NumVertices);
		for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			const int32 RenderVertex = InBinding.RenderVertexOfVertex[Vertex];
			if (RenderVertex < 0 || RenderVertex >= NumRenderVertices)
			{
				OutPositions.Reset();
				OutNormals.Reset();
				OutError = FText::Format(LOCTEXT("VertexRange", "'{0}' has {1} render vertices; the section needs vertex {2}. The topology differs."),
					MeshName, NumRenderVertices, RenderVertex);
				return false;
			}
			const FVector3f Position = PositionBuffer.VertexPosition(RenderVertex);
			const FVector4f TangentZ = VertexBuffer.VertexTangentZ(RenderVertex);
			const FVector3f Normal(TangentZ.X, TangentZ.Y, TangentZ.Z);
			if (Position.ContainsNaN() || Normal.ContainsNaN() || Normal.SizeSquared() < 1e-24f)
			{
				OutPositions.Reset();
				OutNormals.Reset();
				OutError = FText::Format(LOCTEXT("BadVertex", "Render vertex {1} of '{0}' has a non-finite position or a zero normal."), MeshName, RenderVertex);
				return false;
			}
			OutPositions.Add(Position);
			OutNormals.Add(Normal);
		}
		if (InBinding.bWeldedCopies)
		{
			LiveGeometryPrivate::AverageWeldedNormals(LOD, InBinding, OutNormals);
		}
		OutError = FText::GetEmpty();
		return true;
	}

	bool CaptureLiveGeometry(TNotNull<const USkeletalMesh*> InMesh, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, TArray<FVector3f>& OutPositions,
		TArray<FVector3f>& OutNormals, FText& OutError)
	{
		OutPositions.Reset();
		OutNormals.Reset();
		const TSharedPtr<const FCharacterTattooBuilderRenderBinding> Binding = FindOrResolveRenderBinding(InMesh, InData, OutError);
		return Binding && CaptureLiveGeometry(InMesh, InData, *Binding, OutPositions, OutNormals, OutError);
	}
}

#undef LOCTEXT_NAMESPACE
