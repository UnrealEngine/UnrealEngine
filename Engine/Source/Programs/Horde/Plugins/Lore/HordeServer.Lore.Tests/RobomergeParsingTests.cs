// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using HordeServer.VersionControl.Lore;

namespace HordeServer.Tests
{
	/// <summary>
	/// Tests for Robomerge metadata parsing in commit descriptions.
	/// Robomerge is Epic's automated merge tool that adds metadata tags to commit messages.
	/// </summary>
	[TestClass]
	public class LoreRobomergeParsingTests
	{
		private const BindingFlags Flags = BindingFlags.NonPublic | BindingFlags.Static;
		private static readonly MethodInfo s_parseRobomergeSourceMethod = typeof(LoreService).GetMethod("ParseRobomergeSource", Flags)!;
		private static readonly MethodInfo s_parseRobomergeOwnerMethod = typeof(LoreService).GetMethod("ParseRobomergeOwner", Flags)!;
		private static readonly MethodInfo s_parseRobomergeAuthorMethod = typeof(LoreService).GetMethod("ParseRobomergeAuthor", Flags)!;

		#region ParseRobomergeSource Tests

		[TestMethod]
		public void ParseRobomergeSource_ExtractsCL()
		{
			// Arrange - Standard format
			string description = "#ROBOMERGE-SOURCE: CL 13232051 in //UE5/Release-5.4/... via CL 13232062 via CL 13242953";

			// Act
			int? result = InvokeParseRobomergeSource(description);

			// Assert
			Assert.AreEqual(13232051, result);
		}

		[TestMethod]
		public void ParseRobomergeSource_ReturnsNull_WhenMissing()
		{
			// Arrange
			string description = "Regular commit without robomerge tags\nSome more content here.";

			// Act
			int? result = InvokeParseRobomergeSource(description);

			// Assert
			Assert.IsNull(result);
		}

		[TestMethod]
		public void ParseRobomergeSource_HandlesMultipleLines()
		{
			// Arrange
			string description = @"This is a merged commit

Some changes were made to the engine.

#ROBOMERGE-SOURCE: CL 12345678 in //UE5/Main/...
#ROBOMERGE-OWNER: john.smith

More content after the tag";

			// Act
			int? result = InvokeParseRobomergeSource(description);

			// Assert
			Assert.AreEqual(12345678, result);
		}

		[TestMethod]
		public void ParseRobomergeSource_HandlesTagAtStartOfLine()
		{
			// Arrange - Tag must be at start of line
			string description = "Some text #ROBOMERGE-SOURCE: CL 999 in //...";

			// Act
			int? result = InvokeParseRobomergeSource(description);

			// Assert - Should not match because tag is not at start of line
			Assert.IsNull(result);
		}

		[TestMethod]
		public void ParseRobomergeSource_HandlesLargeCLNumbers()
		{
			// Arrange
			string description = "#ROBOMERGE-SOURCE: CL 99999999 in //Large/Repo/...";

			// Act
			int? result = InvokeParseRobomergeSource(description);

			// Assert
			Assert.AreEqual(99999999, result);
		}

		[TestMethod]
		public void ParseRobomergeSource_HandlesSimpleFormat()
		{
			// Arrange - Minimal format without 'via' clauses
			string description = "#ROBOMERGE-SOURCE: CL 5000 in //Test/...";

			// Act
			int? result = InvokeParseRobomergeSource(description);

			// Assert
			Assert.AreEqual(5000, result);
		}

		[TestMethod]
		public void ParseRobomergeSource_IgnoresInvalidFormat()
		{
			// Arrange - Missing CL keyword
			string description = "#ROBOMERGE-SOURCE: 12345 in //Test/...";

			// Act
			int? result = InvokeParseRobomergeSource(description);

			// Assert
			Assert.IsNull(result);
		}

		#endregion

		#region ParseRobomergeOwner Tests

		[TestMethod]
		public void ParseRobomergeOwner_ExtractsOwner()
		{
			// Arrange
			string description = "#ROBOMERGE-OWNER: alice.wonder";

			// Act
			string? result = InvokeParseRobomergeOwner(description);

			// Assert
			Assert.AreEqual("alice.wonder", result);
		}

		[TestMethod]
		public void ParseRobomergeOwner_ReturnsNull_WhenMissing()
		{
			// Arrange
			string description = "Regular commit without owner tag";

			// Act
			string? result = InvokeParseRobomergeOwner(description);

			// Assert
			Assert.IsNull(result);
		}

		[TestMethod]
		public void ParseRobomergeOwner_HandlesMultipleLines()
		{
			// Arrange
			string description = @"Commit message

#ROBOMERGE-SOURCE: CL 12345 in //...
#ROBOMERGE-OWNER: alice.wonder
#ROBOMERGE-AUTHOR: bob.builder";

			// Act
			string? result = InvokeParseRobomergeOwner(description);

			// Assert
			Assert.AreEqual("alice.wonder", result);
		}

		[TestMethod]
		public void ParseRobomergeOwner_HandlesUnderscoresInName()
		{
			// Arrange
			string description = "#ROBOMERGE-OWNER: john_doe_123";

			// Act
			string? result = InvokeParseRobomergeOwner(description);

			// Assert
			Assert.AreEqual("john_doe_123", result);
		}

		[TestMethod]
		public void ParseRobomergeOwner_HandlesHyphensInName()
		{
			// Arrange
			string description = "#ROBOMERGE-OWNER: mary-jane";

			// Act
			string? result = InvokeParseRobomergeOwner(description);

			// Assert
			Assert.AreEqual("mary-jane", result);
		}

		[TestMethod]
		public void ParseRobomergeOwner_StopsAtAtSign()
		{
			// Arrange - Should stop before @ if present (email format)
			string description = "#ROBOMERGE-OWNER: user@domain.com";

			// Act
			string? result = InvokeParseRobomergeOwner(description);

			// Assert - Regex stops at @ or whitespace
			Assert.AreEqual("user", result);
		}

		[TestMethod]
		public void ParseRobomergeOwner_HandlesExtraWhitespace()
		{
			// Arrange
			string description = "#ROBOMERGE-OWNER:    spaced.user";

			// Act
			string? result = InvokeParseRobomergeOwner(description);

			// Assert
			Assert.AreEqual("spaced.user", result);
		}

		#endregion

		#region ParseRobomergeAuthor Tests

		[TestMethod]
		public void ParseRobomergeAuthor_ExtractsAuthor()
		{
			// Arrange
			string description = "#ROBOMERGE-AUTHOR: original.author";

			// Act
			string? result = InvokeParseRobomergeAuthor(description);

			// Assert
			Assert.AreEqual("original.author", result);
		}

		[TestMethod]
		public void ParseRobomergeAuthor_ReturnsNull_WhenMissing()
		{
			// Arrange
			string description = "Regular commit without author tag";

			// Act
			string? result = InvokeParseRobomergeAuthor(description);

			// Assert
			Assert.IsNull(result);
		}

		[TestMethod]
		public void ParseRobomergeAuthor_HandlesEmailFormat()
		{
			// Arrange - Full email format
			string description = "#ROBOMERGE-AUTHOR: user@example.com";

			// Act
			string? result = InvokeParseRobomergeAuthor(description);

			// Assert - Should capture the whole email
			Assert.AreEqual("user@example.com", result);
		}

		[TestMethod]
		public void ParseRobomergeAuthor_HandlesMultipleLines()
		{
			// Arrange
			string description = @"Merge commit

#ROBOMERGE-SOURCE: CL 12345
#ROBOMERGE-AUTHOR: merge.author
#ROBOMERGE-OWNER: code.owner";

			// Act
			string? result = InvokeParseRobomergeAuthor(description);

			// Assert
			Assert.AreEqual("merge.author", result);
		}

		[TestMethod]
		public void ParseRobomergeAuthor_HandlesSpecialCharacters()
		{
			// Arrange
			string description = "#ROBOMERGE-AUTHOR: user_name.test123";

			// Act
			string? result = InvokeParseRobomergeAuthor(description);

			// Assert
			Assert.AreEqual("user_name.test123", result);
		}

		[TestMethod]
		public void ParseRobomergeAuthor_StopsAtWhitespace()
		{
			// Arrange
			string description = "#ROBOMERGE-AUTHOR: author_name extra_stuff_ignored";

			// Act
			string? result = InvokeParseRobomergeAuthor(description);

			// Assert - Should only capture until whitespace
			Assert.AreEqual("author_name", result);
		}

		#endregion

		#region Combined Tag Tests

		[TestMethod]
		public void AllTags_ParseFromRealCommitMessage()
		{
			// Arrange - Realistic commit message with all tags
			string description = @"[UE5] Fixed crash in gameplay system

This is a merged change from the release branch.
Original commit fixed an issue with player spawning.

#ROBOMERGE-SOURCE: CL 13232051 in //UE5/Release-5.4/... via CL 13232062
#ROBOMERGE-OWNER: gameplay.lead
#ROBOMERGE-AUTHOR: john.developer
#ROBOMERGE-BOT: ue5-release-bot";

			// Act
			int? source = InvokeParseRobomergeSource(description);
			string? owner = InvokeParseRobomergeOwner(description);
			string? author = InvokeParseRobomergeAuthor(description);

			// Assert
			Assert.AreEqual(13232051, source);
			Assert.AreEqual("gameplay.lead", owner);
			Assert.AreEqual("john.developer", author);
		}

		[TestMethod]
		public void NoTags_ReturnNullForAll()
		{
			// Arrange
			string description = @"Regular commit message

This is a normal commit without any robomerge metadata.
Just making some changes to the code.";

			// Act
			int? source = InvokeParseRobomergeSource(description);
			string? owner = InvokeParseRobomergeOwner(description);
			string? author = InvokeParseRobomergeAuthor(description);

			// Assert
			Assert.IsNull(source);
			Assert.IsNull(owner);
			Assert.IsNull(author);
		}

		[TestMethod]
		public void EmptyDescription_ReturnsNullForAll()
		{
			// Arrange
			string description = "";

			// Act
			int? source = InvokeParseRobomergeSource(description);
			string? owner = InvokeParseRobomergeOwner(description);
			string? author = InvokeParseRobomergeAuthor(description);

			// Assert
			Assert.IsNull(source);
			Assert.IsNull(owner);
			Assert.IsNull(author);
		}

		#endregion

		#region Helper Methods

		private static int? InvokeParseRobomergeSource(string description)
		{
			return (int?)s_parseRobomergeSourceMethod.Invoke(null, new object[] { description });
		}

		private static string? InvokeParseRobomergeOwner(string description)
		{
			return (string?)s_parseRobomergeOwnerMethod.Invoke(null, new object[] { description });
		}

		private static string? InvokeParseRobomergeAuthor(string description)
		{
			return (string?)s_parseRobomergeAuthorMethod.Invoke(null, new object[] { description });
		}

		#endregion
	}
}
