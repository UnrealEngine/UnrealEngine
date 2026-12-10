// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.Metrics;
using System.IdentityModel.Tokens.Jwt;
using EpicGames.Core;
using EpicGames.Horde.Agents;
using EpicGames.Horde.Agents.Leases;
using EpicGames.Horde.Agents.Pools;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Graphs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Users;
using Google.Protobuf.WellKnownTypes;
using HordeCommon.Rpc.Messages;
using HordeCommon.Rpc.Tasks;
using HordeServer.Acls;
using HordeServer.Agents;
using HordeServer.Agents.Pools;
using HordeServer.Jobs;
using HordeServer.Projects;
using HordeServer.Server;
using HordeServer.Streams;
using HordeServer.Ugs;
using HordeServer.Users;
using HordeServer.Utilities;
using Microsoft.Extensions.DependencyInjection;
using Moq;

namespace HordeServer.Tests.Jobs
{
	using ProjectId = EpicGames.Horde.Projects.ProjectId;

	[TestClass]
	public class JobTaskSourceTests : BuildTestSetup
	{
		private bool _eventReceived;
		private bool? _eventPoolHasAgentsOnline;

		static NewGroup AddGroup(List<NewGroup> groups)
		{
			NewGroup group = new NewGroup("Win64", new List<NewNode>());
			groups.Add(group);
			return group;
		}

		static NewNode AddNode(NewGroup group, string name, string[]? inputDependencies, Action<NewNode>? action = null)
		{
			NewNode node = new NewNode(name, inputDependencies: inputDependencies?.ToList(), orderDependencies: inputDependencies?.ToList());
			action?.Invoke(node);
			group.Nodes.Add(node);
			return node;
		}

		[TestMethod]
		public async Task UpdateJobQueueNormalAsync()
		{
			Fixture fixture = await SetupPoolWithAgentAsync(isPoolAutoScaled: true, shouldCreateAgent: true, isAgentEnabled: true);

			await JobTaskSource.TickAsync(CancellationToken.None);
			Assert.AreEqual(1, JobTaskSource.GetQueueForTesting().Count);
			Assert.AreEqual(fixture.Job1.Id, JobTaskSource.GetQueueForTesting().Min!.Id.Item1);
			Assert.AreEqual(JobStepBatchState.Ready, JobTaskSource.GetQueueForTesting().Min!.Batch.State);

			Assert.IsTrue(_eventReceived);
			Assert.IsTrue(_eventPoolHasAgentsOnline!.Value);
		}

		[TestMethod]
		public async Task UpdateJobQueueWithNoAgentsInPoolAsync()
		{
			Fixture fixture = await SetupPoolWithAgentAsync(isPoolAutoScaled: true, shouldCreateAgent: false, isAgentEnabled: false);

			await JobTaskSource.TickAsync(CancellationToken.None);
			Assert.AreEqual(0, JobTaskSource.GetQueueForTesting().Count);

			IJob job = (await JobService.GetJobAsync(fixture.Job1.Id))!;
			Assert.AreEqual(JobStepBatchError.NoAgentsInPool, job.Batches[0].Error);

			Assert.IsFalse(_eventReceived);
		}

		[TestMethod]
		public async Task UpdateJobQueueWithNoAgentsOnlineInPoolAsync()
		{
			Fixture fixture = await SetupPoolWithAgentAsync(isPoolAutoScaled: false, shouldCreateAgent: true, isAgentEnabled: false);

			await JobTaskSource.TickAsync(CancellationToken.None);
			Assert.AreEqual(1, JobTaskSource.GetQueueForTesting().Count);

			Assert.AreEqual(fixture.Job1.Id, JobTaskSource.GetQueueForTesting().Min!.Id.Item1);
			Assert.AreEqual(JobStepBatchState.Ready, JobTaskSource.GetQueueForTesting().Min!.Batch.State);

			Assert.IsTrue(_eventReceived);
			Assert.IsFalse(_eventPoolHasAgentsOnline!.Value);
		}

		[TestMethod]
		public async Task UpdateJobQueueWithNoAgentsOnlineInAutoScaledPoolAsync()
		{
			Fixture fixture = await SetupPoolWithAgentAsync(isPoolAutoScaled: true, shouldCreateAgent: true, isAgentEnabled: false);

			await JobTaskSource.TickAsync(CancellationToken.None);
			Assert.AreEqual(1, JobTaskSource.GetQueueForTesting().Count);

			Assert.AreEqual(fixture.Job1.Id, JobTaskSource.GetQueueForTesting().Min!.Id.Item1);
			Assert.AreEqual(JobStepBatchState.Ready, JobTaskSource.GetQueueForTesting().Min!.Batch.State);

			Assert.IsTrue(_eventReceived);
			Assert.IsFalse(_eventPoolHasAgentsOnline!.Value);
		}

		[TestMethod]
		public async Task UpdateJobQueueWithPausedStepAsync()
		{
			Fixture fixture = await SetupPoolWithAgentAsync(isPoolAutoScaled: true, shouldCreateAgent: true, isAgentEnabled: true);

			// update template with some step states
			IStream stream = (await StreamCollection.GetAsync(fixture.StreamConfig!.Id))!;
			stream = Deref(await stream.TryUpdateTemplateRefAsync(fixture.TemplateRefId1, new List<UpdateStepStateRequest>() { new UpdateStepStateRequest() { Name = "Paused Step", PausedByUserId = new UserId(BinaryIdUtils.CreateNew()).ToString() } }));

			// create a new graph with the associated nodes
			List<NewGroup> newGroups = new List<NewGroup>();

			NewGroup initialGroup = AddGroup(newGroups);
			AddNode(initialGroup, "Update Version Files", null);
			AddNode(initialGroup, "Paused Step", new[] { "Update Version Files" });
			AddNode(initialGroup, "Step That Depends on Paused Step", new[] { "Paused Step" });
			AddNode(initialGroup, "Step That Depends on Update Version Files", new[] { "Update Version Files" });

			IGraph graph = await GraphCollection.AppendAsync(null, newGroups);

			// remove the default fixture jobs
			IReadOnlyList<IJob> jobs = await JobCollection.FindAsync(new FindJobOptions());
			for (int i = 0; i < jobs.Count; i++)
			{
				await jobs[i].TryDeleteAsync();
			}

			// create a new job
			CreateJobOptions options = new CreateJobOptions();
			options.Arguments.Add("-Target=Step That Depends on Paused Step;Step That Depends on Update Version Files");

			IJob job = await JobCollection.AddAsync(JobIdUtils.GenerateNewId(), stream.Id,
				fixture.TemplateRefId1, fixture.Template.Hash, graph, "Test Paused Step Job",
				CommitIdWithOrder.FromPerforceChange(1000), CommitIdWithOrder.FromPerforceChange(1000), options);

			// validate
			await JobTaskSource.TickAsync(CancellationToken.None);
			Assert.AreEqual(1, JobTaskSource.GetQueueForTesting().Count);
			Assert.AreEqual(job.Id, JobTaskSource.GetQueueForTesting().Min!.Id.Item1);
			Assert.AreEqual(JobStepBatchState.Ready, JobTaskSource.GetQueueForTesting().Min!.Batch.State);

			Assert.IsTrue(_eventReceived);
			Assert.IsTrue(_eventPoolHasAgentsOnline!.Value);

			// make sure we get db value
			job = Deref(await JobService.GetJobAsync(job.Id));

			IJobStepBatch batch = job.Batches[0];

			Assert.AreEqual(4, batch.Steps.Count);
			Assert.AreEqual(JobStepState.Ready, batch.Steps[0].State);
			Assert.AreEqual(JobStepState.Skipped, batch.Steps[1].State);
			Assert.AreEqual(JobStepError.Paused, batch.Steps[1].Error);
			Assert.AreEqual(JobStepState.Skipped, batch.Steps[2].State);
			Assert.AreEqual(JobStepState.Waiting, batch.Steps[3].State);

		}

		[TestMethod]
		public async Task QueueSizeIsReportedPerPoolAsync()
		{
			Fixture fixture = await SetupPoolWithAgentAsync(isPoolAutoScaled: false, shouldCreateAgent: true, isAgentEnabled: false);

			// Add a second pool, with the same agent so it can take work, and an agent type that uses it
			IPool otherPool = await CreatePoolAsync(new PoolConfig { Name = "OtherPool", EnableAutoscaling = false, MinAgents = 0, NumReserveAgents = 0 });
			IAgent agent = Deref(await AgentService.GetAgentAsync(new AgentId("TestAgent")));
			Deref(await agent.TryUpdateAsync(new UpdateAgentOptions { ExplicitPools = [new PoolId(Fixture.PoolName), otherPool.Id] }));
			await UpdateConfigAsync(config => config.Plugins.GetBuildConfig().Projects[0].Streams[0].AgentTypes["Linux"] = new AgentConfig { Pool = otherPool.Id, Workspace = "Workspace1" });

			// A job with one more batch in the fixture's pool and one in the other pool
			List<NewGroup> groups = new List<NewGroup>();
			AddNode(AddGroup(groups), "Compile Win64", null);
			NewGroup linuxGroup = new NewGroup("Linux", new List<NewNode>());
			groups.Add(linuxGroup);
			AddNode(linuxGroup, "Compile Linux", null);
			IGraph graph = await GraphCollection.AppendAsync(null, groups);
			CreateJobOptions options = new CreateJobOptions();
			options.Arguments.Add("-Target=Compile Win64;Compile Linux");
			await JobCollection.AddAsync(JobIdUtils.GenerateNewId(), fixture.StreamId, fixture.TemplateRefId1, fixture.Template.Hash, graph, "Two pools",
				CommitIdWithOrder.FromPerforceChange(1000), CommitIdWithOrder.FromPerforceChange(1000), options);

			await JobTaskSource.TickAsync(CancellationToken.None);

			using MetricRecorder recorder = new(Meter, "horde.jobtasksource.queue_size");
			recorder.RecordObservableInstruments();

			Dictionary<string, double> queueSizes = recorder.Get("horde.jobtasksource.queue_size").ToDictionary(x => x.GetTag("pool")!, x => x.Value);
			Assert.AreEqual(2, queueSizes.Count);
			Assert.AreEqual(2.0, queueSizes[new PoolId(Fixture.PoolName).ToString()]);
			Assert.AreEqual(1.0, queueSizes[otherPool.Id.ToString()]);
		}

		[TestMethod]
		[DataRow(true, 1, DisplayName = "A worker process reports the queue size")]
		[DataRow(false, 0, DisplayName = "Other processes do not report the queue size")]
		public async Task QueueSizeIsReportedByWorkersOnlyAsync(bool workerModeActive, int expectedMeasurements)
		{
			await SetupPoolWithAgentAsync(isPoolAutoScaled: false, shouldCreateAgent: true, isAgentEnabled: false);

			Mock<IServerInfo> serverInfo = new Mock<IServerInfo>();
			serverInfo.Setup(x => x.IsRunModeActive(RunMode.Worker)).Returns(workerModeActive);

			using Meter meter = new Meter(nameof(QueueSizeIsReportedByWorkersOnlyAsync));
			await using JobTaskSource jobTaskSource = ActivatorUtilities.CreateInstance<JobTaskSource>(ServiceProvider, serverInfo.Object, meter);
			await jobTaskSource.TickAsync(CancellationToken.None);
			Assert.AreEqual(1, jobTaskSource.GetQueueForTesting().Count);

			using MetricRecorder recorder = new(meter, "horde.jobtasksource.");
			recorder.RecordObservableInstruments();

			Assert.AreEqual(expectedMeasurements, recorder.Get("horde.jobtasksource.queue_size").Count);

			// Every process reports the waiter count, once per agent state
			Assert.AreEqual(2, recorder.Get("horde.jobtasksource.waiter_count").Count);
		}

		[TestMethod]
		public async Task WaitersAreReportedByAgentStateAsync()
		{
			IAgent idleAgent = await CreateAgentWithSessionAsync("IdleAgent");
			IAgent leasedAgent = await CreateAgentWithSessionAsync("LeasedAgent");
			leasedAgent = Deref(await leasedAgent.TryCreateLeaseAsync(new CreateLeaseOptions(new LeaseId(BinaryIdUtils.CreateNew()), null, "Other lease", null, null, null, null, false, new Empty())));

			using MetricRecorder recorder = new(Meter, "horde.jobtasksource.");
			using (CancellationTokenSource cancellationSource = new CancellationTokenSource())
			{
				// Nothing is queued, so both agents wait
				Task<CreateLeaseOptions?> idleWait = await JobTaskSource.AssignLeaseAsync(idleAgent, cancellationSource.Token);
				Task<CreateLeaseOptions?> leasedWait = await JobTaskSource.AssignLeaseAsync(leasedAgent, cancellationSource.Token);

				recorder.RecordObservableInstruments();
				Dictionary<string, double> waiterCounts = recorder.Get("horde.jobtasksource.waiter_count").ToDictionary(x => x.GetTag("agent_state")!, x => x.Value);
				Assert.AreEqual(1.0, waiterCounts["idle"]);
				Assert.AreEqual(1.0, waiterCounts["leased"]);

				await cancellationSource.CancelAsync();
				Assert.IsNull(await idleWait);
				Assert.IsNull(await leasedWait);
			}

			List<string?> gaveUpStates = recorder.Get("horde.jobtasksource.long_poll_outcome").Where(x => x.GetTag("outcome") == "gave_up").Select(x => x.GetTag("agent_state")).ToList();
			CollectionAssert.AreEquivalent(new[] { "idle", "leased" }, gaveUpStates);
		}

		async Task<IAgent> CreateAgentWithSessionAsync(string name)
		{
			IAgent agent = Deref(await AgentService.CreateAgentAsync(new CreateAgentOptions(new AgentId(name), AgentMode.Dedicated, false, "")));
			agent = Deref(await agent.TryUpdateAsync(new UpdateAgentOptions { Enabled = true }));
			return await AgentService.CreateSessionAsync(agent, new RpcAgentCapabilities(), null);
		}

		const string UgsStreamName = "//UE5/Main";
		const int UgsChange = 1000;

		static readonly (LabelState, LabelOutcome)[] s_notStarted = [(LabelState.Unspecified, LabelOutcome.Unspecified), (LabelState.Unspecified, LabelOutcome.Unspecified)];
		static readonly (LabelState, LabelOutcome)[] s_running = [(LabelState.Running, LabelOutcome.Unspecified), (LabelState.Running, LabelOutcome.Unspecified)];

		[TestMethod]
		[DataRow(false, DisplayName = "Shared label first")]
		[DataRow(true, DisplayName = "Project label first")]
		public async Task UpdateUgsBadgesPerProjectAsync(bool projectLabelFirst)
		{
			(IJob job, IGraph graph) = await SetupUgsBadgeJobAsync(projectLabelFirst);

			await JobTaskSource.UpdateUgsBadgesAsync(job, graph, s_notStarted, s_running, CancellationToken.None);

			CollectionAssert.AreEquivalent(new[] { ":Shared=Starting", "fortnitegame:Proj=Starting" }, await GetUgsBadgesAsync());
		}

		[TestMethod]
		public async Task UpdateUgsBadgesCompleteAsync()
		{
			(IJob job, IGraph graph) = await SetupUgsBadgeJobAsync(projectLabelFirst: false);

			await JobTaskSource.UpdateUgsBadgesAsync(job, graph, s_notStarted, s_running, CancellationToken.None);
			await JobTaskSource.UpdateUgsBadgesAsync(job, graph, s_running, [(LabelState.Complete, LabelOutcome.Success), (LabelState.Complete, LabelOutcome.Failure)], CancellationToken.None);

			CollectionAssert.AreEquivalent(new[] { ":Shared=Success", "fortnitegame:Proj=Failure" }, await GetUgsBadgesAsync());
		}

		async Task<(IJob, IGraph)> SetupUgsBadgeJobAsync(bool projectLabelFirst)
		{
			StreamId streamId = new StreamId("ue5-main");
			GlobalConfig config = new GlobalConfig();
			config.Plugins.AddBuildConfig(new BuildConfig { Projects = [new ProjectConfig { Id = new ProjectId("ue5"), Streams = [new StreamConfig { Id = streamId, Name = UgsStreamName }] }] });
			await SetConfigAsync(config);

			List<NewGroup> groups = new List<NewGroup>();
			AddNode(AddGroup(groups), "Compile", null);

			NewLabel sharedLabel = new NewLabel { UgsName = "Shared", RequiredNodes = ["Compile"] };
			NewLabel projLabel = new NewLabel { UgsName = "Proj", UgsProject = "FortniteGame", RequiredNodes = ["Compile"] };
			IGraph graph = await GraphCollection.AppendAsync(null, groups, null, projectLabelFirst ? [projLabel, sharedLabel] : [sharedLabel, projLabel]);

			CreateJobOptions options = new CreateJobOptions { ShowUgsBadges = true };
			IJob job = await JobCollection.AddAsync(JobIdUtils.GenerateNewId(), streamId, new TemplateId("test-build"), ContentHash.SHA1("hello"), graph, "Test job", CommitIdWithOrder.FromPerforceChange(UgsChange), null, options);
			return (job, graph);
		}

		async Task<List<string>> GetUgsBadgesAsync()
		{
			List<IUgsMetadata> documents = await UgsMetadataCollection.FindAsync(UgsStreamName, [UgsChange], null);
			return documents.SelectMany(x => x.Badges!.Select(badge => $"{x.Project}:{badge.Name}={badge.State}")).ToList();
		}

		private async Task<Fixture> SetupPoolWithAgentAsync(bool isPoolAutoScaled, bool shouldCreateAgent, bool isAgentEnabled)
		{
			Fixture fixture = await CreateFixtureAsync();
			IPool pool = await CreatePoolAsync(new PoolConfig { Name = Fixture.PoolName, EnableAutoscaling = isPoolAutoScaled, MinAgents = 0, NumReserveAgents = 0 });

			if (shouldCreateAgent)
			{
				IAgent? agent = await AgentService.CreateAgentAsync(new CreateAgentOptions(new AgentId("TestAgent"), AgentMode.Dedicated, false, ""));
				Assert.IsNotNull(agent);

				agent = await agent.TryUpdateAsync(new UpdateAgentOptions { Enabled = isAgentEnabled, ExplicitPools = new List<PoolId> { pool.Id } });
				Assert.IsNotNull(agent);

				await AgentService.CreateSessionAsync(agent, new RpcAgentCapabilities(), null);
			}

			JobTaskSource.OnJobScheduled += (pool, poolHasAgentsOnline, job, graph, batchId) =>
			{
				_eventReceived = true;
				_eventPoolHasAgentsOnline = poolHasAgentsOnline;
			};

			return fixture;
		}

		[TestMethod]
		public async Task StepTokenCarriesTheClaimsOfTheJobAsync()
		{
			// The token that a job's steps run with carries every claim stored on the job. One of them is what stops a job
			// that a service account started on behalf of a user from starting other jobs, so it must reach the token.
			Fixture fixture = await CreateFixtureAsync();
			IPool pool = await CreatePoolAsync(new PoolConfig { Name = Fixture.PoolName, EnableAutoscaling = false, MinAgents = 0, NumReserveAgents = 0 });

			IAgent agent = fixture.Agent1;
			agent = Deref(await agent.TryUpdateAsync(new UpdateAgentOptions { Enabled = true, ExplicitPools = [pool.Id] }));

			IUser user = await UserCollection.FindOrAddUserByLoginAsync("jane.doe");

			CreateJobOptions options = new CreateJobOptions { Priority = Priority.Highest };
			options.Claims.Add(new AclClaimConfig(HordeClaimTypes.ExternalRole, "build-automation"));
			options.Claims.Add(new AclClaimConfig(HordeClaimTypes.OnBehalfOf, user.Id.ToString()));
			IJob job = await JobService.CreateJobAsync(null, fixture.StreamConfig!, fixture.TemplateRefId1, fixture.Template.Hash, fixture.Graph, "started on behalf of a user", CommitIdWithOrder.FromPerforceChange(1000001), CommitIdWithOrder.FromPerforceChange(1000002), options);

			List<string> properties = [$"{KnownPropertyNames.WorkingDiskFreeSpace}={4096L * 1024 * 1024}"];
			agent = Deref(await AgentService.CreateSessionAsync(agent, new RpcAgentCapabilities(properties), null));

			await JobTaskSource.TickAsync(CancellationToken.None);

			Task<CreateLeaseOptions?> lease = Deref(await JobTaskSource.AssignLeaseAsync(agent, CancellationToken.None));
			CreateLeaseOptions? leaseResult = await lease.WaitAsync(CancellationToken.None);
			Assert.IsNotNull(leaseResult);

			ExecuteJobTask task = leaseResult.Payload is Any any ? any.Unpack<ExecuteJobTask>() : (ExecuteJobTask)leaseResult.Payload;
			Assert.AreEqual(job.Id.ToString(), task.JobId);

			JwtSecurityToken token = new JwtSecurityTokenHandler().ReadJwtToken(task.Token);
			Assert.IsTrue(token.Claims.Any(x => x.Type == HordeClaimTypes.OnBehalfOf && x.Value == user.Id.ToString()));
			Assert.IsTrue(token.Claims.Any(x => x.Type == HordeClaimTypes.ExternalRole && x.Value == "build-automation"));
		}

		[TestMethod]
		[DataRow(0, true, DisplayName = "Conform is requested when assigning JobTask and agent has low disk free space")]
		[DataRow(4096, false, DisplayName = "Conform is not requested when assigning JobTask and agent has enough disk free space")]
		public async Task AgentAssignLeaseWithConformCheckAsync(long diskFreeSpaceInMb, bool expectingConform)
		{
			// TODO Make workspace conform size an input parameter rather than be hardcoded in Fixture.PopulateAsync

			Fixture fixture = await CreateFixtureAsync();
			IPool pool = await CreatePoolAsync(new PoolConfig { Name = Fixture.PoolName, EnableAutoscaling = false, MinAgents = 0, NumReserveAgents = 0 });

			IAgent agent = fixture.Agent1;
			agent = Deref(await agent.TryUpdateAsync(new UpdateAgentOptions { Enabled = true, ExplicitPools = [pool.Id] }));

			await UpdateConfigAsync(config =>
			{
				config.Plugins.GetBuildConfig().EnableJobTaskConformCheck = true;
			});

			List<string> properties = [$"{KnownPropertyNames.WorkingDiskFreeSpace}={diskFreeSpaceInMb * 1024 * 1024}"];
			agent = Deref(await AgentService.CreateSessionAsync(agent, new RpcAgentCapabilities(properties), null));

			await JobTaskSource.TickAsync(CancellationToken.None);

			Task<CreateLeaseOptions?> lease = Deref(await JobTaskSource.AssignLeaseAsync(agent, CancellationToken.None));
			CreateLeaseOptions? leaseResult = await lease.WaitAsync(CancellationToken.None);

			agent = Deref(await AgentService.GetAgentAsync(agent.Id));

			if (expectingConform)
			{
				Assert.IsTrue(agent.RequestFullConform);
				Assert.IsNull(leaseResult);
			}
			else
			{
				Assert.IsFalse(agent.RequestFullConform);
				Assert.IsNotNull(leaseResult);
			}
		}

		[TestMethod]
		public async Task RetryAssignUsesCurrentQueueItemAfterTickAsync()
		{
			Fixture fixture = await CreateFixtureAsync();
			IPool pool = await CreatePoolAsync(new PoolConfig { Name = Fixture.PoolName, EnableAutoscaling = false, MinAgents = 0, NumReserveAgents = 0 });

			IAgent agent = Deref(await fixture.Agent1.TryUpdateAsync(new UpdateAgentOptions { Enabled = true, ExplicitPools = [pool.Id] }));
			agent = Deref(await AgentService.CreateSessionAsync(agent, new RpcAgentCapabilities(), null));

			await JobTaskSource.TickAsync(CancellationToken.None);
			Assert.AreEqual(1, JobTaskSource.GetQueueForTesting().Count);
			JobTaskSource.QueueItem staleItem = JobTaskSource.GetQueueForTesting().Min!;

			// Mark the item as having an assignment in flight, so the agent waits instead of taking it
			staleItem._assignTask = Task.CompletedTask;
			Task<CreateLeaseOptions?> lease = Deref(await JobTaskSource.AssignLeaseAsync(agent, CancellationToken.None));
			Assert.IsFalse(lease.IsCompleted);

			// Update the job and rebuild the queue, leaving the in-flight item with an out-of-date job
			IJob job = Deref(await staleItem._job.TryUpdateJobAsync(name: "Updated job"));
			await JobTaskSource.TickAsync(CancellationToken.None);
			JobTaskSource.QueueItem currentItem = JobTaskSource.GetQueueForTesting().Min!;
			Assert.AreNotSame(staleItem, currentItem);
			Assert.IsTrue(staleItem._job.UpdateIndex < job.UpdateIndex);
			Assert.AreEqual(job.UpdateIndex, currentItem._job.UpdateIndex);
			Assert.IsFalse(lease.IsCompleted);

			// Retrying the stale item would fail the update index check on every attempt
			JobTaskSource.RetryAssignQueueItem(staleItem, "Test");
			Assert.IsNull(staleItem._assignTask);
			Assert.IsNotNull(currentItem._assignTask);
			CreateLeaseOptions? leaseResult = await lease.WaitAsync(TimeSpan.FromSeconds(30));
			Assert.IsNotNull(leaseResult);

			job = Deref(await JobService.GetJobAsync(job.Id));
			Assert.AreEqual(agent.Id, job.Batches[staleItem._batchIdx].AgentId);
		}

		[TestMethod]
		[DataRow(true, DisplayName = "A Full Conform lease is assigned")]
		[DataRow(false, DisplayName = "A Non-Full Conform lease assigned")]
		public async Task AgentAssignConformLeaseAsync(bool fullConform)
		{
			Fixture fixture = await CreateFixtureAsync();
			IAgent agent = fixture.Agent1;

			UpdateAgentOptions options = fullConform
				? new() { RequestFullConform = true }
				: new() { RequestConform = true };

			agent = Deref(await agent.TryUpdateAsync(options));

			Task<CreateLeaseOptions?> lease = Deref(await ConformTaskSource.AssignLeaseAsync(agent, CancellationToken.None));
			CreateLeaseOptions leaseResult = Deref(await lease.WaitAsync(CancellationToken.None));

			ConformTask? conformTask = leaseResult.Payload as ConformTask;
			Assert.IsNotNull(conformTask);

			if (fullConform)
			{
				Assert.IsTrue(conformTask.RemoveUntrackedFiles);
			}
			else
			{
				Assert.IsFalse(conformTask.RemoveUntrackedFiles);
			}
		}
	}
}
