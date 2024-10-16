// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsTypes.h"
#include "Containers/StringView.h"

namespace PlainProps
{

PLAINPROPS_API FAnsiStringView ToString(ERangeSizeType Width);
PLAINPROPS_API FAnsiStringView ToString(FUnpackedLeafType Leaf);

} // namespace PlainProps
