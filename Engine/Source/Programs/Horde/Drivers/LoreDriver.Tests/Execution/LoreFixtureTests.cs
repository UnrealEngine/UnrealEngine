// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using EpicGames.Lore.Fixture;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace LoreDriver.Tests.Execution
{
	/// <summary>
	/// Tests of the fixture helpers that need no server
	/// </summary>
	[TestClass]
	public class LoreFixtureTests
	{
		private const string Header = "Repository 01a1e93512227359b38cc27ea6d87765\nRevision 51f4\nRevision  : 1\nSignature : 51f4\nTree: hash 8d11 size 289046\n";
		private const string FileLine = "main.cpp id 10 parent 0 sibling 9 mode 00 size 20 flags 1 addr 4361-01a1\n";

		[TestMethod]
		[DataRow("", new string[0])]
		[DataRow(Header + FileLine, new string[0])]
		[DataRow(Header + "Tools/ id 9 parent 0 sibling 6 mode 00 size 19 flags 0 child 11\nTools/run.sh id 11 parent 9 sibling 0 mode 00 size 19 flags 1 addr ec9b-01a1\n", new[] { "Tools" })]
		[DataRow(Header + "Source/A/B/ id 13 parent 12 sibling 0 mode 00 size 28 flags 0 child 14\nSource/ id 4 parent 0 sibling 3 mode 00 size 28 flags 0 child 12\nSource/A/ id 12 parent 4 sibling 0 mode 00 size 28 flags 0 child 13\n", new[] { "Source", "Source/A", "Source/A/B" })]
		[DataRow("Data/ id 3 parent 0 sibling 2 mode 00 size 0 flags 0 child 0\r\nExcluded/ id 2 parent 0 sibling 1 mode 00 size 5 flags 0 child 8\r\nExcluded/big.bin id 8 parent 2 sibling 0 mode 00 size 5 flags 1 addr e1fe-01a1\r\n", new[] { "Data", "Excluded" })]
		public void ParseTrackedDirectories_Output_ReturnsSortedDirectories(string dump, string[] expected)
		{
			CollectionAssert.AreEqual(expected, LoreFixture.ParseTrackedDirectories(dump));
		}

		[TestMethod]
		[DataRow(new[] { "a.txt" }, new string[0], null)]
		[DataRow(new[] { "A/B/c.txt" }, new[] { "A", "A/B" }, null)]
		[DataRow(new[] { "A/B/c.txt" }, new[] { "A" }, "A/B")]
		[DataRow(new[] { "A/B/c.txt" }, new string[0], "A/B")]
		public void FindMissingParentDirectory_Directories_ReturnsFirstMissing(string[] files, string[] directories, string? expected)
		{
			List<LoreFixtureFile> fixtureFiles = [.. System.Linq.Enumerable.Select(files, x => new LoreFixtureFile(x, 0, "", "", false))];
			Assert.AreEqual(expected, LoreFixture.FindMissingParentDirectory(fixtureFiles, directories));
		}
	}
}
