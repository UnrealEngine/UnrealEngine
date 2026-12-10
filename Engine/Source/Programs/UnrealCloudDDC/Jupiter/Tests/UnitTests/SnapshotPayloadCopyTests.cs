// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using System.Reflection;
using Jupiter.DataStore;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit;

/// <summary>Verifies snapshot payload copies across independent source and destination chunk boundaries.</summary>
[TestClass]
public class SnapshotPayloadCopyTests
{
	private delegate void WritePayload(long offset, ReadOnlySpan<byte> bytes);

	[TestMethod]
	[DataRow(4, 4)]
	[DataRow(4, 6)]
	[DataRow(6, 4)]
	public void CopyPreservesBytesAcrossIndependentChunkBoundaries(int sourceShift, int destinationShift)
	{
		Type type = typeof(PartitionReplayBuffer).GetNestedType("PayloadBuffer", BindingFlags.NonPublic)!;
		object arena = Activator.CreateInstance(type, sourceShift)!;
		int sourceSize = 1 << sourceShift;
		int destinationSize = 1 << destinationShift;
		int maxSize = Math.Max(sourceSize, destinationSize);
		byte[] source = new byte[maxSize * 5];
		new Random(1234).NextBytes(source);
		type.GetMethod("Allocate")!.Invoke(arena, new object[] { source.Length });
		type.GetMethod("Write")!.CreateDelegate<WritePayload>(arena)(0, source);
		Action<long, int, byte[][], int, long> copy = type.GetMethod("CopyTo", new[] { typeof(long), typeof(int), typeof(byte[][]), typeof(int), typeof(long) })!
			.CreateDelegate<Action<long, int, byte[][], int, long>>(arena);

		// Empty copies must not access chunks, including at the end of an empty destination.
		copy(0, 0, Array.Empty<byte[]>(), destinationShift, 0);
		int[] lengths = { 1, sourceSize - 1, sourceSize, sourceSize + 1,
			destinationSize - 1, destinationSize, destinationSize + 1, maxSize * 2 + 3 };
		foreach (int from in new[] { 0, 1, sourceSize - 1, sourceSize, sourceSize + 1 })
		{
			foreach (int to in new[] { 0, 1, destinationSize - 1, destinationSize, destinationSize + 1 })
			{
				foreach (int length in lengths.Distinct())
				{
					// The final chunk ends exactly at the copy, exercising a right-sized final destination.
					int total = to + length;
					byte[][] chunks = Enumerable.Range(0, (total + destinationSize - 1) / destinationSize)
						.Select(i => Enumerable.Repeat((byte)0xa5, Math.Min(destinationSize, total - i * destinationSize)).ToArray()).ToArray();
					copy(from, length, chunks, destinationShift, to);
					byte[] expected = Enumerable.Repeat((byte)0xa5, total).ToArray();
					source.AsSpan(from, length).CopyTo(expected.AsSpan(to));
					CollectionAssert.AreEqual(expected, chunks.SelectMany(chunk => chunk).ToArray(),
						$"source shift {sourceShift}, destination shift {destinationShift}, from {from}, to {to}, length {length}");
				}
			}
		}
	}
}
