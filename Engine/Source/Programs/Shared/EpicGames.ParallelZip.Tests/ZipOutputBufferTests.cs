// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Microsoft.Win32.SafeHandles;
using EpicGames.Core;

namespace EpicGames.ParallelZip.Tests;

[TestClass]
public class ZipOutputBufferTests
{
	[TestInitialize]
	public void Setup() => _file = new FileReference(Path.Combine(Path.GetTempPath(), $"ZipOutputBufferTests-{Guid.NewGuid():N}.bin"));

	[TestCleanup]
	public void Cleanup()
	{
		if (FileReference.Exists(_file))
		{
			FileUtils.ForceDeleteFile(_file);
		}
	}

	/// <summary>
	/// Everything written has to reach the file in order, whether it was buffered, passed straight through, or a mix.
	/// </summary>
	[TestMethod]
	public async Task WritesLandInOrderRegardlessOfSizeAsync()
	{
		const int Capacity = 4096;
		List<byte> expected = [];

		using (SafeFileHandle handle = Create())
		{
			await using ZipOutputBuffer buffer = new(handle, Capacity);

			// A mix that straddles the pass-through threshold of Capacity / 4 and overflows the buffer several times.
			foreach (int length in new[] { 10, 3000, 1, Capacity / 4, Capacity, Capacity * 3, 7, 500, Capacity / 4 - 1 })
			{
				byte[] data = Pattern(length, (byte)length);
				await buffer.WriteAsync(data, default);
				expected.AddRange(data);
				Assert.AreEqual(expected.Count, buffer.Position, $"Position wrong after writing {length} bytes");
			}

			await buffer.FlushAsync(default);
		}

		CollectionAssert.AreEqual(expected.ToArray(), await FileReference.ReadAllBytesAsync(_file, default));
	}

	/// <summary>
	/// A patch whose target is still buffered must be applied in memory, and one whose target has already been flushed
	/// must go to the file. Both have to produce the same result.
	/// </summary>
	[TestMethod]
	public async Task PatchWorksWhetherTargetIsBufferedOrFlushedAsync()
	{
		const int Capacity = 4096;
		byte[] patch = [0xde, 0xad, 0xbe, 0xef];

		using (SafeFileHandle handle = Create())
		{
			await using ZipOutputBuffer buffer = new(handle, Capacity);

			// Still resident: nothing has forced a flush yet.
			long resident = buffer.Position;
			await buffer.WriteAsync(Pattern(64, 1), default);
			await buffer.PatchAsync(resident + 8, patch, default);

			// Force everything so far out to the file, then patch back into it.
			long flushed = buffer.Position;
			await buffer.WriteAsync(Pattern(64, 2), default);
			await buffer.WriteAsync(Pattern(Capacity * 2, 3), default);
			await buffer.PatchAsync(flushed + 8, patch, default);
		}

		byte[] written = await FileReference.ReadAllBytesAsync(_file, default);
		CollectionAssert.AreEqual(patch, written[8..12], "Patch of a still buffered range did not apply");
		CollectionAssert.AreEqual(patch, written[72..76], "Patch of an already flushed range did not apply");
	}

	[TestMethod]
	public async Task PatchPastTheEndThrowsAsync()
	{
		using SafeFileHandle handle = Create();
		await using ZipOutputBuffer buffer = new(handle, 4096);

		await buffer.WriteAsync(Pattern(16, 1), default);
		await Assert.ThrowsExactlyAsync<ArgumentOutOfRangeException>(async () => await buffer.PatchAsync(12, new byte[8], default));
	}

	/// <summary>
	/// A patch is only ever applied to a local header, which is written by a single call and so is never split across a
	/// flush. Guard the assumption rather than letting a straddling patch half apply.
	/// </summary>
	[TestMethod]
	public async Task PatchStraddlingTheBufferBoundaryThrowsAsync()
	{
		const int Capacity = 4096;

		using SafeFileHandle handle = Create();
		await using ZipOutputBuffer buffer = new(handle, Capacity);

		// Fill most of the buffer, then add a write that is small enough to buffer but too big for the space left. That
		// flushes and leaves the new bytes resident, so the boundary now falls in the middle of what has been written.
		for (int idx = 0; idx < 4; idx++)
		{
			await buffer.WriteAsync(Pattern(900, (byte)idx), default);
		}

		long boundary = buffer.Position;
		await buffer.WriteAsync(Pattern(600, 9), default);

		await Assert.ThrowsExactlyAsync<ArgumentOutOfRangeException>(async () => await buffer.PatchAsync(boundary - 4, new byte[8], default));
	}

	[TestMethod]
	public async Task EmptyOutputProducesEmptyFileAsync()
	{
		using (SafeFileHandle handle = Create())
		{
			await using ZipOutputBuffer buffer = new(handle, 4096);
			Assert.AreEqual(0, buffer.Position);
		}

		Assert.AreEqual(0, _file.ToFileInfo().Length);
	}

	/// <summary>
	/// Disposal must not write what is still buffered.
	/// </summary>
	/// <remarks>
	/// The writer flushes once the archive is complete, so a buffer still holding anything at disposal belongs to an
	/// archive being abandoned, whose file is about to be deleted. Writing megabytes there would be wasted at best, and at
	/// worst would fail and surface in place of whatever stopped the archive, which is most likely in the very case where
	/// it is most likely to fail: a volume out of space.
	/// </remarks>
	[TestMethod]
	public async Task DisposalDiscardsUnflushedDataAsync()
	{
		using (SafeFileHandle handle = Create())
		{
			await using ZipOutputBuffer buffer = new(handle, 4096);
			await buffer.WriteAsync(Pattern(100, 1), default);
			Assert.AreEqual(100, buffer.Position, "The position accounts for buffered bytes whether or not they are committed");
		}

		Assert.AreEqual(0, _file.ToFileInfo().Length, "Disposal committed data the caller never flushed");
	}

	/// <summary>
	/// Flushing partway through must not disturb the position or duplicate anything.
	/// </summary>
	[TestMethod]
	public async Task RepeatedFlushesAreHarmlessAsync()
	{
		byte[] data = Pattern(100, 1);

		using (SafeFileHandle handle = Create())
		{
			await using ZipOutputBuffer buffer = new(handle, 4096);
			await buffer.WriteAsync(data, default);
			await buffer.FlushAsync(default);
			await buffer.FlushAsync(default);
			Assert.AreEqual(data.Length, buffer.Position);
			await buffer.WriteAsync(data, default);
			await buffer.FlushAsync(default);
			Assert.AreEqual(data.Length * 2, buffer.Position);
		}

		CollectionAssert.AreEqual(data.Concat(data).ToArray(), await FileReference.ReadAllBytesAsync(_file, default));
	}

	private FileReference _file = null!;

	private SafeFileHandle Create() => File.OpenHandle(_file.FullName, FileMode.Create, FileAccess.ReadWrite, FileShare.None, FileOptions.None);

	private static byte[] Pattern(int length, byte seed)
	{
		byte[] data = new byte[length];
		for (int idx = 0; idx < length; idx++)
		{
			data[idx] = (byte)(seed + idx);
		}
		return data;
	}
}
