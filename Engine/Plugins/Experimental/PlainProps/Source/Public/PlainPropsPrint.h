// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsTypes.h"
#include "Containers/StringView.h"

namespace PlainProps
{

class FReadBatchId;
struct FStructView;

///////////////////////////////////////////////////////////////////////////////

PLAINPROPS_API FAnsiStringView ToString(ERangeSizeType Width);
PLAINPROPS_API FAnsiStringView ToString(FUnpackedLeafType Leaf);

///////////////////////////////////////////////////////////////////////////////

PLAINPROPS_API void PrintMemberSchema(
	FUtf8StringBuilderBase& Out,
	const FDebugIds& Names, 
	FMemberType Type,
	FOptionalSchemaId InnerSchema,
	TConstArrayView<FMemberType> InnerRangeTypes);

void PrintBatchAsYamlDoc(
	FUtf8StringBuilderBase& Out,
	const FDebugIds& Names,
	FReadBatchId Batch,
	TConstArrayView<FStructView> Objects);

///////////////////////////////////////////////////////////////////////////////

} // namespace PlainProps
