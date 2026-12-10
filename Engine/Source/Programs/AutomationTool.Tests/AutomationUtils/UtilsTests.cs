// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace AutomationTool.Tests.AutomationUtils;

[TestClass]
public class UtilsTests
{
	[TestInitialize]
	public void Initialize() => _directory = Directory.CreateTempSubdirectory("UtilsTests ").FullName;

	[TestCleanup]
	public void Cleanup() => Directory.Delete(_directory, recursive: true);

	[TestMethod]
	public void SafeCopyFileOntoItselfKeepsTheFile()
	{
		string file = Path.Combine(_directory, "file.txt");
		File.WriteAllText(file, "content");

		Assert.IsTrue(InternalUtils.SafeCopyFile(file, file));
		Assert.AreEqual("content", File.ReadAllText(file));
	}

	[TestMethod]
	public void SafeCopyFileOntoItselfByAnotherSpellingKeepsTheFile()
	{
		string file = Path.Combine(_directory, "file.txt");
		File.WriteAllText(file, "content");

		Assert.IsTrue(InternalUtils.SafeCopyFile(file, Path.Combine(_directory, "subdir", "..", "file.txt")));
		Assert.AreEqual("content", File.ReadAllText(file));
	}

	[TestMethod]
	public void SafeCopyFileOntoItselfStillFiltersAnIni()
	{
		string file = Path.Combine(_directory, "Game.ini");
		File.WriteAllLines(file, ["[Section]", "Kept=1", "Removed=2"]);

		Assert.IsTrue(InternalUtils.SafeCopyFile(file, file, IniKeyDenyList: ["Removed"]));
		CollectionAssert.AreEqual(new[] { "[Section]", "Kept=1" }, File.ReadAllLines(file));
	}

	private string _directory = null!;
}
