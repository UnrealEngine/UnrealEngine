// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Utils/PVDynamicMeshVertexAttribute.h"

#include "IndexTypes.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

#include "Facades/PVAttributesNames.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Serialization/ArchiveCrc32.h"

// Built from the TCHAR literals rather than the FName constants, whose initialisation order is unspecified.
const PV::TDynamicMeshVertexAttributeDefinition<int32> PV::MeshVertexBranchIdsAttribute(PV::AttributeNames::VertexBranchIdsStr);
const PV::TDynamicMeshVertexAttributeDefinition<int32> PV::MeshVertexBranchPointIdsAttribute(PV::AttributeNames::VertexBranchPointIdsStr);

namespace PV::DynamicMeshAttributes::Internal
{
	// A fixed array, because GetAttachedAttributes() is a TMap with no stable iteration order.
	const PV::TDynamicMeshVertexAttributeDefinition<int32>* const CrcIntAttributeDefinitions[] =
	{
		&PV::MeshVertexBranchIdsAttribute,
		&PV::MeshVertexBranchPointIdsAttribute
	};

	// Length prefixed, so a shorter buffer cannot hash as the start of a longer one.
	template <typename ElementType>
	void AddValuesToCrc(TArray<ElementType>& InOutValues, FArchiveCrc32& Ar)
	{
		int32 NumValues = InOutValues.Num();
		Ar << NumValues;

		if (NumValues > 0)
		{
			Ar.Serialize(InOutValues.GetData(), NumValues * static_cast<int64>(sizeof(ElementType)));
		}
	}

	template <typename OverlayType>
	void AddOverlayToCrc(const OverlayType* InOverlay, FArchiveCrc32& Ar)
	{
		bool bHasOverlay = InOverlay != nullptr;
		Ar << bHasOverlay;

		if (InOverlay == nullptr)
		{
			return;
		}

		TArray<typename OverlayType::VectorType> Elements;
		Elements.Reserve(InOverlay->ElementCount());
		for (const int32 ElementID : InOverlay->ElementIndicesItr())
		{
			Elements.Add(InOverlay->GetElement(ElementID));
		}
		AddValuesToCrc(Elements, Ar);

		const UE::Geometry::FDynamicMesh3& Mesh = *InOverlay->GetParentMesh();

		TArray<UE::Geometry::FIndex3i> ElementTriangles;
		ElementTriangles.Reserve(Mesh.TriangleCount());
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			ElementTriangles.Add(InOverlay->IsSetTriangle(TriangleID)
				? InOverlay->GetTriangle(TriangleID)
				: UE::Geometry::FIndex3i::Invalid());
		}
		AddValuesToCrc(ElementTriangles, Ar);
	}
}

void PV::DynamicMeshAttributes::AddAttachedAttributesToCrc(const UE::Geometry::FDynamicMesh3& InMesh, FArchiveCrc32& Ar)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::DynamicMeshAttributes::AddAttachedAttributesToCrc);

	TArray<int32> Values;
	Values.Reserve(InMesh.VertexCount());

	for (const TDynamicMeshVertexAttributeDefinition<int32>* Definition : Internal::CrcIntAttributeDefinitions)
	{
		const TDynamicMeshVertexAttributeExt<int32>* Attribute = Definition->GetAttribute(InMesh);

		bool bHasAttribute = Attribute != nullptr;
		Ar << bHasAttribute;

		if (!bHasAttribute)
		{
			continue;
		}

		FName AttributeName = Definition->AttributeName;
		Ar << AttributeName;

		Values.Reset();
		for (const int32 VertexID : InMesh.VertexIndicesItr())
		{
			Values.Add(Attribute->GetValue(VertexID));
		}

		if (!Values.IsEmpty())
		{
			Ar.Serialize(Values.GetData(), Values.Num() * static_cast<int64>(sizeof(int32)));
		}
	}
}

void PV::DynamicMeshAttributes::AddMeshToCrc(const UE::Geometry::FDynamicMesh3& InMesh, FArchiveCrc32& Ar)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::DynamicMeshAttributes::AddMeshToCrc);

	using namespace PV::DynamicMeshAttributes::Internal;

	TArray<FVector3d> Positions;
	Positions.Reserve(InMesh.VertexCount());
	for (const int32 VertexID : InMesh.VertexIndicesItr())
	{
		Positions.Add(InMesh.GetVertex(VertexID));
	}
	AddValuesToCrc(Positions, Ar);

	TArray<UE::Geometry::FIndex3i> Triangles;
	Triangles.Reserve(InMesh.TriangleCount());
	for (const int32 TriangleID : InMesh.TriangleIndicesItr())
	{
		Triangles.Add(InMesh.GetTriangle(TriangleID));
	}
	AddValuesToCrc(Triangles, Ar);

	bool bHasTriangleGroups = InMesh.HasTriangleGroups();
	Ar << bHasTriangleGroups;
	if (bHasTriangleGroups)
	{
		TArray<int32> TriangleGroups;
		TriangleGroups.Reserve(InMesh.TriangleCount());
		for (const int32 TriangleID : InMesh.TriangleIndicesItr())
		{
			TriangleGroups.Add(InMesh.GetTriangleGroup(TriangleID));
		}
		AddValuesToCrc(TriangleGroups, Ar);
	}

	const UE::Geometry::FDynamicMeshAttributeSet* Attributes = InMesh.Attributes();

	bool bHasAttributes = Attributes != nullptr;
	Ar << bHasAttributes;
	if (bHasAttributes)
	{
		int32 NumUVLayers = Attributes->NumUVLayers();
		Ar << NumUVLayers;
		for (int32 LayerIndex = 0; LayerIndex < NumUVLayers; ++LayerIndex)
		{
			AddOverlayToCrc(Attributes->GetUVLayer(LayerIndex), Ar);
		}

		int32 NumNormalLayers = Attributes->NumNormalLayers();
		Ar << NumNormalLayers;
		for (int32 LayerIndex = 0; LayerIndex < NumNormalLayers; ++LayerIndex)
		{
			AddOverlayToCrc(Attributes->GetNormalLayer(LayerIndex), Ar);
		}

		AddOverlayToCrc(Attributes->PrimaryColors(), Ar);

		const UE::Geometry::FDynamicMeshMaterialAttribute* MaterialIDs = Attributes->GetMaterialID();

		bool bHasMaterialIDs = MaterialIDs != nullptr;
		Ar << bHasMaterialIDs;
		if (bHasMaterialIDs)
		{
			TArray<int32> MaterialIDValues;
			MaterialIDValues.Reserve(InMesh.TriangleCount());
			for (const int32 TriangleID : InMesh.TriangleIndicesItr())
			{
				MaterialIDValues.Add(MaterialIDs->GetValue(TriangleID));
			}
			AddValuesToCrc(MaterialIDValues, Ar);
		}
	}

	AddAttachedAttributesToCrc(InMesh, Ar);
}
