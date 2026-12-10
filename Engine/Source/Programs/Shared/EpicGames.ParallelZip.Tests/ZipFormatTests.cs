// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.ParallelZip.Tests;

[TestClass]
public class ZipFormatTests
{
	/// <summary>
	/// The bound decides whether an entry gets a zip64 record in its local header, which has to be written before the
	/// compressed size is known, so it must hold even for input that deflate expands. It does expand incompressible input:
	/// at Fastest the encoder only emits fixed Huffman blocks, which code half the byte values in nine bits.
	/// </summary>
	[TestMethod]
	public void DeflateUpperBoundHoldsForIncompressibleInput()
	{
		foreach (int length in new[] { 1024, 64 * 1024, 256 * 1024, 1024 * 1024, 4 * 1024 * 1024 })
		{
			byte[] data = new byte[length];
			RandomNumberGenerator.Fill(data);

			foreach (CompressionLevel level in new[] { CompressionLevel.Fastest, CompressionLevel.Optimal, CompressionLevel.SmallestSize })
			{
				using MemoryStream closed = new();
				using (DeflateStream stream = new(closed, level, leaveOpen: true))
				{
					stream.Write(data);
				}

				Assert.IsTrue(closed.Length <= ZipFormat.DeflateUpperBound(length),
					$"{level} deflated {length:n0} incompressible bytes to {closed.Length:n0}, over the bound of {ZipFormat.DeflateUpperBound(length):n0}");

				// Non-final blocks are sync flushed rather than closed, which emits slightly more.
				using MemoryStream flushed = new();
				DeflateStream partial = new(flushed, level, leaveOpen: true);
				partial.Write(data);
				partial.Flush();
				long flushedLength = flushed.Length;
				partial.Dispose();

				Assert.IsTrue(flushedLength <= ZipFormat.DeflateUpperBound(length),
					$"{level} sync flushed {length:n0} incompressible bytes to {flushedLength:n0}, over the bound of {ZipFormat.DeflateUpperBound(length):n0}");
			}
		}
	}

	[TestMethod]
	public void DeflateUpperBoundIsMonotonicAndPositive()
	{
		Assert.IsTrue(ZipFormat.DeflateUpperBound(0) > 0, "An empty entry still needs room for a block header");

		long previous = 0;
		foreach (long length in new long[] { 0, 1, 1024, 1 << 20, 1L << 31, 1L << 32, 1L << 40 })
		{
			long bound = ZipFormat.DeflateUpperBound(length);
			Assert.IsTrue(bound >= length, $"Bound {bound:n0} is below the input length {length:n0}");
			Assert.IsTrue(bound >= previous, $"Bound is not monotonic at {length:n0}");
			previous = bound;
		}
	}

	[TestMethod]
	public void DosDateTimeRoundTripsToTwoSecondResolution()
	{
		foreach (DateTime value in new[]
		{
			new DateTime(1980, 1, 1, 0, 0, 0, DateTimeKind.Unspecified),
			new DateTime(2021, 6, 15, 10, 20, 30, DateTimeKind.Unspecified),
			new DateTime(2107, 12, 31, 23, 59, 58, DateTimeKind.Unspecified),
		})
		{
			(ushort date, ushort time) = ZipFormat.ToDosDateTime(value);

			int year = (date >> 9) + 1980;
			int month = (date >> 5) & 0xf;
			int day = date & 0x1f;
			int hour = time >> 11;
			int minute = (time >> 5) & 0x3f;
			int second = (time & 0x1f) * 2;

			Assert.AreEqual(value, new DateTime(year, month, day, hour, minute, second, DateTimeKind.Unspecified), $"Round trip failed for {value:O}");
		}
	}

	[TestMethod]
	public void DosDateTimeClampsOutOfRangeYears()
	{
		// Seven bits of year cannot represent anything before 1980, so earlier timestamps take the epoch.
		Assert.AreEqual(((ushort)0x0021, (ushort)0), ZipFormat.ToDosDateTime(new DateTime(1601, 1, 1, 12, 34, 56, DateTimeKind.Unspecified)));

		// Nor anything after 2107, so later timestamps saturate.
		(ushort date, ushort time) = ZipFormat.ToDosDateTime(new DateTime(2200, 5, 5, 1, 2, 3, DateTimeKind.Unspecified));
		Assert.AreEqual(2107, (date >> 9) + 1980);
		Assert.AreEqual(58, (time & 0x1f) * 2);
	}

	[TestMethod]
	public void IsAsciiDetectsHighBytes()
	{
		Assert.IsTrue(ZipFormat.IsAscii([]));
		Assert.IsTrue(ZipFormat.IsAscii("Dir/File.bin"u8.ToArray()));
		Assert.IsFalse(ZipFormat.IsAscii("Dir/Fïle.bin"u8.ToArray()));
	}

	/// <summary>
	/// The host byte governs whether a reader honours an entry's recorded Unix mode, so it has to follow the mode and not
	/// the platform doing the writing. Calling it with the host's own platform is the bug this guards: it makes every
	/// mode recorded on Windows unreadable, and every entry written on Unix without one claim mode 0000.
	/// </summary>
	[TestMethod]
	public void VersionMadeByFollowsTheRecordedMode()
	{
		foreach (int mode in new[] { 0b_111_111_101, 0b_110_110_100, 0x8000 | 0b_111_111_101, 1 })
		{
			Assert.AreEqual(ZipFormat.HostUnix, ZipFormat.VersionMadeBy(mode << 16) >> 8, $"Mode 0{Convert.ToString(mode, 8)} should be Unix made");
		}

		// Nothing in the upper sixteen bits means no mode was recorded, so there is nothing to claim a Unix host over.
		Assert.AreEqual(ZipFormat.HostMsDos, ZipFormat.VersionMadeBy(0) >> 8);

		// The lower sixteen bits hold MS-DOS attributes, which say nothing about Unix ownership either way.
		Assert.AreEqual(ZipFormat.HostMsDos, ZipFormat.VersionMadeBy(0xffff) >> 8);
	}

	[TestMethod]
	public void VersionMadeByAlwaysCarriesTheZip64SpecVersion()
	{
		// Deriving the host byte must not disturb the low byte, which readers use to decide whether they understand the
		// archive at all. ArchiveVersionMadeBy is a constant and needs no assertion of its own.
		Assert.AreEqual(ZipFormat.VersionNeededZip64, ZipFormat.VersionMadeBy(0) & 0xff);
		Assert.AreEqual(ZipFormat.VersionNeededZip64, ZipFormat.VersionMadeBy(unchecked((int)0x81ff0000)) & 0xff);
	}
}
