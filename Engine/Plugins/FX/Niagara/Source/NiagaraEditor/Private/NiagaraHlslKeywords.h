// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"

namespace UE::Niagara::Hlsl
{
	/** Case-sensitive like HLSL: the translator's keyword replacements, vector and matrix types, and the attributes and attribute macros Platform.ush defines. */
	bool IsKeyword(FStringView Name);
}
