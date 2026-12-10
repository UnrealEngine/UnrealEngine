// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.ComponentModel;
using System.Diagnostics;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;
using System.Threading;
using Microsoft.Win32.SafeHandles;

namespace EpicGames.Core
{
	/// <summary>
	/// Implements an unmarshlled view of a memory mapped file
	/// </summary>
	public sealed unsafe class MemoryMappedView : IDisposable
	{
		sealed unsafe class MemoryWrapper : MemoryManager<byte>
		{
			private readonly byte* _pointer;
			private readonly int _length;

			public MemoryWrapper(byte* pointer, int length)
			{
				_pointer = pointer;
				_length = length;
			}

			/// <inheritdoc/>
			public override Span<byte> GetSpan() => new(_pointer, _length);

			/// <inheritdoc/>
			public override MemoryHandle Pin(int elementIndex) => new(_pointer + elementIndex);

			/// <inheritdoc/>
			public override void Unpin() { }

			/// <inheritdoc/>
			protected override void Dispose(bool disposing) { }
		}

		const uint FILE_MAP_COPY = 0x0001;
		const uint FILE_MAP_WRITE = 0x0002;
		const uint FILE_MAP_READ = 0x0004;
		const uint FILE_MAP_EXECUTE = 0x0020;

		const int ERROR_LOCK_VIOLATION = 33;

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern void* MapViewOfFile(SafeMemoryMappedFileHandle handle, uint desiredAccess, uint fileOffsetHigh, uint fileOffsetLow, long numberOfBytes);

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern bool UnmapViewOfFile(void* ptr);

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern bool FlushViewOfFile(void* baseAddress, nuint numberOfBytesToFlush);

		byte* _data;
		readonly long _length;
		readonly Action? _flushMethod;
		Action? _disposeMethod;

		/// <summary>
		/// Create a view of a memory mapped file
		/// </summary>
		/// <param name="memoryMappedFile">Handle of the file to map into memory</param>
		/// <param name="offset">Offset within the file to map</param>
		/// <param name="length">Length of the region to map</param>
		/// <param name="access">How to open the file as read only</param>
		public MemoryMappedView(MemoryMappedFile memoryMappedFile, long offset, long length, MemoryMappedFileAccess access = MemoryMappedFileAccess.ReadWrite)
		{
			_length = length;
			if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
			{
				uint accessFlags = access switch
				{
					MemoryMappedFileAccess.Read => FILE_MAP_READ,
					MemoryMappedFileAccess.ReadWrite => FILE_MAP_READ | FILE_MAP_WRITE,
					MemoryMappedFileAccess.Write => FILE_MAP_WRITE,
					MemoryMappedFileAccess.CopyOnWrite => FILE_MAP_READ | FILE_MAP_WRITE | FILE_MAP_COPY,
					MemoryMappedFileAccess.ReadExecute => FILE_MAP_READ | FILE_MAP_EXECUTE,
					MemoryMappedFileAccess.ReadWriteExecute => FILE_MAP_READ | FILE_MAP_WRITE | FILE_MAP_EXECUTE,
					_ => FILE_MAP_READ | FILE_MAP_WRITE
				};

				_data = (byte*)MapViewOfFile(memoryMappedFile.SafeMemoryMappedFileHandle, accessFlags, (uint)(offset >> 32), (uint)offset, length);
				if (_data == null)
				{
					int status = Marshal.GetLastWin32Error();
					throw new Win32Exception(status, $"Unable to create memory mapped file (GetLastError() == {status})");
				}

				_disposeMethod = () =>
				{
					UnmapViewOfFile(_data);
				};
			}
			else
			{
				MemoryMappedViewAccessor memoryMappedViewAccessor = memoryMappedFile.CreateViewAccessor(offset, length, access);
				memoryMappedViewAccessor.SafeMemoryMappedViewHandle.AcquirePointer(ref _data);
				Trace.Assert(_data != null);
				_flushMethod = memoryMappedViewAccessor.Flush;

				_disposeMethod = () =>
				{
					memoryMappedViewAccessor.SafeMemoryMappedViewHandle.ReleasePointer();
					memoryMappedViewAccessor.Dispose();
				};
			}
		}

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="memoryMappedViewAccessor"></param>
		public MemoryMappedView(MemoryMappedViewAccessor memoryMappedViewAccessor)
		{
			memoryMappedViewAccessor.SafeMemoryMappedViewHandle.AcquirePointer(ref _data);
			_length = memoryMappedViewAccessor.Capacity;
			_flushMethod = memoryMappedViewAccessor.Flush;
			_disposeMethod = () => memoryMappedViewAccessor.SafeMemoryMappedViewHandle.ReleasePointer();
		}

		/// <summary>
		/// Writes any modified pages of the file within this view back to disk (FlushViewOfFile on Windows, msync elsewhere),
		/// waiting for the writes to complete. Pages dirtied through another view that is still mapped are not guaranteed to be
		/// included. Does not flush file metadata or the disk's hardware cache; follow with FileStream.Flush(true) for that.
		/// </summary>
		public void Flush()
		{
			ObjectDisposedException.ThrowIf(_data == null, this);

			if (_flushMethod != null)
			{
				_flushMethod();
				return;
			}

			// FlushViewOfFile can fail with ERROR_LOCK_VIOLATION while the memory manager is already writing the same pages
			// (e.g. the mapped page writer). That is transient, so retry with doubling pauses like .NET's own
			// MemoryMappedView.Flush. Pauses of 1, 2, 4 ... 2048 ms add up to about 4.1 s before giving up.
			const int MaxFlushWaits = 12;
			for (int wait = 0; ; wait++)
			{
				if (FlushViewOfFile(_data, (nuint)_length))
				{
					return;
				}

				int status = Marshal.GetLastWin32Error();
				if (status != ERROR_LOCK_VIOLATION || wait >= MaxFlushWaits)
				{
					throw new Win32Exception(status, $"Unable to flush memory mapped view (GetLastError() == {status}, attempts: {wait + 1})");
				}
				Thread.Sleep(1 << wait);
			}
		}

		/// <summary>
		/// Gets a pointer to the data
		/// </summary>
		public byte* GetPointer() => _data;

		/// <summary>
		/// Gets a memory object for the given range
		/// </summary>
		/// <param name="offset"></param>
		/// <param name="length"></param>
		/// <returns></returns>
		public Memory<byte> GetMemory(long offset, int length)
		{
			MemoryWrapper wrapper = new(_data + offset, length);
			return wrapper.Memory;
		}

		/// <inheritdoc/>
		public void Dispose()
		{
			if (_disposeMethod != null)
			{
				_disposeMethod();
				_disposeMethod = null;
			}
			_data = null;
		}
	}
}
