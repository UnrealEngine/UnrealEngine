// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaStringBuffer.h"

namespace uba
{

	class ApplicationRules
	{
	public:
		// This means that process can run entirely without console. (win32 flag DETACHED_PROCESS)
		// Uba stub out console interaction. This is an optimization that is entirely optional
		virtual bool AllowDetach() const
		{
			return false;
		}

		// Some kernel functions are not detoured and can't handle detoured handles (pipe system for example)
		// This function can be used to prevent uba from detouring handles. Defaults to not detour pipes
		virtual bool CanDetour(const tchar* file) const
		{
			if constexpr (IsWindows)
			{
				if (file[0] == '\\' && file[1] == '\\') // This might be too aggressive but will cover pipes etc.. might need revisit
					return false;
			}
			else
			{

			}
			return true;
		}

		// Throw-away means that the file is temporary and will not be used after process exists. (By default these are kept in memory and never touch disk)
		virtual bool IsThrowAway(const StringView& fileName, bool isRunningRemote) const
		{
			return false;
		}

		// Keep file in memory
		// If this returns true it means that file will be kept in memory and never touch disk.
		virtual bool KeepInMemory(const StringView& fileName, const tchar* systemTemp, bool isRunningRemote, bool isWrite) const
		{
			return IsThrowAway(fileName, isRunningRemote);
		}

		// For files that are kept in memory but shared between process (temporary files where one process write and another read)
		// This only works if file is never read outside of the same process hierarchy
		virtual bool NeedsSharedMemory(const tchar* file) const
		{
			return false;
		}

		// Max file size if using memory files.
		virtual u64 FileTypeMaxSize(const StringView& file, bool isSystemOrTempFile) const
		{
			return 8ull * 1024 * 1024 * 1024;
		}

		// Outputfile means that it is kept in memory and then sent back to session process which can decide to write it to disk or send it over network
		virtual bool IsOutputFile(const StringView& fileName) const
		{
			return false;
		}

		// If returns false this means that all GetFileAttribute etc will return file-not-found on this file
		virtual bool CanExist(const tchar* file) const
		{
			return true;
		}

		// Return true if the file is only read by this process or very rarely read more than once
		// This is an optimization to not store the file in the mapping table since it will not be read again and would just take up space
		virtual bool IsRarelyRead(const StringView& file) const
		{
			return false;
		}

		// Return true if the file is never/rarely read after it was written.
		// This is an optimization where the written file is not kept in file mappings after written
		virtual bool IsRarelyReadAfterWritten(const StringView& fileName) const
		{
			return false;
		}

		virtual bool AllowStorageProxy(const StringView& file) const
		{
			return !IsRarelyRead(file);
		}

		// Enable vectored exception handler. This can't be enabled for all processes because some of them actually allow
		// access violations etc and then catch them.
		virtual bool EnableVectoredExceptionHandler() const
		{
			return false;
		}

		// Process is allowed to detour crt allocator and use mimalloc
		virtual bool AllowMiMalloc() const
		{
			return true;// !IsRunningWine();
		}

		// Can be used to disallow libraries we don't want loaded
		virtual bool AllowLoadLibrary(const tchar* libraryName) const
		{
			if (Contains(libraryName, TC("nvinject.dll")))
				return false;
			return true;
		}

		// Silently suppress log lines.
		// Use this to prevent log lines from be marshalled over from detoured process to session and 
		virtual bool SuppressLogLine(const tchar* logLine, u32 logLineLen) const
		{
			return false;
		}

		// Return true if exit code is a success for this application
		virtual bool IsExitCodeSuccess(u32 exitCode) const
		{
			return true;
		}

		// Attempt to work around bugs in pvs studio producing malformed lib paths
		virtual void RepairMalformedLibPath(const tchar* path) const
		{
			// Do nothing
		}

		// Is used by uba scheduler to decide if application can be cached. (This is not used by UBT)
		virtual bool IsCacheable() const
		{
			return false;
		}

		// Return true if we want an output file to be stored compressed in destination.
		// (Used to store .obj files compressed on disk)
		virtual bool StoreFileCompressed(const StringView& fileName) const
		{
			return false;
		}

		// Return true to check if we need to decompress files when loading them (used in conjunction with StoreFileCompressed)
		virtual bool ShouldDecompressFiles(const StringView& fileName) const
		{
			return false;
		}

		// Return false if we for example know file sent from client is already compressed (no need to compress again)
		virtual bool SendFileCompressedFromClient(const StringView& fileName) const
		{
			return true;
		}

		// Return true if uba should attempt to extract symbols from produced file
		// (Used when compiling and extracing symbols from obj files)
		virtual bool ShouldExtractSymbols(const StringView& fileName) const
		{
			return false;
		}

		// Preload if libraries. This is used to prevent deadlocks in combination with mimalloc also loading modules
		virtual const tchar* const* LibrariesToPreload() const // Array should be null terminated
		{
			return nullptr;
		}

		// Full virtualization means that workingdir, exedir etc are virtualized.
		virtual bool IsFullVirtualization() const
		{
			return false;
		}

		// Returns true if produced file should be devirtualized (paths are turned into local paths)
		virtual bool ShouldDevirtualizeFile(const StringView& fileName, bool& outEscapeSpaces) const
		{
			return false;
		}

		u32 index = ~0u;
	};


	struct RulesRec { u32 hash; ApplicationRules* rules; };

	const RulesRec* GetApplicationRules();
	u32 GetApplicationHash(const StringView& str);
}
