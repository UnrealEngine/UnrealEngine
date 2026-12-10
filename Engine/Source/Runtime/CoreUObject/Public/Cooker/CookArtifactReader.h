// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use Cooker/CookArtifactView.h instead of Cooker/CookArtifactReader.h.")

#include "Cooker/CookArtifactView.h"

#if WITH_EDITOR || IS_PROGRAM

namespace UE::Cook
{

UE_DEPRECATED(6.0, "ICookArtifactReader has been renamed, use ICookArtifactView instead.")
typedef ICookArtifactView ICookArtifactReader;

} // namespace UE::Cook

#endif // WITH_EDITOR
