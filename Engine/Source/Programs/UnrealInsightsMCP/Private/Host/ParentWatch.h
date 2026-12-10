// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace McpHost
{
	/**
	 * Notices that the process that started this one is gone.
	 *
	 * The proxy watches its own parent: Claude Code has been reported to orphan stdio servers on reconnect without
	 * closing their stdin, and an orphaned proxy would keep its daemon connection open, so the daemon's grace timer would
	 * never start. trace_export_stream's child watches the server that started it: nobody reads an orphaned export, and
	 * on Linux the child inherits the daemon's descriptors, its single-instance lock among them, so no new daemon could
	 * start until the export ended.
	 *
	 * Linux and Mac reparent an orphan (to init or a subreaper), so its parent pid changes. Windows does not: the parent's
	 * handle is opened and waited on.
	 */
	class FParentWatch
	{
	public:
		/** Watches the parent of this process. */
		FParentWatch();
		/**
		 * Watches InParentId, the process that started this one and passed its own pid and InParentStartTime, its
		 * GetThisProcessStartTime: gone at the first check if it is not this process's parent.
		 */
		FParentWatch(uint32 InParentId, uint64 InParentStartTime);
		~FParentWatch();

		FParentWatch(const FParentWatch&) = delete;
		FParentWatch& operator=(const FParentWatch&) = delete;

		/** False once the parent is gone. Checks at most once a second, and true between checks. Not thread-safe. */
		bool IsParentAlive();

		/**
		 * When this process started, for a child to tell it from a process that gets its pid once it exits: Windows gives
		 * pids again, and a child's parent pid stays the same when its parent exits. 0 on Linux and Mac, where a child's
		 * parent pid changes then.
		 */
		static uint64 GetThisProcessStartTime();

	private:
		/**
		 * Windows: the pid may have gone to another process since the parent exited. bCheckStartedBefore: the parent must
		 * have started before this process. InParentStartTime, unless 0: the parent's start time, exactly.
		 */
		void Watch(uint32 InParentId, bool bCheckStartedBefore, uint64 InParentStartTime);

#if PLATFORM_WINDOWS
		/** The parent's HANDLE, or null. */
		void* ParentHandle = nullptr;
		bool bParentGone = false;
#elif PLATFORM_UNIX || PLATFORM_MAC
		uint32 ParentId = 0;
#endif
		double NextCheckSeconds = 0.0;
	};
}
