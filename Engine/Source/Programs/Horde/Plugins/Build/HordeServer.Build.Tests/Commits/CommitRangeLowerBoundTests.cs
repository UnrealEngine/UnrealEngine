// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Graphs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Streams;
using HordeServer.Jobs;
using HordeServer.Jobs.Templates;
using HordeServer.Jobs.TestData;
using HordeServer.Projects;
using HordeServer.Streams;
using HordeServer.Users;
using Microsoft.Extensions.DependencyInjection;
using MongoDB.Bson;

namespace HordeServer.Tests.Commits
{
	/// <summary>
	/// Queries bounded below by change 0, on a stream whose version control resolves change 0 to its latest
	/// change. The bound means "from the first commit", so each query has to reach what sits behind the latest change.
	/// </summary>
	[TestClass]
	public class CommitRangeLowerBoundTests : BuildTestSetup
	{
		const int Change = 100;
		const int LatestChange = 200;

		StreamId StreamId { get; } = new StreamId("foo");
		CommitId Zero { get; } = CommitId.FromPerforceChange(0);

		[TestInitialize]
		public async Task SetupAsync()
		{
			await UpdateConfigAsync(globalConfig =>
			{
				ProjectConfig projectConfig = new ProjectConfig();
				projectConfig.Streams.Add(new StreamConfig { Id = StreamId });
				globalConfig.Plugins.GetBuildConfig().Projects.Add(projectConfig);
			});

			IUser bob = await UserCollection.FindOrAddUserByLoginAsync("Bob");
			PerforceService.AddChange(StreamId, Change, bob, "", new[] { "code.cpp" });
			PerforceService.AddChange(StreamId, LatestChange, bob, "", new[] { "code.cpp" });
			PerforceService.StreamsResolvingZeroToLatest.Add(StreamId);

			// The stand-in is in effect: resolved as a commit, change 0 is the latest change
			CommitIdWithOrder resolvedZero = await CommitService.GetOrderedAsync(StreamId, Zero);
			Assert.AreEqual(LatestChange, resolvedZero.Order);
		}

		[TestMethod]
		public async Task FindArtifactsFromChangeZeroAsync()
		{
			IArtifactCollection artifactCollection = ServiceProvider.GetRequiredService<IArtifactCollection>();
			IArtifactBuilder artifact = await artifactCollection.CreateAsync(new ArtifactName("default"), ArtifactType.StepOutput, null, StreamId, CommitIdWithOrder.FromPerforceChange(Change), new string[] { "test" }, Array.Empty<string>());

			List<IArtifact> artifacts = await artifactCollection.FindAsync(streamId: StreamId, minCommitId: Zero).ToListAsync();
			Assert.AreEqual(1, artifacts.Count);
			Assert.AreEqual(artifact.Id, artifacts[0].Id);
		}

		[TestMethod]
		public async Task FindTestDataFromChangeZeroAsync()
		{
			ITemplate template = await TemplateCollection.GetOrAddAsync(new TemplateConfig { Name = "Test template" });
			IGraph graph = await GraphCollection.AddAsync(template);

			CommitIdWithOrder commitId = CommitIdWithOrder.FromPerforceChange(Change);
			IJob job = await JobCollection.AddAsync(JobIdUtils.GenerateNewId(), StreamId, new TemplateId("test-template"), template.Hash, graph, "Test job", commitId, commitId, new CreateJobOptions());
			await TestDataCollection.AddAsync(job, job.Batches[0].Steps[0], new[] { ("Test Key", new BsonDocument("value", 1)) });

			IReadOnlyList<ITestData> testData = await TestDataCollection.FindAsync(StreamId, Zero, null, null, null);
			Assert.AreEqual(1, testData.Count);
			Assert.AreEqual(job.Id, testData[0].JobId);
		}
	}
}
