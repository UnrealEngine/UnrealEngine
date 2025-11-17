// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaLogger.h"
#include "UbaBinaryReaderWriter.h"
#include "UbaSharedMemoryAllocator.h"
#include "UbaSharedMemoryView.h"

namespace uba
{
	bool TestSharedMemory(LoggerWithWriter& logger, const StringBufferBase& rootDir)
	{
		{
			SharedMemoryAllocator mem(logger);
			mem.Init(64ull * 1024 * 1024 * 1024);
			SharedMemoryAllocatorHandle handle = mem;

			SharedMemoryHandle viewHandle1 = mem.CreateHandle(logger, TC(""));
			SharedMemoryHandle viewHandle2 = mem.CreateHandle(logger, TC(""));

			SharedMemoryView view1;
			SharedMemoryView view2;

			view1.Init(handle, 1024 * 1024);
			view2.Init(handle, 1024 * 1024);

			for (u32 i = 0; i != 3; ++i)
			{
				{
					StackBinaryWriter<1024> writer;
					mem.ExtendMemory(writer, viewHandle1, 64 * 1024);
					BinaryReader reader(writer.GetData(), 0, writer.GetPosition());
					view1.AddRequestedMemory(handle, reader, SharedMemoryMapType_ReadWrite, 0, TC(""), 0xff);
				}
				{
					StackBinaryWriter<1024> writer;
					mem.ExtendMemory(writer, viewHandle2, 64 * 1024);
					BinaryReader reader(writer.GetData(), 0, writer.GetPosition());
					view2.AddRequestedMemory(handle, reader, SharedMemoryMapType_ReadWrite, 0, TC(""), 0xdd);
				}
			}

			u8* ptr = mem.MapView(viewHandle1, SharedMemoryMapType_ReadOnly);
			mem.UnmapView(viewHandle1, ptr);

			SharedMemoryView view3;
			mem.MapView(view3, viewHandle1, TC(""), SharedMemoryMapType_ReadOnly);

			mem.CloseHandle(logger, viewHandle2, TC(""));
			mem.CloseHandle(logger, viewHandle1, TC(""));


			SharedMemoryHandle viewHandle4 = mem.CreateHandle(logger, TC(""));
			SharedMemoryView view4;
			view4.Init(handle, 1024 * 1024);
			mem.ExtendMemory(view4, viewHandle4, 64 * 1024, TC(""), false, mem.GetReserved() / 2);
			mem.ExtendMemory(view4, viewHandle4, 64 * 1024, TC(""), false, mem.GetReserved() / 2 + view4.GetMappedSize());
		}

		{
			SharedMemoryAllocator mem(logger);
			mem.Init(1024 * 1024);

			SharedMemoryHandle viewHandle1 = mem.CreateHandle(logger, TC(""));
			SharedMemoryHandle viewHandle2 = mem.CreateHandle(logger, TC(""));

			StackBinaryWriter<1024> writer1;
			mem.ExtendMemory(writer1, viewHandle1, 64 * 1024);

			StackBinaryWriter<1024> writer2;
			mem.ExtendMemory(writer2, viewHandle2, (1024-64) * 1024);

			mem.CloseHandle(logger, viewHandle1, TC(""));
			mem.CloseHandle(logger, viewHandle2, TC(""));
		}
		return true;
	}
}
