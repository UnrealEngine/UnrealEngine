// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsTypes.h"
#include "Containers/StringFwd.h"

namespace PlainProps
{

class FBatchIds;
struct FDiffPath;
struct FMemberSchema;
class FReadBatchId;
struct FStructView;

PLAINPROPS_API FAnsiStringView ToString(ERangeSizeType Width);
PLAINPROPS_API FAnsiStringView ToString(FUnpackedLeafType Leaf);
PLAINPROPS_API FAnsiStringView ToString(ELeafWidth Width);

///////////////////////////////////////////////////////////////////////////////

PLAINPROPS_API void PrintMemberSchema(FUtf8Builder& Out, const FIds& Ids, FMemberSchema Member);
PLAINPROPS_API void PrintYamlBatch(FUtf8Builder& Out, const FBatchIds& Ids, TConstArrayView<FStructView> Objects);
PLAINPROPS_API void PrintDiff(FUtf8Builder& Out, const FIds& Ids, const FDiffPath& Diff);

} // namespace PlainProps
