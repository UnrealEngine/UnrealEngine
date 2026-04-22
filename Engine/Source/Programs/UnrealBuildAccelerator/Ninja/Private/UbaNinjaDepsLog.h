// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaSynchronization.h"
#include "UbaStringBuffer.h"

namespace uba
{
	class Logger;
	class ProcessHandle;

	// Writes .ninja_deps (v4) and .ninja_log (v5) files during a UbaNinja build.
	// All public methods are thread-safe.
	//
	// Usage:
	//   NinjaDepsLog log;
	//   log.Init(workingDir, buildStartTime);
	//   // In process-finished callback (for each successful process):
	//   log.RecordResult(logger, handle);
	//   // After build completes:
	//   log.Save(logger, ninjaDir);
	class NinjaDepsLog
	{
	public:
		NinjaDepsLog();
		~NinjaDepsLog();

		// Call before any RecordResult calls.
		// workingDir must end with a path separator.
		void Init(StringView workingDir, u64 buildStartTime);

		// Record deps and timing for a finished process.
		// Call only for processes that succeeded (exit code == 0).
		void RecordResult(Logger& logger, const ProcessHandle& handle);

		// Write .ninja_deps and .ninja_log into ninjaDir.
		// ninjaDir must end with a path separator.
		bool Save(Logger& logger, StringView ninjaDir);

	private:
		// Returns the path ID, writing a path record to m_pathBuf if this is a new path.
		// absPath must be a non-empty absolute path (or any unique path string).
		u32 GetOrAddPath(StringView absPath);

		// Convert an absolute path to be relative to m_workingDir.
		// Writes into out and returns true if the path is under m_workingDir; otherwise copies absPath as-is.
		void MakeRelative(StringBufferBase& out, StringView absPath) const;

		TString           m_workingDir;      // includes trailing separator

		// --- path table ---
		// Guards m_pathIds and m_pathBuf.
		// Path records are appended to m_pathBuf while holding the write lock,
		// BEFORE the id is inserted into m_pathIds.  Any thread that later reads
		// an id from m_pathIds is guaranteed to find the record already in m_pathBuf.
		ReaderWriterLock  m_pathLock;
		UnorderedMap<TString, u32> m_pathIds;
		Vector<u8>        m_pathBuf;         // all path records (binary)
		u32               m_nextPathId = 0;

		// --- deps records ---
		ReaderWriterLock  m_depsLock;
		Vector<u8>        m_depsBuf;         // all deps records (binary)

		// --- log records ---
		ReaderWriterLock  m_logLock;
		Vector<u8>        m_logBuf;          // text lines (not including the header)

		u64               m_buildStart = 0;  // GetTime() at build start
	};
}
