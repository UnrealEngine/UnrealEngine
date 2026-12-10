// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using EpicGames.Core;
using EpicGames.Horde.Agents;
using EpicGames.Horde.Agents.Pools;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Graphs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Streams;
using HordeCommon.Rpc.Messages;
using HordeServer.Acls;
using HordeServer.Agents;
using HordeServer.Artifacts;
using HordeServer.Auditing;
using HordeServer.Jobs;
using HordeServer.Jobs.Templates;
using HordeServer.Logs;
using HordeServer.Projects;
using HordeServer.Server;
using HordeServer.Streams;
using HordeServer.Users;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.Logging;
using MongoDB.Bson;
using MongoDB.Driver;

namespace HordeServer.Tests.Jobs
{
	using ProjectId = EpicGames.Horde.Projects.ProjectId;

	[TestClass]
	public class JobServiceTests : BuildTestSetup
	{
		[TestMethod]
		public async Task TestChainedJobsAsync()
		{
			ProjectId projectId = new ProjectId("ue5");
			StreamId streamId = new StreamId("ue5-main");
			TemplateId templateRefId1 = new TemplateId("template1");
			TemplateId templateRefId2 = new TemplateId("template2");

			StreamConfig streamConfig = new StreamConfig { Id = streamId };
			streamConfig.Templates.Add(new TemplateRefConfig { Id = templateRefId1, Name = "Test Template", ChainedJobs = new List<ChainedJobTemplateConfig> { new ChainedJobTemplateConfig { TemplateId = templateRefId2, Trigger = "Setup Build" } } });
			streamConfig.Templates.Add(new TemplateRefConfig { Id = templateRefId2, Name = "Test Template" });
			streamConfig.Tabs.Add(new TabConfig { Title = "foo", Templates = new List<TemplateId> { templateRefId1, templateRefId2 } });

			ProjectConfig projectConfig = new ProjectConfig { Id = projectId };
			projectConfig.Streams.Add(streamConfig);

			BuildConfig buildConfig = new BuildConfig();
			buildConfig.Projects.Add(projectConfig);

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddBuildConfig(buildConfig);

			await SetConfigAsync(globalConfig);

			CreateJobOptions options = new CreateJobOptions();
			options.PreflightCommitId = CommitId.FromPerforceChange(999);
			options.JobTriggers.AddRange(streamConfig.Templates[0].ChainedJobs!);

			ITemplate template = await TemplateCollection.GetOrAddAsync(streamConfig.Templates[0]);

			IGraph graph = await GraphCollection.AddAsync(template);

			IJob job = await JobService.CreateJobAsync(null, streamConfig, templateRefId1, template.Hash, graph, "Hello", CommitIdWithOrder.FromPerforceChange(1234), CommitIdWithOrder.FromPerforceChange(1233), options);
			Assert.AreEqual(1, job.ChainedJobs.Count);

			job = Deref(await JobService.UpdateBatchAsync(job, job.Batches[0].Id, streamConfig, LogIdUtils.GenerateNewId(), JobStepBatchState.Running));
			job = Deref(await JobService.UpdateStepAsync(job, job.Batches[0].Id, job.Batches[0].Steps[0].Id, streamConfig, JobStepState.Running));
			job = Deref(await JobService.UpdateStepAsync(job, job.Batches[0].Id, job.Batches[0].Steps[0].Id, streamConfig, JobStepState.Completed, JobStepOutcome.Success));

			Assert.IsNotNull(job.ChainedJobs[0].JobId);

			IJob? chainedJob = await JobCollection.GetAsync(job.ChainedJobs[0].JobId!.Value);
			Assert.IsNotNull(chainedJob);
			Assert.AreEqual(chainedJob!.Id, job!.ChainedJobs[0].JobId);

			Assert.AreEqual(chainedJob!.CommitId, job!.CommitId);
			Assert.AreEqual(chainedJob!.CodeCommitId, job!.CodeCommitId);
			Assert.AreEqual(chainedJob!.PreflightCommitId, job!.PreflightCommitId);
			Assert.AreEqual(chainedJob!.StartedByUserId, job!.StartedByUserId);
		}

		[TestMethod]
		public async Task JobAuditLogOmitsStepTransitionsAsync()
		{
			ProjectId projectId = new ProjectId("ue5");
			StreamId streamId = new StreamId("ue5-main");
			TemplateId templateRefId = new TemplateId("template1");

			StreamConfig streamConfig = new StreamConfig { Id = streamId };
			streamConfig.Templates.Add(new TemplateRefConfig { Id = templateRefId, Name = "Test Template" });
			streamConfig.Tabs.Add(new TabConfig { Title = "foo", Templates = new List<TemplateId> { templateRefId } });

			ProjectConfig projectConfig = new ProjectConfig { Id = projectId };
			projectConfig.Streams.Add(streamConfig);

			BuildConfig buildConfig = new BuildConfig();
			buildConfig.Projects.Add(projectConfig);

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddBuildConfig(buildConfig);

			await SetConfigAsync(globalConfig);

			ITemplate template = await TemplateCollection.GetOrAddAsync(streamConfig.Templates[0]);
			IGraph graph = await GraphCollection.AddAsync(template);

			IJob job = await JobService.CreateJobAsync(null, streamConfig, templateRefId, template.Hash, graph, "Hello", CommitIdWithOrder.FromPerforceChange(1234), CommitIdWithOrder.FromPerforceChange(1233), new CreateJobOptions());

			job = Deref(await JobService.UpdateBatchAsync(job, job.Batches[0].Id, streamConfig, LogIdUtils.GenerateNewId(), JobStepBatchState.Running));
			job = Deref(await JobService.UpdateStepAsync(job, job.Batches[0].Id, job.Batches[0].Steps[0].Id, streamConfig, JobStepState.Running));
			job = Deref(await JobService.UpdateStepAsync(job, job.Batches[0].Id, job.Batches[0].Steps[0].Id, streamConfig, JobStepState.Completed, JobStepOutcome.Success));

			IAuditLogChannel<JobId> log = JobService.GetJobLogger(job.Id);
			await log.FlushAsync();
			List<string> messages = new List<string>();
			await foreach (IAuditLogMessage message in log.FindAsync())
			{
				messages.Add(message.Data);
			}

			Assert.IsTrue(messages.Any(x => x.Contains("Job " + job.Id + " added", StringComparison.Ordinal)));
			Assert.IsTrue(messages.Any(x => x.Contains("Creating job at CL", StringComparison.Ordinal)));
			Assert.IsTrue(messages.Any(x => x.Contains("Transitioning job", StringComparison.Ordinal) && x.Contains("to state", StringComparison.Ordinal)));
			Assert.IsFalse(messages.Any(x => x.Contains("Transitioned job", StringComparison.Ordinal)));
			Assert.IsFalse(messages.Any(x => x.Contains("Setting step", StringComparison.Ordinal)));
		}

		[TestMethod]
		public async Task ChangeQueryTestAsync()
		{
			StreamId streamId = new StreamId("ue5-main");
			StreamConfig streamConfig = new StreamConfig { Id = streamId };

			ProjectId projectId = new ProjectId("ue5");
			ProjectConfig projectConfig = new ProjectConfig { Id = projectId, Name = "UE4", Streams = new List<StreamConfig> { streamConfig } };

			BuildConfig buildConfig = new BuildConfig();
			buildConfig.Projects = new List<ProjectConfig> { projectConfig };

			GlobalConfig config = new GlobalConfig();
			config.Plugins.AddBuildConfig(buildConfig);
			await SetConfigAsync(config);

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("Bob");

			PerforceService.AddChange(streamId, 1000, user, "", new[] { "Foo.cpp" });
			PerforceService.AddChange(streamId, 1001, user, "", new[] { "Bar.cpp" });
			PerforceService.AddChange(streamId, 1002, user, "", new[] { "Baz.cpp" });
			PerforceService.AddChange(streamId, 1003, user, "", new[] { "Foo.uasset" });
			PerforceService.AddChange(streamId, 1004, user, "", new[] { "Foo.uasset" });

			ICommitCollection commits = PerforceService.GetCommits(streamConfig);

			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { CommitTag = CommitTag.Code }, null, commits, CancellationToken.None);
				Assert.AreEqual(1002, change!.GetPerforceChange());
			}
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { CommitTag = CommitTag.Content }, null, commits, CancellationToken.None);
				Assert.AreEqual(1004, change!.GetPerforceChange());
			}
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { CommitTag = CommitTag.Content, Condition = "tag.code == 1" }, new List<CommitTag> { CommitTag.Code }, commits, CancellationToken.None);
				Assert.AreEqual(1004, change!.GetPerforceChange());
			}
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { CommitTag = CommitTag.Content, Condition = "tag.content == 1" }, new List<CommitTag> { CommitTag.Code }, commits, CancellationToken.None);
				Assert.IsNull(change);
			}
		}

		[TestMethod]
		public async Task ChangeQueryMultipleTemplatesTestAsync()
		{
			ProjectId projectId = new ProjectId("ue5");
			StreamId streamId = new StreamId("ue5-main");
			TemplateId templateRefId1 = new TemplateId("template1");
			TemplateId templateRefId2 = new TemplateId("template2");
			TemplateId templateRefId3 = new TemplateId("template3");

			StreamConfig streamConfig = new StreamConfig { Id = streamId };
			streamConfig.Templates.Add(new TemplateRefConfig { Id = templateRefId1, Name = "Test Template 1" });
			streamConfig.Templates.Add(new TemplateRefConfig { Id = templateRefId2, Name = "Test Template 2" });
			streamConfig.Tabs.Add(new TabConfig { Title = "foo", Templates = new List<TemplateId> { templateRefId1, templateRefId2 } });

			ProjectConfig projectConfig = new ProjectConfig { Id = projectId };
			projectConfig.Streams.Add(streamConfig);

			BuildConfig buildConfig = new BuildConfig();
			buildConfig.Projects.Add(projectConfig);

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddBuildConfig(buildConfig);

			await SetConfigAsync(globalConfig);

			async Task<IJob> CreateRunningJobAsync(TemplateRefConfig templateRef, int change)
			{
				ITemplate template = await TemplateCollection.GetOrAddAsync(templateRef);
				IGraph graph = await GraphCollection.AddAsync(template);

				IJob job = await JobService.CreateJobAsync(null, streamConfig, templateRef.Id, template.Hash, graph, "Hello", CommitIdWithOrder.FromPerforceChange(change), CommitIdWithOrder.FromPerforceChange(change), new CreateJobOptions());
				job = Deref(await JobService.UpdateBatchAsync(job, job.Batches[0].Id, streamConfig, LogIdUtils.GenerateNewId(), JobStepBatchState.Running));
				return Deref(await JobService.UpdateStepAsync(job, job.Batches[0].Id, job.Batches[0].Steps[0].Id, streamConfig, JobStepState.Running));
			}

			async Task CreateCompletedJobAsync(TemplateRefConfig templateRef, int change)
			{
				IJob job = await CreateRunningJobAsync(templateRef, change);
				Deref(await JobService.UpdateStepAsync(job, job.Batches[0].Id, job.Batches[0].Steps[0].Id, streamConfig, JobStepState.Completed, JobStepOutcome.Success));
			}

			await CreateCompletedJobAsync(streamConfig.Templates[1], 1010);
			for (int change = 1000; change <= 1005; change++)
			{
				await CreateCompletedJobAsync(streamConfig.Templates[0], change);
			}
			await CreateRunningJobAsync(streamConfig.Templates[0], 1011);

			ICommitCollection commits = PerforceService.GetCommits(streamConfig);

			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateId = templateRefId1 }, null, commits, CancellationToken.None);
				Assert.AreEqual(1005, change!.GetPerforceChange());
			}
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateIds = new List<TemplateId> { templateRefId1 } }, null, commits, CancellationToken.None);
				Assert.AreEqual(1005, change!.GetPerforceChange());
			}
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateIds = new List<TemplateId> { templateRefId1, templateRefId2 } }, null, commits, CancellationToken.None);
				Assert.AreEqual(1010, change!.GetPerforceChange());
			}
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateId = templateRefId1, TemplateIds = new List<TemplateId> { templateRefId2 } }, null, commits, CancellationToken.None);
				Assert.AreEqual(1010, change!.GetPerforceChange());
			}
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateIds = new List<TemplateId> { templateRefId3 } }, null, commits, CancellationToken.None);
				Assert.IsNull(change);
			}
			{
				ChangeQueryMessage message = new ChangeQueryMessage(new ChangeQueryConfig { TemplateId = templateRefId1, TemplateIds = new List<TemplateId> { templateRefId2 } });
				CollectionAssert.AreEqual(new List<TemplateId> { templateRefId2 }, message.TemplateIds);

				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, message, null, commits, CancellationToken.None);
				Assert.AreEqual(1010, change!.GetPerforceChange());
			}
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateId = templateRefId2, TemplateIds = new List<TemplateId> { templateRefId1 } }, null, commits, CancellationToken.None);
				Assert.AreEqual(1010, change!.GetPerforceChange());
			}

			IMongoCollection<BsonDocument> jobsCollection = MongoService.GetCollection<BsonDocument>("Jobs");
			UpdateResult result = await jobsCollection.UpdateManyAsync(Builders<BsonDocument>.Filter.Eq("TemplateId", templateRefId2.ToString()) & Builders<BsonDocument>.Filter.Eq("Change", 1010), Builders<BsonDocument>.Update.Set("CreateTimeUtc", DateTime.UtcNow - TimeSpan.FromDays(4.0)));
			Assert.AreEqual(1, result.ModifiedCount);

			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateId = templateRefId2 }, null, commits, CancellationToken.None);
				Assert.AreEqual(1010, change!.GetPerforceChange());
			}
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateId = templateRefId1, TemplateIds = new List<TemplateId> { templateRefId2 } }, null, commits, CancellationToken.None);
				Assert.AreEqual(1005, change!.GetPerforceChange());
			}
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateIds = new List<TemplateId> { templateRefId2 } }, null, commits, CancellationToken.None);
				Assert.IsNull(change);
			}
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateId = templateRefId2, TemplateIds = new List<TemplateId> { templateRefId1 } }, null, commits, CancellationToken.None);
				Assert.AreEqual(1005, change!.GetPerforceChange());
			}
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateId = templateRefId2, TemplateIds = new List<TemplateId>() }, null, commits, CancellationToken.None);
				Assert.AreEqual(1010, change!.GetPerforceChange());
			}

			await UpdateConfigAsync(config => config.Plugins.GetBuildConfig().ChangeQueryTemplateIdsMaxAgeDays = 5);
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateIds = new List<TemplateId> { templateRefId2 } }, null, commits, CancellationToken.None);
				Assert.AreEqual(1010, change!.GetPerforceChange());
			}

			await UpdateConfigAsync(config => config.Plugins.GetBuildConfig().ChangeQueryTemplateIdsMaxAgeDays = 1);
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateIds = new List<TemplateId> { templateRefId2 } }, null, commits, CancellationToken.None);
				Assert.IsNull(change);
			}

			await UpdateConfigAsync(config => config.Plugins.GetBuildConfig().ChangeQueryTemplateIdsMaxAgeDays = 0);
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateIds = new List<TemplateId> { templateRefId2 } }, null, commits, CancellationToken.None);
				Assert.AreEqual(1010, change!.GetPerforceChange());
			}

			await UpdateConfigAsync(config => config.Plugins.GetBuildConfig().ChangeQueryTemplateIdsMaxAgeDays = 1000000);
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateIds = new List<TemplateId> { templateRefId2 } }, null, commits, CancellationToken.None);
				Assert.AreEqual(1010, change!.GetPerforceChange());
			}

			await UpdateConfigAsync(config => config.Plugins.GetBuildConfig().ChangeQueryMaxTemplates = 1);
			{
				CommitIdWithOrder? change = await JobService.EvaluateChangeQueryAsync(streamId, new ChangeQueryConfig { TemplateId = templateRefId1, TemplateIds = new List<TemplateId> { templateRefId2 } }, null, commits, CancellationToken.None);
				Assert.AreEqual(1005, change!.GetPerforceChange());
			}
		}

		sealed class RecordingLogger : ILogger
		{
			public List<LogLevel> Entries { get; } = [];

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;
			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter) => Entries.Add(logLevel);
		}

		[TestMethod]
		public void ChangeQueryTemplateIdsWithoutTemplateIdWarns()
		{
			StreamConfig streamConfig = new StreamConfig();
#pragma warning disable CS0618 // Type or member is obsolete
			streamConfig.DefaultPreflight = new DefaultPreflightConfig { Change = new ChangeQueryConfig { TemplateIds = new List<TemplateId> { new TemplateId("template2") } } };
#pragma warning restore CS0618 // Type or member is obsolete
			streamConfig.Templates.Add(new TemplateRefConfig { Id = new TemplateId("template1"), DefaultChange = new List<ChangeQueryConfig> { new ChangeQueryConfig { TemplateId = new TemplateId("template1"), TemplateIds = new List<TemplateId> { new TemplateId("template2") } } } });

			RecordingLogger logger = new RecordingLogger();
			streamConfig.PostLoad(new StreamId("ue5-main"), new ProjectConfig(), Array.Empty<ArtifactTypeConfig>(), logger);
			Assert.AreEqual(1, logger.Entries.Count(x => x == LogLevel.Warning));
		}

		[TestMethod]
		public async Task StopAnyDuplicateJobsByPreflightAsync()
		{
			Fixture fixture = await CreateFixtureAsync();

			string[] args = { "-Target=bogus" };
			IJob orgJob = await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "elvis", 1000, args);
			IJob newJob = await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "elvis", 1000, args);
			IJob differentTplRef = await CreatePreflightJobAsync(fixture, "tpl-ref-other", "tpl-hash-1", "elvis", 1000, args);
			IJob differentTplHash = await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-other", "elvis", 1000, args);
			IJob differentUserName = await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "julia", 1000, args);
			IJob differentArgs = await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "elvis", 1000, new[] { "-Target=other" });

			orgJob = (await JobService.GetJobAsync(orgJob.Id))!;
			newJob = (await JobService.GetJobAsync(newJob.Id))!;
			differentTplRef = (await JobService.GetJobAsync(differentTplRef.Id))!;
			differentTplHash = (await JobService.GetJobAsync(differentTplHash.Id))!;
			differentUserName = (await JobService.GetJobAsync(differentUserName.Id))!;
			differentArgs = (await JobService.GetJobAsync(differentArgs.Id))!;

			Assert.AreEqual(KnownUsers.System, orgJob.AbortedByUserId);
			Assert.IsNull(newJob.AbortedByUserId);
			Assert.IsNull(differentTplRef.AbortedByUserId);
			Assert.IsNull(differentTplHash.AbortedByUserId);
			Assert.IsNull(differentUserName.AbortedByUserId);
			Assert.IsNull(differentArgs.AbortedByUserId);
		}

		[TestMethod]
		public async Task TestJobTemplateSettingsAsync()
		{
			// Scenario: User creates a number of preflights
			// Expected: The users job template settings are populated and updated in place

			Fixture fixture = await CreateFixtureAsync();
			await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "elvis", 1000, new[] { "-Target=targeta" });
			await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "julia", 1000, new[] { "-Target=targeta" });
			await CreatePreflightJobAsync(fixture, "tpl-ref-other", "tpl-hash-1", "elvis", 1001, new[] { "-Target=targetb" });
			await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "elvis", 1002, new[] { "-Target=targetc" });
			await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "elvis", 1003, new[] { "-Target=targetd" });
			await CreatePreflightJobAsync(fixture, "tpl-ref-other", "tpl-hash-1", "julia", 1004, new[] { "-Target=targete" });
			await CreatePreflightJobAsync(fixture, "tpl-ref-other", "tpl-hash-1", "elvis", 1004, new[] { "-Target=targete" });

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("elvis")!;
			IUserSettings settings = await UserCollection.GetSettingsAsync(user!.Id)!;

			Assert.IsNotNull(settings.JobTemplateSettings);
			Assert.AreEqual(2, settings.JobTemplateSettings!.Count);

			TemplateId templateRef1 = new TemplateId("tpl-ref-1");
			IUserJobTemplateSettings? templateSettings = settings.JobTemplateSettings.FirstOrDefault(x => x.TemplateId == templateRef1);
			Assert.IsNotNull(templateSettings);
			Assert.AreEqual("-Target=targetd", templateSettings.Arguments[0]);

			TemplateId templateRefOther = new TemplateId("tpl-ref-other");
			templateSettings = settings.JobTemplateSettings.FirstOrDefault(x => x.TemplateId == templateRefOther);
			Assert.IsNotNull(templateSettings);
			Assert.AreEqual("-Target=targete", templateSettings.Arguments[0]);
		}

		[TestMethod]
		public async Task JobStartedOnBehalfOfAUserOnlyReplacesTheSameServiceAccountsJobAsync()
		{
			// Scenario: A user and two service accounts acting for that user preflight the same change with the same template and arguments
			// Expected: A new job only replaces the earlier job from the same starter, so a service account cannot abort a job the user started

			Fixture fixture = await CreateFixtureAsync();

			const string Bot = "corp:acme.build-bot";
			const string OtherBot = "corp:acme.other-bot";

			string[] args = { "-Target=bogus" };
			IJob ownJob = await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "elvis", 1000, args);
			IJob botJob = await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "elvis", 1000, args, Bot);
			IJob otherBotJob = await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "elvis", 1000, args, OtherBot);

			Assert.IsNull((await JobService.GetJobAsync(ownJob.Id))!.AbortedByUserId);
			Assert.IsNull((await JobService.GetJobAsync(botJob.Id))!.AbortedByUserId);
			Assert.IsNull((await JobService.GetJobAsync(otherBotJob.Id))!.AbortedByUserId);

			IJob newBotJob = await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "elvis", 1000, args, Bot);

			Assert.IsNull((await JobService.GetJobAsync(ownJob.Id))!.AbortedByUserId);
			Assert.AreEqual(KnownUsers.System, (await JobService.GetJobAsync(botJob.Id))!.AbortedByUserId);
			Assert.IsNull((await JobService.GetJobAsync(otherBotJob.Id))!.AbortedByUserId);
			Assert.IsNull((await JobService.GetJobAsync(newBotJob.Id))!.AbortedByUserId);

			IJob newOwnJob = await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "elvis", 1000, args);

			Assert.AreEqual(KnownUsers.System, (await JobService.GetJobAsync(ownJob.Id))!.AbortedByUserId);
			Assert.IsNull((await JobService.GetJobAsync(otherBotJob.Id))!.AbortedByUserId);
			Assert.IsNull((await JobService.GetJobAsync(newBotJob.Id))!.AbortedByUserId);
			Assert.IsNull((await JobService.GetJobAsync(newOwnJob.Id))!.AbortedByUserId);
		}

		[TestMethod]
		public async Task JobStartedOnBehalfOfAUserLeavesTheirSettingsAloneAsync()
		{
			// Scenario: A user starts a preflight, then a service account starts another one on their behalf
			// Expected: Only the job the user started is pinned for them, and their template settings keep the arguments they chose

			Fixture fixture = await CreateFixtureAsync();

			const string Bot = "corp:acme.build-bot";

			IJob ownJob = await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "elvis", 1000, new[] { "-Target=own" });
			IJob botJob = await CreatePreflightJobAsync(fixture, "tpl-ref-1", "tpl-hash-1", "elvis", 1001, new[] { "-Target=bot" }, Bot);

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("elvis");
			IUser bot = await UserCollection.FindOrAddUserByLoginAsync(Bot);

			// Both ids are stored with the job
			botJob = (await JobService.GetJobAsync(botJob.Id))!;
			Assert.AreEqual(user.Id, botJob.StartedByUserId);
			Assert.AreEqual(bot.Id, botJob.StartedViaUserId);
			Assert.IsNull((await JobService.GetJobAsync(ownJob.Id))!.StartedViaUserId);

			IUserSettings settings = await UserCollection.GetSettingsAsync(user.Id);
			CollectionAssert.AreEqual(new[] { ownJob.Id }, settings.PinnedJobIds.ToArray());
			Assert.IsNotNull(settings.JobTemplateSettings);
			Assert.AreEqual(1, settings.JobTemplateSettings.Count);
			Assert.AreEqual("-Target=own", settings.JobTemplateSettings[0].Arguments[0]);

			// Nor is anything recorded for the service account
			IUserSettings botSettings = await UserCollection.GetSettingsAsync(bot.Id);
			Assert.AreEqual(0, botSettings.PinnedJobIds.Count);
			Assert.IsTrue(botSettings.JobTemplateSettings == null || botSettings.JobTemplateSettings.Count == 0);
		}

		[TestMethod]
		public async Task JobStartedOnBehalfOfAUserIsNeverSubmittedAutomaticallyAsync()
		{
			// Scenario: Three preflights with the auto-submit flag complete successfully. A user started one, a service account started
			// one for its owner, and a service account started one on behalf of a user that it named.
			// Expected: The last one does not attempt the submit. The requests that would set the flag on it are refused by the
			// controller; this is the service's own guard, for a flag that got there some other way.

			StreamId streamId = new StreamId("ue5-main");
			TemplateId templateRefId = new TemplateId("template1");

			StreamConfig streamConfig = new StreamConfig { Id = streamId };
			streamConfig.Templates.Add(new TemplateRefConfig { Id = templateRefId, Name = "Test Template" });
			streamConfig.Tabs.Add(new TabConfig { Title = "foo", Templates = new List<TemplateId> { templateRefId } });

			ProjectConfig projectConfig = new ProjectConfig { Id = new ProjectId("ue5") };
			projectConfig.Streams.Add(streamConfig);

			BuildConfig buildConfig = new BuildConfig();
			buildConfig.Projects.Add(projectConfig);

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddBuildConfig(buildConfig);
			await SetConfigAsync(globalConfig);

			ITemplate template = await TemplateCollection.GetOrAddAsync(streamConfig.Templates[0]);
			IGraph graph = await GraphCollection.AddAsync(template);

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("elvis");
			IUser bot = await UserCollection.FindOrAddUserByLoginAsync("corp:acme.build-bot");

			async Task<IJob> RunPreflightAsync(int preflightChange, IUser? startedVia, bool namedUser)
			{
				CreateJobOptions options = new CreateJobOptions();
				options.PreflightCommitId = CommitId.FromPerforceChange(preflightChange);
				options.AutoSubmit = true;
				options.StartedByUserId = user.Id;
				options.StartedViaUserId = startedVia?.Id;
				if (namedUser)
				{
					// What the job controller stores on a job that a service account starts with the on-behalf-of header
					options.Claims.Add(new AclClaimConfig(HordeClaimTypes.OnBehalfOf, user.Id.ToString()));
				}

				IJob job = await JobService.CreateJobAsync(null, streamConfig, templateRefId, template.Hash, graph, "Hello", CommitIdWithOrder.FromPerforceChange(1234), CommitIdWithOrder.FromPerforceChange(1233), options);
				Assert.IsTrue(job.AutoSubmit);

				job = Deref(await JobService.UpdateBatchAsync(job, job.Batches[0].Id, streamConfig, LogIdUtils.GenerateNewId(), JobStepBatchState.Running));
				job = Deref(await JobService.UpdateStepAsync(job, job.Batches[0].Id, job.Batches[0].Steps[0].Id, streamConfig, JobStepState.Running));
				job = Deref(await JobService.UpdateStepAsync(job, job.Batches[0].Id, job.Batches[0].Steps[0].Id, streamConfig, JobStepState.Completed, JobStepOutcome.Success));
				return Deref(await JobService.GetJobAsync(job.Id));
			}

			// The Perforce stub cannot submit, and the failed attempt is recorded on the job
			IJob ownJob = await RunPreflightAsync(999, null, false);
			Assert.IsNotNull(ownJob.AutoSubmitMessage);
			Assert.IsFalse(ownJob.IsStartedOnBehalfOfUser());
			Assert.AreEqual(user.Id, ownJob.GetActingUserId());

			// Attributing a job to the owner of a service account takes nothing away from the account
			IJob ownerJob = await RunPreflightAsync(1000, bot, false);
			Assert.IsNotNull(ownerJob.AutoSubmitMessage);
			Assert.IsFalse(ownerJob.IsStartedOnBehalfOfUser());
			Assert.AreEqual(bot.Id, ownerJob.GetActingUserId());

			IJob namedUserJob = await RunPreflightAsync(1001, bot, true);
			Assert.IsNull(namedUserJob.AutoSubmitMessage);
			Assert.IsNull(namedUserJob.AutoSubmitChange);
			Assert.IsTrue(namedUserJob.IsStartedOnBehalfOfUser());
			Assert.AreEqual(user.Id, namedUserJob.GetActingUserId());
		}

		// Sets a config with one stream that has the given templates
		async Task<StreamConfig> SetStreamConfigAsync(params TemplateRefConfig[] templates)
		{
			StreamConfig streamConfig = new StreamConfig { Id = new StreamId("ue5-main") };
			streamConfig.Templates.AddRange(templates);
			streamConfig.Tabs.Add(new TabConfig { Title = "foo", Templates = templates.Select(x => x.Id).ToList() });

			ProjectConfig projectConfig = new ProjectConfig { Id = new ProjectId("ue5") };
			projectConfig.Streams.Add(streamConfig);

			BuildConfig buildConfig = new BuildConfig();
			buildConfig.Projects.Add(projectConfig);

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddBuildConfig(buildConfig);
			await SetConfigAsync(globalConfig);
			return streamConfig;
		}

		// Runs the first step of a job to a successful finish, and returns the job as it is stored afterwards
		async Task<IJob> CompleteFirstStepAsync(IJob job, StreamConfig streamConfig)
		{
			job = Deref(await JobService.UpdateBatchAsync(job, job.Batches[0].Id, streamConfig, LogIdUtils.GenerateNewId(), JobStepBatchState.Running));
			job = Deref(await JobService.UpdateStepAsync(job, job.Batches[0].Id, job.Batches[0].Steps[0].Id, streamConfig, JobStepState.Running));
			job = Deref(await JobService.UpdateStepAsync(job, job.Batches[0].Id, job.Batches[0].Steps[0].Id, streamConfig, JobStepState.Completed, JobStepOutcome.Success));
			return Deref(await JobService.GetJobAsync(job.Id));
		}

		[TestMethod]
		public async Task PreflightTagPreferenceFollowsTheUserWhoIsActingAsync()
		{
			// Scenario: Preflights complete successfully. A user has asked for their preflighted changes to be tagged, and a service
			// account has not. Then the two preferences are swapped.
			// Expected: The preference of the user applies to a job that they started, and to one that a service account started on
			// their behalf. A job that is attributed to them as the owner of the account follows the account's preference, as it did
			// before such jobs were attributed to owners.

			TemplateId templateRefId = new TemplateId("template1");
			StreamConfig streamConfig = await SetStreamConfigAsync(new TemplateRefConfig { Id = templateRefId, Name = "Test Template" });

			ITemplate template = await TemplateCollection.GetOrAddAsync(streamConfig.Templates[0]);
			IGraph graph = await GraphCollection.AddAsync(template);

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("elvis");
			IUser bot = await UserCollection.FindOrAddUserByLoginAsync("corp:acme.build-bot");

			async Task<bool> IsTaggedAsync(int preflightChange, IUser? startedVia, bool namedUser)
			{
				CreateJobOptions options = new CreateJobOptions();
				options.PreflightCommitId = CommitId.FromPerforceChange(preflightChange);
				options.StartedByUserId = user.Id;
				options.StartedViaUserId = startedVia?.Id;
				if (namedUser)
				{
					options.Claims.Add(new AclClaimConfig(HordeClaimTypes.OnBehalfOf, user.Id.ToString()));
				}

				IJob job = await JobService.CreateJobAsync(null, streamConfig, templateRefId, template.Hash, graph, "Hello", CommitIdWithOrder.FromPerforceChange(1234), CommitIdWithOrder.FromPerforceChange(1233), options);
				job = await CompleteFirstStepAsync(job, streamConfig);

				List<(int Change, string Description)> updates = PerforceService.UpdatedDescriptions.Where(x => x.Change == preflightChange).ToList();
				Assert.IsTrue(updates.All(x => x.Description.Contains($"#preflight {job.Id}", StringComparison.Ordinal)));
				return updates.Count > 0;
			}

			await UserCollection.UpdateSettingsAsync(user.Id, alwaysTagPreflightCL: true);
			Assert.IsTrue(await IsTaggedAsync(2000, null, false), "own job");
			Assert.IsTrue(await IsTaggedAsync(2001, bot, true), "job for a named user");
			Assert.IsFalse(await IsTaggedAsync(2002, bot, false), "job attributed to the owner");

			await UserCollection.UpdateSettingsAsync(user.Id, alwaysTagPreflightCL: false);
			await UserCollection.UpdateSettingsAsync(bot.Id, alwaysTagPreflightCL: true);
			Assert.IsFalse(await IsTaggedAsync(2003, null, false), "own job");
			Assert.IsFalse(await IsTaggedAsync(2004, bot, true), "job for a named user");
			Assert.IsTrue(await IsTaggedAsync(2005, bot, false), "job attributed to the owner");
		}

		[TestMethod]
		public async Task JobChainedFromAJobStartedOnBehalfOfAUserCarriesItsRestrictionsAsync()
		{
			// Scenario: A service account starts a preflight from a template that chains a second template, which chains a third. It
			// does so once on behalf of a user that it names, and once for its owner.
			// Expected: A chained job preflights the same change. The jobs chained from the first preflight carry the claim that keeps
			// them from being submitted automatically, all the way down the chain. The jobs chained from the second do not.

			TemplateId templateRefId1 = new TemplateId("template1");
			TemplateId templateRefId2 = new TemplateId("template2");
			TemplateId templateRefId3 = new TemplateId("template3");

			StreamConfig streamConfig = await SetStreamConfigAsync(
				new TemplateRefConfig { Id = templateRefId1, Name = "First", ChainedJobs = [new ChainedJobTemplateConfig { TemplateId = templateRefId2, Trigger = "Setup Build" }] },
				new TemplateRefConfig { Id = templateRefId2, Name = "Second", ChainedJobs = [new ChainedJobTemplateConfig { TemplateId = templateRefId3, Trigger = "Setup Build" }] },
				new TemplateRefConfig { Id = templateRefId3, Name = "Third" });

			ITemplate template = await TemplateCollection.GetOrAddAsync(streamConfig.Templates[0]);
			IGraph graph = await GraphCollection.AddAsync(template);

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("elvis");
			IUser bot = await UserCollection.FindOrAddUserByLoginAsync("corp:acme.build-bot");

			// Runs the first job, then the job chained from it, and returns the second and third jobs
			async Task<(IJob Second, IJob Third)> RunChainAsync(int preflightChange, bool namedUser)
			{
				CreateJobOptions options = new CreateJobOptions(streamConfig.Templates[0]);
				options.PreflightCommitId = CommitId.FromPerforceChange(preflightChange);
				options.StartedByUserId = user.Id;
				options.StartedViaUserId = bot.Id;
				if (namedUser)
				{
					options.Claims.Add(new AclClaimConfig(HordeClaimTypes.OnBehalfOf, user.Id.ToString()));
				}

				IJob first = await JobService.CreateJobAsync(null, streamConfig, templateRefId1, template.Hash, graph, "Hello", CommitIdWithOrder.FromPerforceChange(1234), CommitIdWithOrder.FromPerforceChange(1233), options);
				first = await CompleteFirstStepAsync(first, streamConfig);

				IJob second = Deref(await JobService.GetJobAsync(first.ChainedJobs[0].JobId!.Value));
				Assert.AreEqual(templateRefId2, second.TemplateId);
				Assert.AreEqual(first.PreflightCommitId, second.PreflightCommitId);
				second = await CompleteFirstStepAsync(second, streamConfig);

				IJob third = Deref(await JobService.GetJobAsync(second.ChainedJobs[0].JobId!.Value));
				Assert.AreEqual(templateRefId3, third.TemplateId);
				Assert.AreEqual(first.PreflightCommitId, third.PreflightCommitId);
				return (second, third);
			}

			// Chained from a job that was started on behalf of a named user
			(IJob second, IJob third) = await RunChainAsync(3000, true);
			foreach (IJob chained in new[] { second, third })
			{
				Assert.IsTrue(chained.IsStartedOnBehalfOfUser(), chained.Name);
				CollectionAssert.AreEqual(new[] { (HordeClaimTypes.OnBehalfOf, user.Id.ToString()) }, chained.Claims.Select(x => (x.Type, x.Value)).ToArray(), chained.Name);

				// As any chained job, nobody started it
				Assert.IsNull(chained.StartedByUserId);
				Assert.IsNull(chained.StartedViaUserId);
				Assert.IsNull(chained.GetActingUserId());
			}

			// The request to submit it automatically is refused
			ObjectResult? refused = await JobsController.UpdateJobAsync(second.Id, new UpdateJobRequest { AutoSubmit = true }) as ObjectResult;
			Assert.IsNotNull(refused);
			Assert.AreEqual(StatusCodes.Status400BadRequest, refused.StatusCode);
			StringAssert.Contains(refused.Value?.ToString() ?? String.Empty, "cannot be submitted automatically", StringComparison.Ordinal);
			Assert.IsFalse(Deref(await JobService.GetJobAsync(second.Id)).AutoSubmit);

			// And if the flag gets there some other way, the submit is not attempted
			third = Deref(await JobService.UpdateJobAsync(third, autoSubmit: true));
			Assert.IsTrue(third.AutoSubmit);
			third = await CompleteFirstStepAsync(third, streamConfig);
			Assert.IsNull(third.AutoSubmitMessage);
			Assert.IsNull(third.AutoSubmitChange);

			// Chained from a job that is attributed to the owner of the account: not restricted
			(second, third) = await RunChainAsync(3001, false);
			Assert.IsFalse(second.IsStartedOnBehalfOfUser());
			Assert.IsFalse(third.IsStartedOnBehalfOfUser());
			Assert.AreEqual(0, second.Claims.Count);
			Assert.IsInstanceOfType<OkResult>(await JobsController.UpdateJobAsync(second.Id, new UpdateJobRequest { AutoSubmit = true }));

			// The Perforce stub cannot submit, and the failed attempt is recorded on the job
			third = Deref(await JobService.UpdateJobAsync(third, autoSubmit: true));
			third = await CompleteFirstStepAsync(third, streamConfig);
			Assert.IsNotNull(third.AutoSubmitMessage);
		}

		private async Task<IJob> CreatePreflightJobAsync(Fixture fixture, string templateRefId, string templateHash, string startedByUserName, int preflightChange, string[] arguments, string? startedViaUserName = null)
		{
			IUser user = await UserCollection.FindOrAddUserByLoginAsync(startedByUserName);

			CreateJobOptions options = new CreateJobOptions();
			options.PreflightCommitId = CommitId.FromPerforceChange(preflightChange);
			options.StartedByUserId = user.Id;
			if (startedViaUserName != null)
			{
				options.StartedViaUserId = (await UserCollection.FindOrAddUserByLoginAsync(startedViaUserName)).Id;
			}
			options.Arguments.AddRange(arguments);

			return await JobService.CreateJobAsync(
				jobId: JobIdUtils.GenerateNewId(),
				streamConfig: fixture!.StreamConfig!,
				templateRefId: new TemplateId(templateRefId),
				templateHash: new ContentHash(Encoding.ASCII.GetBytes(templateHash)),
				graph: fixture!.Graph,
				name: "hello1",
				commitId: CommitIdWithOrder.FromPerforceChange(1000001),
				codeCommitId: CommitIdWithOrder.FromPerforceChange(1000002),
				options
			);
		}

		// Only test for cancelled preflights
		// [TestMethod]
		// public async Task StopAnyDuplicateJobsByChange()
		// {
		// 	TestSetup TestSetup = await GetTestSetup();
		// 	Fixture Fix = Fixture!;
		// 	IJob Job1 = Fix.Job1;
		// 	IJob Job2 = Fix.Job2;
		// 	
		// 	Assert.AreEqual(JobState.Waiting, Job1.GetState());
		// 	Assert.IsTrue(await JobService.UpdateBatchAsync(Job1, Job1.Batches[0].Id, ObjectId.GenerateNewId(), JobStepBatchState.Running));
		//
		// 	Job1 = (await JobService.GetJobAsync(Job1.Id))!;
		// 	Job2 = (await JobService.GetJobAsync(Job2.Id))!;
		// 	Assert.AreEqual(JobState.Running, Job1.GetState());
		// 	Assert.AreEqual(JobState.Complete, Job2.GetState());
		// 	
		// 	IJob Job3 = await JobService.CreateJobAsync(null, Fix.Stream!.Id, Fix.TemplateRefId1, Fix.Template.Id, Fix.Graph, "Hello", Job1.Change, Job1.CodeChange, null, "joe", null, null, true, true, null, null, new List<string>());
		// 	await DispatchService.TickOnlyForTestingAsync();
		// 	Job1 = (await JobService.GetJobAsync(Job1.Id))!;
		// 	Assert.AreEqual(JobState.Complete, Job1.GetState());
		// 	Assert.AreEqual(JobState.Waiting, Job3.GetState());
		// }

		[TestMethod]
		public async Task TestRunEarlyAsync()
		{
			StreamId streamId = new StreamId("ue5-main");
			StreamConfig streamConfig = new StreamConfig { Id = streamId };

			ProjectId projectId = new ProjectId("ue5");
			ProjectConfig projectConfig = new ProjectConfig { Id = projectId, Name = "UE5", Streams = new List<StreamConfig> { streamConfig } };

			BuildConfig buildConfig = new BuildConfig();
			buildConfig.Projects = new List<ProjectConfig> { projectConfig };

			GlobalConfig globalConfig = new();
			globalConfig.Plugins.AddBuildConfig(buildConfig);
			await SetConfigAsync(globalConfig);

			// ----

			IAgent? agent = await AgentService.CreateAgentAsync(new CreateAgentOptions(new AgentId("TestAgent"), AgentMode.Dedicated, false, ""));
			Assert.IsNotNull(agent);

			agent = await agent.TryUpdateAsync(new UpdateAgentOptions { Enabled = true, ExplicitPools = new List<PoolId> { new PoolId("win") } });
			Assert.IsNotNull(agent);

			await AgentService.CreateSessionAsync(agent, new RpcAgentCapabilities(), null);

			ITemplate template = await TemplateCollection.GetOrAddAsync(new TemplateConfig { Name = "Test template" });
			IGraph graph = await GraphCollection.AddAsync(template);

			NewGroup groupA = new NewGroup("win", new List<NewNode>());
			groupA.Nodes.Add(new NewNode("Compile"));

			NewGroup groupB = new NewGroup("win", new List<NewNode>());
			groupB.Nodes.Add(new NewNode("Cook", runEarly: true));
			groupB.Nodes.Add(new NewNode("Middle"));
			groupB.Nodes.Add(new NewNode("Pak", inputDependencies: new List<string> { "Compile", "Cook" }));

			graph = await GraphCollection.AppendAsync(graph, new List<NewGroup> { groupA, groupB });

			CreateJobOptions options = new CreateJobOptions();
			options.PreflightCommitId = CommitId.FromPerforceChange(999);
			options.Arguments.Add("-Target=Pak");

			IJob job = await JobService.CreateJobAsync(null, streamConfig!, new TemplateId("temp"), new ContentHash(new byte[] { 1, 2, 3 }), graph, "Hello", CommitIdWithOrder.FromPerforceChange(1234), CommitIdWithOrder.FromPerforceChange(1233), options);

			job = Deref(await JobService.UpdateBatchAsync(job, job.Batches[0].Id, streamConfig, LogIdUtils.GenerateNewId(), JobStepBatchState.Running));
			job = Deref(await JobService.UpdateStepAsync(job, job.Batches[0].Id, job.Batches[0].Steps[0].Id, streamConfig, JobStepState.Running));
			job = Deref(await JobService.UpdateStepAsync(job, job.Batches[0].Id, job.Batches[0].Steps[0].Id, streamConfig, JobStepState.Completed, JobStepOutcome.Success));

			job = Deref(await JobService.UpdateBatchAsync(job, job.Batches[1].Id, streamConfig, LogIdUtils.GenerateNewId(), JobStepBatchState.Running));
			job = Deref(await JobService.UpdateStepAsync(job, job.Batches[1].Id, job.Batches[1].Steps[0].Id, streamConfig, JobStepState.Running));

			job = Deref(await JobService.UpdateBatchAsync(job, job.Batches[2].Id, streamConfig, LogIdUtils.GenerateNewId(), JobStepBatchState.Running));
			job = Deref(await JobService.UpdateStepAsync(job, job.Batches[2].Id, job.Batches[2].Steps[0].Id, streamConfig, JobStepState.Running));
			job = Deref(await JobService.UpdateStepAsync(job, job.Batches[2].Id, job.Batches[2].Steps[0].Id, streamConfig, JobStepState.Completed, JobStepOutcome.Success));

			Assert.AreEqual(JobStepState.Waiting, job.Batches[2].Steps[1].State);
		}
	}
}
