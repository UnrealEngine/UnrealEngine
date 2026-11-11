// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "MetasoundFrontend.h"
#include "Misc/Guid.h"

struct FMetaSoundFrontendDocumentBuilder;
struct FMetasoundFrontendEdge;

namespace Metasound::Frontend::VertexDataTypeInference
{
	// Finds the vertex data types that make InEdge valid, set through the node configurations of its source and destination
	// nodes. Sets nothing. OutRefusal is the most specific reason a data type was refused when no data types are found.
	bool TryInferVertexDataTypes(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FMetasoundFrontendEdge& InEdge,
		const FGuid& InPageID, TArray<FInferredVertexInfo>& OutInferred, FConnectability::EReason& OutRefusal);
} // namespace Metasound::Frontend::VertexDataTypeInference
