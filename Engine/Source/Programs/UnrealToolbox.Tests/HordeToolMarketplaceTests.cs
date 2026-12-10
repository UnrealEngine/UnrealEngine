// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Security.Claims;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Acls;
using EpicGames.Horde;
using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Compute;
using EpicGames.Horde.Logs;
using EpicGames.Horde.Projects;
using EpicGames.Horde.Secrets;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Tools;
using Grpc.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class HordeToolMarketplaceTests
	{
		internal sealed class FakeToolCollection : IToolCollection
		{
			public int GetAllCalls { get; private set; }
			public IReadOnlyList<ITool> Tools { get; set; } = Array.Empty<ITool>();

			public Task<ITool?> GetAsync(ToolId id, CancellationToken cancellationToken = default)
				=> Task.FromResult<ITool?>(null);

			public Task<IReadOnlyList<ITool>> GetAllAsync(CancellationToken cancellationToken = default)
			{
				GetAllCalls++;
				return Task.FromResult(Tools);
			}
		}

		sealed class FakeTool : ITool
		{
			public ToolId Id { get; } = new ToolId("test-tool");
			public string Name => "Test Tool";
			public string Description => "Test tool description";
			public string? Category => null;
			public string? Group => null;
			public IReadOnlyList<string>? Platforms => null;
			public bool Public => true;
			public bool Bundled => false;
			public bool ShowInUgs => false;
			public bool ShowInDashboard => false;
			public bool ShowInToolbox => true;
			public IReadOnlyDictionary<string, string> Metadata { get; } = new Dictionary<string, string>();
			public IReadOnlyList<IToolDeployment> Deployments { get; }

			public FakeTool(params IToolDeployment[] deployments)
			{
				Deployments = deployments;
			}

			public bool Authorize(AclAction action, ClaimsPrincipal principal) => throw new NotImplementedException();
			public Task<ITool?> CreateDeploymentAsync(ToolDeploymentConfig options, Stream stream, CancellationToken cancellationToken = default) => throw new NotImplementedException();
			public Task<ITool?> CreateDeploymentAsync(ToolDeploymentConfig options, HashedBlobRefValue target, CancellationToken cancellationToken = default) => throw new NotImplementedException();
			public IStorageBackend GetStorageBackend() => throw new NotImplementedException();
			public IStorageNamespace GetStorageNamespace() => throw new NotImplementedException();
		}

		sealed class FakeToolDeployment : IToolDeployment
		{
			public ToolDeploymentId Id { get; }
			public string Version { get; }
			public ToolDeploymentState State { get; }
			public double Progress => State == ToolDeploymentState.Complete ? 1.0 : 0.0;
			public DateTime? StartedAt => null;
			public TimeSpan Duration => TimeSpan.Zero;
			public NamespaceId NamespaceId => new NamespaceId("test");
			public RefName RefName => new RefName("test");
			public IBlobRef<DirectoryNode> Content { get; }
			public string ContentMarker { get; }

			public FakeToolDeployment(string id, string version, ToolDeploymentState state, string contentMarker)
			{
				Id = ToolDeploymentId.Parse(id);
				Version = version;
				State = state;
				ContentMarker = contentMarker;
				Content = new ThrowingBlobRef(new InvalidOperationException(contentMarker));
			}

			public FakeToolDeployment(string id, IBlobRef<DirectoryNode> content)
			{
				Id = ToolDeploymentId.Parse(id);
				Version = "1.0";
				State = ToolDeploymentState.Complete;
				ContentMarker = String.Empty;
				Content = content;
			}

			public Task<IToolDeployment?> UpdateAsync(ToolDeploymentState state, CancellationToken cancellationToken = default) => throw new NotImplementedException();
			public Task<Stream> OpenZipStreamAsync(CancellationToken cancellationToken = default) => throw new NotImplementedException();
		}

		sealed class ThrowingBlobRef : IBlobRef<DirectoryNode>
		{
			readonly Exception _exception;

			public BlobSerializerOptions? SerializerOptions => null;
			public IBlobRef Innermost => this;

			public ThrowingBlobRef(Exception exception)
			{
				_exception = exception;
			}

			public ValueTask FlushAsync(CancellationToken cancellationToken = default) => ValueTask.CompletedTask;
			public ValueTask<BlobData> ReadBlobDataAsync(CancellationToken cancellationToken = default) => throw _exception;
			public bool TryGetLocator(out BlobLocator locator)
			{
				locator = default;
				return false;
			}
		}

		// Stands in for a blob whose bytes do not match its address. The reader reports that as a raw InvalidDataException rather than wrapping it.
		sealed class CorruptBlobRef : IHashedBlobRef<DirectoryNode>
		{
			public IoHash Hash { get; } = IoHash.Compute(Encoding.UTF8.GetBytes("published directory"));
			public BlobSerializerOptions? SerializerOptions => null;
			public IBlobRef Innermost => this;
			public bool ReadAttempted { get; private set; }

			public ValueTask FlushAsync(CancellationToken cancellationToken = default) => ValueTask.CompletedTask;
			public ValueTask<BlobData> ReadBlobDataAsync(CancellationToken cancellationToken = default)
			{
				ReadAttempted = true;
				throw new InvalidDataException("Blob data does not match its hash.");
			}

			public bool TryGetLocator(out BlobLocator locator)
			{
				locator = default;
				return false;
			}
		}

		internal sealed class FakeHordeClient : IHordeClient
		{
			readonly Queue<bool> _loginResults;
			bool _hasValidAccessToken;

			public Uri ServerUrl { get; set; } = new Uri("https://horde.example.com");
			public IArtifactCollection Artifacts => throw new NotImplementedException();
			public IComputeClient Compute => throw new NotImplementedException();
			public IProjectCollection Projects => throw new NotImplementedException();
			public ISecretCollection Secrets => throw new NotImplementedException();
			public IToolCollection Tools => ToolCollection;
			public FakeToolCollection ToolCollection { get; } = new FakeToolCollection();
			public List<bool> LoginInteractiveValues { get; } = new List<bool>();

			public event Action? OnAccessTokenStateChanged;
			public Func<CancellationToken, Task<string?>>? AccessTokenRequest { get; set; }
			public Func<bool>? AccessTokenValidityCheck { get; set; }

			public void SetAccessTokenValidity(bool isValid, bool notify = true)
			{
				_hasValidAccessToken = isValid;
				if (notify)
				{
					OnAccessTokenStateChanged?.Invoke();
				}
			}

			public FakeHordeClient(bool hasValidAccessToken, params bool[] loginResults)
			{
				_hasValidAccessToken = hasValidAccessToken;
				_loginResults = new Queue<bool>(loginResults);
			}

			public Task<bool> LoginAsync(bool interactive, CancellationToken cancellationToken)
				=> throw new InvalidOperationException("LoginAsync resets active authentication attempts.");

			public Task<string?> GetAccessTokenAsync(bool interactive, CancellationToken cancellationToken = default)
			{
				LoginInteractiveValues.Add(interactive);
				if (AccessTokenRequest != null)
				{
					return AccessTokenRequest(cancellationToken);
				}
				if (_loginResults.Count > 0)
				{
					SetAccessTokenValidity(_loginResults.Dequeue());
				}
				return Task.FromResult<string?>(_hasValidAccessToken ? "access-token" : null);
			}

			public bool HasValidAccessToken() => AccessTokenValidityCheck?.Invoke() ?? _hasValidAccessToken;
			public Task<TClient> CreateGrpcClientAsync<TClient>(CancellationToken cancellationToken = default) where TClient : ClientBase<TClient> => throw new NotImplementedException();
			public Func<HordeHttpClient>? HttpClientFactory { get; set; }
			public HordeHttpClient CreateHttpClient() => HttpClientFactory?.Invoke() ?? throw new NotImplementedException();
			public IStorageNamespace GetStorageNamespace(string relativePath, string? accessToken = null) => throw new NotImplementedException();
			public IServerLogger CreateServerLogger(LogId logId, LogLevel minimumLevel = LogLevel.Information) => throw new NotImplementedException();
		}

		sealed class FakeHordeClientRef : IHordeClientRef
		{
			public IHordeClient Client { get; }

			public FakeHordeClientRef(IHordeClient client) => Client = client;
			public void Dispose() { }
		}

		internal sealed class FakeHordeClientProvider : IHordeClientProvider
		{
			readonly Queue<IHordeClient> _replacementClients;
			IHordeClient _client;

			public event Action? OnStateChanged;

			public event Action? OnAccessTokenStateChanged;
			public int TokenStateSubscriberCount => OnAccessTokenStateChanged?.GetInvocationList().Length ?? 0;
			public int ClientRefCount { get; private set; }

			void ForwardAccessTokenStateChanged() => OnAccessTokenStateChanged?.Invoke();

			public int ResetCount { get; private set; }

			public FakeHordeClientProvider(IHordeClient client, params IHordeClient[] replacementClients)
			{
				_client = client;
				_client.OnAccessTokenStateChanged += ForwardAccessTokenStateChanged;
				_replacementClients = new Queue<IHordeClient>(replacementClients);
			}

			public void Reset()
			{
				ResetCount++;
				if (_replacementClients.Count > 0)
				{
					_client.OnAccessTokenStateChanged -= ForwardAccessTokenStateChanged;
					_client = _replacementClients.Dequeue();
					_client.OnAccessTokenStateChanged += ForwardAccessTokenStateChanged;
				}
				OnStateChanged?.Invoke();
			}

			public IHordeClientRef GetClientRef()
			{
				ClientRefCount++;
				return new FakeHordeClientRef(_client);
			}
		}

		static HordeToolMarketplace CreateMarketplace(FakeHordeClient client)
			=> new HordeToolMarketplace(new FakeHordeClientProvider(client), NullLogger<HordeToolMarketplace>.Instance);

		static async Task<MarketplaceTool> GetMarketplaceToolAsync(params IToolDeployment[] deployments)
		{
			FakeHordeClient client = new FakeHordeClient(true);
			client.ToolCollection.Tools = new[] { new FakeTool(deployments) };
			HordeToolMarketplace marketplace = CreateMarketplace(client);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);
			return Assert.Single(tools);
		}

		[Fact]
		public async Task LatestCompletedDeploymentProvidesInstallCandidate()
		{
			FakeToolDeployment earlierCompleted = new FakeToolDeployment("000000000000000000000010", "1.0", ToolDeploymentState.Complete, "earlier-complete");
			FakeToolDeployment latestCompleted = new FakeToolDeployment("000000000000000000000011", "2.0", ToolDeploymentState.Complete, "latest-complete");
			FakeToolDeployment laterPaused = new FakeToolDeployment("000000000000000000000012", "3.0", ToolDeploymentState.Paused, "later-paused");

			MarketplaceTool tool = await GetMarketplaceToolAsync(earlierCompleted, latestCompleted, laterPaused);
			MarketplaceToolDeployment? candidate = tool.LatestDeployment;

			Assert.NotNull(candidate);
			Assert.Equal(latestCompleted.Id, candidate!.Id);
			Assert.Equal(latestCompleted.Version, candidate.Version);

			InvalidOperationException exception = await Assert.ThrowsAsync<InvalidOperationException>(() => candidate.ExtractAsync(new DirectoryInfo("."), CancellationToken.None));
			Assert.Equal(latestCompleted.ContentMarker, exception.Message);
		}

		[Theory]
		[InlineData(ToolDeploymentState.Paused)]
		[InlineData(ToolDeploymentState.Active)]
		[InlineData(ToolDeploymentState.Cancelled)]
		public async Task LaterIncompleteDeploymentDoesNotReplaceCompletedCandidate(ToolDeploymentState laterState)
		{
			FakeToolDeployment completed = new FakeToolDeployment("000000000000000000000020", "2.0", ToolDeploymentState.Complete, "completed");
			FakeToolDeployment laterDeployment = new FakeToolDeployment("000000000000000000000021", "3.0", laterState, "later");

			MarketplaceTool tool = await GetMarketplaceToolAsync(completed, laterDeployment);

			Assert.Equal(completed.Id, tool.LatestDeployment?.Id);
			Assert.Equal(completed.Version, tool.LatestDeployment?.Version);
		}

		[Fact]
		public async Task ToolWithoutCompletedDeploymentHasNoInstallCandidate()
		{
			MarketplaceTool tool = await GetMarketplaceToolAsync(
				new FakeToolDeployment("000000000000000000000030", "1.0", ToolDeploymentState.Paused, "paused"),
				new FakeToolDeployment("000000000000000000000031", "2.0", ToolDeploymentState.Active, "active"),
				new FakeToolDeployment("000000000000000000000032", "3.0", ToolDeploymentState.Cancelled, "cancelled"));

			Assert.Null(tool.LatestDeployment);
		}

		// Extraction checks each file against the content-addressed tree, so the MSI hashes the catalog checks later come from verified bytes.
		[Fact]
		public async Task DeploymentExtractsVerifiedContentAndHashesEachMsi()
		{
			await using MemoryBlobWriter blobWriter = new MemoryBlobWriter(new BlobSerializerOptions());
			DirectoryNode packages = new DirectoryNode();
			packages.AddFile("LaunchIt.msi", FileEntryFlags.None, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes("package")));
			DirectoryNode root = new DirectoryNode();
			root.AddFile("Toolbox.json", FileEntryFlags.None, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes("{}")));
			root.AddDirectory(new DirectoryEntry("Packages", packages.Length, await blobWriter.WriteBlobAsync(packages)));
			MarketplaceToolDeployment candidate = Assert.IsType<MarketplaceToolDeployment>(
				(await GetMarketplaceToolAsync(new FakeToolDeployment("000000000000000000000040", await blobWriter.WriteBlobAsync(root)))).LatestDeployment);
			DirectoryInfo target = Directory.CreateDirectory(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(HordeToolMarketplaceTests), Guid.NewGuid().ToString("N")));
			try
			{
				Assert.NotNull(candidate.ExtractWithMsiHashesAsync);
				IReadOnlyDictionary<string, string> hashes = await candidate.ExtractWithMsiHashesAsync(target, CancellationToken.None);

				KeyValuePair<string, string> package = Assert.Single(hashes);
				Assert.Equal(Path.Combine("Packages", "LaunchIt.msi"), package.Key);
				Assert.Equal(Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes("package"))), package.Value);
				Assert.Equal("{}", File.ReadAllText(Path.Combine(target.FullName, "Toolbox.json")));
			}
			finally
			{
				target.Delete(recursive: true);
			}
		}

		[Fact]
		public async Task DeploymentRefusesSubstitutedDirectoryBeforeReturningMsiHashes()
		{
			await using MemoryBlobWriter blobWriter = new MemoryBlobWriter(new BlobSerializerOptions());
			IHashedBlobRef<DirectoryNode> published = await blobWriter.WriteBlobAsync(new DirectoryNode());
			DirectoryNode packages = new DirectoryNode();
			packages.AddFile("LaunchIt.msi", FileEntryFlags.None, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes("substituted package")));
			IHashedBlobRef<DirectoryNode> substituted = await blobWriter.WriteBlobAsync(packages);
			DirectoryNode root = new DirectoryNode();
			root.AddDirectory(new DirectoryEntry("Packages", packages.Length, HashedBlobRef.Create<DirectoryNode>(published.Hash, substituted)));
			MarketplaceToolDeployment candidate = Assert.IsType<MarketplaceToolDeployment>(
				(await GetMarketplaceToolAsync(new FakeToolDeployment("000000000000000000000045", await blobWriter.WriteBlobAsync(root)))).LatestDeployment);
			DirectoryInfo target = Directory.CreateDirectory(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(HordeToolMarketplaceTests), Guid.NewGuid().ToString("N")));
			try
			{
				// File verification alone accepts a substituted directory that supplies matching file hashes.
				await candidate.ExtractAsync(target, CancellationToken.None);
				Assert.Equal("substituted package", File.ReadAllText(Path.Combine(target.FullName, "Packages", "LaunchIt.msi")));

				DownloadVerificationException exception = await Assert.ThrowsAsync<DownloadVerificationException>(() => candidate.ExtractWithMsiHashesAsync!(target, CancellationToken.None));
				Assert.IsType<InvalidDataException>(exception.InnerException);
				Assert.Equal(ToolboxTelemetryErrorKind.DownloadHashMismatch, ToolCatalog.ClassifyErrorKind(exception));
			}
			finally
			{
				target.Delete(recursive: true);
			}
		}

		// A tree entry whose content does not match its recorded hash must stop the extraction instead of being installed.
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task DeploymentRefusesContentThatDoesNotMatchItsTree(bool withMsiHashes)
		{
			await using MemoryBlobWriter blobWriter = new MemoryBlobWriter(new BlobSerializerOptions());
			byte[] delivered = Encoding.UTF8.GetBytes("substituted package");
			ChunkedData data = await ChunkedData.CreateAsync(blobWriter, delivered);
			DirectoryNode root = new DirectoryNode();
			root.AddFile(new FileEntry("LaunchIt.msi", FileEntryFlags.None, delivered.Length, IoHash.Compute(Encoding.UTF8.GetBytes("published package")), data.Root));
			IHashedBlobRef<DirectoryNode> content = await blobWriter.WriteBlobAsync(root);
			MarketplaceToolDeployment candidate = Assert.IsType<MarketplaceToolDeployment>(
				(await GetMarketplaceToolAsync(new FakeToolDeployment("000000000000000000000041", content))).LatestDeployment);
			DirectoryInfo target = Directory.CreateDirectory(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(HordeToolMarketplaceTests), Guid.NewGuid().ToString("N")));
			DirectoryInfo unverified = Directory.CreateDirectory(target.FullName + "-unverified");
			try
			{
				// Without verification the same tree extracts cleanly, so the refusal below comes from the verified extraction.
				await content.ExtractAsync(unverified, new ExtractOptions(), NullLogger.Instance, CancellationToken.None);
				Assert.Equal("substituted package", File.ReadAllText(Path.Combine(unverified.FullName, "LaunchIt.msi")));

				DownloadVerificationException exception = await Assert.ThrowsAsync<DownloadVerificationException>(() => withMsiHashes
					? candidate.ExtractWithMsiHashesAsync!(target, CancellationToken.None)
					: candidate.ExtractAsync(target, CancellationToken.None));
				Assert.IsType<InvalidDataException>(Assert.IsType<StorageException>(exception.InnerException).InnerException);
				Assert.Equal(ToolboxTelemetryErrorKind.DownloadHashMismatch, ToolCatalog.ClassifyErrorKind(exception));
				Assert.Equal(exception.Message, ToolCatalog.GetDeploymentFailureMessage("Test Tool", exception));
			}
			finally
			{
				target.Delete(recursive: true);
				unverified.Delete(recursive: true);
			}
		}

		// A corrupt root fails before extraction starts and keeps its verification error and user guidance.
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task DeploymentRefusesARootBlobThatDoesNotMatchItsAddress(bool withMsiHashes)
		{
			CorruptBlobRef content = new CorruptBlobRef();
			MarketplaceToolDeployment candidate = Assert.IsType<MarketplaceToolDeployment>(
				(await GetMarketplaceToolAsync(new FakeToolDeployment("000000000000000000000042", content))).LatestDeployment);
			DirectoryInfo target = Directory.CreateDirectory(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(HordeToolMarketplaceTests), Guid.NewGuid().ToString("N")));
			try
			{
				DownloadVerificationException exception = await Assert.ThrowsAsync<DownloadVerificationException>(() => withMsiHashes
					? candidate.ExtractWithMsiHashesAsync!(target, CancellationToken.None)
					: candidate.ExtractAsync(target, CancellationToken.None));
				Assert.True(content.ReadAttempted);
				Assert.IsType<InvalidDataException>(exception.InnerException);
				Assert.Equal(ToolboxTelemetryErrorKind.DownloadHashMismatch, ToolCatalog.ClassifyErrorKind(exception));
				Assert.Equal(exception.Message, ToolCatalog.GetDeploymentFailureMessage("Test Tool", exception));
			}
			finally
			{
				target.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task DeploymentRefusesAnImmediatelyCorruptChildBlob(bool withMsiHashes)
		{
			await using MemoryBlobWriter blobWriter = new MemoryBlobWriter(new BlobSerializerOptions());
			CorruptBlobRef corruptChild = new CorruptBlobRef();
			DirectoryNode root = new DirectoryNode();
			root.AddFile("Toolbox.json", FileEntryFlags.None, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes("{}")));
			root.AddDirectory(new DirectoryEntry("Packages", 7, corruptChild));
			MarketplaceToolDeployment candidate = Assert.IsType<MarketplaceToolDeployment>(
				(await GetMarketplaceToolAsync(new FakeToolDeployment("000000000000000000000043", await blobWriter.WriteBlobAsync(root)))).LatestDeployment);
			DirectoryInfo target = Directory.CreateDirectory(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(HordeToolMarketplaceTests), Guid.NewGuid().ToString("N")));
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			try
			{
				Exception? exception = await Record.ExceptionAsync(() => withMsiHashes
					? candidate.ExtractWithMsiHashesAsync!(target, cancellation.Token)
					: candidate.ExtractAsync(target, cancellation.Token));
				Assert.True(corruptChild.ReadAttempted);
				Assert.False(cancellation.IsCancellationRequested);
				// AsyncPipeline can hide its saved corruption behind internal cancellation, which must still report a failed download.
				if (exception is DownloadVerificationException verification)
				{
					Assert.IsType<InvalidDataException>(verification.InnerException);
				}
				else
				{
					IOException failure = Assert.IsType<IOException>(exception);
					Assert.IsAssignableFrom<OperationCanceledException>(failure.InnerException);
					Assert.Equal(ToolboxTelemetryErrorKind.Io, ToolCatalog.ClassifyErrorKind(failure));
				}
			}
			finally
			{
				target.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task DeploymentDistinguishesInternalCancellationFromCallerCancellation(bool withMsiHashes, bool callerCancelled)
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			if (callerCancelled)
			{
				cancellation.Cancel();
			}
			OperationCanceledException cause = new OperationCanceledException(cancellation.Token);
			MarketplaceToolDeployment candidate = Assert.IsType<MarketplaceToolDeployment>(
				(await GetMarketplaceToolAsync(new FakeToolDeployment("000000000000000000000044", new ThrowingBlobRef(cause)))).LatestDeployment);
			Task ExtractAsync() => withMsiHashes
				? candidate.ExtractWithMsiHashesAsync!(new DirectoryInfo("."), cancellation.Token)
				: candidate.ExtractAsync(new DirectoryInfo("."), cancellation.Token);

			if (callerCancelled)
			{
				Assert.Same(cause, await Assert.ThrowsAsync<OperationCanceledException>(ExtractAsync));
			}
			else
			{
				IOException failure = await Assert.ThrowsAsync<IOException>(ExtractAsync);
				Assert.Same(cause, failure.InnerException);
				Assert.Equal(ToolboxTelemetryErrorKind.Io, ToolCatalog.ClassifyErrorKind(failure));
				Assert.Contains("failed", ToolCatalog.GetDeploymentFailureMessage("Test Tool", failure), StringComparison.Ordinal);
			}
		}

		// Extracted files stay writable after extraction checks them, so a package replaced or added before hashing must be refused instead of hashed.
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task MsiHashingRefusesAPackageChangedAfterExtraction(bool addPackage)
		{
			await using MemoryBlobWriter blobWriter = new MemoryBlobWriter(new BlobSerializerOptions());
			DirectoryNode packages = new DirectoryNode();
			packages.AddFile("LaunchIt.msi", FileEntryFlags.None, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes("package")));
			DirectoryNode root = new DirectoryNode();
			root.AddDirectory(new DirectoryEntry("Packages", packages.Length, await blobWriter.WriteBlobAsync(packages)));
			IHashedBlobRef<DirectoryNode> content = await blobWriter.WriteBlobAsync(root);
			DirectoryInfo target = Directory.CreateDirectory(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(HordeToolMarketplaceTests), Guid.NewGuid().ToString("N")));
			try
			{
				await content.ExtractAsync(target, new ExtractOptions { VerifyOutput = true }, NullLogger.Instance, CancellationToken.None);
				KeyValuePair<string, string> package = Assert.Single(await HordeToolMarketplace.ComputeMsiHashesAsync(root, target, CancellationToken.None));
				Assert.Equal(Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes("package"))), package.Value);

				File.WriteAllText(Path.Combine(target.FullName, addPackage ? "Added.msi" : package.Key), "replaced");

				await Assert.ThrowsAsync<InvalidDataException>(() => HordeToolMarketplace.ComputeMsiHashesAsync(root, target, CancellationToken.None));
			}
			finally
			{
				target.Delete(recursive: true);
			}
		}

		[Fact]
		public async Task CachedCredentialsRefreshWithoutBrowserPrompt()
		{
			FakeHordeClient client = new FakeHordeClient(false, true);
			HordeToolMarketplace marketplace = CreateMarketplace(client);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Empty(tools);
			Assert.Equal(new[] { false }, client.LoginInteractiveValues);
			Assert.Equal(1, client.ToolCollection.GetAllCalls);
			Assert.True(marketplace.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task CredentialsRequiringInteractionPromptBeforeReadingTools()
		{
			FakeHordeClient client = new FakeHordeClient(false, false, true);
			HordeToolMarketplace marketplace = CreateMarketplace(client);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Empty(tools);
			Assert.Equal(new[] { false, true }, client.LoginInteractiveValues);
			Assert.Equal(1, client.ToolCollection.GetAllCalls);
			Assert.True(marketplace.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task CancelledStartupLoginIsNotRepeatedOnCatalogRetry()
		{
			FakeHordeClient client = new FakeHordeClient(false, false, false, false);
			HordeToolMarketplace marketplace = CreateMarketplace(client);

			await Assert.ThrowsAsync<InvalidCredentialException>(() => marketplace.GetToolsAsync(CancellationToken.None));
			await Assert.ThrowsAsync<InvalidCredentialException>(() => marketplace.GetToolsAsync(CancellationToken.None));

			Assert.Equal(new[] { false, true, false }, client.LoginInteractiveValues);
			Assert.Equal(0, client.ToolCollection.GetAllCalls);
			Assert.False(marketplace.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task ExplicitExpiredSessionResetAllowsAnotherInteractiveCatalogLogin()
		{
			FakeHordeClient expiredClient = new FakeHordeClient(false, false, false);
			FakeHordeClient replacementClient = new FakeHordeClient(false, false, true);
			FakeHordeClientProvider provider = new FakeHordeClientProvider(expiredClient, replacementClient);
			HordeToolMarketplace marketplace = new HordeToolMarketplace(provider, NullLogger<HordeToolMarketplace>.Instance);

			await Assert.ThrowsAsync<InvalidCredentialException>(() => marketplace.GetToolsAsync(CancellationToken.None));
			Assert.Equal(new[] { false, true }, expiredClient.LoginInteractiveValues);

			Assert.True(provider.ResetIfSessionExpired());
			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Empty(tools);
			Assert.Equal(1, provider.ResetCount);
			Assert.Equal(new[] { false, true }, replacementClient.LoginInteractiveValues);
			Assert.Equal(1, replacementClient.ToolCollection.GetAllCalls);
			Assert.True(marketplace.LastRefreshWasAuthoritative);
		}

		[Fact]
		public void ExpiredSessionResetPreservesAnAuthenticatedClient()
		{
			FakeHordeClientProvider provider = new FakeHordeClientProvider(new FakeHordeClient(true));

			Assert.False(provider.ResetIfSessionExpired());
			Assert.Equal(0, provider.ResetCount);
		}
	}
}
