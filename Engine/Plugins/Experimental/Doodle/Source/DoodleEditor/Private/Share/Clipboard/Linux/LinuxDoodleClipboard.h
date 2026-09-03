// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Share/Clipboard/GenericPlatform/GenericDoodleClipboard.h"

namespace UE::Doodle
{

// TODO: Linux support for copy image clipboard 
struct FLinuxDoodleClipboard : FGenericDoodleClipboard
{
};

using FDoodleClipboard = FLinuxDoodleClipboard;

} // UE::Doodle
