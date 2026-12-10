// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Users;
using HordeServer.Issues;
using HordeServer.Notifications.Sinks;
using HordeServer.Utilities;
using Moq;

namespace HordeServer.Tests.Notifications
{
	/// <summary>
	/// Tests for how SlackNotificationSink decides to announce an issue assignment
	/// </summary>
	[TestClass]
	public class SlackIssueAssignmentTests
	{
		static readonly DateTime s_nominatedAt = new DateTime(2026, 10, 12, 19, 0, 34, DateTimeKind.Utc);

		static UserId NewUser() => new UserId(BinaryIdUtils.CreateNew());

		static IIssue CreateIssue(int id, UserId? ownerId, UserId? nominatedById, DateTime? nominatedAt)
		{
			Mock<IIssue> issue = new Mock<IIssue>();
			issue.SetupGet(x => x.Id).Returns(id);
			issue.SetupGet(x => x.OwnerId).Returns(ownerId);
			issue.SetupGet(x => x.NominatedById).Returns(nominatedById);
			issue.SetupGet(x => x.NominatedAt).Returns(nominatedAt);
			return issue.Object;
		}

		[TestMethod]
		public void NominatedByAnotherUserIsDeliberate()
		{
			IIssue issue = CreateIssue(1500178, NewUser(), NewUser(), s_nominatedAt);
			Assert.IsTrue(SlackNotificationSink.IsNominatedByOtherUser(issue));
		}

		[TestMethod]
		public void SelfAssignmentIsNotANomination()
		{
			UserId user = NewUser();
			IIssue issue = CreateIssue(1500178, user, user, s_nominatedAt);
			Assert.IsFalse(SlackNotificationSink.IsNominatedByOtherUser(issue));
		}

		[TestMethod]
		public void OwnerWithoutNominatorIsNotANomination()
		{
			IIssue issue = CreateIssue(1500178, NewUser(), null, null);
			Assert.IsFalse(SlackNotificationSink.IsNominatedByOtherUser(issue));
		}

		[TestMethod]
		public void NominatorWithoutOwnerIsNotANomination()
		{
			IIssue issue = CreateIssue(1500178, null, NewUser(), s_nominatedAt);
			Assert.IsFalse(SlackNotificationSink.IsNominatedByOtherUser(issue));
		}

		[TestMethod]
		public void RepeatedUpdatesOfOneNominationShareAnEventId()
		{
			UserId owner = NewUser();
			UserId nominator = NewUser();
			IIssue first = CreateIssue(1500178, owner, nominator, s_nominatedAt);
			IIssue second = CreateIssue(1500178, owner, nominator, s_nominatedAt);
			Assert.AreEqual(SlackNotificationSink.GetNominatedEventId(first), SlackNotificationSink.GetNominatedEventId(second));
		}

		[TestMethod]
		public void NominatingAnotherOwnerGetsANewEventId()
		{
			UserId nominator = NewUser();
			IIssue first = CreateIssue(1500178, NewUser(), nominator, s_nominatedAt);
			IIssue second = CreateIssue(1500178, NewUser(), nominator, s_nominatedAt.AddMinutes(40));
			Assert.AreNotEqual(SlackNotificationSink.GetNominatedEventId(first), SlackNotificationSink.GetNominatedEventId(second));
		}

		[TestMethod]
		public void NominatingThePreviousOwnerAgainGetsANewEventId()
		{
			UserId owner = NewUser();
			UserId nominator = NewUser();
			IIssue first = CreateIssue(1500178, owner, nominator, s_nominatedAt);
			IIssue again = CreateIssue(1500178, owner, nominator, s_nominatedAt.AddMinutes(77));
			Assert.AreNotEqual(SlackNotificationSink.GetNominatedEventId(first), SlackNotificationSink.GetNominatedEventId(again));
		}

		[TestMethod]
		public void EventIdsAreSeparateForEachIssue()
		{
			UserId owner = NewUser();
			UserId nominator = NewUser();
			IIssue first = CreateIssue(1500178, owner, nominator, s_nominatedAt);
			IIssue other = CreateIssue(1500179, owner, nominator, s_nominatedAt);
			Assert.AreNotEqual(SlackNotificationSink.GetNominatedEventId(first), SlackNotificationSink.GetNominatedEventId(other));
		}
	}
}
