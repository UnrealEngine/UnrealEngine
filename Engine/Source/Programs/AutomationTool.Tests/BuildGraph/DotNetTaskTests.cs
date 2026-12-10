// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using System.Xml.Linq;
using AutomationTool.Tasks;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace AutomationTool.Tests.BuildGraph;

[TestClass]
public class DotNetTaskTests
{
	[TestMethod]
	public void XmlContractRetainsParametersAndDefaults()
	{
		DotNetTaskParameters parameters = new();
		Assert.AreEqual(1, parameters.ErrorLevel);
		TaskElementAttribute element = typeof(DotNetTask).GetCustomAttribute<TaskElementAttribute>()!;
		Assert.AreEqual("DotNet", element.Name);
		Assert.AreEqual(typeof(BgTaskImpl), typeof(DotNetTask).BaseType);
		CollectionAssert.AreEquivalent(
			new[] { "Arguments", "BaseDir", "Environment", "EnvironmentFile", "ErrorLevel", "DotNetPath" },
			typeof(DotNetTaskParameters).GetProperties().Select(x => x.Name).ToArray());
		foreach (PropertyInfo property in typeof(DotNetTaskParameters).GetProperties())
		{
			Assert.IsTrue(property.GetCustomAttribute<TaskParameterAttribute>()!.Optional);
		}
	}

	[TestMethod]
	public void XmlSerializationPreservesRawArgumentsAndAllParameters()
	{
		DotNetTaskParameters parameters = new()
		{
			Arguments = "test \"project with spaces.csproj\" --filter TestCategory=CIS",
			BaseDir = "relative directory",
			Environment = "FIRST=inline;SECOND=value",
			EnvironmentFile = "environment file.txt",
			ErrorLevel = 2,
			DotNetPath = new FileReference(Path.Combine(Path.GetTempPath(), "custom dotnet", "dotnet.exe")),
		};
		DotNetTask task = new(parameters);
		XElement xml = XElement.Parse(task.GetTraceString());
		Assert.AreEqual("DotNet", xml.Name.LocalName);
		foreach (PropertyInfo property in typeof(DotNetTaskParameters).GetProperties())
		{
			Assert.AreEqual(property.GetValue(parameters)?.ToString(), xml.Attribute(property.Name)?.Value);
		}
		Assert.IsFalse(task.FindConsumedTagNames().Any());
		Assert.IsFalse(task.FindProducedTagNames().Any());
	}

	[TestMethod]
	public async Task ExplicitExecutableIsForwardedAndFailureDoesNotChangeProductsOrTags()
	{
		FileReference missingFile = new(Path.Combine(Path.GetTempPath(), Guid.NewGuid().ToString("N"), "dotnet.exe"));
		DotNetTask task = new(new DotNetTaskParameters { DotNetPath = missingFile });
		HashSet<FileReference> products = [missingFile];
		Dictionary<string, HashSet<FileReference>> tags = new() { ["#Existing"] = [missingFile] };

		AutomationException exception = await Assert.ThrowsExactlyAsync<AutomationException>(() => task.ExecuteAsync(null!, products, tags));

		StringAssert.Contains(exception.Message, missingFile.FullName);
		CollectionAssert.AreEquivalent(new[] { missingFile }, products.ToArray());
		Assert.AreEqual(1, tags.Count);
		CollectionAssert.AreEquivalent(new[] { missingFile }, tags["#Existing"].ToArray());
	}

	[TestMethod]
	public async Task AbsoluteEnvironmentFileIsReadThroughSharedParser()
	{
		DirectoryInfo directory = Directory.CreateTempSubdirectory("DotNetTaskTests ");
		try
		{
			FileReference file = new(Path.Combine(directory.FullName, "environment.txt"));
			FileReference.WriteAllText(file, "INVALID");
			DotNetTask task = new(new DotNetTaskParameters { EnvironmentFile = file.FullName });
			AutomationException exception = await Assert.ThrowsExactlyAsync<AutomationException>(() => task.ExecuteAsync(null!, [], new()));
			StringAssert.Contains(exception.Message, "Missing value in environment variable string");
		}
		finally
		{
			directory.Delete(recursive: true);
		}
	}
}
