// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Commits;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Projects;
using EpicGames.Horde.Streams;
using EpicGames.Perforce;
using HordeServer.Jobs;
using HordeServer.Projects;
using HordeServer.Server;
using HordeServer.Streams;
using Microsoft.AspNetCore.Mvc;

namespace HordeServer.Tests.Jobs;

/// <summary>
/// Tests that a preflight job created from a shelved change carries a fingerprint of the shelved
/// content, so tooling can tell whether a user's shelf has drifted since the preflight ran.
/// </summary>
[TestClass]
public class ShelfFingerprintReportTests : BuildTestSetup
{
	const string MetadataPrefix = "ShelfFingerprint=";

	const string PathA = "//depot/main/Source/Foo.cpp";
	const string PathB = "//depot/main/Source/Bar.cpp";
	const string PathGone = "//depot/main/Source/Gone.cpp";

	const string DigestA = "C3A32D01AF44F245C593E2BF09F69B95";
	const string DigestB = "0123456789ABCDEF0123456789ABCDEF";

	// Golden values shared with the editor side; see EpicGames.Perforce.Tests.ShelfFingerprintTests.
	const string SingleFileFingerprint = "v1:D392F92225C1E4D8:1";
	const string TwoFileFingerprint = "v1:FF58673546F5632D:2";
	const string SingleFilePlusTwoDeletesFingerprint = "v1:C4D371994721B308:3";

	static readonly StreamId s_streamId = new StreamId("ue5-main");
	static readonly TemplateId s_templateId = new TemplateId("template1");

	static ShelfFingerprintFile File(string depotPath, string? digest, FileAction action = FileAction.Edit)
	{
		return new ShelfFingerprintFile(depotPath, action, digest);
	}

	async Task SetUpStreamAsync(string vcs = "Perforce")
	{
		StreamConfig streamConfig = new StreamConfig { Id = s_streamId, VCS = vcs };
		streamConfig.Templates.Add(new TemplateRefConfig { Id = s_templateId, Name = "Test Template 1" });

		ProjectConfig projectConfig = new ProjectConfig { Id = new ProjectId("ue5") };
		projectConfig.Streams.Add(streamConfig);

		BuildConfig buildConfig = new BuildConfig();
		buildConfig.Projects.Add(projectConfig);

		GlobalConfig globalConfig = new GlobalConfig();
		globalConfig.Plugins.AddBuildConfig(buildConfig);

		await SetConfigAsync(globalConfig);
	}

	async Task<IJob> CreatePreflightJobAsync(int? preflightChange)
	{
		CreateJobRequest request = new CreateJobRequest(s_streamId, s_templateId);
		request.CommitId = CommitIdWithOrder.FromPerforceChange(123);
		if (preflightChange != null)
		{
			request.PreflightCommitId = CommitId.FromPerforceChange(preflightChange.Value);
		}

		ActionResult<CreateJobResponse> result = await JobsController.CreateJobAsync(request);
		Assert.IsNotNull(result.Value);

		return Deref(await JobCollection.GetAsync(JobId.Parse(result.Value!.Id)));
	}

	static string? FindFingerprintMetadata(IJob job)
	{
		return job.Metadata.FirstOrDefault(x => x.StartsWith(MetadataPrefix, StringComparison.Ordinal))?.Substring(MetadataPrefix.Length);
	}

	[TestMethod]
	public async Task AttachesFingerprintMetadataToPreflightJobAsync()
	{
		await SetUpStreamAsync();
		PerforceService.AddShelf(1000, new[] { File(PathA, DigestA), File(PathB, DigestB) });

		IJob job = await CreatePreflightJobAsync(1000);

		string? fingerprint = FindFingerprintMetadata(job);
		Assert.AreEqual(TwoFileFingerprint, fingerprint);
	}

	[TestMethod]
	public async Task NoMetadataWhenJobIsNotAPreflightAsync()
	{
		await SetUpStreamAsync();

		IJob job = await CreatePreflightJobAsync(null);

		Assert.IsNull(FindFingerprintMetadata(job));
	}

	[TestMethod]
	public async Task NoMetadataWhenShelfCouldNotBeFingerprintedAsync()
	{
		await SetUpStreamAsync();

		// A shelf that validates but yields no fingerprint must produce no metadata at all. Absent metadata
		// is the signal for "unknown"; a partial one would compare as unchanged and be worse than nothing.
		PerforceService.AddShelfWithoutFingerprint(1001);

		IJob job = await CreatePreflightJobAsync(1001);

		Assert.IsNull(FindFingerprintMetadata(job));
	}

	[TestMethod]
	public async Task FingerprintChangesWhenShelvedContentChangesAsync()
	{
		await SetUpStreamAsync();

		PerforceService.AddShelf(1002, new[] { File(PathA, DigestA), File(PathB, DigestB) });
		IJob before = await CreatePreflightJobAsync(1002);

		// Same paths, but one file's contents have been reshelved.
		PerforceService.AddShelf(1003, new[] { File(PathA, DigestA), File(PathB, DigestA) });
		IJob after = await CreatePreflightJobAsync(1003);

		string? beforeFingerprint = FindFingerprintMetadata(before);
		string? afterFingerprint = FindFingerprintMetadata(after);

		Assert.IsNotNull(beforeFingerprint);
		Assert.IsNotNull(afterFingerprint);
		Assert.AreNotEqual(beforeFingerprint, afterFingerprint, "Reshelving different content must change the fingerprint");
	}

	[TestMethod]
	public async Task FingerprintIsStableForUnchangedShelfAsync()
	{
		await SetUpStreamAsync();

		PerforceService.AddShelf(1004, new[] { File(PathA, DigestA), File(PathB, DigestB) });
		IJob first = await CreatePreflightJobAsync(1004);

		// Same contents, reported in a different order, as p4 is free to do.
		PerforceService.AddShelf(1005, new[] { File(PathB, DigestB), File(PathA, DigestA) });
		IJob second = await CreatePreflightJobAsync(1005);

		Assert.AreEqual(TwoFileFingerprint, FindFingerprintMetadata(first));
		Assert.AreEqual(TwoFileFingerprint, FindFingerprintMetadata(second));
	}

	[TestMethod]
	public async Task DeletedFilesChangeTheFingerprintAsync()
	{
		await SetUpStreamAsync();

		PerforceService.AddShelf(1006, new[] { File(PathA, DigestA) });
		IJob withoutDelete = await CreatePreflightJobAsync(1006);

		// A shelf that also deletes a file must not report the same fingerprint as one that never
		// touched it: the delete still needs to be visible as a change to the shelf.
		PerforceService.AddShelf(1007, new[] { File(PathA, DigestA), File(PathGone, null, FileAction.Delete), File(PathGone, null, FileAction.MoveDelete) });
		IJob withDelete = await CreatePreflightJobAsync(1007);

		string? withoutDeleteFingerprint = FindFingerprintMetadata(withoutDelete);
		string? withDeleteFingerprint = FindFingerprintMetadata(withDelete);

		Assert.AreEqual(SingleFileFingerprint, withoutDeleteFingerprint);
		Assert.AreEqual(SingleFilePlusTwoDeletesFingerprint, withDeleteFingerprint);
		Assert.AreNotEqual(withoutDeleteFingerprint, withDeleteFingerprint);
	}

	[TestMethod]
	public async Task WritingFingerprintTwiceAppendsRatherThanUpsertsAsync()
	{
		await SetUpStreamAsync();
		PerforceService.AddShelf(1008, new[] { File(PathA, DigestA) });

		IJob job = await CreatePreflightJobAsync(1008);
		Assert.AreEqual(SingleFileFingerprint, FindFingerprintMetadata(job));

		// Metadata uses AddToSetEach, which has no upsert-by-key semantics: writing the same key again
		// leaves both entries rather than replacing the first.
		await JobService.UpdateMetadataAsync(job.Id, jobMetadata: new List<string> { $"ShelfFingerprint={TwoFileFingerprint}" });

		IJob updated = Deref(await JobCollection.GetAsync(job.Id));
		List<string> fingerprintEntries = updated.Metadata.Where(x => x.StartsWith(MetadataPrefix, StringComparison.Ordinal)).ToList();
		Assert.AreEqual(2, fingerprintEntries.Count);
	}
}
