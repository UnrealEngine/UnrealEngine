// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsTypes.h"
#include "Containers/StringView.h"

namespace PlainProps
{

class FReadBatchId;
struct FStructView;
struct FDiffPath;

///////////////////////////////////////////////////////////////////////////////

PLAINPROPS_API FAnsiStringView ToString(ERangeSizeType Width);
PLAINPROPS_API FAnsiStringView ToString(FUnpackedLeafType Leaf);

///////////////////////////////////////////////////////////////////////////////

PLAINPROPS_API void PrintMemberSchema(
	FUtf8Builder& Out,
	const FDebugIds& Names, 
	FMemberType Type,
	FOptionalSchemaId InnerSchema,
	TConstArrayView<FMemberType> InnerRangeTypes);

void PrintBatchAsYamlDoc(
	FUtf8Builder& Out,
	const FDebugIds& Names,
	FReadBatchId Batch,
	TConstArrayView<FStructView> Objects);

PLAINPROPS_API void PrintDiff(FUtf8Builder& Out, const FDiffPath& Diff, const FDebugIds& Names);

///////////////////////////////////////////////////////////////////////////////

} // namespace PlainProps
