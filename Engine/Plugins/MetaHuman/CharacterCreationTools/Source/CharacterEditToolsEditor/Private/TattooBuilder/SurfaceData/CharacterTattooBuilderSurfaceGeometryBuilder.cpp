// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/SurfaceData/CharacterTattooBuilderSurfaceGeometryBuilder.h"
#include "TattooBuilder/SurfaceData/CharacterTattooBuilderSkinGeometry.h"

#include "Containers/Map.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "HAL/PlatformMisc.h"
#include "Math/IntVector.h"
#include "Misc/FileHelper.h"
#include "Misc/StringBuilder.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderSurfaceGeometryBuilder"

DEFINE_LOG_CATEGORY_STATIC(LogCharacterTattooBuilderSurfaceGeometry, Log, All);

namespace UE::CharacterEditToolsEditor::Tattoo
{
	namespace GeometryPrivate
	{
		/** Format version and reference-space tag used in the surface revision. */
		constexpr int32 PrototypeSurfaceVersion = 1;

		/** UV0 must lie in [-1e-6, 1.000001] to be considered a valid unit coordinate. */
		bool IsUnitUV(double InValue)
		{
			return FMath::IsFinite(InValue) && InValue >= -1e-6 && InValue <= 1.000001;
		}

		/** The material a render section draws with (LODMaterialMap override, else the section's own index). */
		int32 GetSectionMaterial(TNotNull<const USkeletalMesh*> InMesh, int32 InLOD, int32 InSectionIndex, const FSkelMeshRenderSection& InSection)
		{
			const FSkeletalMeshLODInfo* Info = InMesh->GetLODInfo(InLOD);
			return Info && Info->LODMaterialMap.IsValidIndex(InSectionIndex) && Info->LODMaterialMap[InSectionIndex] != INDEX_NONE
				? Info->LODMaterialMap[InSectionIndex]
				: InSection.MaterialIndex;
		}

		/** Weld key: round(v * 1e4) per axis (half to even, using the double of each float). */
		FIntVector WeldKey(const FVector3f& InPosition)
		{
			const double Scale = FCharacterTattooBuilderSurfaceGeometryBuilder::WeldScale;
			return FIntVector(static_cast<int32>(FMath::RoundHalfToEven(double(InPosition.X) * Scale)),
				static_cast<int32>(FMath::RoundHalfToEven(double(InPosition.Y) * Scale)),
				static_cast<int32>(FMath::RoundHalfToEven(double(InPosition.Z) * Scale)));
		}

		template<typename T>
		void AppendBytes(TArray<uint8>& InOut, TConstArrayView<T> InValues)
		{
			const int32 Count = InValues.Num();
			InOut.Append(reinterpret_cast<const uint8*>(&Count), sizeof(Count));
			InOut.Append(reinterpret_cast<const uint8*>(InValues.GetData()), InValues.Num() * sizeof(T));
		}

		void AppendTag(TArray<uint8>& InOut, const ANSICHAR* InTag)
		{
			InOut.Append(reinterpret_cast<const uint8*>(InTag), FCStringAnsi::Strlen(InTag) + 1);
		}

		FString Sha256Hex(TConstArrayView<uint8> InBytes)
		{
			FSHA256Signature Signature;
			FPlatformMisc::GetSHA256Signature(InBytes.GetData(), static_cast<uint32>(InBytes.Num()), Signature);
			return Signature.ToString().ToLower();
		}

		FString ComputeTopologyRevision(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData)
		{
			TArray<uint8> Bytes;
			AppendTag(Bytes, "CharacterTattooBuilderTopology/1");
			Bytes.Append(reinterpret_cast<const uint8*>(&InData->LOD), sizeof(int32));
			Bytes.Append(reinterpret_cast<const uint8*>(&InData->MaterialSection), sizeof(int32));
			AppendBytes<int32>(Bytes, InData->Indices);
			AppendBytes<FVector2f>(Bytes, InData->UV0s);
			AppendBytes<int32>(Bytes, InData->TriangleIds);
			AppendBytes<int32>(Bytes, InData->RenderVertexIndices);
			return Sha256Hex(Bytes);
		}

		FString ComputeGeometryRevision(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData)
		{
			TArray<uint8> Bytes;
			AppendTag(Bytes, "CharacterTattooBuilderGeometry/1");
			AppendTag(Bytes, TCHAR_TO_ANSI(*InData->TopologyRevision));
			AppendBytes<FVector3f>(Bytes, InData->Positions);
			AppendBytes<FVector3f>(Bytes, InData->Normals);
			return Sha256Hex(Bytes);
		}

		/** json.dumps string (ensure_ascii). */
		void AppendJsonString(FAnsiStringBuilderBase& InOut, const FString& InValue)
		{
			InOut << '"';
			for (const TCHAR Char : InValue)
			{
				switch (Char)
				{
					case TEXT('"'):
						InOut << "\\\"";
						break;
					case TEXT('\\'):
						InOut << "\\\\";
						break;
					case TEXT('\n'):
						InOut << "\\n";
						break;
					case TEXT('\r'):
						InOut << "\\r";
						break;
					case TEXT('\t'):
						InOut << "\\t";
						break;
					default:
						if (Char < 0x20 || Char > 0x7e)
						{
							InOut.Appendf("\\u%04x", static_cast<uint32>(Char));
						}
						else
						{
							InOut << static_cast<ANSICHAR>(Char);
						}
				}
			}
			InOut << '"';
		}

		/** Python repr lists ("[1.5,0.0,-2.25]"; Surface casts every component with float()) of one attribute per compacted vertex, packed in one buffer (formatted once, reused per corner). */
		struct FFormattedList
		{
			TArray<ANSICHAR> Chars;
			TArray<int32> Offsets;

			template<typename TVector>
			void Add(const TVector& InValue, int32 InNumComponents)
			{
				Offsets.Add(Chars.Num());
				Chars.Add('[');
				for (int32 Axis = 0; Axis < InNumComponents; ++Axis)
				{
					if (Axis > 0)
					{
						Chars.Add(',');
					}
					const FString Value = FCharacterTattooBuilderSurfaceDataBuilder::FormatPythonFloat(double(InValue[Axis]));
					for (const TCHAR Char : Value)
					{
						Chars.Add(static_cast<ANSICHAR>(Char));
					}
				}
				Chars.Add(']');
			}

			void Append(FAnsiStringBuilderBase& InOut, int32 InVertex) const
			{
				const int32 Start = Offsets[InVertex];
				const int32 End = InVertex + 1 < Offsets.Num() ? Offsets[InVertex + 1] : Chars.Num();
				InOut.Append(Chars.GetData() + Start, End - Start);
			}
		};

		struct FFormattedVertices
		{
			FFormattedList Positions;
			FFormattedList Normals;
			FFormattedList UVs;

			explicit FFormattedVertices(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData)
			{
				for (int32 Vertex = 0; Vertex < InData->Positions.Num(); ++Vertex)
				{
					Positions.Add(InData->Positions[Vertex], 3);
					Normals.Add(InData->Normals[Vertex], 3);
					UVs.Add(InData->UV0s[Vertex], 2);
				}
			}
		};

		void AppendCornerList(FAnsiStringBuilderBase& InOut, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, const FFormattedList& InFormatted)
		{
			InOut << '[';
			for (int32 Corner = 0; Corner < InData->Indices.Num(); ++Corner)
			{
				if (Corner > 0)
				{
					InOut << ',';
				}
				InFormatted.Append(InOut, InData->Indices[Corner]);
			}
			InOut << ']';
		}

		void AppendIds(FAnsiStringBuilderBase& InOut, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData)
		{
			InOut << '[';
			for (int32 Triangle = 0; Triangle < InData->TriangleIds.Num(); ++Triangle)
			{
				if (Triangle > 0)
				{
					InOut << ',';
				}
				InOut << InData->TriangleIds[Triangle];
			}
			InOut << ']';
		}

		bool HasConsistentArrays(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData)
		{
			const int32 NumVertices = InData->Positions.Num();
			if (InData->Normals.Num() != NumVertices || InData->UV0s.Num() != NumVertices || InData->Indices.Num() % 3 != 0
				|| InData->TriangleIds.Num() != InData->Indices.Num() / 3)
			{
				return false;
			}
			for (const int32 Index : InData->Indices)
			{
				if (Index < 0 || Index >= NumVertices)
				{
					return false;
				}
			}
			return true;
		}
	}

	bool FinalizeSkinGeometry(TNotNull<UCharacterTattooBuilderSurfaceData*> InOutData, const FString& InMeshPath, FCharacterTattooBuilderSkinGeometryStats& OutStats, FText& OutError)
	{
		using namespace GeometryPrivate;

		OutStats = FCharacterTattooBuilderSkinGeometryStats();
		if (!InOutData->HasGeometry() || !HasConsistentArrays(InOutData) || InOutData->RenderVertexIndices.Num() != InOutData->Positions.Num())
		{
			OutError = LOCTEXT("InconsistentGeometry", "The skin geometry arrays are empty or inconsistent (positions, normals, UV0, render vertices, indices, triangle ids).");
			return false;
		}
		const TArray<FVector3f>& Positions = InOutData->Positions;
		const TArray<int32>& Indices = InOutData->Indices;
		const int32 NumTriangles = InOutData->GetNumTriangles();

		// Welded vertex ids use rounded position keys (p * 1e4, half to even).
		TMap<FIntVector, int32> WeldIds;
		TArray<int32> VertexWeld;
		VertexWeld.Reserve(Positions.Num());
		for (const FVector3f& Position : Positions)
		{
			const FIntVector Key = WeldKey(Position);
			const int32* Found = WeldIds.Find(Key);
			VertexWeld.Add(Found ? *Found : WeldIds.Add(Key, WeldIds.Num()));
		}

		// Edge uses over welded vertices; degenerate welded edges and zero-area triangles are ambiguous.
		TArray<uint8> TriangleFlags;
		TriangleFlags.Init(0, NumTriangles);
		struct FEdgeUse
		{
			int32 Triangle;
			int32 Corner;
		};
		TMap<TPair<int32, int32>, TArray<FEdgeUse, TInlineAllocator<2>>> Edges;
		Edges.Reserve(NumTriangles * 3 / 2);
		int32 ZeroAreaTriangles = 0;
		for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
		{
			const FVector3d P0(Positions[Indices[Triangle * 3 + 0]]);
			const FVector3d P1(Positions[Indices[Triangle * 3 + 1]]);
			const FVector3d P2(Positions[Indices[Triangle * 3 + 2]]);
			const FVector3d Cross = FVector3d::CrossProduct(P1 - P0, P2 - P0);
			if (Cross.SizeSquared() < 1e-20)
			{
				// Flag zero-area triangles as ambiguous so stamps touching them fail validation.
				TriangleFlags[Triangle] |= static_cast<uint8>(ECharacterTattooBuilderTriangleFlags::Ambiguous);
				++ZeroAreaTriangles;
			}
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 A = VertexWeld[Indices[Triangle * 3 + Corner]];
				const int32 B = VertexWeld[Indices[Triangle * 3 + (Corner + 1) % 3]];
				if (A == B)
				{
					TriangleFlags[Triangle] |= static_cast<uint8>(ECharacterTattooBuilderTriangleFlags::Ambiguous);
					continue;
				}
				TArray<FEdgeUse, TInlineAllocator<2>>& Uses = Edges.FindOrAdd(TPair<int32, int32>(FMath::Min(A, B), FMath::Max(A, B)));
				bool bTriangleAlreadyUsesEdge = false;
				for (const FEdgeUse& Use : Uses)
				{
					if (Use.Triangle == Triangle)
					{
						bTriangleAlreadyUsesEdge = true;
						break;
					}
				}
				if (!bTriangleAlreadyUsesEdge)
				{
					Uses.Add({ Triangle, Corner });
				}
			}
		}

		TArray<int32> Adjacency;
		TArray<uint8> AdjacencyCorners;
		TArray<FCharacterTattooBuilderBoundaryEdge> BoundaryEdges;
		Adjacency.Init(INDEX_NONE, NumTriangles * 3);
		AdjacencyCorners.Init(0, NumTriangles * 3);
		int32 NonManifoldEdges = 0;
		int32 SharedEdges = 0;
		for (const TPair<TPair<int32, int32>, TArray<FEdgeUse, TInlineAllocator<2>>>& Pair : Edges)
		{
			const TArray<FEdgeUse, TInlineAllocator<2>>& Uses = Pair.Value;
			if (Uses.Num() > 2)
			{
				++NonManifoldEdges;
				for (const FEdgeUse& Use : Uses)
				{
					TriangleFlags[Use.Triangle] |= static_cast<uint8>(ECharacterTattooBuilderTriangleFlags::Ambiguous);
				}
				continue;
			}
			if (Uses.Num() == 1)
			{
				FCharacterTattooBuilderBoundaryEdge& Edge = BoundaryEdges.AddDefaulted_GetRef();
				Edge.Triangle = Uses[0].Triangle;
				Edge.Corner0 = static_cast<uint8>(Uses[0].Corner);
				Edge.Corner1 = static_cast<uint8>((Uses[0].Corner + 1) % 3);
				continue;
			}
			++SharedEdges;
			for (int32 Side = 0; Side < 2; ++Side)
			{
				const FEdgeUse& Self = Uses[Side];
				const FEdgeUse& Other = Uses[1 - Side];
				const int32 SelfA = VertexWeld[Indices[Self.Triangle * 3 + Self.Corner]];
				const int32 OtherA = VertexWeld[Indices[Other.Triangle * 3 + Other.Corner]];
				// Bits 0-1: the neighbour corner welded to corner c; bits 2-3: the one welded to corner c+1 (surface data header).
				const uint8 MatchC = static_cast<uint8>(OtherA == SelfA ? Other.Corner : (Other.Corner + 1) % 3);
				const uint8 MatchC1 = static_cast<uint8>(OtherA == SelfA ? (Other.Corner + 1) % 3 : Other.Corner);
				Adjacency[Self.Triangle * 3 + Self.Corner] = Other.Triangle;
				AdjacencyCorners[Self.Triangle * 3 + Self.Corner] = static_cast<uint8>(MatchC | (MatchC1 << 2));
			}
		}
		BoundaryEdges.Sort([](const FCharacterTattooBuilderBoundaryEdge& InLeft, const FCharacterTattooBuilderBoundaryEdge& InRight)
		{
			return InLeft.Triangle != InRight.Triangle ? InLeft.Triangle < InRight.Triangle : InLeft.Corner0 < InRight.Corner0;
		});

		// Components: union-find over Adjacency, numbered in triangle order.
		TArray<int32> Parent;
		Parent.SetNumUninitialized(NumTriangles);
		for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
		{
			Parent[Triangle] = Triangle;
		}
		auto FindRoot = [&Parent](int32 InTriangle)
		{
			while (Parent[InTriangle] != InTriangle)
			{
				Parent[InTriangle] = Parent[Parent[InTriangle]];
				InTriangle = Parent[InTriangle];
			}
			return InTriangle;
		};
		for (int32 Index = 0; Index < Adjacency.Num(); ++Index)
		{
			if (Adjacency[Index] != INDEX_NONE)
			{
				const int32 A = FindRoot(Index / 3);
				const int32 B = FindRoot(Adjacency[Index]);
				Parent[FMath::Max(A, B)] = FMath::Min(A, B);
			}
		}
		TArray<int32> ComponentIds;
		ComponentIds.SetNumUninitialized(NumTriangles);
		TArray<int32> ComponentOfRoot;
		ComponentOfRoot.Init(INDEX_NONE, NumTriangles);
		int32 NumComponents = 0;
		for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
		{
			int32& Component = ComponentOfRoot[FindRoot(Triangle)];
			if (Component == INDEX_NONE)
			{
				Component = NumComponents++;
			}
			ComponentIds[Triangle] = Component;
		}

		int32 AmbiguousTriangles = 0;
		for (const uint8 Flags : TriangleFlags)
		{
			AmbiguousTriangles += (Flags & static_cast<uint8>(ECharacterTattooBuilderTriangleFlags::Ambiguous)) ? 1 : 0;
		}

		InOutData->Adjacency = MoveTemp(Adjacency);
		InOutData->AdjacencyCorners = MoveTemp(AdjacencyCorners);
		InOutData->TriangleFlags = MoveTemp(TriangleFlags);
		InOutData->ComponentIds = MoveTemp(ComponentIds);
		InOutData->BoundaryEdges = MoveTemp(BoundaryEdges);
		InOutData->TopologyRevision = ComputeTopologyRevision(InOutData);
		InOutData->GeometryRevision = ComputeGeometryRevision(InOutData);
		InOutData->PrototypeRevision = FCharacterTattooBuilderSurfaceGeometryBuilder::ComputePrototypeRevision(InOutData, InMeshPath);

		OutStats.WeldedVertices = WeldIds.Num();
		OutStats.SharedEdges = SharedEdges;
		OutStats.NonManifoldEdges = NonManifoldEdges;
		OutStats.ZeroAreaTriangles = ZeroAreaTriangles;
		OutStats.AmbiguousTriangles = AmbiguousTriangles;
		OutStats.Components = NumComponents;
		return true;
	}

	bool FCharacterTattooBuilderSurfaceGeometryBuilder::Build(TNotNull<const USkeletalMesh*> InMesh, int32 InLOD, int32 InSection, TNotNull<UCharacterTattooBuilderSurfaceData*> OutData,
		FCharacterTattooBuilderSurfaceDataBuildReport& InOutReport, FText& OutError)
	{
		using namespace GeometryPrivate;

		const FText MeshName = FText::FromString(InMesh->GetPathName());
		const FSkeletalMeshRenderData* RenderData = InMesh->GetResourceForRendering();
		if (!RenderData || !RenderData->LODRenderData.IsValidIndex(InLOD))
		{
			OutError = FText::Format(LOCTEXT("NoLOD", "'{0}' has no render data for LOD {1}."), MeshName, InLOD);
			return false;
		}
		const FSkeletalMeshLODRenderData& LOD = RenderData->LODRenderData[InLOD];
		const FPositionVertexBuffer& PositionBuffer = LOD.StaticVertexBuffers.PositionVertexBuffer;
		const FStaticMeshVertexBuffer& VertexBuffer = LOD.StaticVertexBuffers.StaticMeshVertexBuffer;
		const int32 NumRenderVertices = static_cast<int32>(PositionBuffer.GetNumVertices());
		if (NumRenderVertices == 0 || !PositionBuffer.GetVertexData() || !VertexBuffer.GetTangentData() || !VertexBuffer.GetTexCoordData()
			|| VertexBuffer.GetNumVertices() != PositionBuffer.GetNumVertices() || VertexBuffer.GetNumTexCoords() == 0)
		{
			OutError = FText::Format(LOCTEXT("NoCPUData", "The LOD {1} render data of '{0}' has no CPU vertex data (positions, tangents and UV0)."), MeshName, InLOD);
			return false;
		}

		TArray<uint32> RenderIndices;
		LOD.MultiSizeIndexContainer.GetIndexBuffer(RenderIndices);
		if (RenderIndices.IsEmpty())
		{
			OutError = FText::Format(LOCTEXT("NoIndices", "The LOD {1} render data of '{0}' has no CPU index data."), MeshName, InLOD);
			return false;
		}

		// Triangles of every render section drawing material InSection (material index 0); ids are index-buffer triangle indices.
		TArray<int32> TriangleIds;
		TArray<int32> CornerRenderVertices;
		for (int32 SectionIndex = 0; SectionIndex < LOD.RenderSections.Num(); ++SectionIndex)
		{
			const FSkelMeshRenderSection& Section = LOD.RenderSections[SectionIndex];
			if (Section.bDisabled || GetSectionMaterial(InMesh, InLOD, SectionIndex, Section) != InSection)
			{
				continue;
			}
			const int64 End = int64(Section.BaseIndex) + int64(Section.NumTriangles) * 3;
			if (End > RenderIndices.Num())
			{
				OutError = FText::Format(LOCTEXT("SectionRange", "Render section {1} of '{0}' runs past the index buffer."), MeshName, SectionIndex);
				return false;
			}
			for (uint32 Offset = Section.BaseIndex; Offset < static_cast<uint32>(End); Offset += 3)
			{
				TriangleIds.Add(static_cast<int32>(Offset / 3));
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const uint32 Vertex = RenderIndices[Offset + Corner];
					if (Vertex >= static_cast<uint32>(NumRenderVertices))
					{
						OutError = FText::Format(LOCTEXT("IndexRange", "Triangle {1} of '{0}' references vertex {2}, past the {3} render vertices."),
							MeshName, Offset / 3, Vertex, NumRenderVertices);
						return false;
					}
					CornerRenderVertices.Add(static_cast<int32>(Vertex));
				}
			}
		}
		if (TriangleIds.IsEmpty())
		{
			OutError = FText::Format(LOCTEXT("NoSection", "LOD {1} of '{0}' has no triangles drawing material {2}."), MeshName, InLOD, InSection);
			return false;
		}

		// Compact the section's vertices in ascending render order (deterministic, independent of triangle order).
		TArray<int32> CompactOfRender;
		CompactOfRender.Init(INDEX_NONE, NumRenderVertices);
		for (const int32 Vertex : CornerRenderVertices)
		{
			CompactOfRender[Vertex] = 0;
		}
		TArray<int32> RenderVertexIndices;
		for (int32 Vertex = 0; Vertex < NumRenderVertices; ++Vertex)
		{
			if (CompactOfRender[Vertex] != INDEX_NONE)
			{
				CompactOfRender[Vertex] = RenderVertexIndices.Add(Vertex);
			}
		}

		TArray<FVector3f> Positions;
		TArray<FVector3f> Normals;
		TArray<FVector2f> UV0s;
		Positions.Reserve(RenderVertexIndices.Num());
		Normals.Reserve(RenderVertexIndices.Num());
		UV0s.Reserve(RenderVertexIndices.Num());
		for (const int32 Vertex : RenderVertexIndices)
		{
			const FVector3f Position = PositionBuffer.VertexPosition(Vertex);
			// Keep render tangent-Z unnormalized so the revision captures the exact source normals.
			const FVector4f TangentZ = VertexBuffer.VertexTangentZ(Vertex);
			const FVector3f Normal(TangentZ.X, TangentZ.Y, TangentZ.Z);
			const FVector2f UV = VertexBuffer.GetVertexUV(Vertex, 0);
			if (Position.ContainsNaN() || Normal.ContainsNaN() || !IsUnitUV(UV.X) || !IsUnitUV(UV.Y))
			{
				OutError = FText::Format(LOCTEXT("BadVertex", "Render vertex {1} of '{0}' has a non-finite position/normal or a UV0 ({2}, {3}) outside [-1e-6, 1.000001]."),
					MeshName, Vertex, FText::AsNumber(UV.X), FText::AsNumber(UV.Y));
				return false;
			}
			if (Normal.SizeSquared() < 1e-24f)
			{
				OutError = FText::Format(LOCTEXT("ZeroNormal", "Render vertex {1} of '{0}' has a zero normal (degenerate stamp frame)."), MeshName, Vertex);
				return false;
			}
			Positions.Add(Position);
			Normals.Add(Normal);
			UV0s.Add(UV);
		}

		TArray<int32> Indices;
		Indices.Reserve(CornerRenderVertices.Num());
		for (const int32 Vertex : CornerRenderVertices)
		{
			Indices.Add(CompactOfRender[Vertex]);
		}

		// Only the geometry fields are written; the transfer fields stay as they are.
		OutData->LOD = InLOD;
		OutData->MaterialSection = InSection;
		OutData->SourceMesh = FSoftObjectPath(InMesh);
		OutData->Positions = MoveTemp(Positions);
		OutData->Normals = MoveTemp(Normals);
		OutData->UV0s = MoveTemp(UV0s);
		OutData->RenderVertexIndices = MoveTemp(RenderVertexIndices);
		OutData->Indices = MoveTemp(Indices);
		OutData->TriangleIds = MoveTemp(TriangleIds);

		FCharacterTattooBuilderSkinGeometryStats Stats;
		if (!FinalizeSkinGeometry(OutData, InMesh->GetPathName(), Stats, OutError))
		{
			return false;
		}

		InOutReport.bGeometry = true;
		InOutReport.GeometryLOD = InLOD;
		InOutReport.GeometrySection = InSection;
		InOutReport.GeometryVertices = OutData->Positions.Num();
		InOutReport.GeometryTriangles = OutData->GetNumTriangles();
		InOutReport.AmbiguousTriangles = Stats.AmbiguousTriangles;
		InOutReport.Components = Stats.Components;
		InOutReport.BoundaryEdges = OutData->BoundaryEdges.Num();
		InOutReport.TopologyRevision = OutData->TopologyRevision;
		InOutReport.GeometryRevision = OutData->GeometryRevision;
		InOutReport.PrototypeRevision = OutData->PrototypeRevision;

		UE_LOGF(LogCharacterTattooBuilderSurfaceGeometry, Display,
			"Skin geometry of '%ls' LOD %d material %d: %d vertices (%d welded), %d triangles, %d shared edges, %d boundary edges, %d non-manifold edges, "
			"%d ambiguous triangles (%d zero-area), %d components",
			*InMesh->GetPathName(), InLOD, InSection, OutData->Positions.Num(), Stats.WeldedVertices, OutData->GetNumTriangles(), Stats.SharedEdges,
			OutData->BoundaryEdges.Num(), Stats.NonManifoldEdges, Stats.AmbiguousTriangles, Stats.ZeroAreaTriangles, Stats.Components);
		return true;
	}

	FString FCharacterTattooBuilderSurfaceGeometryBuilder::ComputePrototypeRevision(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, const FString& InMeshPath)
	{
		using namespace GeometryPrivate;

		if (!InData->HasGeometry() || !HasConsistentArrays(InData))
		{
			return FString();
		}

		// sha256(json.dumps([VERSION, 'reference_cm', 0, mesh, ids, positions, normals, uv], sort_keys=True, separators=(',', ':'))).
		const FFormattedVertices Formatted(InData);
		TAnsiStringBuilder<4096> Json;
		Json << '[' << PrototypeSurfaceVersion << ",\"reference_cm\",0,";
		AppendJsonString(Json, InMeshPath);
		Json << ',';
		AppendIds(Json, InData);
		Json << ',';
		AppendCornerList(Json, InData, Formatted.Positions);
		Json << ',';
		AppendCornerList(Json, InData, Formatted.Normals);
		Json << ',';
		AppendCornerList(Json, InData, Formatted.UVs);
		Json << ']';

		FSHA256Signature Signature;
		FPlatformMisc::GetSHA256Signature(Json.GetData(), static_cast<uint32>(Json.Len()), Signature);
		return Signature.ToString().ToLower();
	}

	bool FCharacterTattooBuilderSurfaceGeometryBuilder::WriteDumpJson(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, const FString& InMeshPath, const FString& InFilePath,
		FText& OutError)
	{
		using namespace GeometryPrivate;

		if (!InData->HasGeometry() || !HasConsistentArrays(InData))
		{
			OutError = LOCTEXT("DumpNoGeometry", "The surface data has no consistent skin geometry to dump.");
			return false;
		}

		// read_surface shape, keys sorted like json.dumps(sort_keys=True); every number reads back as the stored float.
		const FFormattedVertices Formatted(InData);
		TAnsiStringBuilder<4096> Json;
		Json << "{\"ids\":";
		AppendIds(Json, InData);
		Json << ",\"mesh\":";
		AppendJsonString(Json, InMeshPath);
		Json << ",\"normals\":";
		AppendCornerList(Json, InData, Formatted.Normals);
		Json << ",\"positions\":";
		AppendCornerList(Json, InData, Formatted.Positions);
		Json << ",\"uv\":";
		AppendCornerList(Json, InData, Formatted.UVs);
		Json << '}';

		if (!FFileHelper::SaveArrayToFile(TArrayView<const uint8>(reinterpret_cast<const uint8*>(Json.GetData()), Json.Len()), *InFilePath))
		{
			OutError = FText::Format(LOCTEXT("DumpWrite", "Could not write '{0}'."), FText::FromString(InFilePath));
			return false;
		}
		return true;
	}

	FCharacterTattooBuilderSurfaceGeometryBuilder::FContentComparison FCharacterTattooBuilderSurfaceGeometryBuilder::CompareContent(
		TNotNull<const UCharacterTattooBuilderSurfaceData*> InExisting, TNotNull<const UCharacterTattooBuilderSurfaceData*> InBuilt)
	{
		FContentComparison Result;
		const int32 NumVertices = InExisting->Positions.Num();
		const int32 NumTriangles = InExisting->Indices.Num() / 3;
		auto Consistent = [](TNotNull<const UCharacterTattooBuilderSurfaceData*> InData)
		{
			const int32 Num = InData->Positions.Num();
			if (InData->Normals.Num() != Num || InData->UV0s.Num() != Num || InData->RenderVertexIndices.Num() != Num || InData->Indices.Num() % 3 != 0)
			{
				return false;
			}
			for (const int32 Index : InData->Indices)
			{
				if (Index < 0 || Index >= Num)
				{
					return false;
				}
			}
			return true;
		};
		if (!Consistent(InExisting) || !Consistent(InBuilt))
		{
			Result.Reason = TEXT("inconsistent geometry arrays");
			return Result;
		}
		if (InBuilt->Positions.Num() != NumVertices || InBuilt->Indices.Num() != InExisting->Indices.Num() || InBuilt->LOD != InExisting->LOD
			|| InBuilt->MaterialSection != InExisting->MaterialSection)
		{
			Result.Reason = FString::Printf(TEXT("%d/%d vertices, %d/%d indices, LOD %d/%d, section %d/%d"), InBuilt->Positions.Num(), NumVertices, InBuilt->Indices.Num(),
				InExisting->Indices.Num(), InBuilt->LOD, InExisting->LOD, InBuilt->MaterialSection, InExisting->MaterialSection);
			return Result;
		}

		// Vertex class: the bit patterns of position, normal and UV0. A body section may hold several vertices with the same attributes
		// (split by other channels); they are interchangeable for the skin content, so the comparison runs on classes.
		auto KeyOf = [](TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, int32 InVertex)
		{
			const uint32 Bits[8] = { FMath::AsUInt(InData->Positions[InVertex].X), FMath::AsUInt(InData->Positions[InVertex].Y), FMath::AsUInt(InData->Positions[InVertex].Z),
				FMath::AsUInt(InData->Normals[InVertex].X), FMath::AsUInt(InData->Normals[InVertex].Y), FMath::AsUInt(InData->Normals[InVertex].Z),
				FMath::AsUInt(InData->UV0s[InVertex].X), FMath::AsUInt(InData->UV0s[InVertex].Y) };
			return FString::FromHexBlob(reinterpret_cast<const uint8*>(Bits), sizeof(Bits));
		};
		TMap<FString, int32> ClassOfKey;
		ClassOfKey.Reserve(NumVertices);
		TArray<int32> ExistingClass;
		TArray<int32> BuiltClass;
		ExistingClass.SetNumUninitialized(NumVertices);
		BuiltClass.SetNumUninitialized(NumVertices);
		for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			const FString Key = KeyOf(InExisting, Vertex);
			const int32* Found = ClassOfKey.Find(Key);
			ExistingClass[Vertex] = Found ? *Found : ClassOfKey.Add(Key, ClassOfKey.Num());
		}
		const int32 NumClasses = ClassOfKey.Num();
		TArray<int32> ClassCount;
		ClassCount.Init(0, NumClasses);
		for (const int32 Class : ExistingClass)
		{
			++ClassCount[Class];
		}
		// Render vertices of each class in the new build (for the remapped count).
		TMultiMap<int32, int32> BuiltRenderOfClass;
		bool bSameVertexOrder = true;
		for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			const int32* Found = ClassOfKey.Find(KeyOf(InBuilt, Vertex));
			if (!Found || --ClassCount[*Found] < 0)
			{
				Result.Reason = FString::Printf(TEXT("new vertex %d (position %s, UV0 %s) has no bit-equal vertex left in the existing data"), Vertex,
					*InBuilt->Positions[Vertex].ToString(), *InBuilt->UV0s[Vertex].ToString());
				return Result;
			}
			BuiltClass[Vertex] = *Found;
			BuiltRenderOfClass.Add(*Found, InBuilt->RenderVertexIndices[Vertex]);
			bSameVertexOrder &= *Found == ExistingClass[Vertex];
		}
		for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			TArray<int32, TInlineAllocator<4>> Renders;
			BuiltRenderOfClass.MultiFind(ExistingClass[Vertex], Renders);
			Result.RemappedVertices += Renders.Contains(InExisting->RenderVertexIndices[Vertex]) ? 0 : 1;
		}

		// Triangle multisets over classes, rotation-invariant with the winding kept.
		auto TriangleKey = [](int32 InA, int32 InB, int32 InC)
		{
			FIntVector Best(InA, InB, InC);
			const FIntVector RotationB(InB, InC, InA);
			const FIntVector RotationC(InC, InA, InB);
			if (RotationB.X < Best.X || (RotationB.X == Best.X && (RotationB.Y < Best.Y || (RotationB.Y == Best.Y && RotationB.Z < Best.Z))))
			{
				Best = RotationB;
			}
			if (RotationC.X < Best.X || (RotationC.X == Best.X && (RotationC.Y < Best.Y || (RotationC.Y == Best.Y && RotationC.Z < Best.Z))))
			{
				Best = RotationC;
			}
			return Best;
		};
		TMap<FIntVector, int32> BuiltTriangles;
		BuiltTriangles.Reserve(NumTriangles);
		for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
		{
			++BuiltTriangles.FindOrAdd(TriangleKey(BuiltClass[InBuilt->Indices[Triangle * 3]], BuiltClass[InBuilt->Indices[Triangle * 3 + 1]],
				BuiltClass[InBuilt->Indices[Triangle * 3 + 2]]), 0);
		}
		for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
		{
			int32* Count = BuiltTriangles.Find(TriangleKey(ExistingClass[InExisting->Indices[Triangle * 3]], ExistingClass[InExisting->Indices[Triangle * 3 + 1]],
				ExistingClass[InExisting->Indices[Triangle * 3 + 2]]));
			if (!Count || *Count == 0)
			{
				Result.Reason = FString::Printf(TEXT("existing triangle %d is not in the new build with its winding"), Triangle);
				return Result;
			}
			--*Count;
		}

		const bool bIdentityMap = bSameVertexOrder && InExisting->RenderVertexIndices == InBuilt->RenderVertexIndices;
		Result.bEquivalent = true;
		Result.bSameOrder = bIdentityMap && Result.RemappedVertices == 0 && InExisting->Indices == InBuilt->Indices && InExisting->TriangleIds == InBuilt->TriangleIds;
		return Result;
	}
}

#undef LOCTEXT_NAMESPACE
