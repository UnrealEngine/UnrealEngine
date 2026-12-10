// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Perforce.Tests;

/// <summary>
/// These values pin the byte encoding shared with the editor side implementation in
/// FSubmitToolCoreUtils::HashShelfDigests. A change here means the two sides no longer agree on the
/// fingerprint for the same shelf, so update both or neither.
/// </summary>
[TestClass]
public class ShelfFingerprintTests
{
	const string PathA = "//depot/main/Source/Foo.cpp";
	const string PathB = "//depot/main/Source/Bar.cpp";
	const string PathGone = "//depot/main/Source/Gone.cpp";

	const string DigestA = "C3A32D01AF44F245C593E2BF09F69B95";
	const string DigestALower = "c3a32d01af44f245c593e2bf09f69b95";
	const string DigestB = "0123456789ABCDEF0123456789ABCDEF";

	const ulong SingleFile = 0xD392F92225C1E4D8;
	const ulong TwoFiles = 0xFF58673546F5632D;
	const ulong SwappedDigests = 0xD32DE856121E891E;
	const ulong DuplicatePair = 0xA725F2444B83C9B0;
	// CROSS LANGUAGE GOLDEN. DigestFingerprintTest.cpp asserts this same literal (and its payload) for
	// the same fixture, so a divergence between the two implementations fails on both sides instead of
	// leaving each suite green.
	const ulong TwoFilesPlusDelete = 0xF7F8A370D7A54A45;
	const string TwoFilesPlusDeletePayload = "v1:F7F8A370D7A54A45:3";
	const ulong SingleFilePlusDelete = 0xCC33355DB671CBF0;
	const ulong SingleFilePlusTwoDeletes = 0xC4D371994721B308;

	static ShelfFingerprintFile File(string depotPath, string? digest, FileAction action = FileAction.Edit)
	{
		return new ShelfFingerprintFile(depotPath, action, digest);
	}

	static ulong Compute(params ShelfFingerprintFile[] files)
	{
		Assert.IsTrue(ShelfFingerprint.TryCompute(files, out ulong fingerprint, out _));
		return fingerprint;
	}

	[TestMethod]
	public void EmptySet()
	{
		ulong fingerprint;
		int fileCount;
		Assert.IsTrue(ShelfFingerprint.TryCompute(new List<ShelfFingerprintFile>(), out fingerprint, out fileCount));
		Assert.AreEqual(0UL, fingerprint);
		Assert.AreEqual(0, fileCount);
	}

	[TestMethod]
	public void SingleFileMatchesGoldenValue()
	{
		Assert.AreEqual(SingleFile, Compute(File(PathA, DigestA)));
	}

	[TestMethod]
	public void TwoFilesMatchGoldenValue()
	{
		Assert.AreEqual(TwoFiles, Compute(File(PathA, DigestA), File(PathB, DigestB)));
	}

	[TestMethod]
	public void OrderDoesNotMatter()
	{
		ulong forward = Compute(File(PathA, DigestA), File(PathB, DigestB));
		ulong reversed = Compute(File(PathB, DigestB), File(PathA, DigestA));

		Assert.AreEqual(TwoFiles, forward);
		Assert.AreEqual(TwoFiles, reversed);
	}

	[TestMethod]
	public void DigestIsBoundToItsPath()
	{
		// Same two digests, exchanged between the two paths. Hashing digests alone would collide here.
		Assert.AreEqual(SwappedDigests, Compute(File(PathA, DigestB), File(PathB, DigestA)));
	}

	[TestMethod]
	public void DuplicateFilesAreNotDeduplicated()
	{
		// The sum wraps past 2^64 here, so this also proves the arithmetic is unchecked.
		Assert.AreEqual(DuplicatePair, Compute(File(PathA, DigestA), File(PathA, DigestA)));
	}

	[TestMethod]
	public void DigestCaseIsIgnored()
	{
		Assert.AreEqual(SingleFile, Compute(File(PathA, DigestALower)));
	}

	[TestMethod]
	public void PathCaseIsIgnored()
	{
		Assert.AreEqual(SingleFile, Compute(File(PathA.ToUpperInvariant(), DigestA)));
	}

	[TestMethod]
	public void DeletesDoNotFailTheHash()
	{
		// A digestless delete folds its path alone rather than failing the hash, which is what keeps a
		// shelf that removes a file distinguishable from one that never touched it.
		Assert.AreEqual(TwoFilesPlusDelete, Compute(File(PathA, DigestA), File(PathGone, null, FileAction.Delete), File(PathB, DigestB)));
		Assert.AreEqual(TwoFilesPlusDelete, Compute(File(PathA, DigestA), File(PathGone, null, FileAction.MoveDelete), File(PathB, DigestB)));
	}

	[TestMethod]
	public void CrossLanguageFixtureSerializesToTheSharedPayload()
	{
		// The cross language fixture. Keep in step with DigestFingerprintTest.cpp.
		ulong fingerprint;
		int fileCount;
		Assert.IsTrue(ShelfFingerprint.TryCompute([File(PathA, DigestA), File(PathGone, null, FileAction.Delete), File(PathB, DigestB)], out fingerprint, out fileCount));

		Assert.AreEqual(TwoFilesPlusDelete, fingerprint);
		Assert.AreEqual(3, fileCount);
		Assert.AreEqual(TwoFilesPlusDeletePayload, ShelfFingerprint.FormatPayload(fingerprint, fileCount));
	}

	[TestMethod]
	public void DeletesContributeByPathAlone()
	{
		// Both delete forms fold the same way: same path, no digest either way.
		Assert.AreEqual(SingleFilePlusTwoDeletes, Compute(File(PathA, DigestA), File(PathGone, null, FileAction.Delete), File(PathGone, null, FileAction.MoveDelete)));
	}

	[TestMethod]
	public void FileCountIncludesDeletes()
	{
		ulong fingerprint;
		int fileCount;
		Assert.IsTrue(ShelfFingerprint.TryCompute([File(PathA, DigestA), File(PathGone, null, FileAction.Delete)], out fingerprint, out fileCount));
		Assert.AreEqual(SingleFilePlusDelete, fingerprint);
		Assert.AreEqual(2, fileCount);
	}

	[TestMethod]
	public void FailsOnUnfetchedDigest()
	{
		// An edit with no digest means it was never fetched, or a reshelve cleared it. Hashing the
		// remainder would look like a valid fingerprint for a shelf we only partially know.
		ulong fingerprint;
		int fileCount;
		Assert.IsFalse(ShelfFingerprint.TryCompute([File(PathA, DigestA), File(PathB, null)], out fingerprint, out fileCount));
		Assert.AreEqual(0UL, fingerprint);
		Assert.AreEqual(0, fileCount);

		Assert.IsFalse(ShelfFingerprint.TryCompute([File(PathA, "")], out fingerprint, out fileCount));
		Assert.AreEqual(0UL, fingerprint);
		Assert.AreEqual(0, fileCount);
	}

	[TestMethod]
	public void IsDeleteAction()
	{
		Assert.IsTrue(ShelfFingerprint.IsDeleteAction(FileAction.Delete));
		Assert.IsTrue(ShelfFingerprint.IsDeleteAction(FileAction.MoveDelete));
		Assert.IsFalse(ShelfFingerprint.IsDeleteAction(FileAction.Edit));
		Assert.IsFalse(ShelfFingerprint.IsDeleteAction(FileAction.Add));
		Assert.IsFalse(ShelfFingerprint.IsDeleteAction(FileAction.MoveAdd));
		Assert.IsFalse(ShelfFingerprint.IsDeleteAction(FileAction.Integrate));
		Assert.IsFalse(ShelfFingerprint.IsDeleteAction(FileAction.Branch));
	}

	[TestMethod]
	public void FormatIsCanonical()
	{
		Assert.AreEqual("D392F92225C1E4D8", ShelfFingerprint.Format(SingleFile));
		Assert.AreEqual("0000000000000000", ShelfFingerprint.Format(0));
	}

	[TestMethod]
	public void FormatPayloadIncludesVersionAndFileCount()
	{
		Assert.AreEqual("v1:D392F92225C1E4D8:1", ShelfFingerprint.FormatPayload(SingleFile, 1));
		Assert.AreEqual("v1:FF58673546F5632D:2", ShelfFingerprint.FormatPayload(TwoFiles, 2));
	}

	[TestMethod]
	public void PayloadRoundTrips()
	{
		string payload = ShelfFingerprint.FormatPayload(TwoFiles, 2);

		Assert.IsTrue(ShelfFingerprint.TryParsePayload(payload, out string algorithmVersion, out ulong fingerprint, out int fileCount));
		Assert.AreEqual(ShelfFingerprint.AlgorithmVersion, algorithmVersion);
		Assert.AreEqual(TwoFiles, fingerprint);
		Assert.AreEqual(2, fileCount);
	}

	[TestMethod]
	public void TryParsePayloadRejectsMalformedInput()
	{
		Assert.IsFalse(ShelfFingerprint.TryParsePayload(string.Empty, out _, out _, out _));
		Assert.IsFalse(ShelfFingerprint.TryParsePayload("v1:D392F92225C1E4D8", out _, out _, out _));
		Assert.IsFalse(ShelfFingerprint.TryParsePayload("v1:D392F92225C1E4D8:1:extra", out _, out _, out _));
		Assert.IsFalse(ShelfFingerprint.TryParsePayload("v1:notHex:1", out _, out _, out _));
		Assert.IsFalse(ShelfFingerprint.TryParsePayload("v1:D392F92225C1E4D8:notAnInt", out _, out _, out _));

		// A truncated or padded hash never came from Format, which always emits exactly 16 digits.
		Assert.IsFalse(ShelfFingerprint.TryParsePayload("v1:D392F922:1", out _, out _, out _));
		Assert.IsFalse(ShelfFingerprint.TryParsePayload("v1:00D392F92225C1E4D8:1", out _, out _, out _));

		// Whitespace still fails, but a sign is allowed: the editor side's IsNumeric() check on this
		// field also accepts a leading '+' or '-'.
		Assert.IsFalse(ShelfFingerprint.TryParsePayload("v1:D392F92225C1E4D8: 1", out _, out _, out _));
	}
}
