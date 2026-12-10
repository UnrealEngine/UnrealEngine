// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using Jupiter.Implementation;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit
{
	/// <summary>
	/// Pins the 20-byte length of a content hash, and the one place that deliberately reports a malformed one rather
	/// than throwing for it.
	///
	/// Every producer of these already yields 20 bytes - each <see cref="BlobId"/> factory slices a blake3 hash to 20,
	/// and <see cref="BlobId.AsIoHash"/> builds an <c>IoHash</c>, which is 20 bytes by definition. Nothing enforced it
	/// on the way in, though, so a malformed identifier was accepted and then quietly failed to match anything
	/// downstream. These tests are what stop that silence coming back.
	/// </summary>
	[TestClass]
	public class ContentHashValidationTest
	{
		private const string ValidHex = "0123456789abcdef0123456789abcdef01234567"; // 40 chars -> 20 bytes

		[TestMethod]
		public void TwentyBytesIsAccepted()
		{
			Assert.AreEqual(20, new ContentHash(new byte[20]).HashData.Length);
			Assert.AreEqual(20, new BlobId(ValidHex).HashData.Length);
			// ToString formats with "X2", so it round trips the bytes but not the casing
			Assert.AreEqual(ValidHex, new BlobId(ValidHex).ToString(), ignoreCase: true);
		}

		[TestMethod]
		public void AWrongLengthByteArrayIsRejected()
		{
			// 32 bytes is the specific case that matters: a full blake3 hash, which callers are expected to slice to 20
			Assert.Throws<ArgumentException>(() => new ContentHash(new byte[32]));
			Assert.Throws<ArgumentException>(() => new ContentHash(new byte[19]));
			Assert.Throws<ArgumentException>(() => new ContentHash(Array.Empty<byte>()));
			Assert.Throws<ArgumentException>(() => new BlobId(new byte[21]));
			Assert.Throws<ArgumentException>(() => new ContentId(new byte[2]));
		}

		[TestMethod]
		public void AWrongLengthHexStringIsRejected()
		{
			Assert.Throws<ArgumentException>(() => new BlobId("abcd"));
			Assert.Throws<ArgumentException>(() => new BlobId(ValidHex + "00"));
			Assert.Throws<ArgumentException>(() => new ContentHash(""));
		}

		[TestMethod]
		public void TryParseAcceptsOnlyAWellFormedIdentifier()
		{
			Assert.IsTrue(BlobId.TryParse(ValidHex, out BlobId? parsed));
			Assert.AreEqual(ValidHex, parsed!.ToString(), ignoreCase: true);

			Assert.IsTrue(BlobId.TryParse(ValidHex.ToUpperInvariant(), out _), "hex is case insensitive");

			Assert.IsFalse(BlobId.TryParse("", out _));
			Assert.IsFalse(BlobId.TryParse("readme.txt", out _));
			Assert.IsFalse(BlobId.TryParse(ValidHex + ".tmp", out _));
			Assert.IsFalse(BlobId.TryParse(ValidHex[..38], out _));
			Assert.IsFalse(BlobId.TryParse(null!, out _));
		}

		/// <summary>TryParse must never throw, whatever it is handed - reporting failure is the whole point of it.</summary>
		[TestMethod]
		public void TryParseNeverThrows()
		{
			string[] hostile =
			{
				"", " ", "/", "..", "zzzz", "0x1234", ValidHex[..39] + "g", new string('0', 41), new string('0', 39),
			};

			foreach (string candidate in hostile)
			{
				Assert.IsFalse(BlobId.TryParse(candidate, out _), $"'{candidate}' should not parse as a blob id");
			}
		}
	}
}
