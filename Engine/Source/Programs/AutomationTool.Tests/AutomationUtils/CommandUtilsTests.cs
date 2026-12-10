// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace AutomationTool.Tests.AutomationUtils;

[TestClass]
public class CommandUtilsTests
{
	[TestInitialize]
	public void Initialize() => _directory = Directory.CreateTempSubdirectory("CommandUtilsTests ").FullName;

	[TestCleanup]
	public void Cleanup() => Directory.Delete(_directory, recursive: true);

	[TestMethod]
	public void CopyFileOntoItselfKeepsTheFile()
	{
		string file = Path.Combine(_directory, "file.txt");
		File.WriteAllText(file, "content");

		CommandUtils.CopyFile(file, file);
		Assert.AreEqual("content", File.ReadAllText(file));
	}

	[TestMethod]
	public void CopyFileNoExceptionsOntoItselfKeepsTheFile()
	{
		string file = Path.Combine(_directory, "file.txt");
		File.WriteAllText(file, "content");

		Assert.IsTrue(CommandUtils.CopyFile_NoExceptions(file, file));
		Assert.AreEqual("content", File.ReadAllText(file));
	}

	[TestMethod]
	public void CopyDirectoryNoExceptionsOntoItselfKeepsTheDirectory()
	{
		string directory = Path.Combine(_directory, "dir");
		string file = Path.Combine(directory, "file.txt");
		Directory.CreateDirectory(directory);
		File.WriteAllText(file, "content");

		Assert.IsTrue(CommandUtils.CopyDirectory_NoExceptions(directory, directory + Path.DirectorySeparatorChar));
		Assert.AreEqual("content", File.ReadAllText(file));
	}

	private string _directory = null!;
}
