// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Ray.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

#define UE_API MODELINGCOMPONENTS_API

namespace UE::Geometry
{
	class FDynamicMesh3;
	class FGroupTopology;
	struct FGeometrySelection;

	/**
	 * Add the loop through InClickedElement to InOutSelection, whose element and topology types define the loop kind.
	 * Vertices and edges follow edge loops and faces follow face loops. Triangle selections follow the group edges of InTopology.
	 * With an InAnchorElement on the same loop, only the shortest run between the anchor and the clicked element is added.
	 * Otherwise the whole loop is added, and vertex and face loops run along the group edge nearest InRay.
	 * @param InTopology polygroup topology of InMesh that the selection IDs refer to
	 * @param InGetVertexPosition position of a mesh vertex, in the same space as InRay
	 * @return false if no loop runs through InClickedElement
	 */
	UE_EXPERIMENTAL(5.9, "Element loop selection is experimental while the API is under active development.")
	UE_API bool AddElementLoopToSelection(
		const FDynamicMesh3& InMesh,
		const FGroupTopology& InTopology,
		uint64 InClickedElement,
		const TOptional<uint64>& InAnchorElement,
		const FRay3d& InRay,
		TFunctionRef<FVector3d(int32 InVertexID)> InGetVertexPosition,
		FGeometrySelection& InOutSelection);
}

#undef UE_API
