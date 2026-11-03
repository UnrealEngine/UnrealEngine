// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Share/Clipboard/GenericPlatform/GenericDoodleClipboard.h"

namespace UE::Doodle
{

// TODO: Mac support for copy image clipboard 
struct FMacDoodleClipboard : FGenericDoodleClipboard
{
};

using FDoodleClipboard = FMacDoodleClipboard;

} // UE::Doodle
