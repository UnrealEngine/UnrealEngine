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
		if (!CreateTestFile(fooFile, logger, testRootDir, TCV("foo.txt"), TCV("")))
			return false;
		if (!holder.RegisterNewFile(fooFile.data))
			return false;



		StringBuffer<> barFile;
		if (!CreateTestFile(barFile, logger, testRootDir, TCV("bar.txt"), TCV("")))
			return false;
		if (!holder.RegisterNewFile(barFile.data))
			return false;


		return true;
	}
}
