// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaStringBuffer.h"

namespace uba
{
	class Logger;

	// Keep this alive until all users of the selected root directory have shut down.
	class DirectoryPool
	{
	public:
		DirectoryPool() = default;
		DirectoryPool(const DirectoryPool&) = delete;
		DirectoryPool& operator=(const DirectoryPool&) = delete;
		~DirectoryPool();

		bool Acquire(Logger& logger, StringView poolDir, StringBufferBase& rootDir);

	private:
		#if PLATFORM_WINDOWS
		HANDLE m_lock = INVALID_HANDLE_VALUE;
		#else
		int m_lock = -1;
		#endif
	};
}
