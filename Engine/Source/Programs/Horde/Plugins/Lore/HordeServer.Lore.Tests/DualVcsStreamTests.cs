// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.CompilerServices;
using EpicGames.Core;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Graphs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Projects;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Users;
using HordeServer.Jobs;
using HordeServer.Jobs.Templates;
using HordeServer.Projects;
using HordeServer.Server;
using HordeServer.Streams;
using HordeServer.Tests.Stubs.Services;
using HordeServer.Users;
using HordeServer.VersionControl;
using HordeServer.VersionControl.Perforce;
using Microsoft.Extensions.DependencyInjection;

namespace HordeServer.Tests
{
	/// <summary>
	/// Stub implementation of IVersionControlService for Lore, used in tests to verify
	/// that both Perforce and Lore VCS systems can coexist within the same project.
	/// </summary>
	class LoreServiceStub : IVersionControlService
	{
		public string Name { get; } = "Lore";

		class LoreCommit : ICommit
		{
			public StreamId StreamId { get; }
			public int RevisionNumber { get; }
			public string Hash { get; }

			CommitIdWithOrder ICommit.Id => new CommitIdWithOrder(Hash, RevisionNumber);
			CommitIdWithOrder ICommit.OriginalCommitId => new CommitIdWithOrder(Hash, RevisionNumber);

			public UserId AuthorId { get; }
			public UserId OwnerId { get; }
			public string Description { get; }
			public string BasePath => "/";
			public DateTime DateUtc { get; }
			public List<string> Files { get; }

			public LoreCommit(StreamId streamId, int revisionNumber, string hash, UserId authorId, UserId ownerId, string description, List<string> files, DateTime? dateUtc = null)
			{
				StreamId = streamId;
				RevisionNumber = revisionNumber;
				Hash = hash;
				AuthorId = authorId;
				OwnerId = ownerId;
				Description = description;
				Files = files;
				DateUtc = dateUtc ?? DateTime.UtcNow;
			}

			public ValueTask<IReadOnlyList<CommitTag>> GetTagsAsync(CancellationToken cancellationToken)
			{
				StreamConfig config = new StreamConfig();
				Assert.IsTrue(config.TryGetCommitTagFilter(CommitTag.Code, out FileFilter? codeFilter));
				Assert.IsTrue(config.TryGetCommitTagFilter(CommitTag.Content, out FileFilter? contentFilter));

				List<CommitTag> tags = new List<CommitTag>();
				if (codeFilter.ApplyTo(Files).Any())
				{
					tags.Add(CommitTag.Code);
				}
				if (contentFilter.ApplyTo(Files).Any())
				{
					tags.Add(CommitTag.Content);
				}
				return new ValueTask<IReadOnlyList<CommitTag>>(tags);
			}

			public ValueTask<bool> MatchesFilterAsync(FileFilter filter, CancellationToken cancellationToken)
			{
				return new ValueTask<bool>(filter.ApplyTo(Files).Any());
			}

			public ValueTask<IReadOnlyList<string>> GetFilesAsync(int? minFiles, int? maxFiles, CancellationToken cancellationToken)
			{
				return new ValueTask<IReadOnlyList<string>>(Files);
			}
		}

		class RevisionComparer : IComparer<int>
		{
			public int Compare(int x, int y) => y.CompareTo(x);
		}

		Dictionary<StreamId, SortedDictionary<int, LoreCommit>> Revisions { get; } = new Dictionary<StreamId, SortedDictionary<int, LoreCommit>>();

		public void AddRevision(StreamId streamId, int revisionNumber, string hash, IUser author, string description, IEnumerable<string> files)
		{
			if (!Revisions.TryGetValue(streamId, out SortedDictionary<int, LoreCommit>? streamRevisions))
			{
				streamRevisions = new SortedDictionary<int, LoreCommit>(new RevisionComparer());
				Revisions[streamId] = streamRevisions;
			}
			streamRevisions.Add(revisionNumber, new LoreCommit(streamId, revisionNumber, hash, author.Id, author.Id, description, files.ToList()));
		}

		class LoreCommitCollection : ICommitCollection
		{
			readonly LoreServiceStub _owner;
			readonly StreamConfig _streamConfig;

			public LoreCommitCollection(LoreServiceStub owner, StreamConfig streamConfig)
			{
				_owner = owner;
				_streamConfig = streamConfig;
			}

			public Task<CommitIdWithOrder> CreateNewAsync(string path, string description, CancellationToken cancellationToken = default)
			{
				throw new NotImplementedException();
			}

			public async IAsyncEnumerable<ICommit> FindAsync(CommitId? minCommitId = null, bool includeMinCommit = true, CommitId? maxCommitId = null, bool includeMaxCommit = true, int? maxResults = null, IReadOnlyList<CommitTag>? tags = null, CommitSortOrder sortOrder = CommitSortOrder.Descending, [EnumeratorCancellation] CancellationToken cancellationToken = default)
			{
				await Task.CompletedTask;

				if (!_owner.Revisions.TryGetValue(_streamConfig.Id, out SortedDictionary<int, LoreCommit>? streamRevisions))
				{
					yield break;
				}

				int? minOrder = null;
				int? maxOrder = null;

				if (minCommitId != null)
				{
					// Try numeric parse for order-based lookup
					if (Int32.TryParse(minCommitId.Name, out int parsed))
					{
						minOrder = includeMinCommit ? parsed : parsed + 1;
					}
					else
					{
						// Hash-based lookup: find the revision number for this hash
						LoreCommit? match = streamRevisions.Values.FirstOrDefault(c => c.Hash.Equals(minCommitId.Name, StringComparison.OrdinalIgnoreCase));
						if (match != null)
						{
							minOrder = includeMinCommit ? match.RevisionNumber : match.RevisionNumber + 1;
						}
					}
				}

				if (maxCommitId != null)
				{
					if (Int32.TryParse(maxCommitId.Name, out int parsed))
					{
						maxOrder = includeMaxCommit ? parsed : parsed - 1;
					}
					else
					{
						LoreCommit? match = streamRevisions.Values.FirstOrDefault(c => c.Hash.Equals(maxCommitId.Name, StringComparison.OrdinalIgnoreCase));
						if (match != null)
						{
							maxOrder = includeMaxCommit ? match.RevisionNumber : match.RevisionNumber - 1;
						}
					}
				}

				IEnumerable<LoreCommit> commits = streamRevisions.Values;
				if (sortOrder == CommitSortOrder.Ascending)
				{
					commits = commits.Reverse();
				}

				int count = 0;
				foreach (LoreCommit commit in commits)
				{
					if (minOrder.HasValue && commit.RevisionNumber < minOrder.Value)
					{
						continue;
					}
					if (maxOrder.HasValue && commit.RevisionNumber > maxOrder.Value)
					{
						continue;
					}

					if (tags != null && tags.Count > 0)
					{
						IReadOnlyList<CommitTag> commitTags = await commit.GetTagsAsync(cancellationToken);
						if (!tags.Any(x => commitTags.Contains(x)))
						{
							continue;
						}
					}

					yield return commit;
					count++;
					if (maxResults.HasValue && count >= maxResults.Value)
					{
						yield break;
					}
				}
			}

			public Task<ICommit> GetAsync(CommitId commitId, CancellationToken cancellationToken = default)
			{
				if (!_owner.Revisions.TryGetValue(_streamConfig.Id, out SortedDictionary<int, LoreCommit>? streamRevisions))
				{
					throw new KeyNotFoundException($"No revisions found for stream {_streamConfig.Id}");
				}

				// Try hash-based lookup first
				LoreCommit? commit = streamRevisions.Values.FirstOrDefault(c => c.Hash.Equals(commitId.Name, StringComparison.OrdinalIgnoreCase));
				if (commit == null && Int32.TryParse(commitId.Name, out int revNum))
				{
					// Revision number 0 names no revision. Lore answers a request for it with the branch tip.
					commit = (revNum == 0) ? streamRevisions.Values.FirstOrDefault() : streamRevisions.GetValueOrDefault(revNum);
				}

				if (commit == null)
				{
					throw new KeyNotFoundException($"Revision {commitId} not found in stream {_streamConfig.Id}");
				}

				return Task.FromResult<ICommit>(commit);
			}

			public ValueTask<CommitIdWithOrder> GetOrderedAsync(CommitId commitId, CancellationToken cancellationToken = default)
			{
				if (!_owner.Revisions.TryGetValue(_streamConfig.Id, out SortedDictionary<int, LoreCommit>? streamRevisions))
				{
					throw new KeyNotFoundException($"No revisions found for stream {_streamConfig.Id}");
				}

				LoreCommit? commit = streamRevisions.Values.FirstOrDefault(c => c.Hash.Equals(commitId.Name, StringComparison.OrdinalIgnoreCase));
				if (commit == null && Int32.TryParse(commitId.Name, out int revNum))
				{
					// Revision number 0 names no revision. Lore answers a request for it with the branch tip.
					commit = (revNum == 0) ? streamRevisions.Values.FirstOrDefault() : streamRevisions.GetValueOrDefault(revNum);
				}

				if (commit == null)
				{
					throw new KeyNotFoundException($"Revision {commitId} not found");
				}

				return ValueTask.FromResult(new CommitIdWithOrder(commit.Hash, commit.RevisionNumber));
			}

			public IAsyncEnumerable<ICommit> SubscribeAsync(CommitId minCommitId, IReadOnlyList<CommitTag>? tags = null, CancellationToken cancellationToken = default)
			{
				throw new NotImplementedException();
			}
		}

		public ICommitCollection GetCommits(StreamConfig streamConfig)
		{
			return new LoreCommitCollection(this, streamConfig);
		}
	}

	/// <summary>
	/// Tests that verify a project can contain both Perforce and Lore streams,
	/// and that the CommitService correctly dispatches to the appropriate VCS.
	/// </summary>
	[TestClass]
	public class DualVcsStreamTests : BuildTestSetup
	{
		LoreServiceStub _loreService = null!;
		PerforceServiceStub _perforceService = null!;

		protected override void ConfigureServices(IServiceCollection services)
		{
			base.ConfigureServices(services);

			// Register Lore VCS stub as an additional IVersionControlService
			services.AddSingleton<LoreServiceStub>();
			services.AddSingleton<IVersionControlService>(sp => sp.GetRequiredService<LoreServiceStub>());
		}

		[TestInitialize]
		public void Setup()
		{
			_loreService = ServiceProvider.GetRequiredService<LoreServiceStub>();
			_perforceService = (PerforceServiceStub)ServiceProvider.GetRequiredService<IPerforceService>();
		}

		void AddPerforceChange(StreamId streamId, int number, IUser author, string description, string[] files)
		{
			_perforceService.AddChange(streamId, number, author, description, files);
		}

		static StreamConfig CreatePerforceStream(StreamId streamId, string name)
		{
			StreamConfig streamConfig = new StreamConfig { Id = streamId, Name = name, VCS = "Perforce" };
			streamConfig.Tabs.Add(new TabConfig { Title = "General", Templates = new List<EpicGames.Horde.Jobs.Templates.TemplateId> { new EpicGames.Horde.Jobs.Templates.TemplateId("test-template") } });
			streamConfig.Templates.Add(new TemplateRefConfig { Id = new EpicGames.Horde.Jobs.Templates.TemplateId("test-template"), Name = "Test Template" });
			return streamConfig;
		}

		static StreamConfig CreateLoreStream(StreamId streamId, string name, string? repositoryName = null)
		{
			StreamConfig streamConfig = new StreamConfig { Id = streamId, Name = name, VCS = "Lore", RepositoryName = repositoryName ?? "test-repo" };
			streamConfig.Tabs.Add(new TabConfig { Title = "General", Templates = new List<EpicGames.Horde.Jobs.Templates.TemplateId> { new EpicGames.Horde.Jobs.Templates.TemplateId("test-template") } });
			streamConfig.Templates.Add(new TemplateRefConfig { Id = new EpicGames.Horde.Jobs.Templates.TemplateId("test-template"), Name = "Test Template" });
			return streamConfig;
		}

		async Task<(StreamConfig P4Stream, StreamConfig LoreStream)> SetupDualVcsProjectAsync()
		{
			StreamId p4StreamId = new StreamId("ue5-main");
			StreamId loreStreamId = new StreamId("ue5-main-lore");

			StreamConfig p4Stream = CreatePerforceStream(p4StreamId, "//UE5/Main");
			StreamConfig loreStream = CreateLoreStream(loreStreamId, "UE5-Main-Lore");

			ProjectConfig projectConfig = new ProjectConfig
			{
				Id = new ProjectId("ue5"),
				Name = "UE5",
				Streams = new List<StreamConfig> { p4Stream, loreStream }
			};

			BuildConfig buildConfig = new BuildConfig();
			buildConfig.Projects = new List<ProjectConfig> { projectConfig };

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddBuildConfig(buildConfig);

			await SetConfigAsync(globalConfig);

			return (p4Stream, loreStream);
		}

		[TestMethod]
		public async Task CommitService_DispatchesToCorrectVcs_ForPerforceStreamAsync()
		{
			(StreamConfig p4Stream, _) = await SetupDualVcsProjectAsync();

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("testuser");
			AddPerforceChange(p4Stream.Id, 1001, user, "First P4 change", new[] { "Engine/Source/file.cpp" });

			ICommitCollection commitCollection = CommitService.GetCollection(p4Stream);
			ICommit commit = await commitCollection.GetAsync(CommitId.FromPerforceChange(1001));

			Assert.AreEqual(1001, commit.Id.Order);
			Assert.AreEqual("First P4 change", commit.Description);
		}

		[TestMethod]
		public async Task CommitService_DispatchesToCorrectVcs_ForLoreStreamAsync()
		{
			(_, StreamConfig loreStream) = await SetupDualVcsProjectAsync();

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("testuser");
			string commitHash = "a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2";
			_loreService.AddRevision(loreStream.Id, 1, commitHash, user, "First Lore revision", new[] { "Engine/Source/file.cpp" });

			ICommitCollection commitCollection = CommitService.GetCollection(loreStream);
			ICommit commit = await commitCollection.GetAsync(new CommitId(commitHash));

			Assert.AreEqual(1, commit.Id.Order);
			Assert.AreEqual(commitHash, commit.Id.Name);
			Assert.AreEqual("First Lore revision", commit.Description);
		}

		[TestMethod]
		public async Task BothVcsSystems_MaintainIndependentCommitHistoriesAsync()
		{
			(StreamConfig p4Stream, StreamConfig loreStream) = await SetupDualVcsProjectAsync();

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("testuser");

			// Add Perforce changes
			AddPerforceChange(p4Stream.Id, 100, user, "P4 change 100", new[] { "file1.cpp" });
			AddPerforceChange(p4Stream.Id, 101, user, "P4 change 101", new[] { "file2.cpp" });
			AddPerforceChange(p4Stream.Id, 102, user, "P4 change 102", new[] { "file3.cpp" });

			// Add Lore revisions
			_loreService.AddRevision(loreStream.Id, 1, "aaaa000000000000000000000000000000000000000000000000000000000001", user, "Lore rev 1", new[] { "asset1.uasset" });
			_loreService.AddRevision(loreStream.Id, 2, "aaaa000000000000000000000000000000000000000000000000000000000002", user, "Lore rev 2", new[] { "asset2.uasset" });

			// Verify Perforce stream has its own commits
			ICommitCollection p4Commits = CommitService.GetCollection(p4Stream);
			List<ICommit> p4Results = await p4Commits.FindAsync().ToListAsync();
			Assert.AreEqual(3, p4Results.Count);
			Assert.AreEqual("P4 change 102", p4Results[0].Description);
			Assert.AreEqual("P4 change 101", p4Results[1].Description);
			Assert.AreEqual("P4 change 100", p4Results[2].Description);

			// Verify Lore stream has its own commits
			ICommitCollection loreCommits = CommitService.GetCollection(loreStream);
			List<ICommit> loreResults = await loreCommits.FindAsync().ToListAsync();
			Assert.AreEqual(2, loreResults.Count);
			Assert.AreEqual("Lore rev 2", loreResults[0].Description);
			Assert.AreEqual("Lore rev 1", loreResults[1].Description);
		}

		[TestMethod]
		public async Task CommitTags_WorkForBothVcsSystemsAsync()
		{
			(StreamConfig p4Stream, StreamConfig loreStream) = await SetupDualVcsProjectAsync();

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("testuser");

			// Add a code change and a content change to each VCS
			AddPerforceChange(p4Stream.Id, 200, user, "P4 code change", new[] { "Engine/Source/module.cpp" });
			AddPerforceChange(p4Stream.Id, 201, user, "P4 content change", new[] { "Content/Textures/texture.uasset" });

			_loreService.AddRevision(loreStream.Id, 10, "bbbb000000000000000000000000000000000000000000000000000000000010", user, "Lore code change", new[] { "Engine/Source/module.cpp" });
			_loreService.AddRevision(loreStream.Id, 11, "bbbb000000000000000000000000000000000000000000000000000000000011", user, "Lore content change", new[] { "Content/Textures/texture.uasset" });

			// Query Perforce for code-only commits
			ICommitCollection p4Commits = CommitService.GetCollection(p4Stream);
			List<ICommit> p4CodeCommits = await p4Commits.FindAsync(tags: new[] { CommitTag.Code }).ToListAsync();
			Assert.AreEqual(1, p4CodeCommits.Count);
			Assert.AreEqual("P4 code change", p4CodeCommits[0].Description);

			// Query Lore for code-only commits
			ICommitCollection loreCommits = CommitService.GetCollection(loreStream);
			List<ICommit> loreCodeCommits = await loreCommits.FindAsync(tags: new[] { CommitTag.Code }).ToListAsync();
			Assert.AreEqual(1, loreCodeCommits.Count);
			Assert.AreEqual("Lore code change", loreCodeCommits[0].Description);

			// Query Perforce for content-only commits
			List<ICommit> p4ContentCommits = await p4Commits.FindAsync(tags: new[] { CommitTag.Content }).ToListAsync();
			Assert.AreEqual(1, p4ContentCommits.Count);
			Assert.AreEqual("P4 content change", p4ContentCommits[0].Description);

			// Query Lore for content-only commits
			List<ICommit> loreContentCommits = await loreCommits.FindAsync(tags: new[] { CommitTag.Content }).ToListAsync();
			Assert.AreEqual(1, loreContentCommits.Count);
			Assert.AreEqual("Lore content change", loreContentCommits[0].Description);
		}

		[TestMethod]
		public async Task LoreStream_SupportsHashBasedAndOrderBasedLookupAsync()
		{
			(_, StreamConfig loreStream) = await SetupDualVcsProjectAsync();

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("testuser");
			string hash = "cccc000000000000000000000000000000000000000000000000000000000042";
			_loreService.AddRevision(loreStream.Id, 42, hash, user, "Lore revision 42", new[] { "file.cpp" });

			ICommitCollection commits = CommitService.GetCollection(loreStream);

			// Lookup by hash
			ICommit byHash = await commits.GetAsync(new CommitId(hash));
			Assert.AreEqual(42, byHash.Id.Order);
			Assert.AreEqual("Lore revision 42", byHash.Description);

			// Lookup by revision number
			ICommit byNumber = await commits.GetAsync(new CommitId("42"));
			Assert.AreEqual(42, byNumber.Id.Order);
			Assert.AreEqual("Lore revision 42", byNumber.Description);
		}

		[TestMethod]
		public async Task UnknownVcs_ThrowsKeyNotFoundExceptionAsync()
		{
			StreamConfig unknownStream = new StreamConfig { Id = new StreamId("unknown-stream"), Name = "Unknown", VCS = "UnknownVCS" };

			ProjectConfig projectConfig = new ProjectConfig
			{
				Id = new ProjectId("test"),
				Name = "Test",
				Streams = new List<StreamConfig> { unknownStream }
			};

			BuildConfig buildConfig = new BuildConfig();
			buildConfig.Projects = new List<ProjectConfig> { projectConfig };

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddBuildConfig(buildConfig);

			await SetConfigAsync(globalConfig);

			Assert.ThrowsExactly<KeyNotFoundException>(() => CommitService.GetCollection(unknownStream));
		}

		[TestMethod]
		public async Task FindAsync_WithSortOrder_WorksForBothVcsAsync()
		{
			(StreamConfig p4Stream, StreamConfig loreStream) = await SetupDualVcsProjectAsync();

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("testuser");

			AddPerforceChange(p4Stream.Id, 300, user, "P4 first", new[] { "a.cpp" });
			AddPerforceChange(p4Stream.Id, 301, user, "P4 second", new[] { "b.cpp" });
			AddPerforceChange(p4Stream.Id, 302, user, "P4 third", new[] { "c.cpp" });

			_loreService.AddRevision(loreStream.Id, 1, "dddd000000000000000000000000000000000000000000000000000000000001", user, "Lore first", new[] { "a.cpp" });
			_loreService.AddRevision(loreStream.Id, 2, "dddd000000000000000000000000000000000000000000000000000000000002", user, "Lore second", new[] { "b.cpp" });
			_loreService.AddRevision(loreStream.Id, 3, "dddd000000000000000000000000000000000000000000000000000000000003", user, "Lore third", new[] { "c.cpp" });

			// Ascending order for Perforce
			ICommitCollection p4Commits = CommitService.GetCollection(p4Stream);
			List<ICommit> p4Ascending = await p4Commits.FindAsync(sortOrder: CommitSortOrder.Ascending).ToListAsync();
			Assert.AreEqual(3, p4Ascending.Count);
			Assert.AreEqual("P4 first", p4Ascending[0].Description);
			Assert.AreEqual("P4 third", p4Ascending[2].Description);

			// Ascending order for Lore
			ICommitCollection loreCommits = CommitService.GetCollection(loreStream);
			List<ICommit> loreAscending = await loreCommits.FindAsync(sortOrder: CommitSortOrder.Ascending).ToListAsync();
			Assert.AreEqual(3, loreAscending.Count);
			Assert.AreEqual("Lore first", loreAscending[0].Description);
			Assert.AreEqual("Lore third", loreAscending[2].Description);
		}

		[TestMethod]
		public async Task LoreStream_HasCorrectRepositoryNameAsync()
		{
			StreamId loreStreamId = new StreamId("lore-with-repo");
			StreamConfig loreStream = CreateLoreStream(loreStreamId, "Lore-With-Repo", "my-custom-repo");

			Assert.AreEqual("Lore", loreStream.VCS);
			Assert.AreEqual("my-custom-repo", loreStream.RepositoryName);

			ProjectConfig projectConfig = new ProjectConfig
			{
				Id = new ProjectId("test"),
				Name = "Test",
				Streams = new List<StreamConfig> { loreStream }
			};

			BuildConfig buildConfig = new BuildConfig();
			buildConfig.Projects = new List<ProjectConfig> { projectConfig };

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddBuildConfig(buildConfig);

			await SetConfigAsync(globalConfig);

			// Verify the CommitService can create a collection for this stream
			ICommitCollection commits = CommitService.GetCollection(loreStream);
			Assert.IsNotNull(commits);
		}

		[TestMethod]
		public async Task FindAsync_WithMaxResults_WorksForLoreVcsAsync()
		{
			(_, StreamConfig loreStream) = await SetupDualVcsProjectAsync();

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("testuser");

			for (int i = 0; i < 5; i++)
			{
				_loreService.AddRevision(loreStream.Id, 100 + i, $"eeee00000000000000000000000000000000000000000000000000000000{100 + i:D4}", user, $"Lore rev {100 + i}", new[] { $"file{i}.cpp" });
			}

			ICommitCollection loreCommits = CommitService.GetCollection(loreStream);

			// All results
			List<ICommit> allResults = await loreCommits.FindAsync().ToListAsync();
			Assert.AreEqual(5, allResults.Count);

			// Limit to 2 results
			List<ICommit> limited = await loreCommits.FindAsync(maxResults: 2).ToListAsync();
			Assert.AreEqual(2, limited.Count);
			Assert.AreEqual("Lore rev 104", limited[0].Description);
			Assert.AreEqual("Lore rev 103", limited[1].Description);
		}

		#region Cross-branch revision number collisions

		/// <summary>
		/// Two streams pointing at two branches of the SAME Lore repository. This is the shape that
		/// makes the per-branch revision number unusable as an identity: Lore numbers revisions per
		/// branch, so both branches hold a revision 100, and they are different commits.
		/// </summary>
		async Task<(StreamConfig MainStream, StreamConfig ReleaseStream)> SetupTwoLoreBranchesAsync()
		{
			StreamConfig mainStream = CreateLoreStream(new StreamId("lore-main"), "Lore-Main", "shared-repo");
			StreamConfig releaseStream = CreateLoreStream(new StreamId("lore-release"), "Lore-Release", "shared-repo");

			ProjectConfig projectConfig = new ProjectConfig
			{
				Id = new ProjectId("lore-proj"),
				Name = "LoreProj",
				Streams = new List<StreamConfig> { mainStream, releaseStream }
			};

			BuildConfig buildConfig = new BuildConfig();
			buildConfig.Projects = new List<ProjectConfig> { projectConfig };

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddBuildConfig(buildConfig);

			await SetConfigAsync(globalConfig);

			return (mainStream, releaseStream);
		}

		const string MainRevision100Hash = "1111111111111111111111111111111111111111111111111111111111111111";
		const string ReleaseRevision100Hash = "2222222222222222222222222222222222222222222222222222222222222222";

		[TestMethod]
		public async Task SameRevisionNumberOnTwoBranches_HasDistinctCommitIdsAsync()
		{
			(StreamConfig mainStream, StreamConfig releaseStream) = await SetupTwoLoreBranchesAsync();

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("testuser");
			_loreService.AddRevision(mainStream.Id, 100, MainRevision100Hash, user, "Main rev 100", new[] { "Engine/Source/main.cpp" });
			_loreService.AddRevision(releaseStream.Id, 100, ReleaseRevision100Hash, user, "Release rev 100", new[] { "Engine/Source/release.cpp" });

			ICommit mainCommit = await CommitService.GetCollection(mainStream).GetAsync(new CommitId(MainRevision100Hash));
			ICommit releaseCommit = await CommitService.GetCollection(releaseStream).GetAsync(new CommitId(ReleaseRevision100Hash));

			// The ordering value collides - that is the whole point, and it is fine, because order is
			// only ever compared within one stream.
			Assert.AreEqual(100, mainCommit.Id.Order);
			Assert.AreEqual(100, releaseCommit.Id.Order);

			// The identity must not collide.
			Assert.AreNotEqual(mainCommit.Id.Name, releaseCommit.Id.Name);
			Assert.AreEqual(MainRevision100Hash, mainCommit.Id.Name);
			Assert.AreEqual(ReleaseRevision100Hash, releaseCommit.Id.Name);
			Assert.AreEqual("Main rev 100", mainCommit.Description);
			Assert.AreEqual("Release rev 100", releaseCommit.Description);
		}

		[TestMethod]
		public async Task CommitIdsFromOneBranch_DoNotResolveOnTheOtherAsync()
		{
			(StreamConfig mainStream, StreamConfig releaseStream) = await SetupTwoLoreBranchesAsync();

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("testuser");
			_loreService.AddRevision(mainStream.Id, 100, MainRevision100Hash, user, "Main rev 100", new[] { "Engine/Source/main.cpp" });
			_loreService.AddRevision(releaseStream.Id, 100, ReleaseRevision100Hash, user, "Release rev 100", new[] { "Engine/Source/release.cpp" });

			// Reading main's commit id out of the release stream must not silently return release's
			// revision 100. Under number identity both ids were the string "100" and this returned the
			// wrong commit with no error at all.
			ICommit resolved = await CommitService.GetCollection(mainStream).GetAsync(new CommitId(MainRevision100Hash));
			Assert.AreEqual("Main rev 100", resolved.Description);

			List<ICommit> releaseCommits = await CommitService.GetCollection(releaseStream).FindAsync().ToListAsync();
			Assert.AreEqual(1, releaseCommits.Count);
			Assert.AreEqual(ReleaseRevision100Hash, releaseCommits[0].Id.Name);
			Assert.IsFalse(releaseCommits.Any(x => x.Id.Name == MainRevision100Hash), "a commit from another branch must not appear in this stream");
		}

		[TestMethod]
		public async Task CollidingCommitIds_AreDistinctAsDictionaryKeysAsync()
		{
			(StreamConfig mainStream, StreamConfig releaseStream) = await SetupTwoLoreBranchesAsync();

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("testuser");
			_loreService.AddRevision(mainStream.Id, 100, MainRevision100Hash, user, "Main rev 100", new[] { "Engine/Source/main.cpp" });
			_loreService.AddRevision(releaseStream.Id, 100, ReleaseRevision100Hash, user, "Release rev 100", new[] { "Engine/Source/release.cpp" });

			ICommit mainCommit = await CommitService.GetCollection(mainStream).GetAsync(new CommitId(MainRevision100Hash));
			ICommit releaseCommit = await CommitService.GetCollection(releaseStream).GetAsync(new CommitId(ReleaseRevision100Hash));

			// CommitId-typed sets compare by name, which is what dedup and suspect matching rely on.
			HashSet<CommitId> seen = new HashSet<CommitId> { mainCommit.Id };
			Assert.IsFalse(seen.Contains(releaseCommit.Id), "two branches' commits must not dedupe into one");
			Assert.IsTrue(seen.Add(releaseCommit.Id));
			Assert.AreEqual(2, seen.Count);
		}

		#endregion

		/// <summary>
		/// A job search from change 0 on a Lore stream reaches every job, although Lore resolves revision 0
		/// to the branch tip, and combines with an upper bound that is a revision signature carrying its order
		/// </summary>
		[TestMethod]
		public async Task JobSearchFromChangeZero_OnLoreStream_ReachesJobsBelowTheTipAsync()
		{
			(_, StreamConfig loreStream) = await SetupDualVcsProjectAsync();

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("testuser");
			string[] hashes =
			[
				"cccc000000000000000000000000000000000000000000000000000000000001",
				"cccc000000000000000000000000000000000000000000000000000000000002",
				"cccc000000000000000000000000000000000000000000000000000000000003",
				"cccc000000000000000000000000000000000000000000000000000000000004",
			];
			for (int number = 1; number <= hashes.Length; number++)
			{
				_loreService.AddRevision(loreStream.Id, number, hashes[number - 1], user, $"Lore rev {number}", new[] { "Engine/Source/file.cpp" });
			}

			// Resolved as a commit, revision 0 is the tip
			CommitId zero = CommitIdWithOrder.FromPerforceChange(0);
			CommitIdWithOrder tip = await CommitService.GetOrderedAsync(loreStream.Id, zero);
			Assert.AreEqual(hashes[3], tip.Name);
			Assert.AreEqual(4, tip.Order);

			// Jobs at every revision but the tip
			ITemplate template = await TemplateCollection.GetOrAddAsync(new TemplateConfig { Name = "Test template" });
			IGraph graph = await GraphCollection.AddAsync(template);
			TemplateId templateId = loreStream.Templates[0].Id;

			List<IJob> jobs = new List<IJob>();
			for (int number = 1; number <= 3; number++)
			{
				CommitIdWithOrder commitId = new CommitIdWithOrder(hashes[number - 1], number);
				jobs.Add(await JobCollection.AddAsync(JobIdUtils.GenerateNewId(), loreStream.Id, templateId, template.Hash, graph, "Test job", commitId, commitId, new CreateJobOptions()));
			}

			// As a lower bound, it is before the first revision
			IReadOnlyList<IJob> fromZero = await JobCollection.FindAsync(new FindJobOptions(StreamId: loreStream.Id, MinCommitId: zero));
			CollectionAssert.AreEquivalent(new[] { hashes[0], hashes[1], hashes[2] }, fromZero.Select(x => x.CommitId.Name).ToList());

			// The same lower bound with the upper bound a gate search passes once it has stepped back a job
			IReadOnlyList<IJob> upToSecond = await JobCollection.FindAsync(new FindJobOptions(StreamId: loreStream.Id, MinCommitId: zero, MaxCommitId: jobs[1].CommitId));
			CollectionAssert.AreEquivalent(new[] { hashes[0], hashes[1] }, upToSecond.Select(x => x.CommitId.Name).ToList());
		}
	}
}
