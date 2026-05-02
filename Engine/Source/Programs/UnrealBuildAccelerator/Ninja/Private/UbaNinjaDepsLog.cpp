// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaNinjaDepsLog.h"
#include "UbaBinaryReaderWriter.h"
#include "UbaFile.h"
#include "UbaFileAccessor.h"
#include "UbaHash.h"
#include "UbaLogger.h"
#include "UbaMap.h"
#include "UbaPathUtils.h"
#include "UbaProcessHandle.h"
#include "UbaProcessStartInfo.h"
#include "UbaTimer.h"

namespace uba
{
	// High bit of the leading u32: SET = deps record, CLEAR = path record.
	// Must match stock ninja's deps_log.cc.
	static constexpr u32 kDepsMask = 0x80000000u;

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

		// Load prior run so Save merges old + new; otherwise up-to-date edges
		// (which never call RecordResult) vanish from the log on next run.
		LoggerWithWriter quiet(g_nullLogWriter, TC(""));

		// .ninja_log: text. Preserve everything after the header verbatim.
		{
			StringBuffer<512> logPath;
			logPath.Append(m_workingDir.c_str()).Append(TC(".ninja_log"));
			FileAccessor fa(quiet, logPath.data);
			if (fa.OpenMemoryRead(0, /*errorOnFail=*/false))
			{
				static const char header[] = "# ninja log v5\n";
				constexpr u64 headerLen = sizeof(header) - 1;
				if (fa.GetSize() >= headerLen && memcmp(fa.GetData(), header, headerLen) == 0)
				{
					const u8* p    = (const u8*)fa.GetData() + headerLen;
					const u8* pEnd = (const u8*)fa.GetData() + fa.GetSize();
					// Skip stray leading null bytes from legacy off-by-one headers.
					while (p < pEnd && *p == 0) ++p;
					u64 tail = u64(pEnd - p);
					if (tail > 0)
					{
						m_logBuf.resize(tail);
						memcpy(m_logBuf.data(), p, tail);
					}
				}
			}
		}

		// .ninja_deps: binary v4. Parse path records to rebuild m_pathIds +
		// m_nextPathId; copy raw bytes into m_pathBuf / m_depsBuf for Save().
		{
			StringBuffer<512> depsPath;
			depsPath.Append(m_workingDir.c_str()).Append(TC(".ninja_deps"));
			FileAccessor fa(quiet, depsPath.data);
			if (!fa.OpenMemoryRead(0, /*errorOnFail=*/false))
				return;

			static const char header[] = "# ninjadeps\n";
			constexpr u64 headerLen = sizeof(header) - 1;
			if (fa.GetSize() < headerLen + 4 || memcmp(fa.GetData(), header, headerLen) != 0)
				return;
			u32 version;
			memcpy(&version, (const u8*)fa.GetData() + headerLen, 4);
			if (version != 4)
				return;

			const u8* p   = (const u8*)fa.GetData() + headerLen + 4;
			const u8* end = (const u8*)fa.GetData() + fa.GetSize();

			while (p + 4 <= end)
			{
				u32 sizeWithFlag;
				memcpy(&sizeWithFlag, p, 4);
				bool isDeps = (sizeWithFlag & kDepsMask) != 0;
				u32 recordSize = sizeWithFlag & ~kDepsMask;
				if (p + 4 + recordSize > end)
					break; // truncated tail

				if (!isDeps)
				{
					if (recordSize < 4) break;
					u32 paddedLen = recordSize - 4;
					u32 pathLen = paddedLen;
					while (pathLen > 0 && p[4 + pathLen - 1] == 0)
						--pathLen;

					// Disk format is UTF-8; widen to tchar for the map key so GetOrAddPath hits.
					#if PLATFORM_WINDOWS
					tchar wide[4096];
					int wLen = MultiByteToWideChar(CP_UTF8, 0, (const char*)p + 4, (int)pathLen,
						wide, (int)(sizeof_array(wide) - 1));
					if (wLen < 0) wLen = 0;
					TString key(wide, u32(wLen));
					#else
					TString key((const tchar*)(p + 4), pathLen);
					#endif
					u32 checksum;
					memcpy(&checksum, p + 4 + paddedLen, 4);
					u32 pathId = ~checksum;
					m_pathIds.emplace(std::move(key), pathId);
					if (pathId + 1 > m_nextPathId)
						m_nextPathId = pathId + 1;

					u64 before = m_pathBuf.size();
					m_pathBuf.resize(before + 4 + recordSize);
					memcpy(m_pathBuf.data() + before, p, 4 + recordSize);
				}
				else
				{
					u64 before = m_depsBuf.size();
					m_depsBuf.resize(before + 4 + recordSize);
					memcpy(m_depsBuf.data() + before, p, 4 + recordSize);
				}
				p += 4 + recordSize;
			}
		}
	}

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
		{
			SCOPED_READ_LOCK(m_pathLock, rl);
			auto it = m_pathIds.find(TString(absPath.data, absPath.count));
			if (it != m_pathIds.end())
				return it->second;
		}

		SCOPED_WRITE_LOCK(m_pathLock, wl);

		TString key(absPath.data, absPath.count);
		auto it = m_pathIds.find(key);
		if (it != m_pathIds.end())
			return it->second;

		u32 id = m_nextPathId++;

		// Build the path record into m_pathBuf BEFORE publishing to m_pathIds —
		// any reader that observes the id is guaranteed to see the record.
		//
		// Path record (ninja deps v4):
		//   u32  padded_len + 4    (high bit CLEAR)
		//   u8   path[padded_len]  (null-padded to 4-byte boundary)
		//   u32  ~id               (checksum)

		StringBuffer<512> relBuf;
		MakeRelative(relBuf, absPath);

		// Ninja deps/log paths are narrow UTF-8 on all platforms.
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

		u32 paddedLen  = (pathLen + 3u) & ~3u;
		u32 recordSize = paddedLen + 4u;  // padded path + checksum

		u64 offset = m_pathBuf.size();
		m_pathBuf.resize(offset + 4u + paddedLen + 4u, u8(0));
		u8* p = m_pathBuf.data() + offset;

		u32 sizeWithFlag = recordSize;
		memcpy(p, &sizeWithFlag, 4);  p += 4;

		if (pathLen) memcpy(p, pathStr, pathLen);
		p += paddedLen;

		u32 checksum = ~id;
		memcpy(p, &checksum, 4);

		m_pathIds.emplace(std::move(key), id);
		return id;
	}

	// Returns wall-clock time in the same units as stored file mtime:
	// Windows FILETIME (100ns since 1601) / POSIX 100ns since 1970.
	static u64 NowAsFileMtime()
	{
#if PLATFORM_WINDOWS
		FILETIME ft;
		GetSystemTimeAsFileTime(&ft);
		return (u64(ft.dwHighDateTime) << 32) | u64(ft.dwLowDateTime);
#else
		timespec ts;
		clock_gettime(CLOCK_REALTIME, &ts);
		return u64(ts.tv_sec) * 10'000'000ull + u64(ts.tv_nsec / 100);
#endif
	}

	void NinjaDepsLog::RecordResult(Logger& logger, const ProcessHandle& handle,
		const tchar* primaryOutputAbsPath, bool restat, u64 cmdHashOverride)
	{
		const auto& trackedOutputs = handle.GetTrackedOutputs();
		const auto& trackedInputs  = handle.GetTrackedInputs();

		// Prefer the caller-provided primary output; fall back to trackedOutputs[0].
		StringBuffer<512> firstOutput;
		if (primaryOutputAbsPath && *primaryOutputAbsPath)
		{
			firstOutput.Append(primaryOutputAbsPath);
		}
		else
		{
			if (trackedOutputs.empty())
				return;
			BinaryReader r(trackedOutputs.data(), 0, trackedOutputs.size());
			if (!r.GetLeft())
				return;
			r.ReadString(firstOutput);
		}
		if (!firstOutput.count)
			return;

		u64 wallTime = handle.GetTotalWallTime();
		u64 nowTime  = GetTime();
		u64 endMs    = TimeToMs(nowTime > m_buildStart ? nowTime - m_buildStart : 0);
		u64 startMs  = endMs > TimeToMs(wallTime) ? endMs - TimeToMs(wallTime) : 0;

		// Recorded mtime: stat the output (matches ninja). For restat edges,
		// record "now" — the command may not have rewritten the output, so
		// stat'd mtime would falsely register older than inputs.
		u64 mtime64 = 0;
		if (restat)
		{
			mtime64 = NowAsFileMtime();
		}
		else
		{
			FileBasicInformation fbi;
			if (GetFileBasicInformation(fbi, logger, firstOutput.data, /*errorOnFail=*/false))
				mtime64 = fbi.lastWriteTime;
		}

		// Collect dep IDs (inputs). Filter out reads of the edge's own outputs
		// (e.g. linker reading its own .pdb) so mtime checks don't loop forever.
		Set<TString> outputSet;
		if (!trackedOutputs.empty())
		{
			BinaryReader r(trackedOutputs.data(), 0, trackedOutputs.size());
			StringBuffer<512> outPath;
			while (r.GetLeft())
			{
				outPath.Clear();
				r.ReadString(outPath);
				if (outPath.count)
					outputSet.emplace(outPath.data, outPath.count);
			}
		}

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
				if (outputSet.find(TString(depPath.data, depPath.count)) != outputSet.end())
					continue;
				// Skip __pycache__ entries: transient .pyc artifacts that change every
				// Python run; vanilla ninja's depfile pipeline never lists them via -MD/-MF.
				bool isPycache = false;
				for (u32 i = 0; i + 11 <= depPath.count; ++i)
				{
					// Require sep (or string boundary) on both sides of "__pycache__".
					if (memcmp(depPath.data + i, TC("__pycache__"), 11 * sizeof(tchar)) == 0)
					{
						bool leftOk  = (i == 0) || depPath.data[i - 1] == TC('/') || depPath.data[i - 1] == TC('\\');
						bool rightOk = (i + 11 == depPath.count) || depPath.data[i + 11] == TC('/') || depPath.data[i + 11] == TC('\\');
						if (leftOk && rightOk) { isPycache = true; break; }
					}
				}
				if (isPycache)
					continue;
				depIds.push_back(GetOrAddPath(StringView(depPath.data, depPath.count)));
			}
		}

		u32 outId = GetOrAddPath(StringView(firstOutput.data, firstOutput.count));

		// Deps record (ninja deps v4):
		//   u32 record_size = 4*(3+dep_count)  | u32 out_id
		//   u32 mtime_lo    | u32 mtime_hi     | u32 dep_id[dep_count]
		u32 depCount   = u32(depIds.size());
		u32 recordSize = 4u * (3u + depCount);
		u32 totalBytes = 4u + recordSize;

		u32 mtimeLo = u32(mtime64 & 0xFFFFFFFFu);
		u32 mtimeHi = u32(mtime64 >> 32);

		{
			Vector<u8> rec(totalBytes);
			u8* p = rec.data();
			u32 sizeWithFlag = recordSize | kDepsMask;
			memcpy(p, &sizeWithFlag, 4); p += 4;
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

		// Log record (ninja log v5): start_ms\tend_ms\tmtime\toutput_path\tcmd_hash_hex\n
		{
			const ProcessStartInfo& si = handle.GetStartInfo();
			// Caller-supplied pre-Expand hash takes precedence; otherwise hash
			// post-Expand arguments (identity for non-shell-wrapped callers).
			u64 cmdHashVal = cmdHashOverride;
			if (!cmdHashVal)
			{
				StringKey k = ToStringKeyNoCheck(si.arguments, TStrlen(si.arguments));
				cmdHashVal = k.a;
			}
			struct { u64 a; } cmdHash { cmdHashVal };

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

	bool NinjaDepsLog::Save(Logger& logger, StringView ninjaDir)
	{
		StringBuffer<512> dirBuf;
		dirBuf.Append(ninjaDir).EnsureEndsWithSlash();

		StringBuffer<512> depsPathBuf(dirBuf);
		depsPathBuf.Append(TC(".ninja_deps"));

		StringBuffer<512> logPathBuf(dirBuf);
		logPathBuf.Append(TC(".ninja_log"));

		{
			FileHandle fh = CreateFileW(depsPathBuf.data, GENERIC_WRITE, 0, CREATE_ALWAYS, DefaultAttributes());
			if (fh == InvalidFileHandle)
				return logger.Error(TC("NinjaDepsLog: Failed to create %s"), depsPathBuf.data);
			auto fg = MakeGuard([&]() { CloseFile(depsPathBuf.data, fh); });

			static const char depsHeader[] = "# ninjadeps\n";
			constexpr u32 depsHeaderLen = u32(sizeof(depsHeader) - 1);
			const u32 depsVersion = 4u;

			if (!WriteFile(logger, depsPathBuf.data, fh, depsHeader, depsHeaderLen))
				return false;
			if (!WriteFile(logger, depsPathBuf.data, fh, &depsVersion, 4))
				return false;

			// Path records first — deps records reference path ids so order matters.
			if (!m_pathBuf.empty())
				if (!WriteFile(logger, depsPathBuf.data, fh, m_pathBuf.data(), m_pathBuf.size()))
					return false;

			if (!m_depsBuf.empty())
				if (!WriteFile(logger, depsPathBuf.data, fh, m_depsBuf.data(), m_depsBuf.size()))
					return false;
		}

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

	// NinjaLogIndex — reader for .ninja_log (v5) and .ninja_deps (v4)

	namespace
	{
		// Char relative path → absolute-path StringKey (lowercase on Windows).
		// absScratch returns the absolute tchar path for the caller.
		StringKey RelativePathToAbsKey(const char* data, u32 len, StringView workingDir,
			StringBufferBase& tcharScratch, StringBufferBase& absScratch)
		{
			tcharScratch.count = 0;
			if (len > tcharScratch.capacity - 1)
				len = u32(tcharScratch.capacity - 1);
			tcharScratch.count = len;
			for (u32 i = 0; i < len; ++i)
			{
				char c = data[i];
				tcharScratch.data[i] = (tchar)(u8)((c == '\\' || c == '/') ? PathSeparator : c);
			}
			tcharScratch.data[tcharScratch.count] = 0;

			FixPath(absScratch.Clear(), StringView(tcharScratch.data, tcharScratch.count), workingDir);
			return CaseInsensitiveFs
				? ToStringKeyLower(StringView(absScratch.data, absScratch.count))
				: ToStringKeyNoCheck(absScratch.data, absScratch.count);
		}

		UBA_NOINLINE bool LoadLogFileImpl(Logger& logger, const char* fileData, u64 fileSize,
			const tchar* fileName, StringView workingDir, NinjaLogIndex& idx)
		{
			static const char header[] = "# ninja log v5\n";
			constexpr u64 headerLen = sizeof(header) - 1;
			if (fileSize < headerLen || memcmp(fileData, header, headerLen) != 0)
				return logger.Error(TC("%s: unexpected header (not a ninja log v5)"), fileName);

			StringBuffer<512> tcharScratch, absScratch;
			const char* p   = fileData + headerLen;
			const char* end = fileData + fileSize;

			// Each record: start_ms\tend_ms\tmtime\toutput_path\tcommand_hash_hex\n
			while (p < end)
			{
				const char* lineEnd = (const char*)memchr(p, '\n', u64(end - p));
				if (!lineEnd)
					lineEnd = end;

				const char* cursor = p;
				const char* tabs[5] = {};
				u32 tabCount = 0;
				while (cursor < lineEnd && tabCount < 5)
				{
					const char* t = (const char*)memchr(cursor, '\t', u64(lineEnd - cursor));
					if (!t)
						break;
					tabs[tabCount++] = t;
					cursor = t + 1;
				}
				if (tabCount == 4)
				{
					u64 mtime = strtoull(tabs[1] + 1, nullptr, 10);
					const char* pathStart = tabs[2] + 1;
					u32 pathLen = u32(tabs[3] - pathStart);
					const char* hashStart = tabs[3] + 1;
					u32 hashLen = u32(lineEnd - hashStart);

					StringKey outKey = RelativePathToAbsKey(pathStart, pathLen, workingDir,
						tcharScratch, absScratch);

					u64 cmdHash = 0;
					for (u32 i = 0; i < hashLen; ++i)
					{
						char c = hashStart[i];
						u8 nibble;
						if      (c >= '0' && c <= '9') nibble = u8(c - '0');
						else if (c >= 'a' && c <= 'f') nibble = u8(c - 'a' + 10);
						else if (c >= 'A' && c <= 'F') nibble = u8(c - 'A' + 10);
						else break;
						cmdHash = (cmdHash << 4) | nibble;
					}

					// Last writer wins (ninja appends; tail entry is freshest).
					NinjaLogIndex::LogEntry& e = idx.logByOutputKey[outKey];
					e.outMtime = mtime;
					e.cmdHash  = cmdHash;
				}
				// Malformed lines silently skipped — matches ninja's tolerant reader.

				p = (lineEnd < end) ? lineEnd + 1 : end;
			}
			return true;
		}

		bool LoadDepsFileImpl(Logger& logger, const u8* fileData, u64 fileSize,
			const tchar* fileName, StringView workingDir, NinjaLogIndex& idx)
		{
			static const char header[] = "# ninjadeps\n";
			constexpr u64 headerLen = sizeof(header) - 1;
			if (fileSize < headerLen + 4 || memcmp(fileData, header, headerLen) != 0)
				return logger.Error(TC("%s: unexpected header (not a ninjadeps file)"), fileName);

			u32 version;
			memcpy(&version, fileData + headerLen, 4);
			if (version != 4)
				return logger.Error(TC("%s: unsupported deps version %u (expected 4)"), fileName, version);

			// Per-file local path id (record order) → abs-path StringKey + bytes
			// (latter for stat-pass parent registration).
			struct LocalPath
			{
				StringKey key;
				u32       offset; // into idx.flatDepPathBuf
				u32       len;
			};
			Vector<LocalPath> localPaths;

			// Pre-pass: walk record headers only to size the output Vectors exactly.
			// One bandwidth-bound sweep avoids ~7 doubling reallocs on chromium's 511 MB file.
			u64 pathRecordCount = 0;
			u64 pathByteSum     = 0;  // sum of padded path bytes
			u64 depsRecordCount = 0;
			u64 depCountSum     = 0;  // sum of depCount across all deps records
			{
				const u8* hp  = fileData + headerLen + 4;
				const u8* hpe = fileData + fileSize;
				while (hp + 4 <= hpe)
				{
					u32 sizeWithFlag;
					memcpy(&sizeWithFlag, hp, 4);
					bool isPath = (sizeWithFlag & kDepsMask) == 0;
					u32 recordSize = sizeWithFlag & ~kDepsMask;
					if (hp + 4 + recordSize > hpe)
						break; // truncated tail
					if (isPath)
					{
						++pathRecordCount;
						if (recordSize >= 4)
							pathByteSum += (recordSize - 4);  // exclude 4-byte checksum
					}
					else
					{
						++depsRecordCount;
						if (recordSize >= 12 && (recordSize & 3) == 0)
							depCountSum += (recordSize - 12) / 4;
					}
					hp += 4 + recordSize;
				}
			}

			localPaths.reserve(u32(pathRecordCount));
			idx.depsByOutputKey.reserve(u32(depsRecordCount));
			idx.flatDepKeys.reserve(u32(depCountSum));
			idx.flatDepPathOffset.reserve(u32(depCountSum));
			idx.flatDepPathLen.reserve(u32(depCountSum));
			// flatDepPathBuf holds tchar-widened abs paths; ~workingDir.count+relLen
			// tchars per entry (upper bound — FixPath may trim `./`).
			idx.flatDepPathBuf.reserve(pathByteSum + pathRecordCount * u64(workingDir.count));

			StringBuffer<512> tcharScratch, absScratch;
			const u8* p   = fileData + headerLen + 4;
			const u8* end = fileData + fileSize;

			while (p + 4 <= end)
			{
				u32 sizeWithFlag;
				memcpy(&sizeWithFlag, p, 4);
				p += 4;

				// kDepsMask high bit: SET = deps record, CLEAR = path record.
				bool isPath = (sizeWithFlag & kDepsMask) == 0;
				u32 recordSize = sizeWithFlag & ~kDepsMask;

				if (p + recordSize > end)
					return logger.Error(TC("%s: truncated record (size %u, %lld remaining)"),
						fileName, recordSize, s64(end - p));

				if (isPath)
				{
					if (recordSize < 4)
						return logger.Error(TC("%s: path record too short"), fileName);
					u32 paddedLen = recordSize - 4;

					u32 pathLen = paddedLen;
					while (pathLen > 0 && p[pathLen - 1] == 0)
						--pathLen;

					u32 checksum;
					memcpy(&checksum, p + paddedLen, 4);
					u32 expectedId = ~checksum;
					if (expectedId != localPaths.size())
					{
						return logger.Error(TC("%s: path record id mismatch (got %u, expected %u)"),
							fileName, expectedId, u32(localPaths.size()));
					}

					StringKey key = RelativePathToAbsKey((const char*)p, pathLen, workingDir,
						tcharScratch, absScratch);

					u32 bufOff = u32(idx.flatDepPathBuf.size());
					idx.flatDepPathBuf.resize(bufOff + absScratch.count);
					memcpy(idx.flatDepPathBuf.data() + bufOff, absScratch.data, absScratch.count * sizeof(tchar));

					LocalPath lp;
					lp.key    = key;
					lp.offset = bufOff;
					lp.len    = absScratch.count;
					localPaths.push_back(lp);
				}
				else
				{
					if (recordSize < 12 || (recordSize & 3) != 0)
						return logger.Error(TC("%s: malformed deps record (size %u)"), fileName, recordSize);

					u32 outLocalId;
					u32 mtimeLo;
					u32 mtimeHi;
					memcpy(&outLocalId, p +  0, 4);
					memcpy(&mtimeLo,    p +  4, 4);
					memcpy(&mtimeHi,    p +  8, 4);

					u32 depCount = (recordSize - 12) / 4;
					if (outLocalId >= localPaths.size())
						return logger.Error(TC("%s: deps record references unknown path id %u"),
							fileName, outLocalId);

					StringKey outKey = localPaths[outLocalId].key;
					u64 mtime = (u64(mtimeHi) << 32) | u64(mtimeLo);

					u32 depOffset = u32(idx.flatDepKeys.size());
					idx.flatDepKeys.resize(depOffset + depCount);
					idx.flatDepPathOffset.resize(depOffset + depCount);
					idx.flatDepPathLen.resize(depOffset + depCount);
					for (u32 i = 0; i < depCount; ++i)
					{
						u32 depLocalId;
						memcpy(&depLocalId, p + 12 + i * 4, 4);
						if (depLocalId >= localPaths.size())
							return logger.Error(TC("%s: deps record references unknown dep id %u"),
								fileName, depLocalId);
						const LocalPath& lp = localPaths[depLocalId];
						idx.flatDepKeys[depOffset + i]       = lp.key;
						idx.flatDepPathOffset[depOffset + i] = lp.offset;
						idx.flatDepPathLen[depOffset + i]    = lp.len;
					}

					NinjaLogIndex::DepsEntry& e = idx.depsByOutputKey[outKey];
					e.outMtime  = mtime;
					e.depOffset = depOffset;
					e.depCount  = depCount;
				}

				p += recordSize;
			}
			return true;
		}
	}

	bool NinjaLogIndex::Load(Logger& logger, StringView ninjaDir, StringView workingDir)
	{
		{
			StringBuffer<512> logPath(ninjaDir);
			logPath.EnsureEndsWithSlash().Append(TC(".ninja_log"));

			FileAccessor fa(logger, logPath.data);
			if (fa.OpenMemoryRead(0, /*errorOnFail=*/false))
			{
				// Exact line count via memchr to pre-size the map and avoid rehashing.
				u64 lineCount = 0;
				{
					const char* lp  = (const char*)fa.GetData();
					const char* lpe = lp + fa.GetSize();
					while (lp < lpe)
					{
						const char* nl = (const char*)memchr(lp, '\n', size_t(lpe - lp));
						if (!nl) break;
						++lineCount;
						lp = nl + 1;
					}
				}
				logByOutputKey.reserve(u32(lineCount));
				if (!LoadLogFileImpl(logger, (const char*)fa.GetData(), fa.GetSize(),
					logPath.data, workingDir, *this))
					return false;
			}
		}

		{
			StringBuffer<512> depsPath(ninjaDir);
			depsPath.EnsureEndsWithSlash().Append(TC(".ninja_deps"));

			FileAccessor fa(logger, depsPath.data);
			if (fa.OpenMemoryRead(0, /*errorOnFail=*/false))
			{
				if (!LoadDepsFileImpl(logger, fa.GetData(), fa.GetSize(),
					depsPath.data, workingDir, *this))
					return false;
			}
		}

		return true;
	}
}
