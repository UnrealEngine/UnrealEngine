// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaLogger.h"
#include "UbaFileMappingBuffer.h"
#include "UbaSharedMemoryAllocator.h"
#include "UbaTest.h"

namespace uba
{
	bool TestFileMappingBuffer(LoggerWithWriter& logger, const StringBufferBase& rootDir)
	{
		TrackSystemUsage tsu(logger);
		SharedMemoryAllocator allocator(logger);
		allocator.Init(64ull*1024*1024);
		FileMappingBuffer mappingBuffer(logger, allocator);

		mappingBuffer.Init(TC("Temp"), 4ull*1024*1024, 1024*1024);

		for (u32 i = 0; i != 65; ++i)
		{
			MappedView view = mappingBuffer.AllocAndMapView(1024, 1, TC("Foo"));

			u64 v = i + 1337;
			*(u64*)view.memory = v;
			u64 value = *(u64*)view.memory;
			if (value != v)
				return false;
			mappingBuffer.UnmapView(view, TC("Foo"));

			view = mappingBuffer.MapView(view.handle, view.offset, 1024, TC("Foo"));
			value = *(u64*)view.memory;
			if (value != v)
				return false;
			mappingBuffer.UnmapView(view, TC("Foo"));
		}

		{
			// Allow shrink
			MappedView view1 = mappingBuffer.AllocAndMapView(1024, 1, TC("Foo"));
			MappedView view2 = mappingBuffer.AllocAndMapView(1024, 1, TC("Foo"));
			mappingBuffer.UnmapView(view1, TC("Foo"), 1024);
			mappingBuffer.UnmapView(view2, TC("Foo"), 512);
		}

		{
			// Independent
			MappedView view = mappingBuffer.AllocAndMapView(1024, 1, TC("Foo"), true);
			*(u64*)view.memory = 1337;
			u64 value = *(u64*)view.memory;
			if (value != 1337)
				return false;
			mappingBuffer.UnmapView(view, TC("Foo"), 1024);
			view = mappingBuffer.MapView(view.handle, view.offset, 1024, TC("Foo"));
			value = *(u64*)view.memory;
			if (value != 1337)
				return false;
			mappingBuffer.UnmapView(view, TC("Foo"), 1024);
		}
		return true;
	}
}
