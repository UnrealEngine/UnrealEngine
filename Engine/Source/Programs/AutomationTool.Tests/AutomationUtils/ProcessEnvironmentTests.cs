// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace AutomationTool.Tests.AutomationUtils;

[TestClass]
public class ProcessEnvironmentTests
{
	[TestMethod]
	public void MissingAndEmptyInputsProduceIndependentEmptyDictionaries()
	{
		Dictionary<string, string> first = ProcessEnvironment.Parse(null);
		Dictionary<string, string> second = ProcessEnvironment.Parse(" ; ; ");
		Assert.AreEqual(0, first.Count);
		Assert.AreEqual(0, second.Count);
		first["ONLY_FIRST"] = "value";
		Assert.AreEqual(0, second.Count);
	}

	[TestMethod]
	public void InlineEntriesPreserveExistingParsingRules()
	{
		Dictionary<string, string> actual = ProcessEnvironment.Parse(" A = first ; ; EMPTY= ; A=last; VALUE=a=b=c;lower=x;LOWER=y;");
		Assert.AreEqual(5, actual.Count);
		Assert.AreEqual("last", actual["A"]);
		Assert.AreEqual(String.Empty, actual["EMPTY"]);
		Assert.AreEqual("a=b=c", actual["VALUE"]);
		Assert.AreEqual("x", actual["lower"]);
		Assert.AreEqual("y", actual["LOWER"]);
	}

	[TestMethod]
	public void FileOverridesInlineValuesAndHandlesCrLfAndBlankLines()
	{
		DirectoryInfo directory = Directory.CreateTempSubdirectory("ProcessEnvironmentTests ");
		try
		{
			FileReference file = new(Path.Combine(directory.FullName, "environment.txt"));
			FileReference.WriteAllText(file, "\r\n A = from file \r\nVALUE=a=b;c\nEMPTY=\n\nLAST=no-newline");
			Dictionary<string, string> actual = ProcessEnvironment.Parse("A=inline;INLINE=retained;EMPTY=remove-me", file);
			Assert.AreEqual("from file", actual["A"]);
			Assert.AreEqual("retained", actual["INLINE"]);
			Assert.AreEqual("a=b;c", actual["VALUE"]);
			Assert.AreEqual(String.Empty, actual["EMPTY"]);
			Assert.AreEqual("no-newline", actual["LAST"]);
		}
		finally
		{
			directory.Delete(recursive: true);
		}
	}

	[TestMethod]
	public void MissingEqualsIsRejected()
	{
		Assert.ThrowsExactly<AutomationException>(() => ProcessEnvironment.Parse("VALID=value;INVALID"));
	}

	[TestMethod]
	public void MalformedFileIsRejected()
	{
		DirectoryInfo directory = Directory.CreateTempSubdirectory("ProcessEnvironmentTests ");
		try
		{
			FileReference file = new(Path.Combine(directory.FullName, "environment.txt"));
			FileReference.WriteAllText(file, "VALID=value\nINVALID\n");
			Assert.ThrowsExactly<AutomationException>(() => ProcessEnvironment.Parse(null, file));
		}
		finally
		{
			directory.Delete(recursive: true);
		}
	}
}
