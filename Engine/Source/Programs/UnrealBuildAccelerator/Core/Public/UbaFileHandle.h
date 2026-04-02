// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaBase.h"

namespace uba
{
	////////////////////////////////////////////////////////////////////////////////////////////////////

	enum FileHandle : u64 {};
	inline constexpr FileHandle InvalidFileHandle = (FileHandle)-1;

	inline constexpr u64 FileHandleFlagMask = 0x0000'0000'ffff'ffff;

	#if !PLATFORM_WINDOWS
	inline int asFileDescriptor(FileHandle fh) { return fh == InvalidFileHandle ? (int)fh : (int)(fh & FileHandleFlagMask); }
	#endif

	////////////////////////////////////////////////////////////////////////////////////////////////////
}
