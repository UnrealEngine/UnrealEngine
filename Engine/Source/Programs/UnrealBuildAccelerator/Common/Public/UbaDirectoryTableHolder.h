// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaDirectoryTable.h"
#include "UbaFile.h"
#include "UbaSharedMemoryView.h"

namespace uba
{
	class Logger;

	////////////////////////////////////////////////////////////////////////////////////////////////////

	struct DirectoryTableOverlay
	{
		ReaderWriterLock lock;
		SharedMemoryHandle handle;
		u32 size = 0;
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////

	class DirectoryTableHolder
	{
	public:
		DirectoryTableHolder(LogWriter& logWriter, const tchar* logPrefix = TC(""), bool runningRemote = false);
		virtual ~DirectoryTableHolder();
		void SetTreatTempDirAsEmpty(); // We never want to populate files in Temp

		bool RefreshDirectory(const tchar* dirName, bool forceRegister = false); // Tell uba a directory on disk has been changed by some other system while session is running
		bool RegisterNewFile(const tchar* filePath); // Tell uba a new file on disk has been added by some other system while session is running
		void RegisterDeleteFile(const tchar* filePath); // Tell uba a file on disk has been deleted by some other system while session is running
		bool RegisterNewDirectory(const tchar* directoryPath); // Tell uba a directory on disk has been added by some other system while session is running

		const u8* GetDirectoryTableMemory();
		DirTableSize GetDirectoryTableSize(DirectoryTableOverlay* overlay);


		MutableLogger m_logger;

	protected:

		bool RegisterCreateFileForWrite(StringKey fileNameKey, StringView fileName, bool registerRealFile, u64 fileSize = 0, u64 lastWriteTime = 0, bool invalidateStorage = true);
		DirTableSize RegisterDeleteFile(StringKey fileNameKey, const StringView& fileName, DirectoryTableOverlay* overlay);

		u32 WriteDirectoryEntries(const StringKey& dirKey, StringView dirPath, u32* outTableOffset = nullptr);
		void WriteDirectoryEntriesRecursive(const StringKey& dirKey, StringView dirPath, u32& outTableOffset);
		bool WriteDirectoryEntriesInternal(DirectoryTable::Directory& dir, const StringKey& dirKey, StringView dirPath, bool isRefresh, u32& outTableOffset);
		void EnsureDirectoryTableMemory(u64 neededSize);

		virtual void FileEntryAdded(StringKey fileNameKey, u64 lastWritten, u64 size);
		virtual bool ShouldWriteToDisk(StringView fileName);
		virtual void InvalidateCachedFileInfo(const StringKey& fileNameKey);

		bool m_runningRemote;

		Atomic<u64> m_fileIndexCounter = 8000000000;
		MemoryBlock m_directoryTableMemory;
		FileMappingHandle m_directoryTableHandle;
		u8* m_directoryTableMem;
		u64 m_directoryTableMemCommitted = 0;
		DirectoryTable m_directoryTable;
		StringKey m_directoryForcedEmpty;
		VolumeCache m_volumeCache;
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////

	bool GetDirKey(StringKey& outDirKey, StringBufferBase& outDirName, const tchar*& outLastSlash, const StringView& fileName);
	StringKey GetKeyAndFixedName(StringBuffer<>& outFixedFilePath, StringKeyHasher& outHasher, const tchar* filePath, StringKey* outDirKey = nullptr, const tchar** outBaseFileName = nullptr);
	StringKey GetKeyAndFixedName(StringBuffer<>& outFixedFilePath, const tchar* filePath, StringKey* outDirKey = nullptr, const tchar** outBaseFileName = nullptr);

	////////////////////////////////////////////////////////////////////////////////////////////////////
}
