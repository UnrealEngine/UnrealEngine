// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace EpicGames.Build.Tests;

[TestClass]
public class DotnetProjectInfoTests
{
	[TestMethod]
	public void TestParseOwnProject()
	{
		FileReference ownProjectPath = GetOwnProjectPath();
		DotnetProjectInfo projectInfo = DotnetProjectInfo.Read(ownProjectPath, new Dictionary<string, string>());

		// Test properties from the Directory.Build.props file
		CollectionAssert.Contains(projectInfo.Properties.Keys.ToList(), "IsPackable");
		Assert.AreEqual(projectInfo.Properties["IsPackable"], "false");
	}

	[TestMethod]
	public void TestCanParseSameProjectRepeatedly()
	{
		FileReference ownProjectPath = GetOwnProjectPath();
		_ = DotnetProjectInfo.Read(ownProjectPath, new Dictionary<string, string>());
		_ = DotnetProjectInfo.Read(ownProjectPath, new Dictionary<string, string>());
		_ = DotnetProjectInfo.Read(ownProjectPath, new Dictionary<string, string>());
	}

	private static FileReference GetOwnProjectPath()
	{
		DirectoryReference? searchDirectory = new DirectoryReference(Assembly.GetExecutingAssembly().Location);
		FileReference? maybeOwnProjectPath = null;
		while (searchDirectory is not null)
		{
			maybeOwnProjectPath = FileReference.Combine(searchDirectory, "EpicGames.Build.Tests.csproj");
			if (FileReference.Exists(maybeOwnProjectPath))
			{
				break;
			}

			searchDirectory = searchDirectory.ParentDirectory;
			maybeOwnProjectPath = null;
		}

		if (maybeOwnProjectPath is null)
		{
			Assert.Inconclusive("Could not find own project file to test");
		}

		return maybeOwnProjectPath;
	}
}
