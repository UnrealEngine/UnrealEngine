// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using System.Text;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using static EpicGames.Perforce.Tests.PerforceTestRecords;

namespace EpicGames.Perforce.Tests;

/// <summary>
/// Tests for the arguments the label, labels, labelsync, tag and interchanges wrappers pass to p4.
/// </summary>
[TestClass]
public class PerforceLabelCommandTests
{
	static byte[] SavedResponse() => Record("code", "info", "data", "Label lbl saved.");

	[TestMethod]
	public async Task UpdateLabelQuotesHashRevisionAsync()
	{
		using TestPerforceConnection connection = new(SavedResponse());
		await connection.UpdateLabelAsync(UpdateLabelOptions.Global, new LabelRecord("lbl", "someone") { Revision = "#head" });

		Assert.AreEqual("label", connection.LastCommand);
		Assert.IsTrue(connection.Arguments.SequenceEqual(["-i", "-g"]));

		byte[]? input = connection.InputData;
		Assert.IsNotNull(input);
		string inputText = Encoding.UTF8.GetString(input);
		StringAssert.Contains(inputText, "\"#head\"", StringComparison.Ordinal);
		StringAssert.Contains(inputText, "someone", StringComparison.Ordinal);
	}

	[TestMethod]
	public async Task RevisionWithoutHashIsNotQuotedAsync()
	{
		using TestPerforceConnection connection = new(SavedResponse());
		await connection.CreateLabelAsync(UpdateLabelOptions.None, new LabelRecord("lbl", "someone") { Revision = "@5" });

		Assert.IsTrue(connection.Arguments.SequenceEqual(["-i"]));

		byte[]? input = connection.InputData;
		Assert.IsNotNull(input);
		string inputText = Encoding.UTF8.GetString(input);
		StringAssert.Contains(inputText, "@5", StringComparison.Ordinal);
		Assert.IsFalse(inputText.Contains("\"@5\"", StringComparison.Ordinal));
	}

	[TestMethod]
	public async Task LabelsArgumentsAsync()
	{
		using TestPerforceConnection connection = new([]);

		await connection.TryGetLabelsAsync(LabelsOptions.CaseSensitiveFilter | LabelsOptions.WithTimes, "lbl*", 5, "someone", "//depot/a.txt");
		Assert.AreEqual("labels", connection.LastCommand);
		Assert.IsTrue(connection.Arguments.SequenceEqual(["-t", "-u", "someone", "-e", "lbl*", "-m5", "//depot/a.txt"]));
		Assert.IsNull(connection.FileArguments);

		await connection.TryGetLabelsAsync(LabelsOptions.None, "lbl*");
		Assert.IsTrue(connection.Arguments.SequenceEqual(["-E", "lbl*"]));
	}

	[TestMethod]
	public async Task LabelSyncPassesFileArgumentsOnlyWhenGivenAsync()
	{
		using TestPerforceConnection connection = new([]);

		await connection.TryLabelSyncAsync(LabelSyncOptions.Add | LabelSyncOptions.PreviewOnly, "lbl", FileSpecList.Empty).ToListAsync();
		Assert.AreEqual("labelsync", connection.LastCommand);
		Assert.IsTrue(connection.Arguments.SequenceEqual(["-a", "-n", "-l", "lbl"]));
		Assert.IsNull(connection.FileArguments);

		await connection.TryLabelSyncAsync(LabelSyncOptions.None, "lbl", "//depot/a.txt#3").ToListAsync();
		Assert.IsNotNull(connection.FileArguments);
		Assert.IsTrue(connection.FileArguments.SequenceEqual(["//depot/a.txt#3"]));
	}

	[TestMethod]
	public async Task TagArgumentsAsync()
	{
		using TestPerforceConnection connection = new([]);

		await connection.TryTagAsync(TagOptions.Delete | TagOptions.AutoReload, "lbl", "//depot/...").ToListAsync();
		Assert.AreEqual("tag", connection.LastCommand);
		Assert.IsTrue(connection.Arguments.SequenceEqual(["-d", "-U", "-l", "lbl"]));
		Assert.IsNotNull(connection.FileArguments);
		Assert.IsTrue(connection.FileArguments.SequenceEqual(["//depot/..."]));
	}

	[TestMethod]
	public void TagRequiresAFile()
	{
		using TestPerforceConnection connection = new([]);

		Assert.ThrowsExactly<ArgumentException>(() => connection.TryTagAsync(TagOptions.None, "lbl", FileSpecList.Empty));
	}

	[TestMethod]
	public async Task InterchangesArgumentsAsync()
	{
		using TestPerforceConnection connection = new([]);

		await connection.TryGetInterchangesAsync(InterchangesOptions.ListFiles, null, "//depot/main/...", "//depot/rel/...");
		Assert.AreEqual("interchanges", connection.LastCommand);
		Assert.IsTrue(connection.Arguments.SequenceEqual(["-f", "//depot/main/...", "//depot/rel/..."]));
		Assert.IsNull(connection.FileArguments);

		await connection.TryGetStreamInterchangesAsync(InterchangesOptions.Reverse | InterchangesOptions.IgnoreStreamFlow, "someone", "//depot/dev", "//depot/main", FileSpecList.Empty);
		Assert.IsTrue(connection.Arguments.SequenceEqual(["-r", "-F", "-u", "someone", "-S//depot/dev", "-P//depot/main"]));
		Assert.IsNull(connection.FileArguments);

		await connection.TryGetStreamInterchangesAsync(InterchangesOptions.None, null, "//depot/dev", null, "//depot/dev/a/...");
		Assert.IsTrue(connection.Arguments.SequenceEqual(["-S//depot/dev"]));
		Assert.IsNotNull(connection.FileArguments);
		Assert.IsTrue(connection.FileArguments.SequenceEqual(["//depot/dev/a/..."]));
	}
}
