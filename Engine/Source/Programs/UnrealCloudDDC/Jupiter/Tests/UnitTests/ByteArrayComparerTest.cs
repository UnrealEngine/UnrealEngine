// Copyright Epic Games, Inc. All Rights Reserved.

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
	}
}
