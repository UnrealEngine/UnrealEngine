// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using Jupiter.DataStore;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit
{
	/// <summary>
	/// Covers the two ways a replayed log entry gets its write time. Both would regress silently, which is the reason
	/// they are worth a test at all.
	///
	/// A <see cref="DataStorePartitionValue"/> built without an explicit time has to be stamped with the current time:
	/// that timestamp is the only thing <c>ShouldRefresh</c> consults to decide when an unchanging record must be
	/// touched to survive log GC, so a value that stamped anything else would leave live records to be collected. And
	/// <see cref="DataStoreSegmentId.AsTimeOffset"/> has to keep returning exactly what it returned when it reassembled
	/// the two time components through an intermediate array, because it is what stamps every record a hydration
	/// replays.
	/// </summary>
	[TestClass]
	public class DataStoreTimestampTest
	{
		[TestMethod]
		public void ValueWithoutAnExplicitTimeIsStampedNow()
		{
			DateTime before = DateTime.UtcNow;
			DataStorePartitionValue value = new DataStorePartitionValue(new byte[] { 1, 2, 3 }, isFinalized: true);
			DateTime after = DateTime.UtcNow;

			Assert.IsTrue(value.LastLogWriteTimeUtc >= before && value.LastLogWriteTimeUtc <= after,
				$"expected a value with no explicit time to be stamped now, got {value.LastLogWriteTimeUtc:O} outside [{before:O}, {after:O}]");
		}

		[TestMethod]
		public void ValueWithASortKeyAndNoExplicitTimeIsStampedNow()
		{
			DateTime before = DateTime.UtcNow;
			DataStorePartitionValue value = new DataStorePartitionValue(new byte[] { 1, 2, 3 }, isFinalized: true, sortKey: new byte[] { 9 });
			DateTime after = DateTime.UtcNow;

			Assert.IsTrue(value.LastLogWriteTimeUtc >= before && value.LastLogWriteTimeUtc <= after,
				$"expected a value with no explicit time to be stamped now, got {value.LastLogWriteTimeUtc:O} outside [{before:O}, {after:O}]");
		}

		[TestMethod]
		public void ValueKeepsAnExplicitTime()
		{
			DateTime written = new DateTime(2026, 8, 19, 12, 34, 56, DateTimeKind.Utc);

			DataStorePartitionValue value = new DataStorePartitionValue(new byte[] { 1 }, isFinalized: false, written);
			Assert.AreEqual(written, value.LastLogWriteTimeUtc);
			Assert.IsFalse(value.IsFinalized);

			DataStorePartitionValue withSortKey = new DataStorePartitionValue(new byte[] { 1 }, isFinalized: true, written, new byte[] { 7 });
			Assert.AreEqual(written, withSortKey.LastLogWriteTimeUtc);
			Assert.IsTrue(withSortKey.IsFinalized);
			// the sort key still addresses the payload, and only that sort key does
			CollectionAssert.AreEqual(new byte[] { 1 }, withSortKey.GetRow(new byte[] { 7 }));
			Assert.IsNull(withSortKey.GetRow(new byte[] { 8 }));
		}

		/// <summary>
		/// Differential against the implementation this replaced. The two time components concatenated big endian are
		/// the upper and lower halves of one second count, so reassembling them arithmetically has to agree with
		/// reassembling them through a byte[8] for every input, not just for plausible ones.
		/// </summary>
		[TestMethod]
		public void AsTimeOffsetMatchesTheArrayRoundTripItReplaced()
		{
			List<(uint Upper, uint Lower)> cases = new List<(uint, uint)>
			{
				(0, 0),
				(0, 1),
				(0, 86400),
				(0, 178_000_000),        // a segment id written around now
				(0, 1_000_000_000),
				(0, uint.MaxValue),      // the lower component about to carry into the upper one
				(1, 0),
				(1, 12345),
			};

			foreach ((uint upper, uint lower) in cases)
			{
				DataStoreSegmentId id = new DataStoreSegmentId(upper, lower, 0x12345678, 0x9ABCDEF0);

				DateTimeOffset actual = id.AsTimeOffset();
				Assert.AreEqual(ArrayRoundTrip(upper, lower), actual, $"AsTimeOffset diverged for upper {upper}, lower {lower}");
				Assert.AreEqual(TimeSpan.Zero, actual.Offset, "AsTimeOffset must keep returning a zero offset");
			}
		}

		[TestMethod]
		public void AsTimeOffsetOfAFreshIdIsNow()
		{
			// Second granularity, and NewId reads the clock itself, so this only asserts the right ballpark - enough to
			// catch the components being reassembled in the wrong order or against the wrong epoch.
			DateTimeOffset actual = DataStoreSegmentId.NewId().AsTimeOffset();
			Assert.IsTrue((DateTimeOffset.UtcNow - actual).Duration() < TimeSpan.FromMinutes(5), $"a fresh segment id resolved to {actual:O}");
		}

		/// <summary>The previous body of <see cref="DataStoreSegmentId.AsTimeOffset"/>, kept as the reference to diff against.</summary>
		private static DateTimeOffset ArrayRoundTrip(uint upper, uint lower)
		{
			byte[] b = new byte[8];
			Span<byte> span = b;

			BinaryPrimitives.WriteUInt32BigEndian(span[0..4], upper);
			BinaryPrimitives.WriteUInt32BigEndian(span[4..8], lower);

			const long Offset = 1_609_459_200; // Seconds from 1970 -> 2021
			long fullTime = (long)BinaryPrimitives.ReadUInt64BigEndian(span);
			fullTime += Offset;
			return DateTimeOffset.FromUnixTimeSeconds(fullTime).ToUniversalTime();
		}
	}
}
