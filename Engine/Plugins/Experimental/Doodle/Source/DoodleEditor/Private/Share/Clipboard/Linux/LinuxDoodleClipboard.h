// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Share/Clipboard/GenericPlatform/GenericDoodleClipboard.h"

namespace UE::Doodle
{

struct FLinuxDoodleClipboard : FGenericDoodleClipboard
{
	static bool SupportsImages();
	static bool CopyImage(FImageView InImage);
};

using FDoodleClipboard = FLinuxDoodleClipboard;

} // UE::Doodle
