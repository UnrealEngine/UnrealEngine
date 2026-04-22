// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaNinjaDepsLog.h"
#include "UbaBinaryReaderWriter.h"
#include "UbaFile.h"
#include "UbaHash.h"
#include "UbaLogger.h"
#include "UbaProcessHandle.h"
#include "UbaProcessStartInfo.h"
#include "UbaTimer.h"

namespace uba
{
	// High bit of the leading u32 distinguishes path records from deps records.
	static constexpr u32 kPathMask = 0x80000000u;

	NinjaDepsLog::NinjaDepsLog() = default;
	NinjaDepsLog::~NinjaDepsLog() = default;

	void NinjaDepsLog::Init(StringView workingDir, u64 buildStartTime)
	{
		m_workingDir.assign(workingDir.data, workingDir.count);
		if (!m_workingDir.empty() && m_workingDir.back() != PathSeparator)
			m_workingDir += PathSeparator;
		m_buildStart = buildStartTime;

		m_pathBuf.reserve(64  * 1024);
		m_depsBuf.reserve(128 * 1024);
		m_logBuf.reserve(64  * 1024);
	}

	// -----------------------------------------------------------------------
	// Internal helpers
	// -----------------------------------------------------------------------

	void NinjaDepsLog::MakeRelative(StringBufferBase& out, StringView absPath) const
	{
		u32 wdLen = u32(m_workingDir.size());
		if (wdLen > 0 &&
			absPath.count > wdLen &&
			memcmp(absPath.data, m_workingDir.c_str(), wdLen * sizeof(tchar)) == 0)
		{
			out.Append(absPath.data + wdLen, absPath.count - wdLen);
		}
		else
		{
			out.Append(absPath.data, absPath.count);
		}
	}

	u32 NinjaDepsLog::GetOrAddPath(StringView absPath)
	{
		// Fast path: read lock.
		{
			SCOPED_READ_LOCK(m_pathLock, rl);
			auto it = m_pathIds.find(TString(absPath.data, absPath.count));
			if (it != m_pathIds.end())
				return it->second;
		}

		// Slow path: write lock.
		SCOPED_WRITE_LOCK(m_pathLock, wl);

		// Double-check after acquiring write lock.
		TString key(absPath.data, absPath.count);
		auto it = m_pathIds.find(key);
		if (it != m_pathIds.end())
			return it->second;

		u32 id = m_nextPathId++;

		// Build path record into m_pathBuf while still holding the write lock,
		// BEFORE inserting into m_pathIds.  Any thread that later reads the id
		// from m_pathIds is therefore guaranteed to see the path record in m_pathBuf.
		//
		// Path record layout (ninja deps v4):
		//   u32  (padded_len + 4) | kPathMask
		//   u8   path[padded_len]    — path bytes, null-padded to 4-byte boundary
		//   u32  ~id                  — checksum

		StringBuffer<512> relBuf;
		MakeRelative(relBuf, absPath);

		// Ninja deps/log files use narrow (UTF-8) paths on all platforms.
#if PLATFORM_WINDOWS
		char narrow[4096];
		int narrowLen = WideCharToMultiByte(CP_UTF8, 0, relBuf.data, (int)relBuf.count,
		                                    narrow, (int)(sizeof(narrow) - 1), nullptr, nullptr);
		if (narrowLen < 0) narrowLen = 0;
		const char* pathStr = narrow;
		u32 pathLen = u32(narrowLen);
#else
		const char* pathStr = relBuf.data;
		u32 pathLen = relBuf.count;
#endif

		// Round up to 4-byte boundary (may equal pathLen when already aligned).
		u32 paddedLen  = (pathLen + 3u) & ~3u;
		u32 recordSize = paddedLen + 4u;  // padded path + checksum u32

		u64 offset = m_pathBuf.size();
		m_pathBuf.resize(offset + 4u + paddedLen + 4u, u8(0));
		u8* p = m_pathBuf.data() + offset;

		// 1. Leading u32: record_size | kPathMask
		u32 sizeWithFlag = recordSize | kPathMask;
		memcpy(p, &sizeWithFlag, 4);  p += 4;

		// 2. Path bytes (null-padded region already zeroed by resize)
		if (pathLen) memcpy(p, pathStr, pathLen);
		p += paddedLen;

		// 3. Checksum u32: ~id
		u32 checksum = ~id;
		memcpy(p, &checksum, 4);

		// Publish the id — now safe since the path record is in the buffer.
		m_pathIds.emplace(std::move(key), id);
		return id;
	}

	// -----------------------------------------------------------------------
	// RecordResult
	// -----------------------------------------------------------------------

	void NinjaDepsLog::RecordResult(Logger& logger, const ProcessHandle& handle)
	{
		const auto& trackedOutputs = handle.GetTrackedOutputs();
		const auto& trackedInputs  = handle.GetTrackedInputs();

		if (trackedOutputs.empty())
			return;

		// First tracked output is the primary output for both files.
		StringBuffer<512> firstOutput;
		{
			BinaryReader r(trackedOutputs.data(), 0, trackedOutputs.size());
			if (!r.GetLeft())
				return;
			r.ReadString(firstOutput);
		}
		if (!firstOutput.count)
			return;

		// ------------------------------------------------------------------
		// Timing (relative to build start)
		// ------------------------------------------------------------------
		u64 wallTime = handle.GetTotalWallTime();
		u64 nowTime  = GetTime();
		u64 endMs    = TimeToMs(nowTime > m_buildStart ? nowTime - m_buildStart : 0);
		u64 startMs  = endMs > TimeToMs(wallTime) ? endMs - TimeToMs(wallTime) : 0;

		// ------------------------------------------------------------------
		// Output file mtime
		// On all platforms, FileBasicInformation::lastWriteTime is in the same
		// format as Windows FILETIME (100ns intervals since Jan 1, 1601).
		// Ninja stores this value verbatim in both .ninja_deps and .ninja_log.
		// ------------------------------------------------------------------
		u64 mtime64 = 0;
		{
			FileBasicInformation fbi;
			if (GetFileBasicInformation(fbi, logger, firstOutput.data, /*errorOnFail=*/false))
				mtime64 = fbi.lastWriteTime;
		}

		// ------------------------------------------------------------------
		// Collect dep IDs (inputs) — no lock held while iterating.
		// ------------------------------------------------------------------
		Vector<u32> depIds;
		if (!trackedInputs.empty())
		{
			BinaryReader r(trackedInputs.data(), 0, trackedInputs.size());
			StringBuffer<512> depPath;
			depIds.reserve(128);
			while (r.GetLeft())
			{
				depPath.Clear();
				r.ReadString(depPath);
				if (!depPath.count)
					continue;
				depIds.push_back(GetOrAddPath(StringView(depPath.data, depPath.count)));
			}
		}

		// Primary output path ID (also added to the shared path table).
		u32 outId = GetOrAddPath(StringView(firstOutput.data, firstOutput.count));

		// ------------------------------------------------------------------
		// Deps record (ninja deps v4)
		//
		//   u32 record_size  = 4 * (3 + dep_count)  [out_id + mtime_lo + mtime_hi + dep_ids]
		//   u32 out_id
		//   u32 mtime_lo     (low  32 bits of 64-bit timestamp)
		//   u32 mtime_hi     (high 32 bits of 64-bit timestamp)
		//   u32 dep_id[dep_count]
		// ------------------------------------------------------------------
		u32 depCount   = u32(depIds.size());
		u32 recordSize = 4u * (3u + depCount);
		u32 totalBytes = 4u + recordSize;

		u32 mtimeLo = u32(mtime64 & 0xFFFFFFFFu);
		u32 mtimeHi = u32(mtime64 >> 32);

		{
			Vector<u8> rec(totalBytes);
			u8* p = rec.data();
			memcpy(p, &recordSize, 4); p += 4;
			memcpy(p, &outId,      4); p += 4;
			memcpy(p, &mtimeLo,    4); p += 4;
			memcpy(p, &mtimeHi,    4); p += 4;
			if (depCount)
				memcpy(p, depIds.data(), 4u * depCount);

			SCOPED_WRITE_LOCK(m_depsLock, wl);
			u64 off = m_depsBuf.size();
			m_depsBuf.resize(off + totalBytes);
			memcpy(m_depsBuf.data() + off, rec.data(), totalBytes);
		}

		// ------------------------------------------------------------------
		// Log record (ninja log v5)
		//
		//   start_ms\tend_ms\tmtime\toutput_path\tcommand_hash_hex\n
		// ------------------------------------------------------------------
		{
			const ProcessStartInfo& si = handle.GetStartInfo();
			StringKey cmdHash = ToStringKey(si.arguments, TStrlen(si.arguments));

			StringBuffer<512> relOut;
			MakeRelative(relOut, StringView(firstOutput.data, firstOutput.count));

#if PLATFORM_WINDOWS
			char narrowOut[4096];
			int narrowOutLen = WideCharToMultiByte(CP_UTF8, 0, relOut.data, (int)relOut.count,
			                                       narrowOut, (int)(sizeof(narrowOut) - 1), nullptr, nullptr);
			if (narrowOutLen < 0) narrowOutLen = 0;
			narrowOut[narrowOutLen] = '\0';
			const char* outPathStr = narrowOut;
#else
			const char* outPathStr = relOut.data;
#endif

			char logLine[4096];
			int logLineLen = snprintf(logLine, sizeof(logLine),
				"%llu\t%llu\t%llu\t%s\t%llx\n",
				(unsigned long long)startMs,
				(unsigned long long)endMs,
				(unsigned long long)mtime64,
				outPathStr,
				(unsigned long long)cmdHash.a);

			if (logLineLen > 0 && logLineLen < (int)sizeof(logLine))
			{
				SCOPED_WRITE_LOCK(m_logLock, wl);
				u64 off = m_logBuf.size();
				m_logBuf.resize(off + u64(logLineLen));
				memcpy(m_logBuf.data() + off, logLine, u64(logLineLen));
			}
		}
	}

	// -----------------------------------------------------------------------
	// Save
	// -----------------------------------------------------------------------

	bool NinjaDepsLog::Save(Logger& logger, StringView ninjaDir)
	{
		StringBuffer<512> dirBuf;
		dirBuf.Append(ninjaDir).EnsureEndsWithSlash();

		StringBuffer<512> depsPathBuf(dirBuf);
		depsPathBuf.Append(TC(".ninja_deps"));

		StringBuffer<512> logPathBuf(dirBuf);
		logPathBuf.Append(TC(".ninja_log"));

		// ----- .ninja_deps -----
		{
			FileHandle fh = CreateFileW(depsPathBuf.data, GENERIC_WRITE, 0, CREATE_ALWAYS, DefaultAttributes());
			if (fh == InvalidFileHandle)
				return logger.Error(TC("NinjaDepsLog: Failed to create %s"), depsPathBuf.data);
			auto fg = MakeGuard([&]() { CloseFile(depsPathBuf.data, fh); });

			// Header: 12 ASCII bytes + u32 version
			static const char depsHeader[] = "# ninjadeps\n";
			constexpr u32 depsHeaderLen = u32(sizeof(depsHeader) - 1);
			const u32 depsVersion = 4u;

			if (!WriteFile(logger, depsPathBuf.data, fh, depsHeader, depsHeaderLen))
				return false;
			if (!WriteFile(logger, depsPathBuf.data, fh, &depsVersion, 4))
				return false;

			// All path records first — they are always written before the deps records
			// that reference them, so the file is valid even if read sequentially.
			if (!m_pathBuf.empty())
				if (!WriteFile(logger, depsPathBuf.data, fh, m_pathBuf.data(), m_pathBuf.size()))
					return false;

			// Then all deps records.
			if (!m_depsBuf.empty())
				if (!WriteFile(logger, depsPathBuf.data, fh, m_depsBuf.data(), m_depsBuf.size()))
					return false;
		}

		// ----- .ninja_log -----
		{
			FileHandle fh = CreateFileW(logPathBuf.data, GENERIC_WRITE, 0, CREATE_ALWAYS, DefaultAttributes());
			if (fh == InvalidFileHandle)
				return logger.Error(TC("NinjaDepsLog: Failed to create %s"), logPathBuf.data);
			auto fg = MakeGuard([&]() { CloseFile(logPathBuf.data, fh); });

			static const char logHeader[] = "# ninja log v5\n";
			constexpr u32 logHeaderLen = u32(sizeof(logHeader) - 1);

			if (!WriteFile(logger, logPathBuf.data, fh, logHeader, logHeaderLen))
				return false;
			if (!m_logBuf.empty())
				if (!WriteFile(logger, logPathBuf.data, fh, m_logBuf.data(), m_logBuf.size()))
					return false;
		}

		logger.Detail(TC("Wrote %s (%u paths) and %s"),
			depsPathBuf.data, m_nextPathId, logPathBuf.data);

		return true;
	}
}
