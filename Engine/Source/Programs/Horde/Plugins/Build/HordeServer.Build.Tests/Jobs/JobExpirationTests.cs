// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Agents;
using EpicGames.Horde.Agents.Leases;
using EpicGames.Horde.Agents.Pools;
using EpicGames.Horde.Agents.Sessions;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Graphs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Logs;
using EpicGames.Horde.Projects;
using EpicGames.Horde.Streams;
using HordeServer.Jobs;
using HordeServer.Projects;
using HordeServer.Server;
using HordeServer.Streams;
using HordeServer.Utilities;
using Microsoft.Extensions.DependencyInjection;

namespace HordeServer.Tests.Jobs
{
	[TestClass]
	public class JobExpirationTests : BuildTestSetup
	{
		async Task<IJob> CreateJobAsync()
		{
			ProjectId projectId = new ProjectId("ue5");
			StreamId streamId = new StreamId("ue5-main");
			TemplateId templateId = new TemplateId("template1");

			StreamConfig streamConfig = new StreamConfig { Id = streamId };
			streamConfig.JobOptions.ExpireAfterDays = 2;
			streamConfig.Templates.Add(new TemplateRefConfig { Id = templateId, Name = "Test Template" });

			ProjectConfig projectConfig = new ProjectConfig { Id = projectId };
			projectConfig.Streams.Add(streamConfig);

			BuildConfig buildConfig = new BuildConfig();
			buildConfig.Projects.Add(projectConfig);

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddBuildConfig(buildConfig);

			await SetConfigAsync(globalConfig);

			CreateJobOptions options = new CreateJobOptions();
			options.PreflightCommitId = CommitId.FromPerforceChange(999);

			ITemplate template = await TemplateCollection.GetOrAddAsync(streamConfig.Templates[0]);

			IGraph graph = await GraphCollection.AddAsync(template);

			return await JobService.CreateJobAsync(null, streamConfig, templateId, template.Hash, graph, "Hello", CommitIdWithOrder.FromPerforceChange(1234), CommitIdWithOrder.FromPerforceChange(1233), options);
		}

		[TestMethod]
		public async Task TestJobExpiryAsync()
		{
			await ServiceProvider.GetRequiredService<JobExpirationService>().StartAsync(default);

			IJob job = await CreateJobAsync();

			IJob? newJob = await JobCollection.GetAsync(job.Id);
			Assert.IsNotNull(newJob);

			await Clock.AdvanceAsync(TimeSpan.FromDays(1.0));

			newJob = await JobCollection.GetAsync(job.Id);
			Assert.IsNotNull(newJob);

			await Clock.AdvanceAsync(TimeSpan.FromDays(2.0));

			newJob = await JobCollection.GetAsync(job.Id);
			Assert.IsNull(newJob);
		}

		[TestMethod]
		[Ignore] // See CL 50304178
		public async Task StuckRunningStepShouldBeTimedOutAsync()
		{
			await ServiceProvider.GetRequiredService<JobExpirationService>().StartAsync(default);

			IJob job = await CreateJobAsync();

			// Assign a lease to the batch and start running
			job = Deref(await job.TryAssignLeaseAsync(0, new PoolId("foo"), new AgentId("agent"), new SessionId(BinaryIdUtils.CreateNew()), new LeaseId(BinaryIdUtils.CreateNew()), new LogId(BinaryIdUtils.CreateNew())));
			job = Deref(await job.TryUpdateBatchAsync(job.Batches[0].Id, null, JobStepBatchState.Running, null));

			// Start the step (put it in running state)
			job = Deref(await job.TryUpdateStepAsync(job.Batches[0].Id, job.Batches[0].Steps[0].Id, JobStepState.Running, JobStepOutcome.Success));

			Assert.AreEqual(JobStepState.Running, job.Batches[0].Steps[0].State);
			Assert.IsFalse(job.Batches[0].Steps[0].AbortRequested, "Step should not be aborted initially");

			// Advance clock by 23 hours - step should still be running
			await Clock.AdvanceAsync(TimeSpan.FromHours(23.0));

			job = Deref(await JobCollection.GetAsync(job.Id));
			Assert.AreEqual(JobStepState.Running, job.Batches[0].Steps[0].State);
			Assert.IsFalse(job.Batches[0].Steps[0].AbortRequested, "Step should not be aborted before 24h");

			// Advance clock past 24 hours total - step should be timed out
			await Clock.AdvanceAsync(TimeSpan.FromHours(2.0));

			job = Deref(await JobCollection.GetAsync(job.Id));
			Assert.IsTrue(job.Batches[0].Steps[0].AbortRequested, "Step should be aborted after 24h timeout");
			Assert.AreEqual(JobStepError.TimedOut, job.Batches[0].Steps[0].Error, "Step error should be TimedOut");
		}
	}
}
