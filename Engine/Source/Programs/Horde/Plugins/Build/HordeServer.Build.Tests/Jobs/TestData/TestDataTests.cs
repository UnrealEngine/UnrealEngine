// Copyright Epic Games, Inc. All Rights Reserved.

using System.Security.Claims;
using EpicGames.Horde;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Issues;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Graphs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Jobs.TestData;
using EpicGames.Horde.Logs;
using EpicGames.Horde.Projects;
using EpicGames.Horde.Streams;
using HordeServer.Issues.External;
using HordeServer.Jobs;
using HordeServer.Jobs.TestData;
using HordeServer.Logs;
using HordeServer.Projects;
using HordeServer.Server;
using HordeServer.Streams;
using HordeServer.Users;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.DependencyInjection;
using MongoDB.Bson;
using Moq;

namespace HordeServer.Tests.Jobs.TestData
{
	/// <summary>
	/// Tests for the device service
	/// </summary>
	[TestClass]
	public class TestDataTests : BuildTestSetup
	{
		const string MainStreamName = "//UE5/Main";
		readonly StreamId _mainStreamId = new StreamId(StringId.Sanitize(MainStreamName));

		const string ReleaseStreamName = "//UE5/Release";
		readonly StreamId _releaseStreamId = new StreamId(StringId.Sanitize(ReleaseStreamName));

		IGraph _graph = default!;

		TestDataController? _testDataController;

		// override TestDataController with valid user
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Design", "MSTEST0036:Do not use shadowing", Justification = "<Pending>")]
		private new TestDataController TestDataController
		{
			get
			{
				if (_testDataController == null)
				{
					IUser user = UserCollection.FindOrAddUserByLoginAsync("TestUser").Result;
					_testDataController = base.TestDataController;
					ControllerContext controllerContext = new ControllerContext();
					controllerContext.HttpContext = new DefaultHttpContext();
					controllerContext.HttpContext.User = new ClaimsPrincipal(new ClaimsIdentity(
						new List<Claim> { HordeClaims.AdminClaim.ToClaim(),
						new Claim(ClaimTypes.Name, "TestUser"),
						new Claim(HordeClaimTypes.UserId, user.Id.ToString()) }
						, "TestAuthType"));
					_testDataController.ControllerContext = controllerContext;

				}
				return _testDataController;
			}
		}

		public static INode MockNode(string name, IReadOnlyNodeAnnotations annotations)
		{
			Mock<INode> node = new Mock<INode>(MockBehavior.Strict);
			node.SetupGet(x => x.Name).Returns(name);
			node.SetupGet(x => x.Annotations).Returns(annotations);
			return node.Object;
		}

		static StreamConfig CreateStream(StreamId streamId, string streamName)
		{
			StreamConfig streamConfig = new StreamConfig { Id = streamId, Name = streamName };
			streamConfig.Tabs.Add(new TabConfig { Title = "General", Templates = new List<TemplateId> { new TemplateId("test-template") } });
			streamConfig.Templates.Add(new TemplateRefConfig { Id = new TemplateId("test-template") });
			streamConfig.Workflows.Add(new HordeServer.Issues.WorkflowConfig() { Id = new WorkflowId("test-workflow"), ReportChannel = "some-channel" });
			return streamConfig;
		}

		[TestInitialize]
		public async Task SetupAsync()
		{
			ProjectConfig projectConfig = new ProjectConfig { Id = new ProjectId("ue5"), Name = "UE5" };
			projectConfig.Streams.Add(CreateStream(_mainStreamId, MainStreamName));
			projectConfig.Streams.Add(CreateStream(_releaseStreamId, ReleaseStreamName));

			BuildConfig buildConfig = new BuildConfig();
			buildConfig.Projects.Add(projectConfig);

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddBuildConfig(buildConfig);

			await SetConfigAsync(globalConfig);

			NodeAnnotations workflowAnnotations = new NodeAnnotations();
			workflowAnnotations.WorkflowId = new WorkflowId("test-workflow-id");

			List<INode> nodes = new List<INode>();
			nodes.Add(MockNode("Update Version Files", workflowAnnotations));
			nodes.Add(MockNode("Compile UnrealHeaderTool Win64", workflowAnnotations));
			nodes.Add(MockNode("Compile ShooterGameEditor Win64", workflowAnnotations));
			nodes.Add(MockNode("Cook ShooterGame Win64", workflowAnnotations));

			Mock<INodeGroup> grp = new Mock<INodeGroup>(MockBehavior.Strict);
			grp.SetupGet(x => x.Nodes).Returns(nodes);

			Mock<IGraph> graphMock = new Mock<IGraph>(MockBehavior.Strict);
			graphMock.SetupGet(x => x.Groups).Returns(new List<INodeGroup> { grp.Object });
			_graph = graphMock.Object;
		}

		public IJob CreateJob(StreamId streamId, int change, string name, IGraph graph, TimeSpan time = default)
		{
			JobId jobId = JobIdUtils.GenerateNewId();

			List<IJobStepBatch> batches = new List<IJobStepBatch>();
			for (int groupIdx = 0; groupIdx < graph.Groups.Count; groupIdx++)
			{
				INodeGroup @group = graph.Groups[groupIdx];

				List<IJobStep> steps = new List<IJobStep>();
				for (int nodeIdx = 0; nodeIdx < @group.Nodes.Count; nodeIdx++)
				{
					JobStepId stepId = new JobStepId((ushort)((groupIdx * 100) + nodeIdx));

					ILog logFile = LogCollection.AddAsync(jobId, null, null, LogType.Json).Result;

					Mock<IJobStep> step = new Mock<IJobStep>(MockBehavior.Strict);
					step.SetupGet(x => x.Id).Returns(stepId);
					step.SetupGet(x => x.NodeIdx).Returns(nodeIdx);
					step.SetupGet(x => x.LogId).Returns(logFile.Id);
					step.SetupGet(x => x.StartTimeUtc).Returns(DateTime.UtcNow + time);
					step.SetupGet(x => x.Name).Returns(@group.Nodes[nodeIdx].Name);
					step.SetupGet(x => x.Annotations).Returns(@group.Nodes[nodeIdx].Annotations);

					steps.Add(step.Object);
				}

				JobStepBatchId batchId = new JobStepBatchId((ushort)(groupIdx * 100));

				Mock<IJobStepBatch> batch = new Mock<IJobStepBatch>(MockBehavior.Strict);
				batch.SetupGet(x => x.Id).Returns(batchId);
				batch.SetupGet(x => x.GroupIdx).Returns(groupIdx);
				batch.SetupGet(x => x.Steps).Returns(steps);
				batches.Add(batch.Object);
			}

			Mock<IJob> job = new Mock<IJob>(MockBehavior.Strict);
			job.SetupGet(x => x.Id).Returns(jobId);
			job.SetupGet(x => x.Name).Returns(name);
			job.SetupGet(x => x.StreamId).Returns(streamId);
			job.SetupGet(x => x.TemplateId).Returns(new TemplateId("test-template"));
			job.SetupGet(x => x.CommitId).Returns(CommitIdWithOrder.FromPerforceChange(change));
			job.SetupGet(x => x.PreflightCommitId).Returns(default(CommitId));
			job.SetupGet(x => x.Batches).Returns(batches);
			job.SetupGet(x => x.ShowUgsBadges).Returns(false);
			job.SetupGet(x => x.ShowUgsAlerts).Returns(false);
			job.SetupGet(x => x.PromoteIssuesByDefault).Returns(false);
			job.SetupGet(x => x.UpdateIssues).Returns(false);
			job.SetupGet(x => x.NotificationChannel).Returns("#devtools-horde-slack-testing");
			return job.Object;
		}

		[TestMethod]
		public async Task SimpleReportTestAsync()
		{
			await TestDataService.StartAsync(CancellationToken.None);
			string[] streamIds = new string[] { _mainStreamId.ToString(), _releaseStreamId.ToString() };

			IJob job = CreateJob(_mainStreamId, 105, "Test Build", _graph);
			IJobStep step = job.Batches[0].Steps[0];
			IJob job2 = CreateJob(_releaseStreamId, 105, "Test Build", _graph);
			IJobStep step2 = job2.Batches[0].Steps[0];
			IJob job3 = CreateJob(_releaseStreamId, 105, "Test Build", _graph);
			IJobStep step3 = job3.Batches[0].Steps[0];

			BsonDocument testData1 = BsonDocument.Parse(String.Join('\n', _simpleTestDataLines));

			List<(string key, BsonDocument)> data1 = new List<(string key, BsonDocument)>();
			BsonArray items = testData1.GetValue("Items").AsBsonArray;
			foreach (BsonValue item in items.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("Data").AsBsonDocument;
				data1.Add(("Simple Report Key", value));
			}

			BsonDocument testData2 = BsonDocument.Parse(String.Join('\n', _simpleTestDataLines2));

			List<(string key, BsonDocument)> data2 = new List<(string key, BsonDocument)>();
			items = testData2.GetValue("Items").AsBsonArray;
			foreach (BsonValue item in items.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("Data").AsBsonDocument;
				data2.Add(("Simple Report Key", value));
			}

			await TestDataCollection.AddAsync(job, step, data1.ToArray());
			await TestDataCollection.AddAsync(job2, step2, data1.ToArray());
			await TestDataCollection.AddAsync(job3, step3, data2.ToArray());

			await TestDataService.TickForTestingAsync();

			ActionResult<List<GetTestMetaResponse>> metaResult = await TestDataController.GetTestMetaAsync();
			Assert.IsNotNull(metaResult);
			Assert.IsNotNull(metaResult.Value);
			List<GetTestMetaResponse> meta = metaResult.Value;
			Assert.AreEqual(2, meta.Count);

			ActionResult<List<GetTestStreamResponse>> streamResult = await TestDataController.GetTestStreamsAsync(streamIds);
			Assert.IsNotNull(streamResult);
			Assert.IsNotNull(streamResult.Value);
			List<GetTestStreamResponse> streams = streamResult.Value;

			Assert.AreEqual(2, streams.Count);
			Assert.AreEqual(1, streams[0].Tests.Count);
			Assert.AreEqual(2, streams[0].TestMetadata.Count);
			Assert.AreEqual(0, streams[0].TestSuites.Count);
			Assert.AreEqual(1, streams[1].Tests.Count);
			Assert.AreEqual(2, streams[1].TestMetadata.Count);
			Assert.AreEqual(0, streams[1].TestSuites.Count);

			Assert.AreEqual(streams[0].TestMetadata[0].Id, streams[1].TestMetadata[0].Id);

			ActionResult<List<GetTestDataRefResponse>> refResult = await TestDataController.GetTestDataRefAsync(streamIds, meta.Select(x => x.Id).ToArray(), streams[0].Tests.Select(t => t.Id).ToArray());
			Assert.IsNotNull(refResult);
			Assert.IsNotNull(refResult.Value);
			List<GetTestDataRefResponse> refs = refResult.Value;

			Assert.AreEqual(3, refs.Count);

			GetTestsRequest request = new GetTestsRequest() { TestIds = streams[0].Tests.Select(x => x.Id.ToString()).ToList() };
			ActionResult<List<GetTestResponse>> testResults = await TestDataController.GetTestsAsync(request);
			Assert.IsNotNull(testResults);
			Assert.IsNotNull(testResults.Value);
			Assert.IsNotNull(testResults.Value[0].Id, streams[0].Tests[0].Id);
		}

		internal class TestRequest
		{
			public List<string>? TestIds { get; set; }
		}

		[TestMethod]
		public async Task SessionReportTestAsync()
		{
			await TestDataService.StartAsync(CancellationToken.None);

			string[] streamIds = new string[] { _mainStreamId.ToString(), _releaseStreamId.ToString() };

			IJob job = CreateJob(_mainStreamId, 105, "Test Build", _graph);
			IJobStep step = job.Batches[0].Steps[0];
			IJob job2 = CreateJob(_releaseStreamId, 105, "Test Build", _graph);
			IJobStep step2 = job2.Batches[0].Steps[0];
			IJob job3 = CreateJob(_releaseStreamId, 105, "Test Build", _graph);
			IJobStep step3 = job3.Batches[0].Steps[0];

			BsonDocument testData = BsonDocument.Parse(String.Join('\n', _testSessionDataLines));

			List<(string key, BsonDocument)> data = new List<(string key, BsonDocument)>();
			BsonArray items = testData.GetValue("Items").AsBsonArray;
			foreach (BsonValue item in items.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("Data").AsBsonDocument;
				data.Add(($"Session Report Key {data.Count}", value));
			}

			List<string> dataLines2 = new List<string>();
			for (int i = 0; i < _testSessionDataLines.Length; i++)
			{
				dataLines2.Add(_testSessionDataLines[i].Replace("Win64", "Android", StringComparison.OrdinalIgnoreCase));
			}

			BsonDocument testData2 = BsonDocument.Parse(String.Join('\n', dataLines2));

			List<(string key, BsonDocument)> data2 = new List<(string key, BsonDocument)>();
			items = testData2.GetValue("Items").AsBsonArray;
			foreach (BsonValue item in items.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("Data").AsBsonDocument;
				data2.Add(($"Session Report Key {data2.Count}", value));
			}

			await TestDataCollection.AddAsync(job, step, data.ToArray());
			await TestDataCollection.AddAsync(job2, step2, data.ToArray());
			await TestDataCollection.AddAsync(job3, step3, data2.ToArray());

			await TestDataService.TickForTestingAsync();

			ActionResult<List<GetTestMetaResponse>> metaResult = await TestDataController.GetTestMetaAsync();
			Assert.IsNotNull(metaResult);
			Assert.IsNotNull(metaResult.Value);
			List<GetTestMetaResponse> meta = metaResult.Value;
			Assert.AreEqual(2, meta.Count);
			Assert.AreEqual(1, meta[0].BuildTargets.Count);
			Assert.AreEqual("Client", meta[0].BuildTargets[0]);
			Assert.AreEqual(1, meta[0].Platforms.Count);
			Assert.AreEqual("Win64", meta[0].Platforms[0]);
			Assert.AreEqual("Android", meta[1].Platforms[0]);
			Assert.AreEqual(1, meta[0].Configurations.Count);
			Assert.AreEqual("Development", meta[0].Configurations[0]);
			Assert.AreEqual("EngineTest", meta[0].ProjectName);
			Assert.AreEqual("default", meta[0].RHI);
			Assert.AreEqual("default", meta[0].Variation);

			ActionResult<List<GetTestStreamResponse>> streamResult = await TestDataController.GetTestStreamsAsync(streamIds);
			Assert.IsNotNull(streamResult);
			Assert.IsNotNull(streamResult.Value);
			List<GetTestStreamResponse> streams = streamResult.Value;

			Assert.AreEqual(2, streams.Count);

			Assert.AreEqual(0, streams[0].Tests.Count);
			Assert.AreEqual(2, streams[0].TestMetadata.Count);
			Assert.AreEqual(1, streams[0].TestSuites.Count);

			Assert.AreEqual(0, streams[1].Tests.Count);
			Assert.AreEqual(2, streams[1].TestMetadata.Count);
			Assert.AreEqual(1, streams[1].TestSuites.Count);

			//Assert.AreEqual(streams[0].TestMetadata[0].Id, streams[1].TestMetadata[0].Id);

			ActionResult<List<GetTestDataRefResponse>> refResult = await TestDataController.GetTestDataRefAsync(streamIds, meta.Select(x => x.Id).ToArray());
			Assert.IsNotNull(refResult);
			Assert.IsNotNull(refResult.Value);
			List<GetTestDataRefResponse> refs = refResult.Value;

			Assert.AreEqual(3, refs.Count);

			Assert.AreEqual(1, refs[0].SuiteSkipCount);
			Assert.AreEqual(1, refs[0].SuiteWarningCount);
			Assert.AreEqual(1, refs[0].SuiteErrorCount);
		}

		[TestMethod]
		public async Task SessionReportTestV2Async()
		{
			await TestDataService.StartAsync(CancellationToken.None);

			string[] streamIds = new string[] { _mainStreamId.ToString(), _releaseStreamId.ToString() };

			IJob job = CreateJob(_mainStreamId, 105, "Test Build", _graph);
			IJobStep step = job.Batches[0].Steps[0];
			IJob job2 = CreateJob(_releaseStreamId, 105, "Test Build", _graph);
			IJobStep step2 = job2.Batches[0].Steps[0];
			IJob job3 = CreateJob(_mainStreamId, 106, "Test Build", _graph);
			IJobStep step3 = job3.Batches[0].Steps[0];
			IJobStep step4 = job3.Batches[0].Steps[1];

			BsonDocument testData = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines));
			List<(string key, BsonDocument)> data = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in testData.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				data.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			BsonDocument testData2 = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines2));
			BsonDocument testData3 = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines3));
			List<(string key, BsonDocument)> data2 = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in testData2.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				data2.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}
			foreach (BsonValue item in testData3.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				data2.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			await TestDataCollectionV2.AddAsync(job, step, data.ToArray());
			await TestDataCollectionV2.AddAsync(job2, step2, data.ToArray());
			await TestDataCollectionV2.AddAsync(job3, step3, data.ToArray());
			await TestDataCollectionV2.AddAsync(job3, step3, data2.ToArray());
			await TestDataCollectionV2.AddAsync(job3, step4, data.ToArray());

			await TestDataService.TickForTestingAsync();

			GetStreamTestsRequest streamRequest = new GetStreamTestsRequest() { StreamIds = streamIds.ToList() };
			ActionResult<List<GetTestSessionStreamResponse>> streamResult = await TestDataController.GetTestStreamsV2Async(streamRequest);
			Assert.IsNotNull(streamResult);
			Assert.IsNotNull(streamResult.Value);
			List<GetTestSessionStreamResponse> streams = streamResult.Value;
			Assert.AreEqual(2, streams.Count);
			Assert.AreEqual(2, streams[0].Tests.Count);
			Assert.AreEqual(3, streams[0].TestMetadata.Count);
			Assert.AreEqual(3, streams[0].TestTags.Count);
			Assert.AreEqual(1, streams[1].Tests.Count);
			Assert.AreEqual(1, streams[1].TestMetadata.Count);
			Assert.AreEqual(2, streams[1].TestTags.Count);

			GetTestsRequest testRequest = new GetTestsRequest() { TestIds = streams[0].Tests.Select(t => t.Id).ToList() };
			ActionResult<List<GetTestNameResponse>> testnameResult = await TestDataController.GetTestNameRefV2Async(testRequest);
			Assert.IsNotNull(testnameResult);
			Assert.IsNotNull(testnameResult.Value);
			List<GetTestNameResponse> testnames = testnameResult.Value;
			Assert.AreEqual(2, testnames.Count);
			Assert.IsTrue(testnames.Any(t => t.Key == "UE.Automation(Group:Editor) EngineTest"));
			Assert.IsTrue(testnames.Any(t => t.Key == "UE.Automation(Group:Editor) Lyra"));
			Assert.AreEqual("Editor", testnames[0].Name);
			Assert.IsNull(testnames[0].Team);

			GetMetadataRequest metaRequest = new GetMetadataRequest() { Entries = new() { { "Platform", "Win64" } } };
			ActionResult<List<GetTestMetadataResponse>> metaResult = await TestDataController.GetTestMetadataV2Async(metaRequest);
			Assert.IsNotNull(metaResult);
			Assert.IsNotNull(metaResult.Value);
			List<GetTestMetadataResponse> meta = metaResult.Value;
			Assert.AreEqual(2, meta.Count);
			Assert.IsTrue(meta.All(t => t.Entries.Any(i => i.Key == "BuildTarget" && i.Value == "Editor")));
			Assert.IsTrue(meta.Any(t => t.Entries.Any(i => i.Key == "Project" && i.Value == "EngineTest")));
			Assert.IsTrue(meta.Any(t => t.Entries.Any(i => i.Key == "Project" && i.Value == "Lyra")));

			GetTestTagRequest tagRequest = new GetTestTagRequest() { TagIds = streams[0].TestTags.Select(t => t.Id).ToList() };
			ActionResult<List<GetTestTagResponse>> tagResult = await TestDataController.GetTestTagRefV2Async(tagRequest);
			Assert.IsNotNull(tagResult);
			Assert.IsNotNull(tagResult.Value);
			List<GetTestTagResponse> tags = tagResult.Value;
			Assert.AreEqual(3, tags.Count);
			Assert.IsTrue(tags.Any(t => t.Name == "Engine"));
			Assert.IsTrue(tags.Any(t => t.Name == "Group"));
			Assert.IsTrue(tags.Any(t => t.Name == "Parser"));

			GetTestPhasesRequest phaseRequest = new GetTestPhasesRequest() { TestKeys = ["UE.Automation(Group:Editor) EngineTest"] };
			ActionResult<List<GetTestPhaseResponse>> phaseResult = await TestDataController.GetTestPhaseRefFromTestV2Async(phaseRequest);
			Assert.IsNotNull(phaseResult);
			Assert.IsNotNull(phaseResult.Value);
			List<GetTestPhaseResponse> tests = phaseResult.Value;
			Assert.AreEqual(1, tests.Count);
			Assert.AreEqual("Editor", tests[0].TestName);
			Assert.AreEqual(3, tests[0].Phases.Count);
			Assert.IsTrue(tests[0].Phases.Any(i => i.Name == "EditConditionParser.EvaluateBool"));
			Assert.IsTrue(tests[0].Phases.Any(i => i.Name == "Editor.Failing.Test"));
			GetPhaseResponse phase = tests[0].Phases.First(i => i.Name == "Editor.Failing.Test");
			string phaseId = phase.Id.ToString();

			GetTestSessionsRequest sessionsRequest = new GetTestSessionsRequest() { StreamIds = streamIds.ToList(), TestIds = testnames.Select(t => t.Id.ToString()).ToList() };
			ActionResult<List<GetTestSessionResponse>> testSessionResult = await TestDataController.GetTestSessionsV2Async(sessionsRequest);
			Assert.IsNotNull(testSessionResult);
			Assert.IsNotNull(testSessionResult.Value);
			List<GetTestSessionResponse> sessions = testSessionResult.Value;
			Assert.AreEqual(6, sessions.Count);
			Assert.AreEqual(TestOutcome.Failure, sessions[0].Outcome);
			Assert.IsTrue(sessions[0].TagIds?.All(id => tags.Any(t => t.Id == id)));
			Assert.IsNull(sessions[0].RecipeId);

			Assert.IsNotNull(sessions[0].ErrorFingerprints);
			Assert.AreEqual(1, sessions[0].ErrorFingerprints!.Count);
			GetErrorFingerprintResponse errorFingerprint = sessions[0].ErrorFingerprints![0];
			Assert.AreEqual(1, errorFingerprint.Phases.Count);
			Assert.AreEqual(phase.Key, errorFingerprint.Phases[0]);

			GetPhaseSessionsRequest phaseSessionRequest = new GetPhaseSessionsRequest() { StreamIds = streamIds.ToList(), PhaseIds = tests.SelectMany(t => t.Phases.Select(p => p.Id)).ToList() };
			ActionResult<List<GetTestPhaseSessionResponse>> phaseSessionResult = await TestDataController.GetTestPhaseSessionsV2Async(phaseSessionRequest);
			Assert.IsNotNull(phaseSessionResult);
			Assert.IsNotNull(phaseSessionResult.Value);
			List<GetTestPhaseSessionResponse> phaseSessions = phaseSessionResult.Value;
			Assert.AreEqual(15, phaseSessions.Count);
			Assert.AreEqual(TestPhaseOutcome.Failed, phaseSessions.First(p => p.PhaseRef == phaseId).Outcome);
			Assert.IsTrue(phaseSessions.Any(s => s.TagIds?.All(id => tags.Any(t => t.Id == id)) ?? false));

			Assert.IsTrue(phaseSessions.First(p => p.PhaseRef == phaseId).ErrorFingerprint == errorFingerprint.Key);

			// Get the sessions for one phase in one stream
			phaseSessionRequest = new GetPhaseSessionsRequest() { StreamIds = [streamIds[0]], PhaseIds = [tests[0].Phases[0].Id] };
			phaseSessionResult = await TestDataController.GetTestPhaseSessionsV2Async(phaseSessionRequest);
			Assert.IsNotNull(phaseSessionResult);
			Assert.IsNotNull(phaseSessionResult.Value);
			phaseSessions = phaseSessionResult.Value;
			Assert.AreEqual(4, phaseSessions.Count);

			ActionResult<object> testdata =  await TestDataController.GetTestDataV2Async(sessions[0].TestDataId.ToString());
			Assert.IsNotNull(testdata);
			Assert.IsNotNull(testdata.Value);

			ActionResult<List<GetJobStepTestDataIDResponse>> testDataIds = await TestDataController.GetJobStepTestDataV2Async(job3.Id.ToString(), step3.Id.ToString());
			Assert.IsNotNull(testDataIds);
			Assert.IsNotNull(testDataIds.Value);
			Assert.AreEqual(3, testDataIds.Value.Count);
			Assert.IsTrue(testDataIds.Value.All(item => sessions.Any(s => s.TestDataId == item.TestDataId)));
			Assert.IsTrue(testDataIds.Value.All(item => sessions.First(s => s.TestDataId == item.TestDataId).NameRef == item.TestNameRef));

			testDataIds = await TestDataController.GetJobStepTestDataV2Async(job3.Id.ToString());
			Assert.IsNotNull(testDataIds);
			Assert.IsNotNull(testDataIds.Value);
			Assert.AreEqual(4, testDataIds.Value.Count);
		}

		[TestMethod]
		public async Task SessionReportTestV2RecipeAsync()
		{
			await TestDataService.StartAsync(CancellationToken.None);

			string[] streamIds = new string[] { _mainStreamId.ToString(), _releaseStreamId.ToString() };

			IJob job = CreateJob(_mainStreamId, 105, "Test Build", _graph);
			IJobStep step = job.Batches[0].Steps[0];
			IJob job2 = CreateJob(_releaseStreamId, 105, "Test Build", _graph);
			IJobStep step2 = job2.Batches[0].Steps[0];
			IJob job3 = CreateJob(_mainStreamId, 106, "Test Build", _graph);
			IJobStep step3 = job3.Batches[0].Steps[0];

			BsonDocument testData = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines4));
			List<(string key, BsonDocument)> data = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in testData.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				data.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			BsonDocument testData2 = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines4));
			List<(string key, BsonDocument)> data2 = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in testData2.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				data2.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			await TestDataCollectionV2.AddAsync(job, step, data.ToArray());
			await TestDataCollectionV2.AddAsync(job2, step2, data.ToArray());
			await TestDataCollectionV2.AddAsync(job3, step3, data2.ToArray());

			await TestDataService.TickForTestingAsync();

			GetStreamTestsRequest streamRequest = new GetStreamTestsRequest() { StreamIds = streamIds.ToList() };
			ActionResult<List<GetTestSessionStreamResponse>> streamResult = await TestDataController.GetTestStreamsV2Async(streamRequest);
			Assert.IsNotNull(streamResult);
			Assert.IsNotNull(streamResult.Value);
			List<GetTestSessionStreamResponse> streams = streamResult.Value;
			Assert.AreNotEqual(0, streams.Count);

			GetTestsRequest testRequest = new GetTestsRequest() { TestIds = streams[0].Tests.Select(t => t.Id).ToList() };
			ActionResult<List<GetTestNameResponse>> testnameResult = await TestDataController.GetTestNameRefV2Async(testRequest);
			Assert.IsNotNull(testnameResult);
			Assert.IsNotNull(testnameResult.Value);
			List<GetTestNameResponse> testnames = testnameResult.Value;
			Assert.AreEqual(1, testnames.Count);
			Assert.IsTrue(testnames.Any(t => t.Key == "UE.Automation(Group:Editor) Lyra"));
			Assert.AreEqual("Editor", testnames[0].Name);
			Assert.AreEqual("UE", testnames[0].Team);
			Assert.AreEqual("UE Functional Test", testnames[0].Harness);
			Assert.AreEqual("test intent", testnames[0].Intent);
			Assert.AreEqual("functional", testnames[0].Profile);

			GetTestRecipesRequest recipeRequest = new GetTestRecipesRequest() { TestIds = testnames.Select(t => t.Id).ToList() };
			ActionResult<List<GetTestRecipeResponse>> recipeResult = await TestDataController.GetTestRecipeRefV2Async(recipeRequest);
			Assert.IsNotNull(recipeResult);
			Assert.IsNotNull(recipeResult.Value);
			List<GetTestRecipeResponse> testRecipes = recipeResult.Value;
			Assert.AreEqual(2, testRecipes.Count);
			Assert.AreEqual("test-workflow-id", testRecipes[0].WorkflowId);
			Assert.AreEqual(_mainStreamId.ToString(), testRecipes[0].StreamId);
			Assert.AreEqual("test-template", testRecipes[0].JobTemplateId);
			Assert.AreEqual("Update Version Files", testRecipes[0].JobStep);
			Assert.AreEqual(10, testRecipes[0].TimeoutMinutes);
			Assert.IsTrue(testRecipes[0].Params?.Any(p => p.Key == "group" && p.Value.Equals("editor")));
			Assert.IsTrue(testRecipes[0].Params?.Any(p => p.Key == "project" && p.Value.Equals("Lyra")));

			Assert.AreEqual(_releaseStreamId.ToString(), testRecipes[1].StreamId);

			GetTestSessionsRequest sessionsRequest = new GetTestSessionsRequest() { StreamIds = streamIds.ToList(), TestIds = testnames.Select(t => t.Id.ToString()).ToList() };
			ActionResult<List<GetTestSessionResponse>> testSessionResult = await TestDataController.GetTestSessionsV2Async(sessionsRequest);
			Assert.IsNotNull(testSessionResult);
			Assert.IsNotNull(testSessionResult.Value);
			List<GetTestSessionResponse> sessions = testSessionResult.Value;
			Assert.AreEqual(3, sessions.Count);
			Assert.AreEqual(testRecipes[0].Id, sessions[0].RecipeId);
		}

		[TestMethod]
		public async Task SessionReportTestV2AuditAsync()
		{
			await TestDataService.StartAsync(CancellationToken.None);

			string[] streamIds = new string[] { _mainStreamId.ToString(), _releaseStreamId.ToString() };

			IJob job = CreateJob(_mainStreamId, 105, "Test Build", _graph);
			IJobStep step = job.Batches[0].Steps[0];
			IJob job2 = CreateJob(_releaseStreamId, 105, "Test Build", _graph);
			IJobStep step2 = job2.Batches[0].Steps[0];
			IJob job3 = CreateJob(_mainStreamId, 106, "Test Build", _graph);
			IJobStep step3 = job3.Batches[0].Steps[0];

			BsonDocument testData = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines4));
			List<(string key, BsonDocument)> data = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in testData.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				data.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			BsonDocument testData2 = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines2));
			List<(string key, BsonDocument)> data2 = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in testData2.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				data2.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			await TestDataCollectionV2.AddAsync(job, step, data.ToArray());
			await TestDataCollectionV2.AddAsync(job2, step2, data.ToArray());
			await TestDataCollectionV2.AddAsync(job3, step3, data2.ToArray());

			await TestDataService.TickForTestingAsync();

			GetStreamTestsRequest streamRequest = new GetStreamTestsRequest() { StreamIds = streamIds.ToList() };
			ActionResult<List<GetTestSessionStreamResponse>> streamResult = await TestDataController.GetTestStreamsV2Async(streamRequest);
			Assert.IsNotNull(streamResult);
			Assert.IsNotNull(streamResult.Value);
			List<GetTestSessionStreamResponse> streams = streamResult.Value;
			Assert.AreNotEqual(0, streams.Count);
			Assert.AreEqual(2, streams[0].Tests.Count);
			Assert.IsNull(streams[0].Tests[0].Intent);
			Assert.AreEqual("UE", streams[0].Tests[0].Team);

			GetTestAuditRequest testRequestAll = new GetTestAuditRequest() { TestIds = streams[0].Tests.Select(t => t.Id).ToList() };
			ActionResult<List<GetTestAuditResponse>> testauditResult = await TestDataController.GetTestAuditsV2Async(testRequestAll);
			Assert.IsNotNull(testauditResult);
			Assert.IsNotNull(testauditResult.Value);
			List<GetTestAuditResponse> testaudits = testauditResult.Value;
			Assert.AreEqual(0, testaudits.Count);

			string? userIdString = TestDataController.HttpContext.User.GetUserId()?.ToString();

			// Add one entry for a test id
			DateTime auditDate = DateTime.UtcNow;
			string testId1 = streams[0].Tests.FirstOrDefault()!.Id;
			AddTestAuditRequest testAuditPostRequest = new AddTestAuditRequest()
			{
				TestId = testId1,
				Notes = "Some audit notes",
				LastAuditDate = auditDate,
			};
			ActionResult<GetTestAuditResponse> testauditPostResult = await TestDataController.AddTestAuditV2Async(testAuditPostRequest);
			Assert.IsNotNull(testauditPostResult);
			Assert.IsNotNull(testauditPostResult.Value);
			GetTestAuditResponse testauditPost = testauditPostResult.Value;
			Assert.AreEqual(testId1, testauditPost.TestId);
			Assert.AreEqual("Some audit notes", testauditPost.Notes);
			Assert.AreEqual(auditDate, testauditPost.LastAuditDate);
			Assert.AreEqual(true, testauditPost.EnableSchedule);
			Assert.AreEqual(userIdString, testauditPost.UserId);
			Assert.IsTrue(testauditPost.UserInputDate > auditDate);
			Assert.IsNull(testauditPost.Intent);

			// Add a second entry for another test id
			string testId2 = streams[0].Tests[1].Id;
			AddTestAuditRequest testAuditPostRequest2 = new AddTestAuditRequest()
			{
				TestId = testId2,
				Notes = "Some audit notes 2",
				LastAuditDate = auditDate,
			};
			testauditPostResult = await TestDataController.AddTestAuditV2Async(testAuditPostRequest2);
			Assert.IsNotNull(testauditPostResult);
			Assert.IsNotNull(testauditPostResult.Value);
			GetTestAuditResponse testauditPost2 = testauditPostResult.Value;
			Assert.AreEqual(testId2, testauditPost2.TestId);
			Assert.AreEqual("Some audit notes 2", testauditPost2.Notes);
			Assert.AreEqual(auditDate, testauditPost2.LastAuditDate);
			Assert.AreEqual(true, testauditPost2.EnableSchedule);
			Assert.IsNull(testauditPost2.Intent);

			// Check history output
			GetTestAuditRequest testRequestOne = new GetTestAuditRequest() { TestIds = [testId1] };
			testauditResult = await TestDataController.GetTestAuditsV2Async(testRequestOne);
			Assert.IsNotNull(testauditResult);
			Assert.IsNotNull(testauditResult.Value);
			testaudits = testauditResult.Value;
			Assert.AreEqual(1, testaudits.Count);
			testauditPost = testaudits[0];
			Assert.AreEqual(testId1, testauditPost.TestId);
			Assert.AreEqual("Some audit notes", testauditPost.Notes);
			Assert.AreEqual(auditDate.ToString(), testauditPost.LastAuditDate.ToString());
			Assert.AreEqual(true, testauditPost.EnableSchedule);
			Assert.IsNull(testauditPost.Intent);
			Assert.AreEqual(userIdString, testauditPost.UserId);
			Assert.IsTrue(testauditPost.UserInputDate > auditDate);

			// Add one more entry for first test id
			testAuditPostRequest = new AddTestAuditRequest()
			{
				TestId = testId1,
				Notes = "Some audit notes updated",
				Intent = "Test intent",
				Team = "TeamTest",
				Owner = userIdString,
				AltOwners = ["000000000000000000000001", null!], // null entries are ignored
				Customers = [userIdString!],
				Notifications = new Dictionary<string, string>(){ { _mainStreamId.ToString(), "test-workflow1" } , { _releaseStreamId.ToString(), "test-workflow2" } }
			};
			testauditPostResult = await TestDataController.AddTestAuditV2Async(testAuditPostRequest);
			Assert.IsNotNull(testauditPostResult);
			Assert.IsNotNull(testauditPostResult.Value);
			testauditPost = testauditPostResult.Value;
			Assert.AreEqual(testId1, testauditPost.TestId);
			Assert.AreEqual("Some audit notes updated", testauditPost.Notes);
			Assert.AreEqual("Test intent", testauditPost.Intent);
			Assert.AreEqual("TeamTest", testauditPost.Team);

			// Check history output with time range for one test
			testauditResult = await TestDataController.GetTestAuditsV2Async(testRequestOne, DateTimeOffset.UtcNow.AddHours(-1));
			Assert.IsNotNull(testauditResult);
			Assert.IsNotNull(testauditResult.Value);
			testaudits = testauditResult.Value;
			Assert.AreEqual(2, testaudits.Count);
			Assert.IsNull(testaudits[0].LastAuditDate);
			Assert.AreEqual(auditDate.ToString(), testaudits[1].LastAuditDate.ToString());

			// Check history output for latest for 2 tests
			testRequestOne = new GetTestAuditRequest() { TestIds = [testId1, testId2] };
			testauditResult = await TestDataController.GetTestAuditsV2Async(testRequestOne);
			Assert.IsNotNull(testauditResult);
			Assert.IsNotNull(testauditResult.Value);
			testaudits = testauditResult.Value;
			Assert.AreEqual(2, testaudits.Count);
			Assert.IsTrue(testRequestOne.TestIds.All(t => testaudits.Any( a => a.TestId == t)));
			testauditPost = testaudits[0];
			Assert.AreEqual("Some audit notes updated", testauditPost.Notes);
			Assert.AreEqual(userIdString, testauditPost.Owner);
			CollectionAssert.AreEqual(new List<string>(["000000000000000000000001"]), testauditPost.AltOwners);
			Assert.IsTrue(testauditPost.Customers?.All(c => c == userIdString));
			Assert.IsTrue(streamIds.All(s => testauditPost.Notifications?.Any(n => n.Key == s) ?? false));
			Assert.IsTrue(new List<string>(["test-workflow1", "test-workflow2"]).All(w => testauditPost.Notifications?.Any(n => n.Value == w) ?? false));
			Assert.IsNull(testauditPost.LastAuditDate);
			Assert.AreEqual("Test intent", testauditPost.Intent);
			Assert.AreEqual("TeamTest", testauditPost.Team);

			// Check test stream update
			streamRequest = new GetStreamTestsRequest() { StreamIds = streamIds.ToList() };
			streamResult = await TestDataController.GetTestStreamsV2Async(streamRequest);
			Assert.IsNotNull(streamResult);
			Assert.IsNotNull(streamResult.Value);
			streams = streamResult.Value;
			Assert.AreEqual(2, streams.Count);
			Assert.AreEqual("TeamTest", streams[0].Tests[0].Team);
		}

		[TestMethod]
		public async Task TestHealthReportAsync()
		{
			await TestDataService.StartAsync(CancellationToken.None);

			string[] streamIds = new string[] { _mainStreamId.ToString(), _releaseStreamId.ToString() };

			IJob job = CreateJob(_mainStreamId, 105, "Test Build", _graph);
			IJobStep step = job.Batches[0].Steps[0];
			IJob job2 = CreateJob(_releaseStreamId, 105, "Test Build", _graph);
			IJobStep step2 = job2.Batches[0].Steps[0];
			IJob job3 = CreateJob(_mainStreamId, 106, "Test Build", _graph);
			IJobStep step3 = job3.Batches[0].Steps[0];
			IJob job4 = CreateJob(_releaseStreamId, 107, "Test Build", _graph);
			IJobStep step4 = job4.Batches[0].Steps[0];

			BsonDocument testData = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines5));
			List<(string key, BsonDocument)> data = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in testData.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				data.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			BsonDocument testData2 = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines4));
			List<(string key, BsonDocument)> data2 = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in testData2.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				data2.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			await TestDataCollectionV2.AddAsync(job, step, data.ToArray());
			await TestDataCollectionV2.AddAsync(job2, step2, data.ToArray());
			await TestDataCollectionV2.AddAsync(job3, step3, data2.ToArray());

			await TestDataService.TickForTestingAsync();

			string? userIdString = TestDataController.HttpContext.User.GetUserId()?.ToString();

			GetStreamTestsRequest streamRequest = new GetStreamTestsRequest() { StreamIds = streamIds.ToList() };
			ActionResult<List<GetTestSessionStreamResponse>> streamResult = await TestDataController.GetTestStreamsV2Async(streamRequest);
			Assert.IsNotNull(streamResult);
			Assert.IsNotNull(streamResult.Value);
			List<GetTestSessionStreamResponse> streams = streamResult.Value;
			Assert.AreNotEqual(0, streams.Count);
			string streamId1 = streams[0].StreamId;
			string[] testIds = streams.SelectMany(s => s.Tests.Select(t => t.Id)).Distinct().ToArray();
			Assert.AreEqual(1, testIds.Length);
			string testId1 = testIds[0];

			AddTestAuditRequest testAuditPostRequest = new AddTestAuditRequest()
			{
				TestId = testId1,
				Owner = userIdString,
				Customers = [userIdString!],
				Notifications = new Dictionary<string, string>() { { _mainStreamId.ToString(), "test-workflow" }, { _releaseStreamId.ToString(), "test-workflow" } }
			};
			await TestDataController.AddTestAuditV2Async(testAuditPostRequest);

			GetTestHealthReportRequest testRequestOne = new GetTestHealthReportRequest() { StreamIds = [streamId1], TestIds = [testId1] };
			ActionResult<List<GetTestHealthReportResponse>> testHealthReports = await TestDataController.GetTestHealthReportsV2Async(testRequestOne);

			Assert.IsNotNull(testHealthReports);
			Assert.IsNotNull(testHealthReports.Value);
			List<GetTestHealthReportResponse> reports = testHealthReports.Value;
			Assert.AreEqual(0, reports.Count);

			await TestHealthService.TickForTestingAsync();

			testHealthReports = await TestDataController.GetTestHealthReportsV2Async(testRequestOne);

			Assert.IsNotNull(testHealthReports);
			Assert.IsNotNull(testHealthReports.Value);
			reports = testHealthReports.Value;
			Assert.AreEqual(1, reports.Count);

			GetTestHealthReportRequest testRequestAll = new GetTestHealthReportRequest() { StreamIds = streamIds.ToList() };
			testHealthReports = await TestDataController.GetTestHealthReportsV2Async(testRequestAll);

			Assert.IsNotNull(testHealthReports);
			Assert.IsNotNull(testHealthReports.Value);
			reports = testHealthReports.Value;
			Assert.AreEqual(2, reports.Count);

			Assert.AreEqual(true, reports[0].IsHealthy);
			Assert.AreEqual("Fair", reports[0].State);
			Assert.AreEqual(33, reports[0].SuccessRate);
			Assert.AreEqual(25, reports[0].CatastrophicFailureRate);
			Assert.AreEqual(25, reports[0].RedundantErrorRate);
			Assert.IsNull(reports[0].NotificationLastDate);

			Assert.AreEqual(false, reports[1].IsHealthy);
			Assert.AreEqual("Unstable[3 stars]", reports[1].State);
			Assert.AreEqual(0, reports[1].SuccessRate);
			Assert.AreEqual(33, reports[1].CatastrophicFailureRate);
			Assert.AreEqual(0, reports[1].RedundantErrorRate);
			Assert.IsNotNull(reports[1].NotificationLastDate);

			// Add another run that should improve only the unstable test
			await TestDataCollectionV2.AddAsync(job4, step4, data2.ToArray());
			await TestDataService.TickForTestingAsync();
			await TestHealthService.TickForTestingAsync(true);

			testHealthReports = await TestDataController.GetTestHealthReportsV2Async(testRequestAll);

			Assert.IsNotNull(testHealthReports);
			Assert.IsNotNull(testHealthReports.Value);
			reports = testHealthReports.Value;
			Assert.AreEqual(2, reports.Count);

			Assert.AreEqual(true, reports[0].IsHealthy);
			Assert.AreEqual("Fair", reports[0].State);
			Assert.AreEqual(33, reports[0].SuccessRate);
			Assert.AreEqual(25, reports[0].CatastrophicFailureRate);
			Assert.AreEqual(25, reports[0].RedundantErrorRate);
			Assert.IsNull(reports[0].NotificationLastDate);

			Assert.AreEqual(true, reports[1].IsHealthy);
			Assert.AreEqual("Fair", reports[1].State);
			Assert.AreEqual(33, reports[1].SuccessRate);
			Assert.AreEqual(25, reports[1].CatastrophicFailureRate);
			Assert.AreEqual(25, reports[1].RedundantErrorRate);
			Assert.IsNull(reports[1].NotificationLastDate);
		}

		static (string key, BsonDocument)[] ParseTestDataItems(string[] lines, Func<string, string>? transform = null)
		{
			string json = String.Join('\n', lines);
			BsonDocument testData = BsonDocument.Parse(transform is null ? json : transform(json));
			return testData.GetValue("items").AsBsonArray
				.Select(item => (item.AsBsonDocument.GetValue("key").AsString, item.AsBsonDocument.GetValue("data").AsBsonDocument))
				.ToArray();
		}

		[TestMethod]
		public async Task TestHealthReportDegradedEnvironmentAsync()
		{
			await TestDataService.StartAsync(CancellationToken.None);

			// Healthy environment: 21 phases, 1 failure
			(string key, BsonDocument)[] healthyItems = ParseTestDataItems(_sessionTestDataV2Lines4,
				json => json.Replace("\"phasesTotalCount\": 3", "\"phasesTotalCount\": 21", StringComparison.Ordinal).Replace("\"phasesSucceededCount\": 2", "\"phasesSucceededCount\": 20", StringComparison.Ordinal));
			// Broken environment: same test on another RHI, 3 runs failing all phases
			(string key, BsonDocument)[] brokenItems = ParseTestDataItems(_sessionTestDataV2Lines5, json => json.Replace("\"RHI\": \"default\"", "\"RHI\": \"broken\"", StringComparison.Ordinal));

			IJob healthyJob = CreateJob(_mainStreamId, 105, "Test Build", _graph);
			await TestDataCollectionV2.AddAsync(healthyJob, healthyJob.Batches[0].Steps[0], healthyItems);
			foreach (int change in new[] { 106, 107, 108 })
			{
				IJob brokenJob = CreateJob(_mainStreamId, change, "Test Build", _graph);
				await TestDataCollectionV2.AddAsync(brokenJob, brokenJob.Batches[0].Steps[0], brokenItems);
			}

			await TestDataService.TickForTestingAsync();

			GetStreamTestsRequest streamRequest = new GetStreamTestsRequest() { StreamIds = [_mainStreamId.ToString()] };
			ActionResult<List<GetTestSessionStreamResponse>> streamResult = await TestDataController.GetTestStreamsV2Async(streamRequest);
			string testId = streamResult.Value!.SelectMany(s => s.Tests.Select(t => t.Id)).Distinct().Single();

			string? userIdString = TestDataController.HttpContext.User.GetUserId()?.ToString();
			await TestDataController.AddTestAuditV2Async(new AddTestAuditRequest()
			{
				TestId = testId,
				Owner = userIdString,
				Customers = [userIdString!],
				Notifications = new Dictionary<string, string>() { { _mainStreamId.ToString(), "test-workflow" } }
			});

			await TestHealthService.TickForTestingAsync(true);

			GetTestHealthReportRequest request = new GetTestHealthReportRequest() { StreamIds = [_mainStreamId.ToString()], TestIds = [testId] };
			ActionResult<List<GetTestHealthReportResponse>> result = await TestDataController.GetTestHealthReportsV2Async(request);
			Assert.IsNotNull(result.Value);
			Assert.AreEqual(1, result.Value.Count);
			GetTestHealthReportResponse report = result.Value[0];

			// Pooled rates alone would be Fair (4 stars); the broken environment caps the health at Unstable
			Assert.AreEqual(false, report.IsHealthy);
			Assert.AreEqual("Unstable[3 stars]", report.State);
			Assert.AreEqual(67, report.SuccessRate);
			Assert.AreEqual(33, report.FailureRate);
			Assert.AreEqual(30, report.CatastrophicFailureRate);
			Assert.AreEqual(70, report.RedundantErrorRate);
			Assert.IsNotNull(report.NotificationLastDate);
		}

		[TestMethod]
		public async Task TestHealthReportSingleEnvironmentUnchangedAsync()
		{
			await TestDataService.StartAsync(CancellationToken.None);

			// One environment only: aggregate must equal the pooled heuristic
			(string key, BsonDocument)[] items = ParseTestDataItems(_sessionTestDataV2Lines5);
			foreach (int change in new[] { 105, 106 })
			{
				IJob job = CreateJob(_mainStreamId, change, "Test Build", _graph);
				await TestDataCollectionV2.AddAsync(job, job.Batches[0].Steps[0], items);
			}

			await TestDataService.TickForTestingAsync();

			GetStreamTestsRequest streamRequest = new GetStreamTestsRequest() { StreamIds = [_mainStreamId.ToString()] };
			ActionResult<List<GetTestSessionStreamResponse>> streamResult = await TestDataController.GetTestStreamsV2Async(streamRequest);
			string testId = streamResult.Value!.SelectMany(s => s.Tests.Select(t => t.Id)).Distinct().Single();

			string? userIdString = TestDataController.HttpContext.User.GetUserId()?.ToString();
			await TestDataController.AddTestAuditV2Async(new AddTestAuditRequest()
			{
				TestId = testId,
				Owner = userIdString,
				Notifications = new Dictionary<string, string>() { { _mainStreamId.ToString(), "test-workflow" } }
			});

			await TestHealthService.TickForTestingAsync(true);

			GetTestHealthReportRequest request = new GetTestHealthReportRequest() { StreamIds = [_mainStreamId.ToString()], TestIds = [testId] };
			ActionResult<List<GetTestHealthReportResponse>> result = await TestDataController.GetTestHealthReportsV2Async(request);
			Assert.IsNotNull(result.Value);
			Assert.AreEqual(1, result.Value.Count);
			Assert.AreEqual(false, result.Value[0].IsHealthy);
			Assert.AreEqual("Unstable[3 stars]", result.Value[0].State);
		}

		[TestMethod]
		public async Task FindTestSessionsMaxSessionsPerTestAsync()
		{
			await TestDataService.StartAsync(CancellationToken.None);

			BsonDocument engineTestData = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines));
			List<(string key, BsonDocument)> engineTestItems = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in engineTestData.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				engineTestItems.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			BsonDocument lyraTestData = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines3));
			List<(string key, BsonDocument)> lyraTestItems = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in lyraTestData.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				lyraTestItems.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			List<(string key, BsonDocument)> combinedItems = new List<(string key, BsonDocument)>(engineTestItems);
			combinedItems.AddRange(lyraTestItems);

			// Report the same pair of tests across 4 builds, so each test accrues 4 sessions with increasing commit order.
			int[] changes = { 105, 106, 107, 108 };
			foreach (int change in changes)
			{
				IJob job = CreateJob(_mainStreamId, change, "Test Build", _graph);
				IJobStep step = job.Batches[0].Steps[0];
				await TestDataCollectionV2.AddAsync(job, step, combinedItems.ToArray());
			}

			await TestDataService.TickForTestingAsync();

			GetStreamTestsRequest streamRequest = new GetStreamTestsRequest() { StreamIds = new List<string> { _mainStreamId.ToString() } };
			ActionResult<List<GetTestSessionStreamResponse>> streamResult = await TestDataController.GetTestStreamsV2Async(streamRequest);
			Assert.IsNotNull(streamResult.Value);
			List<GetTestSessionStreamResponse> streams = streamResult.Value!;

			GetTestsRequest testRequest = new GetTestsRequest() { TestIds = streams[0].Tests.Select(t => t.Id).ToList() };
			ActionResult<List<GetTestNameResponse>> testnameResult = await TestDataController.GetTestNameRefV2Async(testRequest);
			Assert.IsNotNull(testnameResult.Value);
			List<GetTestNameResponse> testnames = testnameResult.Value!;
			Assert.AreEqual(2, testnames.Count);

			TestId engineTestId = TestId.Parse(testnames.First(t => t.Key == "UE.Automation(Group:Editor) EngineTest").Id);
			TestId lyraTestId = TestId.Parse(testnames.First(t => t.Key == "UE.Automation(Group:Editor) Lyra").Id);
			TestId[] bothTestIds = new[] { engineTestId, lyraTestId };
			StreamId[] mainStream = new[] { _mainStreamId };

			// Sanity check: 4 sessions per test are present when no cap is applied.
			IReadOnlyList<ITestSession> uncapped = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, bothTestIds);
			Assert.AreEqual(8, uncapped.Count);

			// A cap of 2 keeps the 2 most recent (highest commit order) sessions, independently for each test id.
			IReadOnlyList<ITestSession> capped = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, bothTestIds, maxSessionsPerTest: 2);
			Assert.AreEqual(4, capped.Count);
			foreach (TestId testId in bothTestIds)
			{
				List<int> orders = capped.Where(s => s.NameRef == testId).Select(s => s.BuildCommitId.Order).ToList();
				CollectionAssert.AreEqual(new List<int> { 108, 107 }, orders);
			}

			// A cap of 1 keeps only the single most recent session per test id.
			IReadOnlyList<ITestSession> cappedToOne = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, bothTestIds, maxSessionsPerTest: 1);
			Assert.AreEqual(2, cappedToOne.Count);
			Assert.IsTrue(cappedToOne.All(s => s.BuildCommitId.Order == 108));

			// The cap applies independently when only a single test id is requested.
			IReadOnlyList<ITestSession> cappedSingleTest = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, new[] { engineTestId }, maxSessionsPerTest: 3);
			CollectionAssert.AreEqual(new List<int> { 108, 107, 106 }, cappedSingleTest.Select(s => s.BuildCommitId.Order).ToList());

			// The cap still applies with no testIds filter at all: grouping is discovered dynamically by the
			// aggregation (per test, per metadata), not enumerated by the caller, so it does not depend on testIds
			// being supplied.
			IReadOnlyList<ITestSession> cappedNoTestIds = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, testIds: null, maxSessionsPerTest: 2);
			Assert.AreEqual(4, cappedNoTestIds.Count);

			IReadOnlyList<ITestSession> cappedEmptyTestIds = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, testIds: Array.Empty<TestId>(), maxSessionsPerTest: 2);
			Assert.AreEqual(4, cappedEmptyTestIds.Count);

			// The cap is ignored when the value is not positive, but the testIds filter still applies.
			IReadOnlyList<ITestSession> ignoredZeroCap = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, bothTestIds, maxSessionsPerTest: 0);
			Assert.AreEqual(8, ignoredZeroCap.Count);

			IReadOnlyList<ITestSession> ignoredNegativeCap = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, bothTestIds, maxSessionsPerTest: -5);
			Assert.AreEqual(8, ignoredNegativeCap.Count);
		}

		[TestMethod]
		public async Task FindTestSessionsMaxSessionsPerTestIncludesAlternateRunsAsync()
		{
			await TestDataService.StartAsync(CancellationToken.None);

			BsonDocument testData = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines3));
			List<(string key, BsonDocument)> items = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in testData.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				items.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			// Commit 107 is reported 3 times (e.g. retries/reruns of the same build), commits 105 and 106 once each.
			(int change, int runCount)[] builds = { (105, 1), (106, 1), (107, 3) };
			foreach ((int change, int runCount) in builds)
			{
				for (int i = 0; i < runCount; i++)
				{
					IJob job = CreateJob(_mainStreamId, change, "Test Build", _graph);
					IJobStep step = job.Batches[0].Steps[0];
					await TestDataCollectionV2.AddAsync(job, step, items.ToArray());
				}
			}

			await TestDataService.TickForTestingAsync();

			GetStreamTestsRequest streamRequest = new GetStreamTestsRequest() { StreamIds = new List<string> { _mainStreamId.ToString() } };
			ActionResult<List<GetTestSessionStreamResponse>> streamResult = await TestDataController.GetTestStreamsV2Async(streamRequest);
			Assert.IsNotNull(streamResult.Value);
			List<GetTestSessionStreamResponse> streams = streamResult.Value!;

			GetTestsRequest testRequest = new GetTestsRequest() { TestIds = streams[0].Tests.Select(t => t.Id).ToList() };
			ActionResult<List<GetTestNameResponse>> testnameResult = await TestDataController.GetTestNameRefV2Async(testRequest);
			Assert.IsNotNull(testnameResult.Value);
			List<GetTestNameResponse> testnames = testnameResult.Value!;
			Assert.AreEqual(1, testnames.Count);

			TestId testId = TestId.Parse(testnames[0].Id);
			StreamId[] mainStream = new[] { _mainStreamId };

			// Sanity check: 5 total sessions (1 + 1 + 3) when uncapped.
			IReadOnlyList<ITestSession> uncapped = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, new[] { testId });
			Assert.AreEqual(5, uncapped.Count);

			// A cap of 2 keeps the 2 most recent commit orders (107, 106) - all 3 alternate runs at 107 are included,
			// so the total exceeds the cap value even though only 2 distinct commit orders are retained.
			IReadOnlyList<ITestSession> capped = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, new[] { testId }, maxSessionsPerTest: 2);
			Assert.AreEqual(4, capped.Count);
			Assert.AreEqual(3, capped.Count(s => s.BuildCommitId.Order == 107));
			Assert.AreEqual(1, capped.Count(s => s.BuildCommitId.Order == 106));

			// A cap of 1 keeps only the single most recent commit order (107), still including all 3 alternate runs.
			IReadOnlyList<ITestSession> cappedToOne = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, new[] { testId }, maxSessionsPerTest: 1);
			Assert.AreEqual(3, cappedToOne.Count);
			Assert.IsTrue(cappedToOne.All(s => s.BuildCommitId.Order == 107));
		}

		[TestMethod]
		public async Task FindTestSessionsMaxSessionsPerTestPerMetadataAsync()
		{
			await TestDataService.StartAsync(CancellationToken.None);

			BsonDocument win64Data = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines));
			List<(string key, BsonDocument)> win64Items = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in win64Data.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				win64Items.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			BsonDocument macData = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines2));
			List<(string key, BsonDocument)> macItems = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in macData.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				macItems.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			// Same test ("UE.Automation(Group:Editor) EngineTest"), reported under two metadata combinations
			// (Platform Win64 vs Mac), at non-overlapping commit ranges where every Win64 session is newer than
			// every Mac session.
			int[] win64Changes = { 201, 202, 203, 204 };
			foreach (int change in win64Changes)
			{
				IJob job = CreateJob(_mainStreamId, change, "Test Build", _graph);
				IJobStep step = job.Batches[0].Steps[0];
				await TestDataCollectionV2.AddAsync(job, step, win64Items.ToArray());
			}

			int[] macChanges = { 101, 102, 103, 104 };
			foreach (int change in macChanges)
			{
				IJob job = CreateJob(_mainStreamId, change, "Test Build", _graph);
				IJobStep step = job.Batches[0].Steps[0];
				await TestDataCollectionV2.AddAsync(job, step, macItems.ToArray());
			}

			await TestDataService.TickForTestingAsync();

			GetStreamTestsRequest streamRequest = new GetStreamTestsRequest() { StreamIds = new List<string> { _mainStreamId.ToString() } };
			ActionResult<List<GetTestSessionStreamResponse>> streamResult = await TestDataController.GetTestStreamsV2Async(streamRequest);
			Assert.IsNotNull(streamResult.Value);
			List<GetTestSessionStreamResponse> streams = streamResult.Value!;

			GetTestsRequest testRequest = new GetTestsRequest() { TestIds = streams[0].Tests.Select(t => t.Id).ToList() };
			ActionResult<List<GetTestNameResponse>> testnameResult = await TestDataController.GetTestNameRefV2Async(testRequest);
			Assert.IsNotNull(testnameResult.Value);
			List<GetTestNameResponse> testnames = testnameResult.Value!;
			Assert.AreEqual(1, testnames.Count, "Both metadata variants must resolve to the same test.");

			TestId engineTestId = TestId.Parse(testnames[0].Id);
			StreamId[] mainStream = new[] { _mainStreamId };

			// Sanity check: 4 sessions per metadata combination when uncapped, across 2 distinct metadata ids.
			IReadOnlyList<ITestSession> uncapped = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, new[] { engineTestId });
			Assert.AreEqual(8, uncapped.Count);
			Assert.AreEqual(2, uncapped.Select(s => s.Metadata).Distinct().Count());

			// A cap of 1 must keep the latest session for EACH metadata combination independently. Pooling across
			// metadata (capping per test only) would keep just the single most recent session overall and silently
			// drop the Mac history entirely, since every Win64 session is newer than every Mac session.
			IReadOnlyList<ITestSession> cappedToOne = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, new[] { engineTestId }, maxSessionsPerTest: 1);
			CollectionAssert.AreEquivalent(new List<int> { 204, 104 }, cappedToOne.Select(s => s.BuildCommitId.Order).ToList());

			// A cap of 2 keeps the 2 most recent sessions for each metadata combination.
			IReadOnlyList<ITestSession> cappedToTwo = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, new[] { engineTestId }, maxSessionsPerTest: 2);
			CollectionAssert.AreEquivalent(new List<int> { 204, 203, 104, 103 }, cappedToTwo.Select(s => s.BuildCommitId.Order).ToList());

			// The cap applies the same way with no testIds filter at all.
			IReadOnlyList<ITestSession> cappedNoTestIds = await TestDataCollectionV2.FindTestSessionsAsync(mainStream, testIds: null, maxSessionsPerTest: 1);
			CollectionAssert.AreEquivalent(new List<int> { 204, 104 }, cappedNoTestIds.Select(s => s.BuildCommitId.Order).ToList());
		}

		[TestMethod]
		public async Task FindTestSessionsMaxSessionsPerTestAcrossStreamsAsync()
		{
			await TestDataService.StartAsync(CancellationToken.None);

			BsonDocument testData = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines3));
			List<(string key, BsonDocument)> items = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in testData.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				items.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			// Same test (same key/metadata, so same global TestId and TestMetaId), reported in two different
			// streams, with every release session newer than every main session.
			int[] mainChanges = { 301, 302, 303, 304 };
			foreach (int change in mainChanges)
			{
				IJob job = CreateJob(_mainStreamId, change, "Test Build", _graph);
				IJobStep step = job.Batches[0].Steps[0];
				await TestDataCollectionV2.AddAsync(job, step, items.ToArray());
			}

			int[] releaseChanges = { 401, 402, 403, 404 };
			foreach (int change in releaseChanges)
			{
				IJob job = CreateJob(_releaseStreamId, change, "Test Build", _graph);
				IJobStep step = job.Batches[0].Steps[0];
				await TestDataCollectionV2.AddAsync(job, step, items.ToArray());
			}

			await TestDataService.TickForTestingAsync();

			string[] streamIds = new string[] { _mainStreamId.ToString(), _releaseStreamId.ToString() };
			GetStreamTestsRequest streamRequest = new GetStreamTestsRequest() { StreamIds = streamIds.ToList() };
			ActionResult<List<GetTestSessionStreamResponse>> streamResult = await TestDataController.GetTestStreamsV2Async(streamRequest);
			Assert.IsNotNull(streamResult.Value);
			List<GetTestSessionStreamResponse> streams = streamResult.Value!;

			TestId testId = TestId.Parse(streams.SelectMany(s => s.Tests).Select(t => t.Id).Distinct().Single());
			StreamId[] bothStreams = new[] { _mainStreamId, _releaseStreamId };

			// Sanity check: 4 sessions per stream when uncapped.
			IReadOnlyList<ITestSession> uncapped = await TestDataCollectionV2.FindTestSessionsAsync(bothStreams, new[] { testId });
			Assert.AreEqual(8, uncapped.Count);

			// A cap of 1 must keep the latest session for EACH requested stream independently. Pooling across
			// streams (capping per test/metadata only) would keep just the single most recent session overall and
			// silently drop the main stream's history entirely, since every release session is newer than every
			// main session.
			IReadOnlyList<ITestSession> cappedToOne = await TestDataCollectionV2.FindTestSessionsAsync(bothStreams, new[] { testId }, maxSessionsPerTest: 1);
			CollectionAssert.AreEquivalent(new List<int> { 304, 404 }, cappedToOne.Select(s => s.BuildCommitId.Order).ToList());
			Assert.IsTrue(cappedToOne.Any(s => s.StreamId == _mainStreamId));
			Assert.IsTrue(cappedToOne.Any(s => s.StreamId == _releaseStreamId));

			// A cap of 2 keeps the 2 most recent sessions for each stream.
			IReadOnlyList<ITestSession> cappedToTwo = await TestDataCollectionV2.FindTestSessionsAsync(bothStreams, new[] { testId }, maxSessionsPerTest: 2);
			CollectionAssert.AreEquivalent(new List<int> { 304, 303, 404, 403 }, cappedToTwo.Select(s => s.BuildCommitId.Order).ToList());
		}

		[TestMethod]
		public async Task GetTestSessionsV2MaxSessionsPerTestAsync()
		{
			await TestDataService.StartAsync(CancellationToken.None);

			string[] streamIds = new string[] { _mainStreamId.ToString() };

			BsonDocument testData = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines3));
			List<(string key, BsonDocument)> data = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in testData.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				data.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			// Report the same test across 3 builds with increasing commit order.
			int[] changes = { 105, 106, 107 };
			foreach (int change in changes)
			{
				IJob job = CreateJob(_mainStreamId, change, "Test Build", _graph);
				IJobStep step = job.Batches[0].Steps[0];
				await TestDataCollectionV2.AddAsync(job, step, data.ToArray());
			}

			await TestDataService.TickForTestingAsync();

			GetStreamTestsRequest streamRequest = new GetStreamTestsRequest() { StreamIds = streamIds.ToList() };
			ActionResult<List<GetTestSessionStreamResponse>> streamResult = await TestDataController.GetTestStreamsV2Async(streamRequest);
			Assert.IsNotNull(streamResult.Value);
			List<GetTestSessionStreamResponse> streams = streamResult.Value!;

			GetTestsRequest testRequest = new GetTestsRequest() { TestIds = streams[0].Tests.Select(t => t.Id).ToList() };
			ActionResult<List<GetTestNameResponse>> testnameResult = await TestDataController.GetTestNameRefV2Async(testRequest);
			Assert.IsNotNull(testnameResult.Value);
			List<GetTestNameResponse> testnames = testnameResult.Value!;
			Assert.AreEqual(1, testnames.Count);

			GetTestSessionsRequest sessionsRequest = new GetTestSessionsRequest() { StreamIds = streamIds.ToList(), TestIds = testnames.Select(t => t.Id).ToList() };

			// Uncapped: all 3 sessions are returned.
			ActionResult<List<GetTestSessionResponse>> uncappedResult = await TestDataController.GetTestSessionsV2Async(sessionsRequest);
			Assert.IsNotNull(uncappedResult.Value);
			Assert.AreEqual(3, uncappedResult.Value!.Count);

			// Capped to 2 via the maxTestSessionsPerTest query parameter: only the 2 most recent sessions are returned.
			ActionResult<List<GetTestSessionResponse>> cappedResult = await TestDataController.GetTestSessionsV2Async(sessionsRequest, maxTestSessionsPerTest: 2);
			Assert.IsNotNull(cappedResult.Value);
			List<GetTestSessionResponse> cappedSessions = cappedResult.Value!;
			CollectionAssert.AreEqual(new List<int> { 107, 106 }, cappedSessions.Select(s => s.CommitOrder).ToList());

			// The cap still applies with no TestIds in the request at all: the (test, metadata) grouping is
			// discovered dynamically server-side, so it does not depend on the caller enumerating test ids.
			GetTestSessionsRequest noTestIdsRequest = new GetTestSessionsRequest() { StreamIds = streamIds.ToList() };
			ActionResult<List<GetTestSessionResponse>> noTestIdsResult = await TestDataController.GetTestSessionsV2Async(noTestIdsRequest, maxTestSessionsPerTest: 2);
			Assert.IsNotNull(noTestIdsResult.Value);
			CollectionAssert.AreEqual(new List<int> { 107, 106 }, noTestIdsResult.Value!.Select(s => s.CommitOrder).ToList());
		}

		[TestMethod]
		public async Task SessionReportTestV2IssueAsync()
		{
			await TestDataService.StartAsync(CancellationToken.None);

			string[] streamIds = new string[] { _mainStreamId.ToString(), _releaseStreamId.ToString() };

			IJob job = CreateJob(_mainStreamId, 105, "Test Build", _graph);
			IJobStep step = job.Batches[0].Steps[0];
			IJob job2 = CreateJob(_releaseStreamId, 105, "Test Build", _graph);
			IJobStep step2 = job2.Batches[0].Steps[0];
			IJob job3 = CreateJob(_mainStreamId, 106, "Test Build", _graph);
			IJobStep step3 = job3.Batches[0].Steps[0];
			IJob job4 = CreateJob(_mainStreamId, 107, "Test Build", _graph);
			IJobStep step4 = job4.Batches[0].Steps[0];

			BsonDocument testData = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines5));
			List<(string key, BsonDocument)> data = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in testData.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				data.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			BsonDocument testData2 = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines4));
			List<(string key, BsonDocument)> data2 = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in testData2.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				data2.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			await TestDataCollectionV2.AddAsync(job, step, data.ToArray());
			await TestDataCollectionV2.AddAsync(job2, step2, data.ToArray());

			await TestDataService.TickForTestingAsync();

			GetStreamTestsRequest streamRequest = new GetStreamTestsRequest() { StreamIds = streamIds.ToList() };
			ActionResult<List<GetTestSessionStreamResponse>> streamResult = await TestDataController.GetTestStreamsV2Async(streamRequest);
			Assert.IsNotNull(streamResult);
			Assert.IsNotNull(streamResult.Value);
			List<GetTestSessionStreamResponse> streams = streamResult.Value;
			Assert.AreNotEqual(0, streams.Count);
			Assert.AreEqual(1, streams[0].Tests.Count);

			GetTestsRequest testRequest = new GetTestsRequest() { TestIds = streams[0].Tests.Select(t => t.Id).ToList() };
			ActionResult<List<GetTestNameResponse>> testnameResult = await TestDataController.GetTestNameRefV2Async(testRequest);
			Assert.IsNotNull(testnameResult);
			Assert.IsNotNull(testnameResult.Value);
			List<GetTestNameResponse> testnames = testnameResult.Value;
			Assert.AreEqual(1, testnames.Count);
			string testId = testnames[0].Id;

			GetTestPhasesRequest phaseRequest = new GetTestPhasesRequest() { TestKeys = ["UE.Automation(Group:Editor) Lyra"] };
			ActionResult<List<GetTestPhaseResponse>> phaseResult = await TestDataController.GetTestPhaseRefFromTestV2Async(phaseRequest);
			Assert.IsNotNull(phaseResult);
			Assert.IsNotNull(phaseResult.Value);
			List<GetTestPhaseResponse> tests = phaseResult.Value;
			Assert.AreEqual(1, tests.Count);
			Assert.AreEqual(3, tests[0].Phases.Count);
			GetPhaseResponse phase = tests[0].Phases.First(i => i.Name == "EditConditionParser.EvaluateBool");
			string phaseId = phase.Id.ToString();

			GetPhaseSessionsRequest sessionsRequest = new GetPhaseSessionsRequest() { StreamIds = streamIds.ToList(), PhaseIds = [phaseId] };
			ActionResult<List<GetTestPhaseSessionResponse>> phaseSessionResult = await TestDataController.GetTestPhaseSessionsV2Async(sessionsRequest);
			Assert.IsNotNull(phaseSessionResult);
			Assert.IsNotNull(phaseSessionResult.Value);
			List<GetTestPhaseSessionResponse> sessions = phaseSessionResult.Value;
			Assert.AreEqual(2, sessions.Count);

			Assert.IsNotNull(sessions[0].ErrorFingerprint);
			string errorFingerprint = sessions[0].ErrorFingerprint!;
			Assert.IsNotNull(sessions[0].MetadataId);
			string metaId = sessions[0].MetadataId;

			PatchTestIssueRequest issuePatchRequest = new PatchTestIssueRequest() { ErrorFingerprints = [errorFingerprint], Phases = [new IssuePhaseOccurenceEntry() { PhaseId = phaseId, TestId = testId }] };
			ActionResult<PatchTestIssueResponse> issuePatchResult = await TestDataController.LinkTestIssuePhaseAsync(issuePatchRequest);
			Assert.IsNotNull(issuePatchResult);
			Assert.IsNotNull(issuePatchResult.Value);
			Assert.IsNotNull(issuePatchResult.Value.IssueId);
			string issueId = issuePatchResult.Value.IssueId;

			IssuePhaseOccurenceEntry[] extraPhases = [new IssuePhaseOccurenceEntry() { PhaseId = "69fbac734a1dae70646858f7", TestId = "69fbac734a1dae70617858f7" }, new IssuePhaseOccurenceEntry() { PhaseId = "69fbac734a1dae70646958f7", TestId = "69fbac734a1dae70617858f7" }];

			issuePatchRequest = new PatchTestIssueRequest() { Summary = "A Summary", Notes = "Some notes", ExternalIssueKey = "UE-12345", Phases = extraPhases };
			issuePatchResult = await TestDataController.LinkTestIssuePhaseAsync(issuePatchRequest, issueId);
			Assert.IsNotNull(issuePatchResult);
			Assert.IsNotNull(issuePatchResult.Value);
			Assert.AreEqual(issueId, issuePatchResult.Value.IssueId);

			ActionResult<List<GetTestIssuesResponse>> issueResult = await TestDataController.GetTestIssuesAsync(DateTime.Now.AddDays(-1), [testId]);
			Assert.IsNotNull(issueResult);
			Assert.IsNotNull(issueResult.Value);
			Assert.AreEqual(1, issueResult.Value.Count);
			GetTestIssuesResponse issue = issueResult.Value[0];
			Assert.AreEqual(issueId, issue.Id);
			Assert.AreEqual("A Summary", issue.Summary);
			Assert.AreEqual("Some notes", issue.Notes);
			Assert.AreEqual("UE-12345", issue.ExternalIssueKey);
			Assert.AreEqual(3, issue.Phases.Count);
			Assert.IsTrue(issue.Phases.Any(p => p.PhaseId == phaseId && p.TestId == testId));
			Assert.AreEqual(1, issue.ErrorFingerprints.Length);
			Assert.AreEqual(errorFingerprint, issue.ErrorFingerprints[0]);

			issuePatchRequest = new PatchTestIssueRequest() { ErrorFingerprints = ["123456"] };
			issuePatchResult = await TestDataController.LinkTestIssuePhaseAsync(issuePatchRequest, issueId);
			Assert.IsNotNull(issuePatchResult);
			Assert.IsNotNull(issuePatchResult.Value);
			Assert.AreEqual(issueId, issuePatchResult.Value.IssueId);

			issueResult = await TestDataController.GetTestIssuesAsync(DateTime.UtcNow.AddDays(-1), [testId]);
			Assert.IsNotNull(issueResult);
			Assert.IsNotNull(issueResult.Value);
			Assert.AreEqual(1, issueResult.Value.Count);
			issue = issueResult.Value[0];
			Assert.AreEqual(2, issue.ErrorFingerprints.Length);
			Assert.IsTrue(issue.ErrorFingerprints.Any(e => e == errorFingerprint));
			Assert.IsTrue(issue.ErrorFingerprints.Any(e => e == "123456"));

			issuePatchResult = await TestDataController.UnlinkTestIssuePhaseAsync(issueId, issuePatchRequest);
			Assert.IsNotNull(issuePatchResult);
			Assert.IsNotNull(issuePatchResult.Value);
			Assert.AreEqual(issueId, issuePatchResult.Value.IssueId);

			issueResult = await TestDataController.GetTestIssuesAsync(DateTime.UtcNow.AddDays(-1), null, [phaseId]);
			Assert.IsNotNull(issueResult);
			Assert.IsNotNull(issueResult.Value);
			Assert.AreEqual(1, issueResult.Value.Count);
			issue = issueResult.Value[0];
			Assert.AreEqual(1, issue.ErrorFingerprints.Length);
			Assert.IsTrue(issue.ErrorFingerprints.Any(e => e == errorFingerprint));
			Assert.AreEqual(3, issue.Phases.Count);

			issuePatchRequest = new PatchTestIssueRequest() { Summary = "A Summary", Notes = "Some notes", ExternalIssueKey = "UE-12345", Phases = extraPhases };
			issuePatchResult = await TestDataController.UnlinkTestIssuePhaseAsync(issueId, issuePatchRequest);
			Assert.IsNotNull(issuePatchResult);
			Assert.IsNotNull(issuePatchResult.Value);
			Assert.AreEqual(issueId, issuePatchResult.Value.IssueId);

			issueResult = await TestDataController.GetTestIssuesAsync(DateTime.UtcNow.AddDays(-1), null, null, [errorFingerprint]);
			Assert.IsNotNull(issueResult);
			Assert.IsNotNull(issueResult.Value);
			Assert.AreEqual(1, issueResult.Value.Count);
			issue = issueResult.Value[0];
			Assert.AreEqual(1, issue.ErrorFingerprints.Length);
			Assert.AreEqual(1, issue.Phases.Count);
			Assert.IsNull(issue.Summary);
			Assert.IsNull(issue.Notes);
			Assert.IsNull(issue.ExternalIssueKey);
			Assert.IsTrue(issue.Phases.Any(p => p.PhaseId == phaseId && p.TestId == testId));

			ActionResult<List<GetStreamPhaseLatestStateChainResponse>> outcomesResponse = await TestDataController.GetTestPhaseOutcomesCrossStreamAsync(_mainStreamId.ToString(), phaseId, DateTime.UtcNow.AddDays(-1));
			Assert.IsNotNull(outcomesResponse);
			Assert.IsNotNull(outcomesResponse.Value);
			Assert.AreEqual(1, outcomesResponse.Value.Count);
			GetStreamPhaseLatestStateChainResponse outcome = outcomesResponse.Value[0];
			Assert.AreEqual(_mainStreamId.ToString(), outcome.StreamId);
			Assert.AreEqual(phaseId, outcome.PhaseId);
			Assert.AreEqual(1, outcome.Chain.Count);
			Assert.AreEqual(TestPhaseOutcome.Failed, outcome.Chain[0].Outcome);
			Assert.AreEqual(errorFingerprint, outcome.Chain[0].ErrorFingerprint);
			Assert.IsNotNull(outcome.Chain[0].TestDataId);

			await TestDataCollectionV2.AddAsync(job3, step3, data2.ToArray());
			await TestDataService.TickForTestingAsync();

			outcomesResponse = await TestDataController.GetTestPhaseOutcomesCrossStreamAsync(_mainStreamId.ToString(), phaseId, DateTime.UtcNow.AddDays(-1));
			Assert.IsNotNull(outcomesResponse);
			Assert.IsNotNull(outcomesResponse.Value);
			Assert.AreEqual(1, outcomesResponse.Value.Count);
			outcome = outcomesResponse.Value[0];
			Assert.AreEqual(_mainStreamId.ToString(), outcome.StreamId);
			Assert.AreEqual(phaseId, outcome.PhaseId);
			Assert.AreEqual(1, outcome.Chain.Count);
			Assert.AreEqual(TestPhaseOutcome.Success, outcome.Chain[0].Outcome);
			Assert.IsNull(outcome.Chain[0].ErrorFingerprint);
			Assert.IsNotNull(outcome.Chain[0].TestDataId);

			await TestDataCollectionV2.AddAsync(job4, step4, data.ToArray());
			await TestDataService.TickForTestingAsync();

			outcomesResponse = await TestDataController.GetTestPhaseOutcomesCrossStreamAsync(_mainStreamId.ToString(), phaseId, DateTime.UtcNow.AddDays(-1));
			Assert.IsNotNull(outcomesResponse);
			Assert.IsNotNull(outcomesResponse.Value);
			Assert.AreEqual(1, outcomesResponse.Value.Count);
			outcome = outcomesResponse.Value[0];
			Assert.AreEqual(_mainStreamId.ToString(), outcome.StreamId);
			Assert.AreEqual(phaseId, outcome.PhaseId);
			Assert.AreEqual(1, outcome.Chain.Count);
			Assert.AreEqual(TestPhaseOutcome.Failed, outcome.Chain[0].Outcome);
			Assert.AreEqual(errorFingerprint, outcome.Chain[0].ErrorFingerprint);
			Assert.IsNotNull(outcome.Chain[0].TestDataId);
		}

		// Constructs a TestDataController wired to the given IExternalIssueService, rather than the DI-resolved
		// DefaultExternalIssueService the test host uses when Jira isn't configured.
		private async Task<TestDataController> CreateTestDataControllerAsync(IExternalIssueService externalIssueService)
		{
			IUser user = await UserCollection.FindOrAddUserByLoginAsync("TestUser");
			TestDataController controller = ActivatorUtilities.CreateInstance<TestDataController>(ServiceProvider, externalIssueService);
			ControllerContext controllerContext = new ControllerContext();
			controllerContext.HttpContext = new DefaultHttpContext();
			controllerContext.HttpContext.User = new ClaimsPrincipal(new ClaimsIdentity(
				new List<Claim> { HordeClaims.AdminClaim.ToClaim(),
				new Claim(ClaimTypes.Name, "TestUser"),
				new Claim(HordeClaimTypes.UserId, user.Id.ToString()) }
				, "TestAuthType"));
			controller.ControllerContext = controllerContext;
			return controller;
		}

		// Ingests a V2 session report for the "EngineTest" test into the main stream only, and links a test issue
		// to its "Editor.Failing.Test" phase. Returns the issue id and the id of the test the phase belongs to.
		private async Task<(string IssueId, string TestId)> CreateLinkedTestIssueInMainStreamAsync()
		{
			await TestDataService.StartAsync(CancellationToken.None);

			IJob job = CreateJob(_mainStreamId, 105, "Test Build", _graph);
			IJobStep step = job.Batches[0].Steps[0];

			BsonDocument testData = BsonDocument.Parse(String.Join('\n', _sessionTestDataV2Lines));
			List<(string key, BsonDocument)> data = new List<(string key, BsonDocument)>();
			foreach (BsonValue item in testData.GetValue("items").AsBsonArray.ToList())
			{
				BsonDocument value = item.AsBsonDocument.GetValue("data").AsBsonDocument;
				data.Add((item.AsBsonDocument.GetValue("key").AsString, value));
			}

			await TestDataCollectionV2.AddAsync(job, step, data.ToArray());
			await TestDataService.TickForTestingAsync();

			GetStreamTestsRequest streamRequest = new GetStreamTestsRequest() { StreamIds = new List<string> { _mainStreamId.ToString() } };
			ActionResult<List<GetTestSessionStreamResponse>> streamResult = await TestDataController.GetTestStreamsV2Async(streamRequest);
			List<GetTestSessionStreamResponse> streams = streamResult.Value!;

			GetTestsRequest testRequest = new GetTestsRequest() { TestIds = streams[0].Tests.Select(t => t.Id).ToList() };
			ActionResult<List<GetTestNameResponse>> testnameResult = await TestDataController.GetTestNameRefV2Async(testRequest);
			List<GetTestNameResponse> testnames = testnameResult.Value!;
			string testId = testnames.First(t => t.Key == "UE.Automation(Group:Editor) EngineTest").Id;

			GetTestPhasesRequest phaseRequest = new GetTestPhasesRequest() { TestKeys = ["UE.Automation(Group:Editor) EngineTest"] };
			ActionResult<List<GetTestPhaseResponse>> phaseResult = await TestDataController.GetTestPhaseRefFromTestV2Async(phaseRequest);
			GetPhaseResponse phase = phaseResult.Value![0].Phases.First(i => i.Name == "Editor.Failing.Test");
			string phaseId = phase.Id.ToString();

			PatchTestIssueRequest issuePatchRequest = new PatchTestIssueRequest() { ErrorFingerprints = ["some-fingerprint"], Phases = [new IssuePhaseOccurenceEntry() { PhaseId = phaseId, TestId = testId }] };
			ActionResult<PatchTestIssueResponse> issuePatchResult = await TestDataController.LinkTestIssuePhaseAsync(issuePatchRequest);
			Assert.IsNotNull(issuePatchResult.Value);
			Assert.IsNotNull(issuePatchResult.Value.IssueId);

			return (issuePatchResult.Value.IssueId, testId);
		}

		// Configures a strict IExternalIssueService mock's GetProjectsAsync to return a single allowed project
		// matching the ProjectId/ComponentId/IssueTypeId used by the CreateTestIssueExternalIssue* tests below, so
		// the controller's stream-allowlist check (ProjectId/ComponentId/IssueTypeId must belong to a project
		// GetProjectsAsync returns for the request's stream) passes.
		private static void SetupAllowedExternalProject(Mock<IExternalIssueService> externalIssueServiceMock)
		{
			List<IExternalIssueProject> allowedProjects = new List<IExternalIssueProject>
			{
				new JiraProject()
				{
					Id = "PROJ",
					Key = "PROJ",
					Name = "Project",
					Components = new Dictionary<string, string> { ["COMP"] = "Component" },
					IssueTypes = new Dictionary<string, string> { ["Bug"] = "Bug" }
				}
			};

			externalIssueServiceMock
				.Setup(x => x.GetProjectsAsync(It.IsAny<StreamConfig>(), It.IsAny<CancellationToken>()))
				.ReturnsAsync(allowedProjects);
		}

		[TestMethod]
		public async Task CreateTestIssueExternalIssueNotConfiguredAsync()
		{
			// The test host has no Jira configured, so DI resolves IExternalIssueService to DefaultExternalIssueService;
			// the endpoint should report NotFound rather than throwing NotImplementedException.
			CreateTestIssueExternalIssueRequest request = new CreateTestIssueExternalIssueRequest()
			{
				TestIssueId = "000000000000000000000000",
				StreamId = _mainStreamId.ToString(),
				Summary = "A summary",
				ProjectId = "PROJ",
				ComponentId = "COMP",
				IssueTypeId = "Bug"
			};

			ActionResult<CreateExternalIssueResponse> result = await TestDataController.CreateTestIssueExternalIssueAsync(request, CancellationToken.None);

			Assert.IsInstanceOfType(result.Result, typeof(NotFoundResult));
		}

		[TestMethod]
		public async Task CreateTestIssueExternalIssueWrongStreamAsync()
		{
			(string issueId, string _) = await CreateLinkedTestIssueInMainStreamAsync();

			Mock<IExternalIssueService> externalIssueServiceMock = new Mock<IExternalIssueService>(MockBehavior.Strict);
			SetupAllowedExternalProject(externalIssueServiceMock);
			TestDataController controller = await CreateTestDataControllerAsync(externalIssueServiceMock.Object);

			// The issue's phase was only reported against the main stream, so requesting it for the release
			// stream should report NotFound rather than creating an external issue for an unrelated stream.
			CreateTestIssueExternalIssueRequest request = new CreateTestIssueExternalIssueRequest()
			{
				TestIssueId = issueId,
				StreamId = _releaseStreamId.ToString(),
				Summary = "A summary",
				ProjectId = "PROJ",
				ComponentId = "COMP",
				IssueTypeId = "Bug"
			};

			ActionResult<CreateExternalIssueResponse> result = await controller.CreateTestIssueExternalIssueAsync(request, CancellationToken.None);

			Assert.IsInstanceOfType(result.Result, typeof(NotFoundObjectResult));
			Assert.AreEqual("Test issue not found", ((NotFoundObjectResult)result.Result!).Value);
			externalIssueServiceMock.Verify(x => x.GetProjectsAsync(It.IsAny<StreamConfig>(), It.IsAny<CancellationToken>()), Times.Once());
			externalIssueServiceMock.VerifyNoOtherCalls();
		}

		[TestMethod]
		public async Task CreateTestIssueExternalIssuePersistsKeyAsync()
		{
			(string issueId, string testId) = await CreateLinkedTestIssueInMainStreamAsync();

			Mock<IExternalIssueService> externalIssueServiceMock = new Mock<IExternalIssueService>(MockBehavior.Strict);
			SetupAllowedExternalProject(externalIssueServiceMock);
			externalIssueServiceMock
				.Setup(x => x.CreateIssueAsync(
					It.IsAny<IUser>(),
					It.IsAny<string?>(),
					It.IsAny<string>(),
					It.IsAny<string>(),
					It.IsAny<string>(),
					It.IsAny<string>(),
					It.IsAny<string?>(),
					It.IsAny<string?>(),
					It.IsAny<string?>(),
					It.IsAny<CancellationToken>()))
				.ReturnsAsync(("JIRA-123", "https://jira.example.com/browse/JIRA-123"));

			TestDataController controller = await CreateTestDataControllerAsync(externalIssueServiceMock.Object);

			CreateTestIssueExternalIssueRequest request = new CreateTestIssueExternalIssueRequest()
			{
				TestIssueId = issueId,
				StreamId = _mainStreamId.ToString(),
				Summary = "A jira summary",
				ProjectId = "PROJ",
				ComponentId = "COMP",
				IssueTypeId = "Bug"
			};

			ActionResult<CreateExternalIssueResponse> result = await controller.CreateTestIssueExternalIssueAsync(request, CancellationToken.None);

			Assert.IsNotNull(result.Value);
			Assert.AreEqual("JIRA-123", result.Value.Key);
			Assert.AreEqual("https://jira.example.com/browse/JIRA-123", result.Value.Link);

			externalIssueServiceMock.Verify(x => x.CreateIssueAsync(
				It.IsAny<IUser>(), It.IsAny<string?>(), It.IsAny<string>(), It.IsAny<string>(), It.IsAny<string>(), It.IsAny<string>(),
				It.IsAny<string?>(), It.IsAny<string?>(), It.IsAny<string?>(), It.IsAny<CancellationToken>()), Times.Once());

			// The created key must be persisted onto the test issue, not just returned to the caller.
			ActionResult<List<GetTestIssuesResponse>> issueResult = await TestDataController.GetTestIssuesAsync(DateTime.UtcNow.AddDays(-1), [testId]);
			Assert.IsNotNull(issueResult.Value);
			GetTestIssuesResponse issue = issueResult.Value.Single(i => i.Id == issueId);
			Assert.AreEqual("JIRA-123", issue.ExternalIssueKey);
		}

		[TestMethod]
		public async Task CreateTestIssueExternalIssueAlreadyLinkedAsync()
		{
			(string issueId, string _) = await CreateLinkedTestIssueInMainStreamAsync();

			Mock<IExternalIssueService> externalIssueServiceMock = new Mock<IExternalIssueService>(MockBehavior.Strict);
			SetupAllowedExternalProject(externalIssueServiceMock);
			externalIssueServiceMock
				.Setup(x => x.CreateIssueAsync(
					It.IsAny<IUser>(),
					It.IsAny<string?>(),
					It.IsAny<string>(),
					It.IsAny<string>(),
					It.IsAny<string>(),
					It.IsAny<string>(),
					It.IsAny<string?>(),
					It.IsAny<string?>(),
					It.IsAny<string?>(),
					It.IsAny<CancellationToken>()))
				.ReturnsAsync(("JIRA-123", "https://jira.example.com/browse/JIRA-123"));

			TestDataController controller = await CreateTestDataControllerAsync(externalIssueServiceMock.Object);

			CreateTestIssueExternalIssueRequest request = new CreateTestIssueExternalIssueRequest()
			{
				TestIssueId = issueId,
				StreamId = _mainStreamId.ToString(),
				Summary = "A summary",
				ProjectId = "PROJ",
				ComponentId = "COMP",
				IssueTypeId = "Bug"
			};

			ActionResult<CreateExternalIssueResponse> firstResult = await controller.CreateTestIssueExternalIssueAsync(request, CancellationToken.None);
			Assert.IsNotNull(firstResult.Value);

			// A second create attempt against an issue that's already linked must not silently overwrite the
			// existing key (which would orphan the first Jira ticket and create an untracked duplicate).
			ActionResult<CreateExternalIssueResponse> secondResult = await controller.CreateTestIssueExternalIssueAsync(request, CancellationToken.None);

			Assert.IsInstanceOfType(secondResult.Result, typeof(ConflictObjectResult));
			externalIssueServiceMock.Verify(x => x.CreateIssueAsync(
				It.IsAny<IUser>(), It.IsAny<string?>(), It.IsAny<string>(), It.IsAny<string>(), It.IsAny<string>(), It.IsAny<string>(),
				It.IsAny<string?>(), It.IsAny<string?>(), It.IsAny<string?>(), It.IsAny<CancellationToken>()), Times.Once());
		}

		[TestMethod]
		public async Task CreateTestIssueExternalIssueDisallowedProjectAsync()
		{
			(string issueId, string _) = await CreateLinkedTestIssueInMainStreamAsync();

			Mock<IExternalIssueService> externalIssueServiceMock = new Mock<IExternalIssueService>(MockBehavior.Strict);
			SetupAllowedExternalProject(externalIssueServiceMock);
			TestDataController controller = await CreateTestDataControllerAsync(externalIssueServiceMock.Object);

			// ViewStream only authorizes reading the stream, not which Jira project/component/issue type a ticket
			// may be filed against - a projectId outside the stream's configured allowlist must be rejected before
			// ever reaching the external issue tracker, regardless of stream ACLs.
			CreateTestIssueExternalIssueRequest request = new CreateTestIssueExternalIssueRequest()
			{
				TestIssueId = issueId,
				StreamId = _mainStreamId.ToString(),
				Summary = "A summary",
				ProjectId = "SOME-OTHER-PROJECT",
				ComponentId = "COMP",
				IssueTypeId = "Bug"
			};

			ActionResult<CreateExternalIssueResponse> result = await controller.CreateTestIssueExternalIssueAsync(request, CancellationToken.None);

			Assert.IsInstanceOfType(result.Result, typeof(BadRequestObjectResult));
			externalIssueServiceMock.Verify(x => x.GetProjectsAsync(It.IsAny<StreamConfig>(), It.IsAny<CancellationToken>()), Times.Once());
			externalIssueServiceMock.VerifyNoOtherCalls();
		}

		[TestMethod]
		public async Task CreateTestIssueExternalIssueDisallowedComponentAsync()
		{
			(string issueId, string _) = await CreateLinkedTestIssueInMainStreamAsync();

			Mock<IExternalIssueService> externalIssueServiceMock = new Mock<IExternalIssueService>(MockBehavior.Strict);
			SetupAllowedExternalProject(externalIssueServiceMock);
			TestDataController controller = await CreateTestDataControllerAsync(externalIssueServiceMock.Object);

			// The project is allowed for this stream, but the requested component isn't one of that project's
			// configured components - must be rejected the same way as an unknown project.
			CreateTestIssueExternalIssueRequest request = new CreateTestIssueExternalIssueRequest()
			{
				TestIssueId = issueId,
				StreamId = _mainStreamId.ToString(),
				Summary = "A summary",
				ProjectId = "PROJ",
				ComponentId = "SOME-OTHER-COMPONENT",
				IssueTypeId = "Bug"
			};

			ActionResult<CreateExternalIssueResponse> result = await controller.CreateTestIssueExternalIssueAsync(request, CancellationToken.None);

			Assert.IsInstanceOfType(result.Result, typeof(BadRequestObjectResult));
			externalIssueServiceMock.Verify(x => x.GetProjectsAsync(It.IsAny<StreamConfig>(), It.IsAny<CancellationToken>()), Times.Once());
			externalIssueServiceMock.VerifyNoOtherCalls();
		}

		private readonly string[] _simpleTestDataLines =
		{
			@"{",
			@"  ""Items"": [",
			@"    {",
			@"      ""Key"": ""Simple Report::UE.BootTest EngineTest Editor Win64"",",
			@"      ""Data"": {",
			@"  	  ""Version"" : 1,",
			@"        ""Type"": ""Simple Report"",",
			@"        ""TestName"": ""EditorBootTest"",",
			@"        ""Description"": ""Win64 Development EditorGame"",",
			@"        ""ReportCreatedOn"": ""10/31/2022 11:44:56 AM"",",
			@"        ""TotalDurationSeconds"": 35.33694,",
			@"        ""HasSucceeded"": true,",
			@"        ""Status"": ""Passed"",",
			@"        ""URLLink"": """",",
			@"        ""BuildChangeList"": 22815797,",
			@"        ""MainRole"": {",
			@"          ""Type"": ""Editor"",",
			@"          ""Platform"": ""Win64"",",
			@"          ""Configuration"": ""Development""",
			@"        },",
			@"        ""Roles"": [",
			@"          {",
			@"            ""Type"": ""Editor"",",
			@"            ""Platform"": ""Win64"",",
			@"            ""Configuration"": ""Development""",
			@"          }",
			@"        ],",
			@"        ""TestResult"": ""Passed"",",
			@"        ""Logs"": [],",
			@"        ""Errors"": [],",
			@"        ""Warnings"": [],",
			@"        ""Metadata"": {",
			@"          ""Platform"": ""Win64"",",
			@"          ""BuildTarget"": ""Editor"",",
			@"          ""Configuration"": ""Development"",",
			@"          ""Project"": ""EngineTest""",
			@"        }",
			@"      }",
			@"    }",
			@"  ],",
			@"}"
		};

		private readonly string[] _simpleTestDataLines2 =
		{
			@"{",
			@"  ""Items"": [",
			@"    {",
			@"      ""Key"": ""Simple Report::UE.BootTest EngineTest Editor Win64"",",
			@"      ""Data"": {",
			@"  	  ""Version"" : 1,",
			@"        ""Type"": ""Simple Report"",",
			@"        ""TestName"": ""EditorBootTest"",",
			@"        ""Description"": ""Win64 Development EditorGame"",",
			@"        ""ReportCreatedOn"": ""10/31/2022 11:44:56 AM"",",
			@"        ""TotalDurationSeconds"": 35.33694,",
			@"        ""HasSucceeded"": true,",
			@"        ""Status"": ""Passed"",",
			@"        ""URLLink"": """",",
			@"        ""BuildChangeList"": 22815797,",
			@"        ""MainRole"": {",
			@"          ""Type"": ""Client"",",
			@"          ""Platform"": ""Android"",",
			@"          ""Configuration"": ""Development""",
			@"        },",
			@"        ""Roles"": [",
			@"          {",
			@"            ""Type"": ""Client"",",
			@"            ""Platform"": ""Android"",",
			@"            ""Configuration"": ""Development""",
			@"          }",
			@"        ],",
			@"        ""TestResult"": ""Passed"",",
			@"        ""Logs"": [],",
			@"        ""Errors"": [],",
			@"        ""Warnings"": [],",
			@"        ""Metadata"": {",
			@"          ""Platform"": ""Android"",",
			@"          ""BuildTarget"": ""Client"",",
			@"          ""Configuration"": ""Development"",",
			@"          ""Project"": ""EngineTest""",
			@"        }",
			@"      }",
			@"    }",
			@"  ],",
			@"}"
		};

		private readonly string[] _testSessionDataLines =
		{
			@"{",
			@"    ""Items"": [	",
			@"        {",
			@"            ""Key"": ""Automated Test Session"",",
			@"            ""Data"": {",
			@"  	          ""Version"" : 1,",
			@"                ""Type"": ""Automated Test Session"",",
			@"                ""Name"": ""UE.Automation(Group:UI) EngineTest"",",
			@"                ""PreFlightChange"": """",",
			@"                ""TestSessionInfo"": {",
			@"                    ""DateTime"": ""2022.10.31-01.35.07"",",
			@"                    ""TimeElapseSec"": 17.63286,",
			@"                    ""Tests"": {",
			@"                        ""cbdb55ea"": {",
			@"                            ""Name"": ""Project.Functional Tests.Tests.UI.Clipping.WidgetClipping.Simple UI"",",
			@"                            ""TestUID"": ""cbdb55ea"",",
			@"                            ""Suite"": ""UI"",",
			@"                            ""State"": ""Skipped"",",
			@"                            ""DeviceAppInstanceName"": [",
			@"                                ""3da3633f-c82a-5c25-9a60-1e852705b65e-C0218E40D9AC4B4FBD07326E10179042""",
			@"                            ],",
			@"                            ""ErrorCount"": 0,",
			@"                            ""WarningCount"": 0,",
			@"                            ""ErrorHashAggregate"": """",",
			@"                            ""DateTime"": ""2022.10.31-01.34.41"",",
			@"                            ""TimeElapseSec"": 0",
			@"                        },",
			@"                        ""eafa1362"": {",
			@"                            ""Name"": ""Project.Functional Tests.Tests.UI.Effects.UI_Effects.Blur"",",
			@"                            ""TestUID"": ""eafa1362"",",
			@"                            ""Suite"": ""UI"",",
			@"                            ""State"": ""Success"",",
			@"                            ""DeviceAppInstanceName"": [",
			@"                                ""3da3633f-c82a-5c25-9a60-1e852705b65e-C0218E40D9AC4B4FBD07326E10179042""",
			@"                            ],",
			@"                            ""ErrorCount"": 0,",
			@"                            ""WarningCount"": 0,",
			@"                            ""ErrorHashAggregate"": """",",
			@"                            ""DateTime"": ""2022.10.31-01.34.49"",",
			@"                            ""TimeElapseSec"": 10.5334",
			@"                        },",
			@"                        ""1521079c"": {",
			@"                            ""Name"": ""Project.Functional Tests.Tests.UI.Fonts.FontOutlineTestUI.FontOutlineTest"",",
			@"                            ""TestUID"": ""1521079c"",",
			@"                            ""Suite"": ""UI"",",
			@"                            ""State"": ""Success"",",
			@"                            ""DeviceAppInstanceName"": [",
			@"                                ""3da3633f-c82a-5c25-9a60-1e852705b65e-C0218E40D9AC4B4FBD07326E10179042""",
			@"                            ],",
			@"                            ""ErrorCount"": 0,",
			@"                            ""WarningCount"": 0,",
			@"                            ""ErrorHashAggregate"": """",",
			@"                            ""DateTime"": ""2022.10.31-01.35.00"",",
			@"                            ""TimeElapseSec"": 3.53325",
			@"                        },",
			@"                        ""c2638213"": {",
			@"                            ""Name"": ""Project.Functional Tests.Tests.UI.Fonts.FontRenderingTestUI.FontRenderingTest"",",
			@"                            ""TestUID"": ""c2638213"",",
			@"                            ""Suite"": ""UI"",",
			@"                            ""State"": ""Fail"",",
			@"                            ""DeviceAppInstanceName"": [",
			@"                                ""3da3633f-c82a-5c25-9a60-1e852705b65e-C0218E40D9AC4B4FBD07326E10179042""",
			@"                            ],",
			@"                            ""ErrorCount"": 1,",
			@"                            ""WarningCount"": 2,",
			@"                            ""ErrorHashAggregate"": """",",
			@"                            ""DateTime"": ""2022.10.31-01.35.03"",",
			@"                            ""TimeElapseSec"": 3.56621",
			@"                        }",
			@"                    },",
			@"                    ""TestResultsTestDataUID"": ""b420bdde-c030-4add-81d2-3a8404ab3e45""",
			@"                },",
			@"                ""Devices"": [",
			@"                    {",
			@"                        ""Name"": ""RDU-WIN64-12"",",
			@"                        ""AppInstanceName"": ""3da3633f-c82a-5c25-9a60-1e852705b65e-C0218E40D9AC4B4FBD07326E10179042"",",
			@"                        ""AppInstanceLog"": ""UI_Win64_Game/Client/ClientOutput.log"",",
			@"                        ""Metadata"": {",
			@"                            ""platform"": ""Win64"",",
			@"                            ""os_version"": ""14 3"",",
			@"                            ""model"": ""Default"",",
			@"                            ""gpu"": ""Win64 GPU"",",
			@"                            ""cpumodel"": ""Win64 CPU"",",
			@"                            ""ram_in_gb"": ""5"",",
			@"                            ""render_mode"": ""ES3_1"",",
			@"                            ""rhi"": """"",
			@"                        }",
			@"                    }",
			@"                ],",
			@"                ""IndexedErrors"": {},",
			@"                ""Metadata"": {",
			@"                    ""Platform"": ""Win64"",",
			@"                    ""BuildTarget"": ""Client"",",
			@"                    ""Configuration"": ""Development"",",
			@"                    ""Project"": ""EngineTest"",",
			@"                    ""RHI"": ""default""",
			@"                }",
			@"            }",
			@"        },",
			@"        {",
			@"            ""Key"": ""Unreal Automated Tests::UE.TargetAutomation(RunTest=UI) Win64"",",
			@"            ""Data"": {",
			@"                ""Type"": ""Unreal Automated Tests"",",
			@"   		      ""Version"" : 1,",
			@"                ""Devices"": [",
			@"                    {",
			@"                        ""DeviceName"": ""RDU-WIN64-12"",",
			@"                        ""Instance"": ""3da3633f-c82a-5c25-9a60-1e852705b65e-C0218E40D9AC4B4FBD07326E10179042"",",
			@"                        ""Platform"": ""Win64"",",
			@"                        ""OSVersion"": ""14 3"",",
			@"                        ""Model"": ""Default"",",
			@"                        ""GPU"": ""Win64 GPU"",",
			@"                        ""CPUModel"": ""Win64 CPU"",",
			@"                        ""RAMInGB"": 5,",
			@"                        ""RenderMode"": ""ES3_1"",",
			@"                        ""RHI"": """"",
			@"                    }",
			@"                ],",
			@"                ""ReportCreatedOn"": ""2022.10.31-01.35.07"",",
			@"                ""ReportURL"": """",",
			@"                ""SucceededCount"": 3,",
			@"                ""SucceededWithWarningsCount"": 0,",
			@"                ""FailedCount"": 0,",
			@"                ""NotRunCount"": 0,",
			@"                ""InProcessCount"": 0,",
			@"                ""TotalDurationSeconds"": 17.63286,",
			@"                ""Tests"": [",
			@"                    {",
			@"                        ""TestDisplayName"": ""Simple UI"",",
			@"                        ""FullTestPath"": ""Project.Functional Tests.Tests.UI.Clipping.WidgetClipping.Simple UI"",",
			@"                        ""State"": ""Skipped"",",
			@"                        ""DeviceInstance"": ""3da3633f-c82a-5c25-9a60-1e852705b65e-C0218E40D9AC4B4FBD07326E10179042"",",
			@"                        ""Errors"": 0,",
			@"                        ""Warnings"": 0,",
			@"                        ""ArtifactName"": ""33ec1c33-71b7-41a1-84ba-d5ee2f42af8c.json""",
			@"                    },",
			@"                    {",
			@"                        ""TestDisplayName"": ""Blur"",",
			@"                        ""FullTestPath"": ""Project.Functional Tests.Tests.UI.Effects.UI_Effects.Blur"",",
			@"                        ""State"": ""Success"",",
			@"                        ""DeviceInstance"": ""3da3633f-c82a-5c25-9a60-1e852705b65e-C0218E40D9AC4B4FBD07326E10179042"",",
			@"                        ""Errors"": 0,",
			@"                        ""Warnings"": 0,",
			@"                        ""ArtifactName"": ""450130ac-18cb-4bee-b529-c1d8ae943a61.json""",
			@"                    },",
			@"                    {",
			@"                        ""TestDisplayName"": ""FontOutlineTest"",",
			@"                        ""FullTestPath"": ""Project.Functional Tests.Tests.UI.Fonts.FontOutlineTestUI.FontOutlineTest"",",
			@"                        ""State"": ""Success"",",
			@"                        ""DeviceInstance"": ""3da3633f-c82a-5c25-9a60-1e852705b65e-C0218E40D9AC4B4FBD07326E10179042"",",
			@"                        ""Errors"": 0,",
			@"                        ""Warnings"": 0,",
			@"                        ""ArtifactName"": ""12752762-6332-462f-8ef3-254c7502b57a.json""",
			@"                    },",
			@"                    {",
			@"                        ""TestDisplayName"": ""FontRenderingTest"",",
			@"                        ""FullTestPath"": ""Project.Functional Tests.Tests.UI.Fonts.FontRenderingTestUI.FontRenderingTest"",",
			@"                        ""State"": ""Success"",",
			@"                        ""DeviceInstance"": ""3da3633f-c82a-5c25-9a60-1e852705b65e-C0218E40D9AC4B4FBD07326E10179042"",",
			@"                        ""Errors"": 0,",
			@"                        ""Warnings"": 0,",
			@"                        ""ArtifactName"": ""711a5bd9-26dd-470b-a3c6-98f04a522e98.json""",
			@"                    }",
			@"                ],",
			@"                ""Metadata"": {",
			@"                    ""Platform"": ""Win64"",",
			@"                    ""BuildTarget"": ""Client"",",
			@"                    ""Configuration"": ""Development"",",
			@"                    ""Project"": ""EngineTest""",
			@"                }",
			@"            }",
			@"        },",
			@"        {",
			@"            ""Key"": ""Automated Test Session Result Details::b420bdde-c030-4add-81d2-3a8404ab3e45"",",
			@"            ""Data"": {",
			@"                ""cbdb55ea"": {",
			@"                    ""Events"": [",
			@"                        {",
			@"                            ""Message"": ""Skipping test because of exclude list: Sporadic failure with animated UI elements. Jira UE-113396"",",
			@"                            ""Context"": """",",
			@"                            ""Type"": ""Info"",",
			@"                            ""Tag"": ""entry"",",
			@"                            ""Hash"": """",",
			@"                            ""DateTime"": ""0001.01.01-00.00.00"",",
			@"                            ""Artifacts"": []",
			@"                        }",
			@"                    ]",
			@"                },",
			@"                ""eafa1362"": {",
			@"                    ""Events"": [",
			@"                        {",
			@"                            ""Message"": ""LogGauntlet: GauntletHeartbeat: Idle "",",
			@"                            ""Context"": """",",
			@"                            ""Type"": ""Info"",",
			@"                            ""Tag"": ""entry"",",
			@"                            ""Hash"": """",",
			@"                            ""DateTime"": ""0001.01.01-00.00.00"",",
			@"                            ""Artifacts"": []",
			@"                        },",
			@"                        {",
			@"                            ""Message"": ""Screenshot 'Blur' was similar!  Global Difference = 0.000303, Max Local Difference = 0.005257"",",
			@"                            ""Context"": ""UI_Effects/Blur"",",
			@"                            ""Type"": ""Info"",",
			@"                            ""Tag"": ""image comparison"",",
			@"                            ""Hash"": """",",
			@"                            ""DateTime"": ""0001.01.01-00.00.00"",",
			@"                            ""Artifacts"": [",
			@"                                {",
			@"                                    ""Tag"": ""unapproved"",",
			@"                                    ""ReferencePath"": ""imageCompare/UI_Effects/Blur/Win64/ES3_1/Incoming.png""",
			@"                                }",
			@"                            ]",
			@"                        }",
			@"                    ]",
			@"                },",
			@"                ""1521079c"": {",
			@"                    ""Events"": [",
			@"                        {",
			@"                            ""Message"": ""Screenshot 'FontOutlineTest' was similar!  Global Difference = 0.000083, Max Local Difference = 0.003520"",",
			@"                            ""Context"": ""FontOutlineTestUI/FontOutlineTest"",",
			@"                            ""Type"": ""Info"",",
			@"                            ""Tag"": ""image comparison"",",
			@"                            ""Hash"": """",",
			@"                            ""DateTime"": ""0001.01.01-00.00.00"",",
			@"                            ""Artifacts"": [",
			@"                                {",
			@"                                    ""Tag"": ""unapproved"",",
			@"                                    ""ReferencePath"": ""imageCompare/FontOutlineTestUI/FontOutlineTest/Win64/ES3_1/Incoming.png""",
			@"                                }",
			@"                            ]",
			@"                        }",
			@"                    ]",
			@"                },",
			@"                ""c2638213"": {",
			@"                    ""Events"": [",
			@"                        {",
			@"                            ""Message"": ""Screenshot 'FontRenderingTest' was similar!  Global Difference = 0.000000, Max Local Difference = 0.000000"",",
			@"                            ""Context"": ""FontRenderingTestUI/FontRenderingTest"",",
			@"                            ""Type"": ""Info"",",
			@"                            ""Tag"": ""image comparison"",",
			@"                            ""Hash"": """",",
			@"                            ""DateTime"": ""0001.01.01-00.00.00"",",
			@"                            ""Artifacts"": [",
			@"                                {",
			@"                                    ""Tag"": ""unapproved"",",
			@"                                    ""ReferencePath"": ""imageCompare/FontRenderingTestUI/FontRenderingTest/Win64/ES3_1/Incoming.png""",
			@"                                }",
			@"                            ]",
			@"                        }",
			@"                    ]",
			@"                }",
			@"            }",
			@"        }",
			@"    ]",
			@"}"
		};

		private readonly string[] _sessionTestDataV2Lines =
		{
			@"{",
			@"  ""items"": [",
			@"        {",
			@"            ""key"": ""UE.Automation(Group:Editor) EngineTest"",",
			@"            ""data"": {",
			@"   		      ""version"" : 2,",
			@"                ""summary"": {",
			@"                   ""testName"": ""Editor"",",
			@"        		     ""dateTime"": ""2025-03-03T18:14:04"",",
			@"		             ""timeElapseSec"": 207.02324,",
			@"        		     ""phasesTotalCount"": 1075,",
			@"		             ""phasesSucceededCount"": 1074,",
			@"        		     ""phasesUndefinedCount"": 0,",
			@"		             ""phasesFailedCount"": 1",
			@"        		  },",
			@"                ""phases"": [",
			@"                    {",
			@"                        ""key"": ""874a6711"",",
			@"                        ""name"": ""EditConditionParser.EvaluateBitFlags"",",
			@"                        ""dateTime"": ""2025-03-03T18:07:55"",",
			@"                        ""timeElapseSec"": 0.0879574,",
			@"                        ""outcome"": ""Success"",",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ]",
			@"                    },",
			@"                    {",
			@"                        ""key"": ""03f772e3"",",
			@"                        ""name"": ""EditConditionParser.EvaluateBool"",",
			@"                        ""dateTime"": ""2025-03-03T18:08:08"",",
			@"                        ""timeElapseSec"": 0.008163903,",
			@"                        ""outcome"": ""Success"",",
			@"                        ""tags"": [""Group""],",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ]",
			@"                   },",
			@"                   {",
			@"                        ""key"": ""62d99b42"",",
			@"                        ""name"": ""Editor.Failing.Test"",",
			@"                        ""dateTime"": ""2025-03-03T18:08:14"",",
			@"                        ""timeElapseSec"": 0.1961886,",
			@"                        ""outcome"": ""Failed"",",
			@"                        ""errorFingerprint"": ""a6efc189"",",
			@"                        ""tags"": [""Engine""],",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ],",
			@"                        ""eventStreamPath"": ""Engine/Programs/AutomationTool/Saved/Logs/UE.EditorAutomation(RunTest=Group_Editor)_(Win64_Development_Editor)/EventStreams/62d99b42.json""",
			@"                   }",
			@"                ]",
			@"                ""tags"": [""Group"", ""Engine""]",
			@"                ""metadata"": {",
			@"                    ""Platform"": ""Win64"",",
 			@"                    ""BuildTarget"": ""Editor"",",
			@"                    ""Configuration"": ""Development"",",
 			@"                    ""Project"": ""EngineTest"",",
			@"                    ""RHI"": ""default""",
			@"                }",
			@"                ""devices"": {",
			@"                  ""9AF6B8CC484096D351EC56ABDFBB919F"": {",
			@"                    ""name"": ""M-SIHLOYQHDOUKO"",",
			@"                    ""appInstanceLogPath"": ""Engine/Programs/AutomationTool/Saved/Logs/UE.EditorAutomation(RunTest=Group_Editor)_(Win64_Development_Editor)/Editor/EditorOutput.log"",",
			@"                    ""metadata"": {",
			@"                      ""platform"": ""WindowsEditor"",",
			@"                      ""os_version"": ""Windows 10 (22H2) [10.0.19045.5487] "",",
			@"                      ""model"": ""Default"",",
			@"                      ""gpu"": ""Parsec Virtual Display Adapter"",",
			@"                      ""cpumodel"": ""AMD EPYC 7R32"",",
			@"                      ""ram_in_gb"": ""127"",",
			@"                      ""render_mode"": ""D3D12_SM6"",",
			@"                      ""rhi"": ""D3D12 (SM6)""",
			@"                    }",
			@"                  }",
			@"                },",
			@"            }",
			@"        }",
			@"    ]",
			@"}"
		};

		private readonly string[] _sessionTestDataV2Lines2 =
		{
			@"{",
			@"  ""items"": [",
			@"        {",
			@"            ""key"": ""UE.Automation(Group:Editor) EngineTest"",",
			@"            ""data"": {",
			@"   		      ""version"" : 2,",
			@"                ""summary"": {",
			@"                   ""testName"": ""Editor"",",
			@"        		     ""dateTime"": ""2025-03-03T18:14:04"",",
			@"		             ""timeElapseSec"": 207.02324,",
			@"        		     ""phasesTotalCount"": 1075,",
			@"		             ""phasesSucceededCount"": 1074,",
			@"        		     ""phasesUndefinedCount"": 0,",
			@"		             ""phasesFailedCount"": 1",
			@"        		  },",
			@"                ""phases"": [",
			@"                    {",
			@"                        ""key"": ""874a6711"",",
			@"                        ""name"": ""EditConditionParser.EvaluateBitFlags"",",
			@"                        ""dateTime"": ""2025-03-03T18:07:55"",",
			@"                        ""timeElapseSec"": 0.0879574,",
			@"                        ""outcome"": ""Success"",",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ]",
			@"                    },",
			@"                    {",
			@"                        ""key"": ""03f772e3"",",
			@"                        ""name"": ""EditConditionParser.EvaluateBool"",",
			@"                        ""dateTime"": ""2025-03-03T18:08:08"",",
			@"                        ""timeElapseSec"": 0.008163903,",
			@"                        ""outcome"": ""Success"",",
			@"                        ""tags"": [""Parser""],",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ]",
			@"                   },",
			@"                   {",
			@"                        ""key"": ""62d99b42"",",
			@"                        ""name"": ""Editor.Failing.Test"",",
			@"                        ""dateTime"": ""2025-03-03T18:08:14"",",
			@"                        ""timeElapseSec"": 0.1961886,",
			@"                        ""outcome"": ""Failed"",",
			@"                        ""errorFingerprint"": ""a6efc189"",",
			@"                        ""tags"": [""Engine""],",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ],",
			@"                        ""eventStreamPath"": ""Engine/Programs/AutomationTool/Saved/Logs/UE.EditorAutomation(RunTest=Group_Editor)_(Win64_Development_Editor)/EventStreams/62d99b42.json""",
			@"                   }",
			@"                ]",
			@"                ""tags"": [""Parser"", ""Engine""]",
			@"                ""metadata"": {",
			@"                    ""Platform"": ""Mac"",",
 			@"                    ""BuildTarget"": ""Editor"",",
			@"                    ""Configuration"": ""Development"",",
 			@"                    ""Project"": ""EngineTest"",",
			@"                    ""RHI"": ""default""",
			@"                }",
			@"                ""devices"": {",
			@"                  ""9AF6B8CC484096D351EC56ABDFBB919F"": {",
			@"                    ""name"": ""M-SIHLOYQHDOUKO"",",
			@"                    ""appInstanceLogPath"": ""Engine/Programs/AutomationTool/Saved/Logs/UE.EditorAutomation(RunTest=Group_Editor)_(Win64_Development_Editor)/Editor/EditorOutput.log"",",
			@"                    ""metadata"": {",
			@"                      ""platform"": ""WindowsEditor"",",
			@"                      ""os_version"": ""Windows 10 (22H2) [10.0.19045.5487] "",",
			@"                      ""model"": ""Default"",",
			@"                      ""gpu"": ""Parsec Virtual Display Adapter"",",
			@"                      ""cpumodel"": ""AMD EPYC 7R32"",",
			@"                      ""ram_in_gb"": ""127"",",
			@"                      ""render_mode"": ""D3D12_SM6"",",
			@"                      ""rhi"": ""D3D12 (SM6)""",
			@"                    }",
			@"                  }",
			@"                },",
			@"            }",
			@"        }",
			@"    ]",
			@"}"
		};

		private readonly string[] _sessionTestDataV2Lines3 =
		{
			@"{",
			@"  ""items"": [",
			@"        {",
			@"            ""key"": ""UE.Automation(Group:Editor) Lyra"",",
			@"            ""data"": {",
			@"   		      ""version"" : 2,",
			@"                ""summary"": {",
			@"                   ""testName"": ""Editor"",",
			@"        		     ""dateTime"": ""2025-03-03T18:14:04"",",
			@"		             ""timeElapseSec"": 207.02324,",
			@"        		     ""phasesTotalCount"": 1075,",
			@"		             ""phasesSucceededCount"": 1074,",
			@"        		     ""phasesUndefinedCount"": 0,",
			@"		             ""phasesFailedCount"": 1",
			@"        		  },",
			@"                ""phases"": [",
			@"                    {",
			@"                        ""key"": ""874a6711"",",
			@"                        ""name"": ""EditConditionParser.EvaluateBitFlags"",",
			@"                        ""dateTime"": ""2025-03-03T18:07:55"",",
			@"                        ""timeElapseSec"": 0.0879574,",
			@"                        ""outcome"": ""Success"",",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ]",
			@"                    },",
			@"                    {",
			@"                        ""key"": ""03f772e3"",",
			@"                        ""name"": ""EditConditionParser.EvaluateBool"",",
			@"                        ""dateTime"": ""2025-03-03T18:08:08"",",
			@"                        ""timeElapseSec"": 0.008163903,",
			@"                        ""outcome"": ""Success"",",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ]",
			@"                   },",
			@"                   {",
			@"                        ""key"": ""62d99b42"",",
			@"                        ""name"": ""Editor.Failing.Test"",",
			@"                        ""dateTime"": ""2025-03-03T18:08:14"",",
			@"                        ""timeElapseSec"": 0.1961886,",
			@"                        ""outcome"": ""Failed"",",
			@"                        ""errorFingerprint"": ""a6efc189"",",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ],",
			@"                        ""eventStreamPath"": ""Engine/Programs/AutomationTool/Saved/Logs/UE.EditorAutomation(RunTest=Group_Editor)_(Win64_Development_Editor)/EventStreams/62d99b42.json""",
			@"                   }",
			@"                ]",
			@"                ""metadata"": {",
			@"                    ""Platform"": ""Win64"",",
 			@"                    ""BuildTarget"": ""Editor"",",
			@"                    ""Configuration"": ""Development"",",
 			@"                    ""Project"": ""Lyra"",",
			@"                    ""RHI"": ""default""",
			@"                }",
			@"                ""devices"": {",
			@"                  ""9AF6B8CC484096D351EC56ABDFBB919F"": {",
			@"                    ""name"": ""M-SIHLOYQHDOUKO"",",
			@"                    ""appInstanceLogPath"": ""Engine/Programs/AutomationTool/Saved/Logs/UE.EditorAutomation(RunTest=Group_Editor)_(Win64_Development_Editor)/Editor/EditorOutput.log"",",
			@"                    ""metadata"": {",
			@"                      ""platform"": ""WindowsEditor"",",
			@"                      ""os_version"": ""Windows 10 (22H2) [10.0.19045.5487] "",",
			@"                      ""model"": ""Default"",",
			@"                      ""gpu"": ""Parsec Virtual Display Adapter"",",
			@"                      ""cpumodel"": ""AMD EPYC 7R32"",",
			@"                      ""ram_in_gb"": ""127"",",
			@"                      ""render_mode"": ""D3D12_SM6"",",
			@"                      ""rhi"": ""D3D12 (SM6)""",
			@"                    }",
			@"                  }",
			@"                },",
			@"            }",
			@"        }",
			@"    ]",
			@"}"
		};

		private readonly string[] _sessionTestDataV2Lines4 =
		{
			@"{",
			@"  ""items"": [",
			@"        {",
			@"            ""key"": ""UE.Automation(Group:Editor) Lyra"",",
			@"            ""data"": {",
			@"   		      ""version"" : 2,",
			@"                ""summary"": {",
			@"                   ""testName"": ""Editor"",",
			@"        		     ""dateTime"": ""2025-03-03T18:14:04"",",
			@"		             ""timeElapseSec"": 207.02324,",
			@"                   ""commandline"": ""run ue.automation -group=editor -project=Lyra"",",
			@"        		     ""phasesTotalCount"": 3,",
			@"		             ""phasesSucceededCount"": 2,",
			@"        		     ""phasesUndefinedCount"": 0,",
			@"		             ""phasesFailedCount"": 1",
			@"        		  },",
			@"                ""phases"": [",
			@"                    {",
			@"                        ""key"": ""874a6711"",",
			@"                        ""name"": ""EditConditionParser.EvaluateBitFlags"",",
			@"                        ""dateTime"": ""2025-03-03T18:07:55"",",
			@"                        ""timeElapseSec"": 0.0879574,",
			@"                        ""outcome"": ""Success"",",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ]",
			@"                    },",
			@"                    {",
			@"                        ""key"": ""03f772e3"",",
			@"                        ""name"": ""EditConditionParser.EvaluateBool"",",
			@"                        ""dateTime"": ""2025-03-03T18:08:08"",",
			@"                        ""timeElapseSec"": 0.008163903,",
			@"                        ""outcome"": ""Success"",",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ]",
			@"                   },",
			@"                   {",
			@"                        ""key"": ""62d99b42"",",
			@"                        ""name"": ""Editor.Failing.Test"",",
			@"                        ""dateTime"": ""2025-03-03T18:08:14"",",
			@"                        ""timeElapseSec"": 0.1961886,",
			@"                        ""outcome"": ""Failed"",",
			@"                        ""errorFingerprint"": ""a6efc189"",",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ],",
			@"                        ""eventStreamPath"": ""Engine/Programs/AutomationTool/Saved/Logs/UE.EditorAutomation(RunTest=Group_Editor)_(Win64_Development_Editor)/EventStreams/62d99b42.json""",
			@"                   }",
			@"                ]",
			@"                ""description"": {",
			@"                    ""intent"": ""test intent"",",
 			@"                    ""profile"": ""functional"",",
			@"                    ""harness"": ""UE Functional Test"",",
 			@"                    ""team"": ""UE""",
			@"                }",
			@"                ""recipe"": {",
			@"                    ""nodeClass"": ""testClass"",",
 			@"                    ""version"": ""1.0.0"",",
 			@"                    ""timeoutMinutes"": 10,",
			@"                    ""harness"": ""UE Functional Test"",",
 			@"                    ""params"": {",
			@"                      ""group"": ""editor"",",
			@"                      ""project"": ""Lyra""",
			@"                    }",
			@"                }",
			@"                ""metadata"": {",
			@"                    ""Platform"": ""Win64"",",
 			@"                    ""BuildTarget"": ""Editor"",",
			@"                    ""Configuration"": ""Development"",",
 			@"                    ""Project"": ""Lyra"",",
			@"                    ""RHI"": ""default""",
			@"                }",
			@"                ""devices"": {",
			@"                  ""9AF6B8CC484096D351EC56ABDFBB919F"": {",
			@"                    ""name"": ""M-SIHLOYQHDOUKO"",",
			@"                    ""appInstanceLogPath"": ""Engine/Programs/AutomationTool/Saved/Logs/UE.EditorAutomation(RunTest=Group_Editor)_(Win64_Development_Editor)/Editor/EditorOutput.log"",",
			@"                    ""metadata"": {",
			@"                      ""platform"": ""WindowsEditor"",",
			@"                      ""os_version"": ""Windows 10 (22H2) [10.0.19045.5487] "",",
			@"                      ""model"": ""Default"",",
			@"                      ""gpu"": ""Parsec Virtual Display Adapter"",",
			@"                      ""cpumodel"": ""AMD EPYC 7R32"",",
			@"                      ""ram_in_gb"": ""127"",",
			@"                      ""render_mode"": ""D3D12_SM6"",",
			@"                      ""rhi"": ""D3D12 (SM6)""",
			@"                    }",
			@"                  }",
			@"                },",
			@"            }",
			@"        }",
			@"    ]",
			@"}"
		};

		private readonly string[] _sessionTestDataV2Lines5 =
		{
			@"{",
			@"  ""items"": [",
			@"        {",
			@"            ""key"": ""UE.Automation(Group:Editor) Lyra"",",
			@"            ""data"": {",
			@"   		      ""version"" : 2,",
			@"                ""summary"": {",
			@"                   ""testName"": ""Editor"",",
			@"        		     ""dateTime"": ""2025-03-03T18:14:04"",",
			@"		             ""timeElapseSec"": 207.02324,",
			@"                   ""commandline"": ""run ue.automation -group=editor -project=Lyra"",",
			@"        		     ""phasesTotalCount"": 3,",
			@"		             ""phasesSucceededCount"": 0,",
			@"        		     ""phasesUndefinedCount"": 1,",
			@"		             ""phasesFailedCount"": 2",
			@"        		  },",
			@"                ""phases"": [",
			@"                    {",
			@"                        ""key"": ""874a6711"",",
			@"                        ""name"": ""EditConditionParser.EvaluateBitFlags"",",
			@"                        ""dateTime"": ""2025-03-03T18:07:55"",",
			@"                        ""timeElapseSec"": 0.0879574,",
			@"                        ""outcome"": ""Failed"",",
			@"                        ""errorFingerprint"": ""a6efc189"",",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ]",
			@"                    },",
			@"                    {",
			@"                        ""key"": ""03f772e3"",",
			@"                        ""name"": ""EditConditionParser.EvaluateBool"",",
			@"                        ""dateTime"": ""2025-03-03T18:08:08"",",
			@"                        ""timeElapseSec"": 0.008163903,",
			@"                        ""outcome"": ""Failed"",",
			@"                        ""errorFingerprint"": ""a6efc188"",",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ]",
			@"                   },",
			@"                   {",
			@"                        ""key"": ""62d99b42"",",
			@"                        ""name"": ""Editor.Failing.Test"",",
			@"                        ""dateTime"": ""2025-03-03T18:08:14"",",
			@"                        ""timeElapseSec"": 0.1961886,",
			@"                        ""outcome"": ""Failed"",",
			@"                        ""errorFingerprint"": ""a6efc180"",",
			@"                        ""deviceKeys"": [",
			@"                            ""9AF6B8CC484096D351EC56ABDFBB919F""",
			@"                        ],",
			@"                   }",
			@"                ]",
			@"                ""description"": {",
			@"                    ""intent"": ""test intent"",",
 			@"                    ""profile"": ""functional"",",
			@"                    ""harness"": ""UE Functional Test"",",
 			@"                    ""team"": ""UE""",
			@"                }",
			@"                ""recipe"": {",
			@"                    ""nodeClass"": ""testClass"",",
 			@"                    ""version"": ""1.0.0"",",
 			@"                    ""timeoutMinutes"": 10,",
			@"                    ""harness"": ""UE Functional Test"",",
 			@"                    ""params"": {",
			@"                      ""group"": ""editor"",",
			@"                      ""project"": ""Lyra""",
			@"                    }",
			@"                }",
			@"                ""metadata"": {",
			@"                    ""Platform"": ""Win64"",",
 			@"                    ""BuildTarget"": ""Editor"",",
			@"                    ""Configuration"": ""Development"",",
 			@"                    ""Project"": ""Lyra"",",
			@"                    ""RHI"": ""default""",
			@"                }",
			@"                ""devices"": {",
			@"                  ""9AF6B8CC484096D351EC56ABDFBB919F"": {",
			@"                    ""name"": ""M-SIHLOYQHDOUKO"",",
			@"                    ""appInstanceLogPath"": ""Engine/Programs/AutomationTool/Saved/Logs/UE.EditorAutomation(RunTest=Group_Editor)_(Win64_Development_Editor)/Editor/EditorOutput.log"",",
			@"                    ""metadata"": {",
			@"                      ""platform"": ""WindowsEditor"",",
			@"                      ""os_version"": ""Windows 10 (22H2) [10.0.19045.5487] "",",
			@"                      ""model"": ""Default"",",
			@"                      ""gpu"": ""Parsec Virtual Display Adapter"",",
			@"                      ""cpumodel"": ""AMD EPYC 7R32"",",
			@"                      ""ram_in_gb"": ""127"",",
			@"                      ""render_mode"": ""D3D12_SM6"",",
			@"                      ""rhi"": ""D3D12 (SM6)""",
			@"                    }",
			@"                  }",
			@"                },",
			@"            }",
			@"        }",
			@"    ]",
			@"}"
		};
	}
}
