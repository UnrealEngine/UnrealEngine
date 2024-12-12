// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsTypes.h"
#include "Containers/StringFwd.h"

namespace PlainProps
{

class FReadBatchId;
struct FStructView;
struct FDiffPath;

///////////////////////////////////////////////////////////////////////////////

PLAINPROPS_API FAnsiStringView ToString(ERangeSizeType Width);
PLAINPROPS_API FAnsiStringView ToString(FUnpackedLeafType Leaf);
PLAINPROPS_API FAnsiStringView ToString(ELeafWidth Width);

///////////////////////////////////////////////////////////////////////////////

PLAINPROPS_API void PrintMemberSchema(
	FUtf8Builder& Out,
	const FDebugIds& Names, 
	FMemberType Type,
	FOptionalSchemaId InnerSchema,
	TConstArrayView<FMemberType> InnerRangeTypes);

PLAINPROPS_API void PrintYamlBatch(
	FUtf8Builder& Out,
	const FDebugIds& Names,
	FReadBatchId Batch,
	TConstArrayView<FStructView> Objects);

PLAINPROPS_API void PrintDiff(FUtf8Builder& Out, const FDiffPath& Diff, const FDebugIds& Names);

} // namespace PlainProps
