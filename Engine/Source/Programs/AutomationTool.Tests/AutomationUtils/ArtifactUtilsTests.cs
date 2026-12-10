// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Compute;
using EpicGames.Horde.Logs;
using EpicGames.Horde.Projects;
using EpicGames.Horde.Secrets;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Bundles;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Tools;
using EpicGames.Horde.Utilities;
using Grpc.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace AutomationTool.Tests.AutomationUtils;

[TestClass]
public class ArtifactUtilsTests
{
	static readonly ArtifactName s_name = new("test-artifact");
	static readonly ArtifactType s_type = new("step-saved");
	static readonly StreamId s_streamId = new("test-main");
	static readonly CommitId s_commitId = CommitId.FromPerforceChange(1234);

	private DirectoryReference _directory = null!;

	[TestInitialize]
	public void Initialize() => _directory = new DirectoryReference(Directory.CreateTempSubdirectory("ArtifactUtilsTests ").FullName);

	[TestCleanup]
	public void Cleanup() => Directory.Delete(_directory.FullName, recursive: true);

	[TestMethod]
	public async Task CreateArtifactUploadsFilesRelativeToBaseDirAndForwardsArtifactInfo()
	{
		DirectoryReference baseDir = DirectoryReference.Combine(_directory, "Output");
		FileReference rootFile = WriteFile(baseDir, "report.html", "<html/>");
		FileReference nestedFile = WriteFile(baseDir, "pages/module.html", "module");

		FakeArtifactCollection artifacts = new();
		IArtifact artifact = await CommandUtils.CreateArtifactAsync(s_name, s_type, baseDir, [rootFile, nestedFile], description: "Test description", streamId: s_streamId, commitId: s_commitId, keys: ["first", "second"], metadata: ["category=Test"], hordeClient: new FakeHordeClient(artifacts));

		FakeArtifactBuilder builder = artifacts.Builders.Single();
		Assert.AreEqual(builder.Id, artifact.Id);
		Assert.AreEqual(s_name, builder.Name);
		Assert.AreEqual(s_type, builder.Type);
		Assert.AreEqual("Test description", builder.Description);
		Assert.AreEqual(s_streamId, builder.StreamId);
		Assert.AreEqual(s_commitId.Name, builder.RequestedCommitId.Name);
		CollectionAssert.AreEqual(ExpectedKeys("first", "second"), builder.Keys.ToList());
		CollectionAssert.AreEqual(new[] { "category=Test" }, builder.Metadata.ToList());
		Assert.IsFalse(builder.Aliases.Any());

		DirectoryNode root = await artifact.Content.ReadBlobAsync();
		Assert.IsTrue(root.TryGetFileEntry("report.html", out _));
		Assert.IsTrue(root.TryGetDirectoryEntry("pages", out DirectoryEntry? pages));
		DirectoryNode pagesNode = await pages!.Handle.ReadBlobAsync();
		Assert.IsTrue(pagesNode.TryGetFileEntry("module.html", out _));
	}

	[TestMethod]
	public async Task CreateArtifactRejectsFilesOutsideBaseDirBeforeContactingHorde()
	{
		DirectoryReference baseDir = DirectoryReference.Combine(_directory, "Output");
		FileReference insideFile = WriteFile(baseDir, "inside.txt", "inside");
		FileReference outsideFile = WriteFile(_directory, "outside.txt", "outside");

		FakeArtifactCollection artifacts = new();
		AutomationException exception = await Assert.ThrowsExactlyAsync<AutomationException>(() => CommandUtils.CreateArtifactAsync(s_name, s_type, baseDir, [insideFile, outsideFile], streamId: s_streamId, commitId: s_commitId, hordeClient: new FakeHordeClient(artifacts)));

		StringAssert.Contains(exception.Message, s_name.ToString());
		Assert.AreEqual(0, artifacts.Builders.Count);
	}

	[TestMethod]
	public async Task CreateSummaryArtifactSubstitutesTokensAndWritesReport()
	{
		DirectoryReference baseDir = DirectoryReference.Combine(_directory, "Output");
		FileReference reportFile = WriteFile(baseDir, "report.html", "<html/>");
		DirectoryReference reportDir = DirectoryReference.Combine(_directory, "Logs");
		DirectoryReference.CreateDirectory(reportDir);

		FakeArtifactCollection artifacts = new();
		IArtifact artifact = await CommandUtils.CreateSummaryArtifactAsync(s_name, s_type, baseDir, [reportFile], "Upload Size", "[Open]({HordeUrl}/api/v2/artifacts/{ArtifactId}/browse/report.html) {ArtifactId}", reportPlacement: "Details", streamId: s_streamId, commitId: s_commitId, hordeClient: new FakeHordeClient(artifacts), reportDir: reportDir);

		Assert.AreEqual(artifacts.Builders.Single().Id, artifact.Id);

		string hordeUrl = (HordeEnvVars.HordeUrl?.ToString() ?? "").TrimEnd('/');
		string expectedText = $"[Open]({hordeUrl}/api/v2/artifacts/{artifact.Id}/browse/report.html) {artifact.Id}";
		Assert.AreEqual(expectedText, await FileReference.ReadAllTextAsync(FileReference.Combine(reportDir, "Upload Size.md")));

		using JsonDocument descriptor = JsonDocument.Parse(await FileReference.ReadAllTextAsync(FileReference.Combine(reportDir, "Upload Size.report.json")));
		Assert.AreEqual("Job", descriptor.RootElement.GetProperty("scope").GetString());
		Assert.AreEqual("Details", descriptor.RootElement.GetProperty("placement").GetString());
	}

	[TestMethod]
	public async Task CreateSummaryArtifactDoesNotWriteReportWhenUploadFails()
	{
		DirectoryReference baseDir = DirectoryReference.Combine(_directory, "Output");
		FileReference outsideFile = WriteFile(_directory, "outside.txt", "outside");
		DirectoryReference reportDir = DirectoryReference.Combine(_directory, "Logs");
		DirectoryReference.CreateDirectory(reportDir);

		await Assert.ThrowsExactlyAsync<AutomationException>(() => CommandUtils.CreateSummaryArtifactAsync(s_name, s_type, baseDir, [outsideFile], "Upload Size", "{ArtifactId}", streamId: s_streamId, commitId: s_commitId, hordeClient: new FakeHordeClient(new FakeArtifactCollection()), reportDir: reportDir));

		Assert.IsFalse(DirectoryReference.EnumerateFiles(reportDir).Any());
	}

	[TestMethod]
	public async Task CreateHordeReportWritesMarkdownAndDescriptor()
	{
		await CommandUtils.CreateHordeReportAsync("Upload Size", "Job", "Summary", "[Open](</api/v2/artifacts/abc/browse/report.html>)", _directory);

		FileReference textFile = FileReference.Combine(_directory, "Upload Size.md");
		Assert.AreEqual("[Open](</api/v2/artifacts/abc/browse/report.html>)", await FileReference.ReadAllTextAsync(textFile));

		using JsonDocument descriptor = JsonDocument.Parse(await FileReference.ReadAllTextAsync(FileReference.Combine(_directory, "Upload Size.report.json")));
		Assert.AreEqual("Job", descriptor.RootElement.GetProperty("scope").GetString());
		Assert.AreEqual("Upload Size", descriptor.RootElement.GetProperty("name").GetString());
		Assert.AreEqual("Summary", descriptor.RootElement.GetProperty("placement").GetString());
		Assert.AreEqual("Upload Size.md", descriptor.RootElement.GetProperty("fileName").GetString());
	}

	static FileReference WriteFile(DirectoryReference baseDir, string relativePath, string contents)
	{
		FileReference file = FileReference.Combine(baseDir, relativePath);
		DirectoryReference.CreateDirectory(file.Directory);
		FileReference.WriteAllText(file, contents);
		return file;
	}

	static List<string> ExpectedKeys(params string[] keys)
	{
		// Keys for the current Horde job and step are appended automatically when running under Horde
		List<string> expected = [.. keys];
		string? jobId = HordeEnvVars.JobId;
		if (!String.IsNullOrEmpty(jobId))
		{
			expected.Add($"job:{jobId}");
			string? stepId = HordeEnvVars.StepId;
			if (!String.IsNullOrEmpty(stepId))
			{
				expected.Add($"job:{jobId}/step:{stepId}");
			}
		}
		return expected;
	}

	sealed class FakeArtifactCollection : IArtifactCollection
	{
		public BundleStorageNamespace Storage { get; } = BundleStorageNamespace.CreateInMemory(NullLogger.Instance);
		public List<FakeArtifactBuilder> Builders { get; } = [];

		public Task<IArtifactBuilder> CreateAsync(ArtifactName name, ArtifactType type, string? description, StreamId streamId, CommitId commitId, IEnumerable<string> keys, IEnumerable<string> metadata, CancellationToken cancellationToken = default)
		{
			FakeArtifactBuilder builder = new(Storage, name, type, description, streamId, commitId, keys.ToList(), metadata.ToList());
			Builders.Add(builder);
			return Task.FromResult<IArtifactBuilder>(builder);
		}

		public IAsyncEnumerable<IArtifact> FindAsync(ArtifactId[]? ids = null, StreamId? streamId = null, CommitId? minCommitId = null, CommitId? maxCommitId = null, ArtifactName? name = null, ArtifactType? type = null, IEnumerable<string>? keys = null, int maxResults = 100, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public Task<IArtifact?> GetAsync(ArtifactId artifactId, CancellationToken cancellationToken = default) => throw new NotSupportedException();
	}

	sealed class FakeArtifactBuilder(IStorageNamespace storage, ArtifactName name, ArtifactType type, string? description, StreamId streamId, CommitId commitId, IReadOnlyList<string> keys, IReadOnlyList<string> metadata) : IArtifactBuilder
	{
		public ArtifactId Id { get; } = ArtifactId.Parse("65f0a1b2c3d4e5f6a7b8c9d0");
		public ArtifactName Name => name;
		public ArtifactType Type => type;
		public string? Description => description;
		public StreamId StreamId => streamId;
		public CommitIdWithOrder CommitId { get; } = new CommitIdWithOrder(commitId.Name, 0);
		public CommitId RequestedCommitId => commitId;
		public IReadOnlyList<string> Keys => keys;
		public IReadOnlyList<string> Metadata => metadata;
		public NamespaceId NamespaceId { get; } = new("horde-artifacts");
		public RefName RefName { get; } = new("test-ref");
		public List<string> Aliases { get; } = [];

		public IBlobWriter CreateBlobWriter() => storage.CreateBlobWriter();

		public Task AddAliasAsync(string name, IBlobRef handle, int rank = 0, ReadOnlyMemory<byte> data = default, CancellationToken cancellationToken = default)
		{
			Aliases.Add(name);
			return Task.CompletedTask;
		}

		public Task<IArtifact> CompleteAsync(IHashedBlobRef blobRef, CancellationToken cancellationToken = default)
			=> Task.FromResult<IArtifact>(new FakeArtifact(this, blobRef.ForType<DirectoryNode>()));
	}

	sealed class FakeArtifact(FakeArtifactBuilder builder, IBlobRef<DirectoryNode> content) : IArtifact
	{
		public ArtifactId Id => builder.Id;
		public ArtifactName Name => builder.Name;
		public ArtifactType Type => builder.Type;
		public string? Description => builder.Description;
		public StreamId StreamId => builder.StreamId;
		public CommitIdWithOrder CommitId => builder.CommitId;
		public IReadOnlyList<string> Keys => builder.Keys;
		public IReadOnlyList<string> Metadata => builder.Metadata;
		public NamespaceId NamespaceId => builder.NamespaceId;
		public RefName RefName => builder.RefName;
		public DateTime CreatedAtUtc { get; } = DateTime.UtcNow;
		public IBlobRef<DirectoryNode> Content => content;
		public Task DeleteAsync(CancellationToken cancellationToken) => throw new NotSupportedException();
	}

	sealed class FakeHordeClient(IArtifactCollection artifacts) : IHordeClient
	{
		public Uri ServerUrl { get; } = new("https://horde.example.com");
		public IArtifactCollection Artifacts => artifacts;
		public IComputeClient Compute => throw new NotSupportedException();
		public IProjectCollection Projects => throw new NotSupportedException();
		public ISecretCollection Secrets => throw new NotSupportedException();
		public IToolCollection Tools => throw new NotSupportedException();

		public event Action? OnAccessTokenStateChanged { add { } remove { } }

		public Task<bool> LoginAsync(bool interactive, CancellationToken cancellationToken) => throw new NotSupportedException();
		public bool HasValidAccessToken() => throw new NotSupportedException();
		public Task<string?> GetAccessTokenAsync(bool interactive, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public Task<TClient> CreateGrpcClientAsync<TClient>(CancellationToken cancellationToken = default) where TClient : ClientBase<TClient> => throw new NotSupportedException();
		public HordeHttpClient CreateHttpClient() => throw new NotSupportedException();
		public IStorageNamespace GetStorageNamespace(string relativePath, string? accessToken = null) => throw new NotSupportedException();
		public IServerLogger CreateServerLogger(LogId logId, LogLevel minimumLevel = LogLevel.Information) => throw new NotSupportedException();
	}
}
