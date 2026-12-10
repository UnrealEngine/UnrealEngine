// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaTest.h"
#include "UbaLogger.h"
#include "UbaBinaryReaderWriter.h"
#include "UbaFileMapping.h"
#include "UbaSharedMemoryAllocator.h"
#include "UbaSharedMemoryView.h"

UBA_DEFINE_TEST_GROUP(SharedMemory, 110)

namespace uba
{
	UBA_TEST(SharedMemory, Basic)
	{
		TrackSystemUsage tsu(logger);
		FileMappingBackend backend;

		{
			SharedMemoryAllocator mem(logger, backend);
			mem.Init(64ull * 1024 * 1024 * 1024);
			SharedMemoryAllocatorHandle handle = mem;

			SharedMemoryHandle viewHandle1 = mem.CreateHandle(logger, TC(""));
			SharedMemoryHandle viewHandle2 = mem.CreateHandle(logger, TC(""));

			SharedMemoryView view1(backend);
			SharedMemoryView view2(backend);

			view1.Init(handle, 1024 * 1024);
			view2.Init(handle, 1024 * 1024);

			for (u32 i = 0; i != 3; ++i)
			{
				{
					StackBinaryWriter<1024> writer;
					mem.ExtendMemory(writer, viewHandle1, PageSize);
					BinaryReader reader(writer.GetData(), 0, writer.GetPosition());
					view1.AddRequestedMemory(handle, reader, SharedMemoryMapType_ReadWrite, 0, TC(""), 0xff);
				}
				{
					StackBinaryWriter<1024> writer;
					mem.ExtendMemory(writer, viewHandle2, PageSize);
					BinaryReader reader(writer.GetData(), 0, writer.GetPosition());
					view2.AddRequestedMemory(handle, reader, SharedMemoryMapType_ReadWrite, 0, TC(""), 0xdd);
				}
			}

			u8* ptr = mem.MapView(viewHandle1, TC(""), SharedMemoryMapType_ReadOnly);
			mem.UnmapView(viewHandle1, ptr);

			SharedMemoryView view3(backend);
			mem.MapView(view3, viewHandle1, TC(""), SharedMemoryMapType_ReadOnly);

			mem.CloseHandle(logger, viewHandle2, TC(""));
			mem.CloseHandle(logger, viewHandle1, TC(""));


			SharedMemoryHandle viewHandle4 = mem.CreateHandle(logger, TC(""));
			SharedMemoryView view4(backend);
			view4.Init(handle, 1024 * 1024);
			mem.ExtendMemory(view4, viewHandle4, PageSize, TC(""), false);
			mem.ExtendMemory(view4, viewHandle4, PageSize, TC(""), false);
		}

		{
			SharedMemoryAllocator mem(logger, backend);
			mem.Init(1024 * 1024);
			SharedMemoryHandle viewHandle1 = mem.CreateHandle(logger, TC(""));
			SharedMemoryHandle viewHandle2 = mem.CreateHandle(logger, TC(""));

			StackBinaryWriter<1024> writer1;
			mem.ExtendMemory(writer1, viewHandle1, PageSize);

			StackBinaryWriter<1024> writer2;
			mem.ExtendMemory(writer2, viewHandle2, (1024-64) * 1024);

			mem.CloseHandle(logger, viewHandle1, TC(""));
			mem.CloseHandle(logger, viewHandle2, TC(""));
		}

		{
			SharedMemoryAllocator mem(logger, backend);
			mem.Init(1024 * 1024);
			SharedMemoryAllocatorHandle allocatorHandle = mem;
			SharedMemoryHandle memoryHandle = mem.CreateHandle(logger, TC("CoalescedGrowth"));

			{
				SharedMemoryView view(backend);
				CHECK_TRUE(view.Init(allocatorHandle, 2 * PageSize));
				for (u32 i = 0; i != 2; ++i)
				{
					StackBinaryWriter<128> writer;
					mem.ExtendMemory(writer, memoryHandle, PageSize, TC("CoalescedGrowth"), i != 0);
					BinaryReader reader(writer.GetData(), 0, writer.GetPosition());
					CHECK_TRUE(view.AddRequestedMemory(allocatorHandle, reader, SharedMemoryMapType_ReadWrite, 0, TC("CoalescedGrowth"), 0));
					if (i == 0)
						memset(view.GetMemory(), 0x7b, PageSize);
				}
				CHECK_TRUE(view.GetMappedSize() == 2 * PageSize);
				CHECK_TRUE(view.GetMemory()[0] == 0x7b && view.GetMemory()[PageSize - 1] == 0x7b);
				CHECK_TRUE(view.GetMemory()[PageSize] == 0 && view.GetMemory()[2 * PageSize - 1] == 0);
			}

			StackBinaryWriter<128> writer;
			mem.WriteViewSlices(writer, memoryHandle);
			BinaryReader reader(writer.GetData(), 0, writer.GetPosition());
			CHECK_TRUE(reader.ReadU32() == 1);
			reader.Read7BitEncoded();
			CHECK_TRUE(reader.Read7BitEncoded() == 2 * PageSize);

			mem.CloseHandle(logger, memoryHandle, TC("CoalescedGrowth"));
		}

		return true;
	}

	UBA_TEST(SharedMemory, ExhaustedCapacity)
	{
		TrackSystemUsage tsu(logger);
		FileMappingBackend backend;

		constexpr u64 MB = 1024 * 1024;
		constexpr u64 Block = 16 * MB; // Large enough to not be gathered from holes while there is address space left

		auto readSlices = [&](SharedMemoryAllocator& mem, SharedMemoryHandle handle, Vector<u64>& out)
			{
				StackBinaryWriter<256> writer;
				mem.WriteViewSlices(writer, handle);
				BinaryReader reader(writer.GetData(), 0, writer.GetPosition());
				out.resize(reader.ReadU32() * 2);
				for (u64& v : out)
					v = reader.Read7BitEncoded();
			};

		// A free block at the end of the address space only needs the difference committed
		{
			SharedMemoryAllocator mem(logger, backend);
			CHECK_TRUE(mem.Init(4 * Block, Block));
			SharedMemoryHandle handles[3];
			for (auto& h : handles)
			{
				h = mem.CreateHandle(logger, TC("Fill"));
				mem.ExtendMemory(h, Block, TC("Fill"), false);
			}
			mem.CloseHandle(logger, handles[2], TC("Fill"));

			SharedMemoryHandle large = mem.CreateHandle(logger, TC("Large"));
			mem.ExtendMemory(large, 2 * Block, TC("Large"), false);
			Vector<u64> slices;
			readSlices(mem, large, slices);
			CHECK_TRUE(slices.size() == 2 && slices[0] == 2 * Block && slices[1] == 2 * Block);

			mem.CloseHandle(logger, large, TC("Large"));
			mem.CloseHandle(logger, handles[1], TC("Fill"));
			mem.CloseHandle(logger, handles[0], TC("Fill"));
		}

		// A request that does not fit in the address space left is assembled from the rest of it plus free blocks
		{
			SharedMemoryAllocator mem(logger, backend);
			CHECK_TRUE(mem.Init(4 * Block, Block));
			SharedMemoryHandle handles[3];
			for (auto& h : handles)
			{
				h = mem.CreateHandle(logger, TC("Fill"));
				mem.ExtendMemory(h, Block, TC("Fill"), false);
			}
			mem.CloseHandle(logger, handles[0], TC("Fill"));

			SharedMemoryHandle large = mem.CreateHandle(logger, TC("Large"));
			mem.ExtendMemory(large, 2 * Block, TC("Large"), false);
			Vector<u64> slices;
			readSlices(mem, large, slices);
			CHECK_TRUE(slices.size() == 4);
			CHECK_TRUE(slices[0] == 3 * Block && slices[1] == Block);
			CHECK_TRUE(slices[2] == 0 && slices[3] == Block);

			// Address space is used up, so the next one comes from free blocks only
			mem.CloseHandle(logger, large, TC("Large"));
			SharedMemoryHandle large2 = mem.CreateHandle(logger, TC("Large2"));
			mem.ExtendMemory(large2, 2 * Block, TC("Large2"), false);
			readSlices(mem, large2, slices);
			CHECK_TRUE(slices.size() == 4);
			CHECK_TRUE(slices[0] == 3 * Block && slices[1] == Block);
			CHECK_TRUE(slices[2] == 0 && slices[3] == Block);

			mem.CloseHandle(logger, large2, TC("Large2"));
			mem.CloseHandle(logger, handles[2], TC("Fill"));
			mem.CloseHandle(logger, handles[1], TC("Fill"));
		}

		// An extend that can't be satisfied fails without changing the handle, and works once memory is freed
		{
			SharedMemoryAllocator mem(logger, backend);
			CHECK_TRUE(mem.Init(4 * Block, Block));
			SharedMemoryHandle handles[4];
			for (auto& h : handles)
			{
				h = mem.CreateHandle(logger, TC("Fill"));
				mem.ExtendMemory(h, Block, TC("Fill"), false);
			}
			mem.CloseHandle(logger, handles[1], TC("Fill"));

			Vector<u64> slices;
			{
				// Takes the free block after the last slice before failing
				StackBinaryWriter<256> writer;
				CHECK_TRUE(!mem.ExtendMemory(writer, handles[0], 2 * Block, TC("Grow"), false));
				CHECK_TRUE(writer.GetPosition() == 0);
				CHECK_TRUE(mem.GetUsed() == 3 * Block);
				readSlices(mem, handles[0], slices);
				CHECK_TRUE(slices.size() == 2 && slices[0] == 0 && slices[1] == Block);
			}
			{
				// Takes the free block as a new slice before failing
				StackBinaryWriter<256> writer;
				CHECK_TRUE(!mem.ExtendMemory(writer, handles[2], 2 * Block, TC("Grow"), false));
				CHECK_TRUE(writer.GetPosition() == 0);
				CHECK_TRUE(mem.GetUsed() == 3 * Block);
				readSlices(mem, handles[2], slices);
				CHECK_TRUE(slices.size() == 2 && slices[0] == 2 * Block && slices[1] == Block);
			}

			mem.CloseHandle(logger, handles[3], TC("Fill"));
			{
				StackBinaryWriter<256> writer;
				CHECK_TRUE(mem.ExtendMemory(writer, handles[0], 2 * Block, TC("Grow"), false));
				BinaryReader reader(writer.GetData(), 0, writer.GetPosition());
				CHECK_TRUE(reader.ReadU32() == 2);
				CHECK_TRUE(reader.Read7BitEncoded() == Block && reader.Read7BitEncoded() == Block);
				CHECK_TRUE(reader.Read7BitEncoded() == 3 * Block && reader.Read7BitEncoded() == Block);
				readSlices(mem, handles[0], slices);
				CHECK_TRUE(slices.size() == 4 && slices[0] == 0 && slices[1] == 2 * Block && slices[2] == 3 * Block && slices[3] == Block);
			}

			mem.CloseHandle(logger, handles[2], TC("Fill"));
			mem.CloseHandle(logger, handles[0], TC("Fill"));
		}

		return true;
	}

	UBA_TEST(SharedMemory, IsFileBacked)
	{
		TrackSystemUsage tsu(logger);
		FileMappingBackend backend;

		// Linux disk backing is process wide and cached once ResolveBacking has run, so the allocator is checked against it instead of forcing it
		bool isDiskBacked = FileMapping_IsDiskBacked();
		{
			SharedMemoryAllocator mem(logger, backend);
			CHECK_TRUE(!mem.IsFileBacked());
			CHECK_TRUE(mem.Init(1024 * 1024));
			CHECK_TRUE(mem.IsFileBacked() == isDiskBacked);
			mem.Deinit(false);
			CHECK_TRUE(!mem.IsFileBacked());
		}

		StringBuffer<> tempFile;
		tempFile.Append(testRootDir).Append(TC("SharedMemoryTempFile.tmp"));
		{
			SharedMemoryAllocator mem(logger, backend);
			CHECK_TRUE(mem.Init(1024 * 1024, 16ull * 1024 * 1024, tempFile.data, false));
			#if PLATFORM_WINDOWS
			CHECK_TRUE(mem.IsFileBacked());
			#else
			CHECK_TRUE(mem.IsFileBacked() == isDiskBacked);
			#endif
			mem.Deinit(false);
			CHECK_TRUE(!mem.IsFileBacked());
		}

		return true;
	}
}
