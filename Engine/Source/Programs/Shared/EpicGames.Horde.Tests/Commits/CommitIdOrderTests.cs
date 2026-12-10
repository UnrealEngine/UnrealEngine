// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using EpicGames.Horde.Commits;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Horde.Tests.Commits
{
	/// <summary>
	/// Tests for <see cref="CommitId.TryGetOrder"/> and the legacy numeric accessors built on it.
	/// </summary>
	/// <remarks>
	/// These pin behaviour that the REST responses depend on. A Perforce commit id is a changelist
	/// number, so the ordering value and the changelist are the same thing and nothing about those
	/// responses may move. A content-addressed id - a Lore revision signature - is not a changelist,
	/// and the point of <see cref="CommitId.TryGetOrder"/> is that such an id still reports an
	/// ordering value when one has been resolved, rather than collapsing to -1.
	/// </remarks>
	[TestClass]
	public class CommitIdOrderTests
	{
		const string Signature = "a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2";

		[TestMethod]
		public void TryGetOrder_NumericCommitId_ReturnsTheNumber()
		{
			Assert.AreEqual(12345, new CommitId("12345").TryGetOrder());
			Assert.AreEqual(12345, CommitId.FromPerforceChange(12345).TryGetOrder());
		}

		[TestMethod]
		public void TryGetOrder_BareSignature_HasNoOrder()
		{
			// A signature carries no ordering information on its own - the per-branch revision number
			// it corresponds to is only knowable by resolving it against a stream.
			Assert.IsNull(new CommitId(Signature).TryGetOrder());
		}

		[TestMethod]
		public void TryGetOrder_WithOrder_ReturnsTheResolvedOrder()
		{
			// The whole point: a signature-named id still reports its order once resolved.
			Assert.AreEqual(4711, new CommitIdWithOrder(Signature, 4711).TryGetOrder());

			// And for Perforce, where name and order agree, nothing changes.
			Assert.AreEqual(12345, CommitIdWithOrder.FromPerforceChange(12345).TryGetOrder());
		}

		[TestMethod]
		public void TryGetOrder_Empty_HasNoOrder()
		{
			// Empty has an empty name and order 0. It must report null, not 0, or every legacy
			// numeric response field would start reporting 0 where it used to report -1.
			Assert.IsNull(CommitIdWithOrder.Empty.TryGetOrder());
			Assert.IsNull(CommitId.Empty.TryGetOrder());
		}

		[TestMethod]
		public void GetOrderOrMinusOne_MatchesTryGetOrder()
		{
			Assert.AreEqual(12345, CommitIdWithOrder.FromPerforceChange(12345).GetOrderOrMinusOne());
			Assert.AreEqual(4711, new CommitIdWithOrder(Signature, 4711).GetOrderOrMinusOne());
			Assert.AreEqual(-1, new CommitId(Signature).GetOrderOrMinusOne());
			Assert.AreEqual(-1, CommitIdWithOrder.Empty.GetOrderOrMinusOne());
		}

		[TestMethod]
		public void TryGetOrder_EmptyNameWithOrder_HasNoOrder()
		{
			// An empty name is not an identity, so an order attached to it describes nothing. This is
			// reachable: a deserialized payload whose name was null but whose order was not, and
			// StructuredAnalytics constructs exactly this shape from a telemetry DTO
			// (TypeHandlers.CommitIdWithOrder(dto.Change.Name ?? String.Empty, dto.Change.Order)).
			// Reporting 99 here would move every legacy numeric response field off -1.
			Assert.IsNull(new CommitIdWithOrder(String.Empty, 99).TryGetOrder());
			Assert.AreEqual(-1, new CommitIdWithOrder(String.Empty, 99).GetOrderOrMinusOne());
		}

		[TestMethod]
		public void GetOrderOrMinusOne_AgreesWithPerforceAccessorForEveryNonLoreShape()
		{
			// Adopting the new accessor across the response messages is only safe because the two
			// agree for every id shape that is NOT a content-addressed name. Enumerate the shapes
			// actually constructed in the tree, not just the happy path.
			CommitIdWithOrder[] shapes =
			[
				CommitIdWithOrder.FromPerforceChange(1),
				CommitIdWithOrder.FromPerforceChange(12345),
				CommitIdWithOrder.FromPerforceChange(Int32.MaxValue),
				CommitIdWithOrder.Empty,
				new CommitIdWithOrder("12345", 0),       // Mongo rows with a null order column
				new CommitIdWithOrder(String.Empty, 99), // telemetry DTO with a null name
				new CommitIdWithOrder(String.Empty, 0),
			];

			foreach (CommitIdWithOrder commitId in shapes)
			{
				Assert.AreEqual(commitId.GetPerforceChangeOrMinusOne(), commitId.GetOrderOrMinusOne(), $"diverged for Name='{commitId.Name}' Order={commitId.Order}");
			}
		}

		[TestMethod]
		public void TryGetPerforceChange_IsUnchangedForSignatures()
		{
			// TryGetPerforceChange keeps its exact meaning: it answers "is this a Perforce changelist",
			// and the sites that need a real changelist (Swarm URLs, shelved-change submits) rely on
			// it saying no for anything else - including a resolved signature that HAS an order.
			Assert.IsNull(new CommitId(Signature).TryGetPerforceChange());
			Assert.IsNull(new CommitIdWithOrder(Signature, 4711).TryGetPerforceChange());
			Assert.AreEqual(12345, new CommitIdWithOrder("12345", 12345).TryGetPerforceChange());
		}
	}
}
