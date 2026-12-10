// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Operations/MeshConvexVolumeCut.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"
#include "Templates/SharedPointer.h"
#include "VectorUtil.h"

namespace UE
{
namespace Geometry
{

namespace MeshConvexVolumeCutInternal
{
	// Generic manager for overlay data (normal/tangent, UV, or color overlay layers)
	struct FOverlayHandler
	{
		int32 ComponentCount = 0;
		int32 ValueOffset = 0;	// where this overlay's captured values start in FCapturedTriangle::OverlayValues

		// Read a source triangle's three element values into Out (3 * ComponentCount floats); false if the triangle has no elements set
		TFunction<bool(int32 TriangleID, float* Out)> ReadTriangle;
		// Return an element on VertexID holding Value, reusing an existing one within tolerance or appending a new one
		TFunction<int32(int32 VertexID, const float* Value)> FindOrAddElement;
		TFunction<void(int32 TriangleID, const FIndex3i& ElementTriple)> SetTriangle;
	};

	// A crossing triangle's per-corner attribute values, captured before removal frees its overlay elements
	struct FCapturedTriangle
	{
		FIndex3i SourceVertices;
		int32 GroupID = 0;
		int32 MaterialID = 0;
		TArray<int32, TInlineAllocator<2>> PolygroupIDs;
		TArray<float, TInlineAllocator<32>> OverlayValues;
		TArray<uint8, TInlineAllocator<8>> bOverlaySet;
	};

	struct FDynamicMeshCutState
	{
		FDynamicMesh3& Mesh;
		bool bHasGroups = false;
		FDynamicMeshMaterialAttribute* Material = nullptr;
		TArray<FDynamicMeshPolygroupAttribute*, TInlineAllocator<2>> PolygroupLayers;
		// Per-vertex families, interpolated when the new vertex is created (source triangle still present)
		TArray<FDynamicMeshWeightAttribute*, TInlineAllocator<4>> WeightLayers;
		TArray<FDynamicMeshVertexSkinWeightsAttribute*, TInlineAllocator<2>> SkinProfiles;
		TArray<FOverlayHandler> Overlays;
		int32 OverlayStride = 0;
		// The most recently removed crossing triangle, pending its replacement pieces
		FCapturedTriangle Captured;
		int32 CapturedTriangleID = INDEX_NONE;

		explicit FDynamicMeshCutState(FDynamicMesh3& MeshIn) : Mesh(MeshIn) {}
	};

	template<typename OverlayType>
	FOverlayHandler MakeOverlayHandler(OverlayType* Overlay, int32 ComponentCount, int32 ValueOffset, float ElementWeldTolerance)
	{
		using VectorType = typename OverlayType::VectorType;

		FOverlayHandler Handler;
		Handler.ComponentCount = ComponentCount;
		Handler.ValueOffset = ValueOffset;
		Handler.ReadTriangle = [Overlay, ComponentCount](int32 TriangleID, float* Out) -> bool
		{
			FIndex3i ElementTriple;
			if (!Overlay->GetTriangleIfValid(TriangleID, ElementTriple))
			{
				return false;
			}
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				VectorType Value;
				Overlay->GetElement(ElementTriple[Corner], Value);
				for (int32 Component = 0; Component < ComponentCount; ++Component)
				{
					Out[Corner * ComponentCount + Component] = Value[Component];
				}
			}
			return true;
		};
		Handler.FindOrAddElement = [Overlay, ComponentCount, ElementWeldTolerance](int32 VertexID, const float* Value) -> int32
		{
			TArray<int32> ExistingElements;
			Overlay->GetVertexElements(VertexID, ExistingElements);
			for (int32 ElementID : ExistingElements)
			{
				VectorType Current;
				Overlay->GetElement(ElementID, Current);
				bool bMatches = true;
				for (int32 Component = 0; Component < ComponentCount; ++Component)
				{
					if (FMath::Abs(Current[Component] - Value[Component]) > ElementWeldTolerance)
					{
						bMatches = false;
						break;
					}
				}
				if (bMatches)
				{
					return ElementID;
				}
			}
			VectorType NewValue;
			for (int32 Component = 0; Component < ComponentCount; ++Component)
			{
				NewValue[Component] = Value[Component];
			}
			return Overlay->AppendElement(NewValue);
		};
		Handler.SetTriangle = [Overlay](int32 TriangleID, const FIndex3i& ElementTriple)
		{
			Overlay->SetTriangle(TriangleID, ElementTriple);
		};
		return Handler;
	}

	// Barycentric coordinates of the corner VertexID within the source triangle.
	// Exact unit vectors for the source's own corners, computed from position for cut vertices
	FVector3d CornerBary(const FDynamicMeshCutState& State, const FCapturedTriangle& Captured, int32 VertexID)
	{
		if (VertexID == Captured.SourceVertices.A) { return FVector3d(1, 0, 0); }
		if (VertexID == Captured.SourceVertices.B) { return FVector3d(0, 1, 0); }
		if (VertexID == Captured.SourceVertices.C) { return FVector3d(0, 0, 1); }
		// Note: Uses ClosestPoint variant to ensure we are always on the triangle and robust to slivers/degenerate tris
		return VectorUtil::ClosestPointBarycentricCoords(State.Mesh.GetVertex(VertexID),
			State.Mesh.GetVertex(Captured.SourceVertices.A),
			State.Mesh.GetVertex(Captured.SourceVertices.B),
			State.Mesh.GetVertex(Captured.SourceVertices.C));
	}
}

FConvexVolumeCutEditFunctions MakeConvexVolumeCutEditFunctionsForDynamicMesh(FDynamicMesh3& Mesh, float ElementWeldTolerance)
{
	using namespace MeshConvexVolumeCutInternal;

	TSharedRef<FDynamicMeshCutState> State = MakeShared<FDynamicMeshCutState>(Mesh);
	State->bHasGroups = Mesh.HasTriangleGroups();

	if (FDynamicMeshAttributeSet* Attributes = Mesh.HasAttributes() ? Mesh.Attributes() : nullptr)
	{
		State->Material = Attributes->HasMaterialID() ? Attributes->GetMaterialID() : nullptr;
		for (int32 Layer = 0; Layer < Attributes->NumPolygroupLayers(); ++Layer)
		{
			State->PolygroupLayers.Add(Attributes->GetPolygroupLayer(Layer));
		}
		for (int32 Layer = 0; Layer < Attributes->NumWeightLayers(); ++Layer)
		{
			State->WeightLayers.Add(Attributes->GetWeightLayer(Layer));
		}
		for (const TPair<FName, TUniquePtr<FDynamicMeshVertexSkinWeightsAttribute>>& Profile : Attributes->GetSkinWeightsAttributes())
		{
			State->SkinProfiles.Add(Profile.Value.Get());
		}

		int32 Offset = 0;
		for (int32 Layer = 0; Layer < Attributes->NumNormalLayers(); ++Layer)
		{
			State->Overlays.Add(MakeOverlayHandler(Attributes->GetNormalLayer(Layer), 3, Offset, ElementWeldTolerance));
			Offset += 3 * 3;
		}
		for (int32 Layer = 0; Layer < Attributes->NumUVLayers(); ++Layer)
		{
			State->Overlays.Add(MakeOverlayHandler(Attributes->GetUVLayer(Layer), 2, Offset, ElementWeldTolerance));
			Offset += 3 * 2;
		}
		if (Attributes->HasPrimaryColors())
		{
			State->Overlays.Add(MakeOverlayHandler(Attributes->PrimaryColors(), 4, Offset, ElementWeldTolerance));
			Offset += 3 * 4;
		}
		State->OverlayStride = Offset;
	}

	FConvexVolumeCutEditFunctions Edit;
	Edit.AppendVertex = [State](int32 SourceTriangleID, const FVector3d& BaryCoords)
	{
		// Source triangle still present, so interpolate directly from it
		const FIndex3i SourceTri = State->Mesh.GetTriangle(SourceTriangleID);
		const FVector3d Position =
			BaryCoords.X * State->Mesh.GetVertex(SourceTri.A) +
			BaryCoords.Y * State->Mesh.GetVertex(SourceTri.B) +
			BaryCoords.Z * State->Mesh.GetVertex(SourceTri.C);
		const int32 NewVertexID = State->Mesh.AppendVertex(Position);

		// Legacy per-vertex channels, interpolated when the mesh carries them
		const FVector3f BaryF(BaryCoords);
		if (State->Mesh.HasVertexNormals())
		{
			const FVector3f Normal =
				BaryF.X * State->Mesh.GetVertexNormal(SourceTri.A) +
				BaryF.Y * State->Mesh.GetVertexNormal(SourceTri.B) +
				BaryF.Z * State->Mesh.GetVertexNormal(SourceTri.C);
			State->Mesh.SetVertexNormal(NewVertexID, Normal.GetSafeNormal(UE_SMALL_NUMBER, State->Mesh.GetVertexNormal(SourceTri.A)));
		}
		if (State->Mesh.HasVertexColors())
		{
			const FVector3f Color =
				BaryF.X * State->Mesh.GetVertexColor(SourceTri.A) +
				BaryF.Y * State->Mesh.GetVertexColor(SourceTri.B) +
				BaryF.Z * State->Mesh.GetVertexColor(SourceTri.C);
			State->Mesh.SetVertexColor(NewVertexID, Color);
		}
		if (State->Mesh.HasVertexUVs())
		{
			const FVector2f UV =
				BaryF.X * State->Mesh.GetVertexUV(SourceTri.A) +
				BaryF.Y * State->Mesh.GetVertexUV(SourceTri.B) +
				BaryF.Z * State->Mesh.GetVertexUV(SourceTri.C);
			State->Mesh.SetVertexUV(NewVertexID, UV);
		}

		// Per-vertex weight layers
		for (FDynamicMeshWeightAttribute* WeightLayer : State->WeightLayers)
		{
			float WeightA = 0, WeightB = 0, WeightC = 0;
			WeightLayer->GetValue(SourceTri.A, &WeightA);
			WeightLayer->GetValue(SourceTri.B, &WeightB);
			WeightLayer->GetValue(SourceTri.C, &WeightC);
			const float Blended = float(BaryCoords.X * WeightA + BaryCoords.Y * WeightB + BaryCoords.Z * WeightC);
			WeightLayer->SetValue(NewVertexID, &Blended);
		}

		// Per-vertex skin weights: the attribute's own barycentric interpolation (matching poke/split).
		// The new vertex is already allocated by AppendVertex above (OnNewVertex resized the store).
		for (FDynamicMeshVertexSkinWeightsAttribute* SkinProfile : State->SkinProfiles)
		{
			SkinProfile->SetBoneWeightsFromBary(NewVertexID, SourceTri.A, SourceTri.B, SourceTri.C, BaryCoords);
		}

		return NewVertexID;
	};

	Edit.RemoveTriangle = [State](int32 TriangleID, bool bReplacingTriangle)
	{
		if (!bReplacingTriangle)
		{
			State->Mesh.RemoveTriangle(TriangleID, /*bRemoveIsolatedVertices*/ true);
			return;
		}

		// Crossing triangle: capture all needed state before removal, for reference/interpolation by subsequent AppendTriangle calls
		FCapturedTriangle& Captured = State->Captured;
		State->CapturedTriangleID = TriangleID;
		Captured.SourceVertices = State->Mesh.GetTriangle(TriangleID);
		Captured.GroupID = State->bHasGroups ? State->Mesh.GetTriangleGroup(TriangleID) : 0;
		if (State->Material)
		{
			Captured.MaterialID = State->Material->GetValue(TriangleID);
		}
		Captured.PolygroupIDs.Reset();
		for (FDynamicMeshPolygroupAttribute* Layer : State->PolygroupLayers)
		{
			Captured.PolygroupIDs.Add(Layer->GetValue(TriangleID));
		}
		Captured.OverlayValues.SetNumUninitialized(State->OverlayStride);
		Captured.bOverlaySet.SetNumUninitialized(State->Overlays.Num());
		for (int32 Index = 0; Index < State->Overlays.Num(); ++Index)
		{
			const FOverlayHandler& Overlay = State->Overlays[Index];
			Captured.bOverlaySet[Index] = Overlay.ReadTriangle(TriangleID, Captured.OverlayValues.GetData() + Overlay.ValueOffset) ? 1 : 0;
		}

		State->Mesh.RemoveTriangle(TriangleID, /*bRemoveIsolatedVertices*/ false);
	};

	Edit.RemoveVertexIfUnused = [State](int32 VertexID)
	{
		if (State->Mesh.IsVertex(VertexID) && !State->Mesh.IsReferencedVertex(VertexID))
		{
			State->Mesh.RemoveVertex(VertexID);
		}
	};

	Edit.AppendTriangle = [State](const FIndex3i& TriVertices, int32 SourceTriangleID)
	{
		checkSlow(SourceTriangleID == State->CapturedTriangleID);
		const FCapturedTriangle& Captured = State->Captured;
		const int32 NewTriangleID = State->Mesh.AppendTriangle(TriVertices, Captured.GroupID);
		if (NewTriangleID < 0)
		{
			// Non-manifold or degenerate; the base triangle was not added, so skip its attributes
			return NewTriangleID;
		}

		if (State->Material)
		{
			State->Material->SetValue(NewTriangleID, Captured.MaterialID);
		}
		for (int32 Index = 0; Index < State->PolygroupLayers.Num(); ++Index)
		{
			State->PolygroupLayers[Index]->SetValue(NewTriangleID, Captured.PolygroupIDs[Index]);
		}

		for (int32 Index = 0; Index < State->Overlays.Num(); ++Index)
		{
			if (!Captured.bOverlaySet[Index])
			{
				continue;
			}
			const FOverlayHandler& Overlay = State->Overlays[Index];
			const float* CornerValues = Captured.OverlayValues.GetData() + Overlay.ValueOffset;
			FIndex3i ElementTriple;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 VertexID = TriVertices[Corner];
				const FVector3d Bary = CornerBary(*State, Captured, VertexID);
				float Value[4] = { 0, 0, 0, 0 };
				for (int32 Component = 0; Component < Overlay.ComponentCount; ++Component)
				{
					Value[Component] = float(
						Bary.X * CornerValues[Component] +
						Bary.Y * CornerValues[Overlay.ComponentCount + Component] +
						Bary.Z * CornerValues[2 * Overlay.ComponentCount + Component]);
				}
				ElementTriple[Corner] = Overlay.FindOrAddElement(VertexID, Value);
			}
			Overlay.SetTriangle(NewTriangleID, ElementTriple);
		}

		return NewTriangleID;
	};

	return Edit;
}

} // end namespace UE::Geometry
} // end namespace UE
