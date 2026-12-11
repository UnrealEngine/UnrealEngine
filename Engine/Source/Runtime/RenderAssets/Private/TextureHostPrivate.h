// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/ITextureBuildHost.h"
#include "Engine/ITextureHost.h"

extern ITextureHost* GTextureHost;
#if WITH_EDITORONLY_DATA
extern ITextureBuildHost* GTextureBuildHost;
#endif
