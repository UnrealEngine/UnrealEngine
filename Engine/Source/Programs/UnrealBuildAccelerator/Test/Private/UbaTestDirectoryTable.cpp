// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaDirectoryTableHolder.h"
#include "UbaTest.h"

namespace uba
{
	bool TestDirectoryTable(LoggerWithWriter& logger, const StringBufferBase& testRootDir)
	{
		DirectoryTableHolder holder(logger.m_writer, TC(""), false);
		//holder.SetTreatTempDirAsEmpty();

		if (!holder.RefreshDirectory(testRootDir.data, true))
			return false;

		MemoryBlock dirMem(TC("Mem"));
		DirectoryTable dir(dirMem);
		dir.Init(holder.GetDirectoryTableMemory(), 0, holder.GetDirectoryTableSize(nullptr).main);
		
		if (dir.EntryExists(testRootDir, false) != DirectoryTable::Exists_Yes)
			return false;
		if (dir.EntryExists(testRootDir, true) != DirectoryTable::Exists_Yes)
			return false;

		StringBuffer<> fooFile;
		if (!CreateTestFile(fooFile, logger, testRootDir, TCV("foo.txt"), TCV("foo")))
			return false;
		if (!holder.RegisterNewFile(fooFile.data))
			return false;

		if (dir.EntryExists(fooFile, true) != DirectoryTable::Exists_No)
			return false;
		dir.ParseDirectoryTable(holder.GetDirectoryTableSize(nullptr));
		if (dir.EntryExists(fooFile, true) != DirectoryTable::Exists_Yes)
			return false;


		DirectoryTableOverlay overlay;
		holder.CreateOverlay(overlay);

		dir.InitOverlay(overlay.memory, overlay.size);

		StringBuffer<> barFile;
		if (!CreateTestFile(barFile, logger, testRootDir, TCV("bar.txt"), TCV("bar")))
			return false;

		holder.PopulateOverlayFile(overlay, barFile, [](FileInformation& out, StringKey) { out.size = 6; out.attributes = DefaultAttributes(); return true; });

		if (dir.EntryExists(barFile, true) != DirectoryTable::Exists_No)
			return false;
		dir.ParseDirectoryTable(holder.GetDirectoryTableSize(&overlay));
		if (dir.EntryExists(barFile, true) != DirectoryTable::Exists_Yes)
			return false;

		StringBuffer<> mehFile;
		if (!CreateTestFile(mehFile, logger, testRootDir, TCV("meh.txt"), TCV("meh")))
			return false;
		if (!holder.RegisterNewFile(mehFile.data))
			return false;

		if (dir.EntryExists(mehFile, true) != DirectoryTable::Exists_No)
			return false;
		dir.ParseDirectoryTable(holder.GetDirectoryTableSize(&overlay));
		if (dir.EntryExists(mehFile, true) != DirectoryTable::Exists_Yes)
			return false;

#if PLATFORM_WINDOWS
		u32 counter = 0;
		StringBuffer<> testRootDirLower(StringView(testRootDir.data, testRootDir.count - 1));
		testRootDirLower.MakeLower();
		bool success = true;
		dir.TraverseFilesRecursiveNoLock(testRootDirLower, [&](const DirectoryTable::EntryInformation& info, StringView fileName, DirTableOffset fileOffset)
			{
				++counter;
				success = success && info.size == 6;
				success = success && info.attributes != 0;
				success = success && fileName.GetFileName().count == 7;
			});
		if (!success)
			return false;
		if (counter != 3)
			return false;
#endif


		return true;
	}
}
