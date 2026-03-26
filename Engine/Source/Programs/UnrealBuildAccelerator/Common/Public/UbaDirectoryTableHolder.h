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
		FileMappingHandle handle;
		u8* memory = nullptr;
		u32 committed = 0;
		u32 size = 0;
		UnorderedMap<StringKey, u32> lookup;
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

		void CreateOverlay(DirectoryTableOverlay& overlay);
		void ResetOverlay(DirectoryTableOverlay& overlay, void* data, u64 dataSize);
		bool EnsureOverlayMemory(DirectoryTableOverlay& overlay, u64 neededSize);
		void DestroyOverlay(DirectoryTableOverlay& overlay);

		MutableLogger m_logger;

	//protected:

		bool PopulateOverlayFile(DirectoryTableOverlay& overlay, StringView fileName, const Function<bool(FileInformation& out, StringKey)>& getFileInformation);
		bool AddOverlayFile(DirectoryTableOverlay& overlay, StringView fileName);
		bool MoveOverlayFile(DirectoryTableOverlay& overlay, StringView from, StringView to);
		bool WriteOverlayEntry(DirectoryTableOverlay& overlay, StringView fileName, const FileInformation& fileInfo);
		bool WriteOverlayEntry(DirectoryTableOverlay& overlay, StringKey dirKey, StringView fileNameWithoutSlash, const FileInformation& fileInfo);

		bool RegisterCreateFileForWrite(StringKey fileNameKey, StringView fileName, DirectoryTableOverlay* overlay, u64 fileSize, u64 lastWriteTime, bool registerRealFile, bool invalidateStorage);
		bool RegisterDeleteFile(StringKey fileNameKey, StringView fileName, DirectoryTableOverlay* overlay);

		u32 WriteDirectoryEntries(const StringKey& dirKey, StringView dirPath, u32* outTableOffset = nullptr);
		void WriteDirectoryEntriesRecursive(const StringKey& dirKey, StringView dirPath, u32& outTableOffset);
		bool WriteDirectoryEntriesInternal(DirectoryTable::Directory& dir, const StringKey& dirKey, StringView dirPath, bool isRefresh, u32& outTableOffset);
		void EnsureDirectoryTableMemory(u64 neededSize);

		virtual void FileEntryAdded(StringKey fileNameKey, u64 lastWritten, u64 size);
		virtual bool ShouldWriteToDisk(StringView fileName);
		virtual void InvalidateCachedFileInfo(const StringKey& fileNameKey);

		bool m_runningRemote;

		Atomic<u64> m_fileIndexCounter = 8000000000; // Try not to collide with ntfs
		MemoryBlock m_directoryTableMemory;
		FileMappingHandle m_directoryTableHandle;
		u8* m_directoryTableMem;
		u64 m_directoryTableMemCommitted = 0;
		DirectoryTable m_directoryTable;
		StringKey m_directoryForcedEmpty;
		VolumeCache m_volumeCache;
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////

	bool GetDirKey(StringKey& outDirKey, StringBufferBase& outDirName, const tchar*& outLastSlash, StringView fileName);
	StringKey GetKeyAndFixedName(StringBuffer<>& outFixedFilePath, StringKeyHasher& outHasher, const tchar* filePath, StringKey* outDirKey = nullptr, const tchar** outBaseFileName = nullptr);
	StringKey GetKeyAndFixedName(StringBuffer<>& outFixedFilePath, const tchar* filePath, StringKey* outDirKey = nullptr, const tchar** outBaseFileName = nullptr);

	////////////////////////////////////////////////////////////////////////////////////////////////////
}
