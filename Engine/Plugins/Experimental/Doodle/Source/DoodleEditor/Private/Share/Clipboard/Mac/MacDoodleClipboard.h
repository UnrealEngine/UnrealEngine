// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Share/Clipboard/GenericPlatform/GenericDoodleClipboard.h"

namespace UE::Doodle
{

struct FMacDoodleClipboard : FGenericDoodleClipboard
{
	static bool SupportsImages();
	static bool CopyImage(FImageView InImage);
};

using FDoodleClipboard = FMacDoodleClipboard;

} // UE::Doodle
