// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"

namespace UE::Niagara::Hlsl
{
	/** Case-sensitive like HLSL: the translator's keyword replacements, vector and matrix types, and the attributes and attribute macros Platform.ush defines. */
	bool IsKeyword(FStringView Name);
}
