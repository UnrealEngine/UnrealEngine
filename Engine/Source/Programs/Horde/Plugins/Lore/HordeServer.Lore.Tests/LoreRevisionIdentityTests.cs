// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Commits;
using HordeServer.VersionControl.Lore;

namespace HordeServer.Tests
{
	/// <summary>
	/// Tests for the revision identity helpers in LoreService: hex/ByteString conversion,
	/// revision-signature shape checks, commit id classification, per-branch number conversion,
	/// the RevisionList page filter, and changed-path selection from a RevisionDiff record.
	/// Also covers how LoreServiceCache reads a lower bound of revision number 0.
	/// </summary>
	[TestClass]
	public class LoreRevisionIdentityTests
	{
		const string Hash = "a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2";

		#region Hex conversion

		[TestMethod]
		public void ToHexString_ProducesLowercase()
		{
			Google.Protobuf.ByteString bytes = Google.Protobuf.ByteString.CopyFrom(new byte[] { 0xA1, 0xB2, 0xC3 });

			Assert.AreEqual("a1b2c3", LoreService.ToHexString(bytes));
		}

		[TestMethod]
		public void FromHexString_RoundTrips()
		{
			Google.Protobuf.ByteString bytes = LoreService.FromHexString(Hash);

			Assert.AreEqual(32, bytes.Length);
			Assert.AreEqual(Hash, LoreService.ToHexString(bytes));
		}

		[TestMethod]
		public void FromHexString_AcceptsUppercase()
		{
			// CommitId names compare case-insensitively, so uppercase input must parse;
			// ToHexString canonicalizes back to lowercase.
			Google.Protobuf.ByteString bytes = LoreService.FromHexString(Hash.ToUpperInvariant());

			Assert.AreEqual(Hash, LoreService.ToHexString(bytes));
		}

		#endregion

		#region Revision hash shape

		[TestMethod]
		public void IsRevisionHash_Accepts64Hex()
		{
			Assert.IsTrue(LoreService.IsRevisionHash(Hash));
			Assert.IsTrue(LoreService.IsRevisionHash(Hash.ToUpperInvariant()));
		}

		[TestMethod]
		public void IsRevisionHash_RejectsOtherShapes()
		{
			Assert.IsFalse(LoreService.IsRevisionHash(""));
			Assert.IsFalse(LoreService.IsRevisionHash("12345"), "a revision number is not a hash");
			Assert.IsFalse(LoreService.IsRevisionHash(Hash[..63]), "63 chars is not a hash");
			Assert.IsFalse(LoreService.IsRevisionHash(Hash + "a"), "65 chars is not a hash");
			Assert.IsFalse(LoreService.IsRevisionHash(new string('g', 64)), "non-hex content is not a hash");
		}

		#endregion

		#region Commit id classification

		static LoreService.LoreCommitIdKind Classify(string name)
			=> LoreService.ClassifyCommitId(name, out _);

		[TestMethod]
		public void ClassifyCommitId_RecognisesEachForm()
		{
			// Order matters wherever a form is ambiguous: a branch may be named "4711" or 64 hex
			// characters, and the older reading wins so existing commit ids resolve as they did.
			Assert.AreEqual(LoreService.LoreCommitIdKind.Signature, Classify(Hash));
			Assert.AreEqual(LoreService.LoreCommitIdKind.RevisionNumber, Classify("4711"));
			Assert.AreEqual(LoreService.LoreCommitIdKind.BranchName, Classify("main"));
		}

		[TestMethod]
		public void ClassifyCommitId_YieldsTheParsedRevisionNumber()
		{
			Assert.AreEqual(LoreService.LoreCommitIdKind.RevisionNumber, LoreService.ClassifyCommitId("4711", out ulong number));
			Assert.AreEqual(4711UL, number);
		}

		[TestMethod]
		public void ClassifyCommitId_EmptyOrWhitespaceIsInvalid()
		{
			// An empty id has no reading. Falling through to BranchName would spend a lookup to
			// discover that, and report caller error as a missing branch.
			Assert.AreEqual(LoreService.LoreCommitIdKind.Invalid, Classify(""));
			Assert.AreEqual(LoreService.LoreCommitIdKind.Invalid, Classify("   "));
		}

		[TestMethod]
		public void ClassifyCommitId_FallsBackToBranchName()
		{
			Assert.AreEqual(LoreService.LoreCommitIdKind.BranchName, Classify("users/AnneDroid/lore-preflight"));
			Assert.AreEqual(LoreService.LoreCommitIdKind.BranchName, Classify("2fix-crash"), "a number-led name is not a revision number");
			Assert.AreEqual(LoreService.LoreCommitIdKind.BranchName, Classify(Hash[..63]), "63 hex chars is a name, not a signature");
			Assert.AreEqual(LoreService.LoreCommitIdKind.BranchName, Classify("-1"), "a negative number is not a revision number");
		}

		#endregion

		#region Lower bounds

		[TestMethod]
		public void IsBeforeFirstRevision_AcceptsRevisionNumberZero()
		{
			// A schedule that has never triggered stores this as its last trigger commit. Resolved
			// live, number 0 is the branch tip, and a schedule bounded below by the tip never starts.
			Assert.IsTrue(LoreServiceCache.IsBeforeFirstRevision(CommitIdWithOrder.FromPerforceChange(0)));
			Assert.IsTrue(LoreServiceCache.IsBeforeFirstRevision(new CommitId("0")));
		}

		[TestMethod]
		public void IsBeforeFirstRevision_RejectsOtherIds()
		{
			Assert.IsFalse(LoreServiceCache.IsBeforeFirstRevision(new CommitId("141")));
			Assert.IsFalse(LoreServiceCache.IsBeforeFirstRevision(new CommitId(Hash)));
			Assert.IsFalse(LoreServiceCache.IsBeforeFirstRevision(new CommitIdWithOrder(Hash, 141)));
			Assert.IsFalse(LoreServiceCache.IsBeforeFirstRevision(new CommitId("main")));
		}

		#endregion

		#region Per-branch number conversion

		[TestMethod]
		public void ToOrder_ConvertsInRangeValues()
		{
			Assert.AreEqual(0, LoreService.ToOrder(0));
			Assert.AreEqual(4711, LoreService.ToOrder(4711));
			Assert.AreEqual(Int32.MaxValue, LoreService.ToOrder(Int32.MaxValue));
		}

		[TestMethod]
		public void ToOrder_ThrowsOnOverflow()
		{
			Assert.ThrowsExactly<OverflowException>(() => LoreService.ToOrder((ulong)Int32.MaxValue + 1));
		}

		#endregion

		#region Resource id

		[TestMethod]
		public void GetResourceId_PrefixesLowercaseHex()
		{
			LoreRPC.Model.V1.Repository repository = new LoreRPC.Model.V1.Repository
			{
				Id = Google.Protobuf.ByteString.CopyFrom(new byte[] { 0xAB, 0xCD, 0xEF }),
			};

			Assert.AreEqual("urc-abcdef", LoreService.GetResourceId(repository));
		}

		#endregion

		#region RevisionList page filtering

		static LoreRPC.Model.V1.RevisionItem Item(ulong number)
			=> new LoreRPC.Model.V1.RevisionItem { Number = number };

		static LoreRPC.Model.V1.RevisionItem[] Page(params ulong[] numbers)
			=> numbers.Select(Item).ToArray();

		[TestMethod]
		public void FilterRevisionListPage_AnchorMidPage_DropsItemsAboveMaxBound()
		{
			// The server may align pages on cached-segment boundaries: the anchor (max bound)
			// can sit mid-page with newer items before it. Those must not leak into the result.
			(List<LoreRPC.Model.V1.RevisionItem> items, bool pastMin) = LoreService.FilterRevisionListPage(
				Page(105, 104, 103, 102, 101),
				lastYieldedNumber: null,
				minOrder: null, includeMinCommit: true,
				maxOrder: 103, includeMaxCommit: true);

			CollectionAssert.AreEqual(new ulong[] { 103, 102, 101 }, items.Select(x => x.Number).ToArray());
			Assert.IsFalse(pastMin);
		}

		[TestMethod]
		public void FilterRevisionListPage_MinBound_StopsAndReportsEnd()
		{
			(List<LoreRPC.Model.V1.RevisionItem> items, bool pastMin) = LoreService.FilterRevisionListPage(
				Page(105, 104, 103, 102, 101),
				lastYieldedNumber: null,
				minOrder: 103, includeMinCommit: true,
				maxOrder: null, includeMaxCommit: true);

			CollectionAssert.AreEqual(new ulong[] { 105, 104, 103 }, items.Select(x => x.Number).ToArray());
			Assert.IsTrue(pastMin, "crossing below the min bound ends the walk - items are newest-to-oldest");
		}

		[TestMethod]
		public void FilterRevisionListPage_ExclusiveBounds_DropBoundaryItems()
		{
			(List<LoreRPC.Model.V1.RevisionItem> items, bool pastMin) = LoreService.FilterRevisionListPage(
				Page(105, 104, 103, 102, 101),
				lastYieldedNumber: null,
				minOrder: 102, includeMinCommit: false,
				maxOrder: 104, includeMaxCommit: false);

			CollectionAssert.AreEqual(new ulong[] { 103 }, items.Select(x => x.Number).ToArray());
			Assert.IsTrue(pastMin);
		}

		[TestMethod]
		public void FilterRevisionListPage_CursorOverlap_DropsAlreadyYieldedItems()
		{
			// The cursor item reappears at the top of the next page; only strictly older
			// items may yield again.
			(List<LoreRPC.Model.V1.RevisionItem> items, bool pastMin) = LoreService.FilterRevisionListPage(
				Page(102, 101, 100),
				lastYieldedNumber: 102,
				minOrder: null, includeMinCommit: true,
				maxOrder: null, includeMaxCommit: true);

			CollectionAssert.AreEqual(new ulong[] { 101, 100 }, items.Select(x => x.Number).ToArray());
			Assert.IsFalse(pastMin);
		}

		[TestMethod]
		public void FilterRevisionListPage_NoBounds_PassesEverything()
		{
			(List<LoreRPC.Model.V1.RevisionItem> items, bool pastMin) = LoreService.FilterRevisionListPage(
				Page(3, 2, 1),
				lastYieldedNumber: null,
				minOrder: null, includeMinCommit: true,
				maxOrder: null, includeMaxCommit: true);

			Assert.AreEqual(3, items.Count);
			Assert.IsFalse(pastMin);
		}

		#endregion

		#region Changed-path selection

		static LoreRPC.ThinClient.V1.DiffChange Change(
			LoreRPC.ThinClient.V1.Action action,
			LoreRPC.ThinClient.V1.NodeType nodeType,
			string path,
			string pathFrom = "")
			=> new LoreRPC.ThinClient.V1.DiffChange { Action = action, NodeType = nodeType, Path = path, PathFrom = pathFrom };

		[TestMethod]
		public void GetChangedPaths_KeepOnFile_IsAModification()
		{
			// The single most important case: KEEP on a file is Lore's action for an ordinary
			// in-place edit, not "unchanged". Dropping it empties the changed-file list for the
			// majority of commits, which silently disables all commit-tag filtering.
			string[] paths = LoreService.GetChangedPaths(
				Change(LoreRPC.ThinClient.V1.Action.Keep, LoreRPC.ThinClient.V1.NodeType.File, "Engine/Source/Runtime/Core/Private/Foo.cpp")).ToArray();

			CollectionAssert.AreEqual(new[] { "Engine/Source/Runtime/Core/Private/Foo.cpp" }, paths);
		}

		[TestMethod]
		public void GetChangedPaths_KeepOnLink_IsAModification()
		{
			string[] paths = LoreService.GetChangedPaths(
				Change(LoreRPC.ThinClient.V1.Action.Keep, LoreRPC.ThinClient.V1.NodeType.Link, "Engine/Content/Link")).ToArray();

			CollectionAssert.AreEqual(new[] { "Engine/Content/Link" }, paths);
		}

		[TestMethod]
		public void GetChangedPaths_Directory_IsSkipped()
		{
			foreach (LoreRPC.ThinClient.V1.Action action in Enum.GetValues<LoreRPC.ThinClient.V1.Action>())
			{
				string[] paths = LoreService.GetChangedPaths(
					Change(action, LoreRPC.ThinClient.V1.NodeType.Directory, "Engine/Source/Runtime")).ToArray();

				Assert.AreEqual(0, paths.Length, $"directory entries must be skipped for action {action}");
			}
		}

		[TestMethod]
		public void GetChangedPaths_AddAndDelete_YieldTheDestinationPath()
		{
			CollectionAssert.AreEqual(
				new[] { "New.cpp" },
				LoreService.GetChangedPaths(Change(LoreRPC.ThinClient.V1.Action.Add, LoreRPC.ThinClient.V1.NodeType.File, "New.cpp")).ToArray());

			CollectionAssert.AreEqual(
				new[] { "Gone.cpp" },
				LoreService.GetChangedPaths(Change(LoreRPC.ThinClient.V1.Action.Delete, LoreRPC.ThinClient.V1.NodeType.File, "Gone.cpp")).ToArray());
		}

		[TestMethod]
		public void GetChangedPaths_MoveAndCopy_YieldBothSides()
		{
			// A rename out of a filtered directory has to be visible on the source side too, or a
			// path-based commit tag misses it.
			CollectionAssert.AreEqual(
				new[] { "Engine/New/Foo.cpp", "Engine/Old/Foo.cpp" },
				LoreService.GetChangedPaths(Change(LoreRPC.ThinClient.V1.Action.Move, LoreRPC.ThinClient.V1.NodeType.File, "Engine/New/Foo.cpp", "Engine/Old/Foo.cpp")).ToArray());

			CollectionAssert.AreEqual(
				new[] { "Engine/Copy/Foo.cpp", "Engine/Orig/Foo.cpp" },
				LoreService.GetChangedPaths(Change(LoreRPC.ThinClient.V1.Action.Copy, LoreRPC.ThinClient.V1.NodeType.File, "Engine/Copy/Foo.cpp", "Engine/Orig/Foo.cpp")).ToArray());
		}

		[TestMethod]
		public void GetChangedPaths_PathFromEqualToPath_IsNotDuplicated()
		{
			string[] paths = LoreService.GetChangedPaths(
				Change(LoreRPC.ThinClient.V1.Action.Move, LoreRPC.ThinClient.V1.NodeType.File, "Same.cpp", "Same.cpp")).ToArray();

			CollectionAssert.AreEqual(new[] { "Same.cpp" }, paths);
		}

		#endregion
	}
}
