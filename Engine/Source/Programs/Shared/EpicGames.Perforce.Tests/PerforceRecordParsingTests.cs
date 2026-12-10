// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using static EpicGames.Perforce.Tests.PerforceTestRecords;

namespace EpicGames.Perforce.Tests;

/// <summary>
/// Tests for parsing typed records from the marshalled byte stream that 'p4 -G' produces.
/// </summary>
[TestClass]
public class PerforceRecordParsingTests
{
	/// <summary>
	/// Parses data that holds exactly one record
	/// </summary>
	/// <typeparam name="T">Type of record to parse</typeparam>
	/// <param name="data">Marshalled record data</param>
	/// <returns>The parsed record</returns>
	static async Task<T> ParseSingleAsync<T>(byte[] data) where T : class
	{
		await using TestPerforceOutput output = new(data);
		List<PerforceResponse> responses = await output.ReadResponsesAsync(typeof(T), CancellationToken.None);
		Assert.AreEqual(1, responses.Count);
		return new PerforceResponse<T>(responses[0]).Data;
	}

	[TestMethod]
	public async Task FlagsEnumReadsEveryWordAsync()
	{
		byte[] data = Record("code", "stat", "client", "ws", "Owner", "someone", "Update", "1793290358", "Access", "1793290358", "Root", "D:\\ws", "Options", "allwrite noclobber nocompress unlocked nomodtime normdir noaltsync", "SubmitOptions", "submitunchanged", "LineEnd", "local");
		ClientsRecord record = await ParseSingleAsync<ClientsRecord>(data);

		Assert.AreEqual(ClientOptions.AllWrite | ClientOptions.NoClobber | ClientOptions.NoCompress | ClientOptions.Unlocked | ClientOptions.NoModTime | ClientOptions.NoRmdir | ClientOptions.NoAltSync, record.Options);
	}

	[TestMethod]
	public async Task StreamOptionsAreParsedAsync()
	{
		StreamRecord noFlow = await ParseSingleAsync<StreamRecord>(Record("code", "stat", "Stream", "//Depot/Main", "Name", "Main", "Owner", "someone", "Options", "allsubmit locked notoparent nofromparent mergedown", "Paths0", "share ..."));
		Assert.AreEqual(StreamOptions.AllSubmit | StreamOptions.Locked | StreamOptions.NoToParent | StreamOptions.NoFromParent | StreamOptions.MergeDown, noFlow.Options);

		StreamRecord flow = await ParseSingleAsync<StreamRecord>(Record("code", "stat", "Stream", "//Depot/Release", "Name", "Release", "Owner", "someone", "Options", "ownersubmit unlocked toparent fromparent mergeany", "Paths0", "share ..."));
		Assert.AreEqual(StreamOptions.OwnerSubmit | StreamOptions.Unlocked | StreamOptions.ToParent | StreamOptions.FromParent | StreamOptions.MergeAny, flow.Options);
	}

	[TestMethod]
	public async Task LabelsRecordIsParsedAsync()
	{
		byte[] data = Record("code", "stat", "label", "autolbl", "Update", "1793290894", "Access", "1793290894", "Owner", "someone", "Options", "locked noautoreload", "Revision", "@5", "Description", "Created by someone.\n");
		LabelsRecord record = await ParseSingleAsync<LabelsRecord>(data);

		Assert.AreEqual("autolbl", record.Name);
		Assert.AreEqual("someone", record.Owner);
		Assert.AreEqual(LabelOptions.Locked | LabelOptions.NoAutoReload, record.Options);
		Assert.AreEqual("@5", record.Revision);
		Assert.AreEqual(DateTimeOffset.FromUnixTimeSeconds(1793290894).UtcDateTime, record.Update);
	}

	[TestMethod]
	public async Task LabelRecordIsParsedAsync()
	{
		byte[] data = Record("code", "stat", "Label", "lbl1", "Update", "2026/10/29 16:12:38", "Access", "2026/10/29 16:12:38", "Owner", "someone", "Description", "Test label\n", "Options", "unlocked autoreload", "View0", "//depot/a/...", "View1", "//depot/b/...");
		LabelRecord record = await ParseSingleAsync<LabelRecord>(data);

		Assert.AreEqual("lbl1", record.Name);
		Assert.AreEqual(LabelOptions.Unlocked | LabelOptions.AutoReload, record.Options);
		Assert.IsNull(record.Revision);
		Assert.IsTrue(record.View.SequenceEqual(["//depot/a/...", "//depot/b/..."]));
	}

	[TestMethod]
	public async Task LabelRecordRevisionQuotesAreRemovedAsync()
	{
		LabelRecord record = await ParseSingleAsync<LabelRecord>(Record("code", "stat", "Label", "alias", "Owner", "someone", "Options", "unlocked noautoreload", "Revision", "\"#head\""));

		Assert.AreEqual("#head", record.Revision);
	}

	[TestMethod]
	public async Task LabelSyncRecordIsParsedAsync()
	{
		byte[] data = Record("code", "stat", "depotFile", "//depot/a/file.txt", "rev", "3", "action", "updated");
		LabelSyncRecord record = await ParseSingleAsync<LabelSyncRecord>(data);

		Assert.AreEqual("//depot/a/file.txt", record.DepotFile);
		Assert.AreEqual(3, record.Revision);
		Assert.AreEqual(LabelSyncAction.Updated, record.Action);
	}

	[TestMethod]
	public async Task InterchangesRecordIsParsedAsync()
	{
		byte[] data = Record("code", "stat", "change", "59515916", "time", "1792591080", "user", "someone", "client", "someone_ws", "desc", "Full description\n", "depotFile0", "//depot/a/file.cs", "rev0", "1", "action0", "add", "type0", "text", "depotFile1", "//depot/a/other.cs", "rev1", "4", "action1", "integrate", "type1", "text+x");
		InterchangesRecord record = await ParseSingleAsync<InterchangesRecord>(data);

		Assert.AreEqual(59515916, record.Number);
		Assert.AreEqual("someone", record.User);
		Assert.AreEqual("someone_ws", record.Client);
		Assert.AreEqual(2, record.Files.Count);
		Assert.AreEqual("//depot/a/other.cs", record.Files[1].DepotFile);
		Assert.AreEqual(4, record.Files[1].Revision);
		Assert.AreEqual(FileAction.Integrate, record.Files[1].Action);
		Assert.AreEqual("text+x", record.Files[1].Type);
	}
}
