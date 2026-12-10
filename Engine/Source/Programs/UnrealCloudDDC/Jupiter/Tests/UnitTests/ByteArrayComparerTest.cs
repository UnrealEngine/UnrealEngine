// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit
{
	/// <summary>
	/// Pins <see cref="ByteArrayComparer.Default"/> to a by-value comparison. Drop the Default declaration and this
	/// still compiles, silently binding to the inherited reference comparison - which is how it was broken.
	/// </summary>
	[TestClass]
	public class ByteArrayComparerTest
	{
		[TestMethod]
		public void DefaultIsAContentComparerAndNotTheInheritedOne()
		{
			Assert.IsInstanceOfType(ByteArrayComparer.Default, typeof(ByteArrayComparer),
				"ByteArrayComparer.Default must be a ByteArrayComparer, not EqualityComparer<byte[]>.Default");
			Assert.AreNotSame(EqualityComparer<byte[]>.Default, ByteArrayComparer.Default);
		}

		[TestMethod]
		public void EqualContentsInDistinctArraysCompareEqual()
		{
			byte[] a = new byte[] { 1, 2, 3 };
			byte[] b = new byte[] { 1, 2, 3 };

			Assert.AreNotSame(a, b, "the test is meaningless if these are the same instance");
			Assert.IsTrue(ByteArrayComparer.Default.Equals(a, b));
			Assert.AreEqual(ByteArrayComparer.Default.GetHashCode(a), ByteArrayComparer.Default.GetHashCode(b));
		}

		[TestMethod]
		public void DifferingContentsCompareUnequal()
		{
			Assert.IsFalse(ByteArrayComparer.Default.Equals(new byte[] { 1, 2, 3 }, new byte[] { 1, 2, 4 }));
			Assert.IsFalse(ByteArrayComparer.Default.Equals(new byte[] { 1, 2, 3 }, new byte[] { 1, 2 }));
		}

		[TestMethod]
		public void NullsAreHandled()
		{
			Assert.IsTrue(ByteArrayComparer.Default.Equals(null, null));
			Assert.IsFalse(ByteArrayComparer.Default.Equals(new byte[] { 1 }, null));
			Assert.IsFalse(ByteArrayComparer.Default.Equals(null, new byte[] { 1 }));
		}

		[TestMethod]
		public void EmptyArraysCompareEqual()
		{
			// the DataStore uses an empty payload as a tombstone, so this case reaches the write suppression guard
			Assert.IsTrue(ByteArrayComparer.Default.Equals(Array.Empty<byte>(), Array.Empty<byte>()));
			Assert.IsFalse(ByteArrayComparer.Default.Equals(Array.Empty<byte>(), new byte[] { 1 }));
		}

		/// <summary>
		/// The hash consumes whole words where it can, so every length either side of a word boundary has to be exercised
		/// - a version that read fixed-size words without checking what was left would read out of bounds here.
		/// <see cref="Jupiter.Implementation.ContentHash"/> does not enforce its 20-byte length, so short arrays genuinely do reach this.
		/// </summary>
		[TestMethod]
		public void HashHandlesEveryLengthAroundAWordBoundary()
		{
			for (int length = 0; length <= 24; length++)
			{
				byte[] a = new byte[length];
				byte[] b = new byte[length];
				for (int i = 0; i < length; i++)
				{
					a[i] = (byte)(i * 7 + 1);
					b[i] = (byte)(i * 7 + 1);
				}

				Assert.AreNotSame(a, b);
				Assert.IsTrue(ByteArrayComparer.Default.Equals(a, b), $"equal contents of length {length} compared unequal");
				Assert.AreEqual(ByteArrayComparer.Default.GetHashCode(a), ByteArrayComparer.Default.GetHashCode(b), $"equal contents of length {length} hashed differently");
			}
		}

		/// <summary>
		/// Only the equal-contents-hash-alike direction is a contract, but a hash that ignored the tail bytes would
		/// satisfy that and still be useless - every key here shares its first 16 bytes with the next one.
		/// </summary>
		[TestMethod]
		public void HashDistinguishesArraysThatDifferOnlyInTheTail()
		{
			HashSet<int> hashes = new HashSet<int>();
			for (int i = 0; i < 32; i++)
			{
				byte[] key = new byte[20];
				key[19] = (byte)i;
				hashes.Add(ByteArrayComparer.Default.GetHashCode(key));
			}

			Assert.AreEqual(32, hashes.Count, "arrays differing only in their last byte collapsed onto the same hash");
		}

		[TestMethod]
		public void HashRejectsNull()
		{
			// it threw before and it has to keep throwing: hashing null as if it were empty would collide with a
			// genuinely empty array, which Equals reports as a different value
			Assert.Throws<ArgumentNullException>(() => ByteArrayComparer.Default.GetHashCode(null!));
		}
	}
}
