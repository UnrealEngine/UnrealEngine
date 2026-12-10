// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Core;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Issues;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.TestData;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Users;
using HordeServer.Auditing;
using HordeServer.Issues.External;
using HordeServer.RoboMerge;
using HordeServer.Server;
using HordeServer.Streams;
using HordeServer.Users;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using MongoDB.Bson;
using MongoDB.Bson.Serialization;

namespace HordeServer.Jobs.TestData
{
	/// <summary>
	/// Controller for the /api/v1/testdata endpoint
	/// </summary>
	[ApiController]
	[Authorize]
	[Route("[controller]")]
	public class TestDataController : ControllerBase
	{
		/// <summary>
		/// Collection of job documents
		/// </summary>
		private readonly JobService _jobService;

		/// <summary>
		/// Collection of test data documents
		/// </summary>
		private readonly ITestDataCollection _testDataCollection;

		private readonly IUserCollection _userCollection;
		private readonly IMergeGraphService _mergeGraphService;
		private readonly ILogger<TestDataController> _logger;

		readonly TestDataService _testDataService;

		readonly IOptionsSnapshot<BuildConfig> _buildConfig;

		private readonly IExternalIssueService _externalIssueService;

		/// <summary>
		/// Constructor
		/// </summary>
		public TestDataController(TestDataService testDataService, JobService jobService, ITestDataCollection testDataCollection, ILogger<TestDataController> logger, IMergeGraphService mergeGraphService, IOptionsSnapshot<BuildConfig> buildConfig, IUserCollection userCollection, IExternalIssueService externalIssueService)
		{
			_jobService = jobService;
			_testDataCollection = testDataCollection;
			_testDataService = testDataService;
			_buildConfig = buildConfig;
			_userCollection = userCollection;
			_mergeGraphService = mergeGraphService;
			_logger = logger;
			_externalIssueService = externalIssueService;
		}

		/// <summary>
		/// Get metadata 
		/// </summary>
		/// <param name="projects"></param>
		/// <param name="platforms"></param>
		/// <param name="targets"></param>
		/// <param name="configurations"></param>
		/// <returns></returns>
		[HttpGet]
		[Route("/api/v2/testdata/metadata")]
		[ProducesResponseType(typeof(List<GetTestMetaResponse>), 200)]
		public async Task<ActionResult<List<GetTestMetaResponse>>> GetTestMetaAsync(
			[FromQuery(Name = "project")] string[]? projects = null,
			[FromQuery(Name = "platform")] string[]? platforms = null,
			[FromQuery(Name = "target")] string[]? targets = null,
			[FromQuery(Name = "configuration")] string[]? configurations = null)
		{
			IReadOnlyList<ITestMeta> metaData = await _testDataService.FindTestMetaAsync(projects, platforms, configurations, targets);
			return metaData.ConvertAll(m => new GetTestMetaResponse
			{
				Id = m.Id.ToString(),
				Platforms = m.Platforms.Select(p => p).ToList(),
				Configurations = m.Configurations.Select(p => p).ToList(),
				BuildTargets = m.BuildTargets.Select(p => p).ToList(),
				ProjectName = m.ProjectName,
				RHI = m.RHI,
				Variation = m.Variation

			});
		}

		/// <summary>
		/// Get test details from provided refs
		/// </summary>
		/// <param name="ids"></param>
		/// <returns></returns>
		[HttpGet]
		[Route("/api/v2/testdata/details")]
		[ProducesResponseType(typeof(List<GetTestDataDetailsResponse>), 200)]
		public async Task<ActionResult<List<GetTestDataDetailsResponse>>> GetTestDetailsAsync([FromQuery(Name = "id")] string[] ids)
		{
			TestRefId[] idValues = Array.ConvertAll(ids, x => TestRefId.Parse(x));
			IReadOnlyList<ITestDataDetails> details = await _testDataService.FindTestDetailsAsync(idValues);
			return details.Select(d => new GetTestDataDetailsResponse
			{
				Id = d.Id.ToString(),
				TestDataIds = d.TestDataIds.Select(x => x.ToString()).ToList(),
				SuiteTests = d.SuiteTests?.Select(x => new GetSuiteTestDataResponse
				{
					TestId = x.TestId.ToString(),
					Outcome = x.Outcome,
					Duration = x.Duration,
					UID = x.UID,
					WarningCount = x.WarningCount,
					ErrorCount = x.ErrorCount
				}).ToList()
			}).ToList();
		}

		/// <summary>
		/// Get test details from provided refs
		/// </summary>
		/// <param name="request"></param>
		/// <returns></returns>
		[HttpPost]
		[Route("/api/v2/testdata/tests")]
		[ProducesResponseType(typeof(List<GetTestResponse>), 200)]
		public async Task<ActionResult<List<GetTestResponse>>> GetTestsAsync([FromBody] GetTestsRequest request)
		{
			HashSet<string> testIds = new HashSet<string>(request.TestIds);

			IReadOnlyList<ITest> testValues = await _testDataService.FindTestsAsync(testIds.Select(x => TestId.Parse(x)).ToArray());

			return testValues.Select(x => new GetTestResponse
			{
				Id = x.Id.ToString(),
				Name = x.Name,
				DisplayName = x.DisplayName,
				SuiteName = x.SuiteName?.ToString(),
				Metadata = x.Metadata.Select(m => m.ToString()).ToList(),
			}).ToList();
		}

		/// <summary>
		/// Get stream test data for the provided ids
		/// </summary>
		/// <param name="streamIds"></param>
		/// <returns></returns>
		[HttpGet]
		[Route("/api/v2/testdata/streams")]
		[ProducesResponseType(typeof(List<GetTestStreamResponse>), 200)]
		public async Task<ActionResult<List<GetTestStreamResponse>>> GetTestStreamsAsync([FromQuery(Name = "Id")] string[] streamIds)
		{
			StreamId[] streamIdValues = Array.ConvertAll(streamIds, x => new StreamId(x));

			List<StreamId> queryStreams = new List<StreamId>();
			List<GetTestStreamResponse> responses = new List<GetTestStreamResponse>();

			// authorize streams
			foreach (StreamId streamId in streamIdValues)
			{
				if (_buildConfig.Value.TryGetStream(streamId, out StreamConfig? streamConfig) && streamConfig.Authorize(JobAclAction.ViewJob, User))
				{
					queryStreams.Add(streamId);
				}
			}

			if (queryStreams.Count == 0)
			{
				return responses;
			}

			HashSet<TestId> testIds = new HashSet<TestId>();
			HashSet<TestMetaId> metaIds = new HashSet<TestMetaId>();

			IReadOnlyList<ITestStream> streams = await _testDataService.FindTestStreamsAsync(queryStreams.ToArray());

			// flatten requested streams to single service queries		
			HashSet<TestSuiteId> suiteIds = new HashSet<TestSuiteId>();
			for (int i = 0; i < streams.Count; i++)
			{
				foreach (TestId testId in streams[i].Tests)
				{
					testIds.Add(testId);
				}

				foreach (TestSuiteId suiteId in streams[i].TestSuites)
				{
					suiteIds.Add(suiteId);
				}
			}

			IReadOnlyList<ITestSuite> suites = new List<ITestSuite>();
			if (suiteIds.Count > 0)
			{
				suites = await _testDataService.FindTestSuitesAsync(suiteIds.ToArray());
			}

			IReadOnlyList<ITest> tests = new List<ITest>();
			if (testIds.Count > 0)
			{
				tests = await _testDataService.FindTestsAsync(testIds.ToArray());
			}

			// gather all meta data
			IReadOnlyList<ITestMeta> metaData = new List<ITestMeta>();
			foreach (ITest test in tests)
			{
				foreach (TestMetaId metaId in test.Metadata)
				{
					metaIds.Add(metaId);
				}
			}

			foreach (ITestSuite suite in suites)
			{
				foreach (TestMetaId metaId in suite.Metadata)
				{
					metaIds.Add(metaId);
				}
			}

			if (metaIds.Count > 0)
			{
				metaData = await _testDataService.FindTestMetaAsync(metaIds: metaIds.ToArray());
			}

			// generate individual stream responses
			foreach (ITestStream s in streams)
			{
				List<ITest> streamTests = tests.Where(x => s.Tests.Contains(x.Id)).ToList();

				List<ITestSuite> streamSuites = new List<ITestSuite>();
				foreach (TestSuiteId suiteId in s.TestSuites)
				{
					ITestSuite? suite = suites.FirstOrDefault(x => x.Id == suiteId);
					if (suite != null)
					{
						streamSuites.Add(suite);
					}
				}

				HashSet<TestMetaId> streamMetaIds = new HashSet<TestMetaId>();
				foreach (ITest test in streamTests)
				{
					foreach (TestMetaId id in test.Metadata)
					{
						streamMetaIds.Add(id);
					}
				}

				foreach (ITestSuite suite in streamSuites)
				{
					foreach (TestMetaId id in suite.Metadata)
					{
						streamMetaIds.Add(id);
					}
				}

				List<ITestMeta> streamMetaData = metaData.Where(x => streamMetaIds.Contains(x.Id)).ToList();

				responses.Add(new GetTestStreamResponse
				{
					StreamId = s.StreamId.ToString(),
					Tests = tests.Select(test => new GetTestResponse
					{
						Id = test.Id.ToString(),
						Name = test.Name,
						DisplayName = test.DisplayName,
						SuiteName = test.SuiteName?.ToString(),
						Metadata = test.Metadata.Select(m => m.ToString()).ToList()
					}).ToList(),
					TestSuites = suites.Select(suite => new GetTestSuiteResponse
					{
						Id = suite.Id.ToString(),
						Name = suite.Name,
						Metadata = suite.Metadata.Select(x => x.ToString()).ToList()
					}).ToList(),
					TestMetadata = metaData.Select(meta => new GetTestMetaResponse
					{
						Id = meta.Id.ToString(),
						Platforms = meta.Platforms.Select(p => p).ToList(),
						Configurations = meta.Configurations.Select(p => p).ToList(),
						BuildTargets = meta.BuildTargets.Select(p => p).ToList(),
						ProjectName = meta.ProjectName,
						RHI = meta.RHI,
						Variation = meta.Variation
					}).ToList()
				});
			}

			return responses;
		}

		/// <summary>
		/// Gets test data refs 
		/// </summary>
		/// <param name="streamIds"></param>
		/// <param name="testIds"></param>
		/// <param name="suiteIds"></param>
		/// <param name="metaIds"></param>
		/// <param name="minCreateTime"></param>
		/// <param name="maxCreateTime"></param>
		/// <param name="minChange"></param>
		/// <param name="maxChange"></param>
		/// <returns></returns>
		[HttpGet]
		[Route("/api/v2/testdata/refs")]
		[ProducesResponseType(typeof(List<GetTestDataRefResponse>), 200)]
		public async Task<ActionResult<List<GetTestDataRefResponse>>> GetTestDataRefAsync(
			[FromQuery(Name = "Id")] string[] streamIds,
			[FromQuery(Name = "Mid")] string[] metaIds,
			[FromQuery(Name = "Tid")] string[]? testIds = null,
			[FromQuery(Name = "Sid")] string[]? suiteIds = null,
			[FromQuery] DateTimeOffset? minCreateTime = null,
			[FromQuery] DateTimeOffset? maxCreateTime = null,
			[FromQuery] CommitId? minChange = null,
			[FromQuery] CommitId? maxChange = null)
		{
			StreamId[] streamIdValues = Array.ConvertAll(streamIds, x => new StreamId(x));

			List<StreamId> queryStreams = new List<StreamId>();
			List<GetTestDataRefResponse> responses = new List<GetTestDataRefResponse>();

			// authorize streams
			foreach (StreamId streamId in streamIdValues)
			{
				if (_buildConfig.Value.TryGetStream(streamId, out StreamConfig? streamConfig) && streamConfig.Authorize(JobAclAction.ViewJob, User))
				{
					queryStreams.Add(streamId);
				}
			}

			if (queryStreams.Count == 0)
			{
				return responses;
			}

			IReadOnlyList<ITestDataRef> dataRefs = await _testDataService.FindTestRefsAsync(queryStreams.ToArray(), metaIds.ConvertAll(x => TestMetaId.Parse(x)).ToArray(), testIds, suiteIds, minCreateTime?.UtcDateTime, maxCreateTime?.UtcDateTime, minChange, maxChange);
			foreach (ITestDataRef testData in dataRefs)
			{
				responses.Add(new GetTestDataRefResponse
				{
					Id = testData.Id.ToString(),
					StreamId = testData.StreamId.ToString(),
					JobId = testData.JobId?.ToString(),
					StepId = testData.StepId?.ToString(),
					Duration = testData.Duration,
					BuildCommitId = testData.BuildCommitId,
					MetaId = testData.Metadata.ToString(),
					TestId = testData.TestId?.ToString(),
					Outcome = testData.TestId != null ? testData.Outcome : null,
					SuiteId = testData.SuiteId?.ToString(),
					SuiteSkipCount = testData.SuiteSkipCount,
					SuiteWarningCount = testData.SuiteWarningCount,
					SuiteErrorCount = testData.SuiteErrorCount,
					SuiteSuccessCount = testData.SuiteSuccessCount
				});
			}

			return responses;
		}

		/// <summary>
		/// Creates a new TestData document
		/// </summary>
		/// <returns>The stream document</returns>
		[HttpPost]
		[Route("/api/v1/testdata")]
		public async Task<ActionResult<CreateTestDataResponse>> CreateAsync(CreateTestDataRequest request)
		{
			IJob? job = await _jobService.GetJobAsync(request.JobId);
			if (job == null)
			{
				return NotFound();
			}
			if (!_buildConfig.Value.Authorize(job, JobAclAction.UpdateJob, User))
			{
				return Forbid();
			}

			IJobStep? jobStep;
			if (!job.TryGetStep(request.StepId, out jobStep))
			{
				return NotFound();
			}

			string dataJson = JsonSerializer.Serialize(request.Data);
			BsonDocument dataBson = BsonSerializer.Deserialize<BsonDocument>(dataJson);
			IReadOnlyList<ITestData> testData = await _testDataCollection.AddAsync(job, jobStep, new (string key, BsonDocument value)[] { (request.Key, dataBson) });
			return new CreateTestDataResponse(testData[0].Id.ToString());
		}

		/// <summary>
		/// Searches for test data that matches a set of criteria
		/// </summary>
		/// <param name="streamId">The stream id</param>
		/// <param name="minChange">The minimum changelist number to return (inclusive)</param>
		/// <param name="maxChange">The maximum changelist number to return (inclusive)</param>
		/// <param name="jobId">The job id</param>
		/// <param name="jobStepId">The unique step id</param>
		/// <param name="key">Key identifying the result to return</param>
		/// <param name="index">Offset within the results to return</param>
		/// <param name="count">Number of results to return</param>
		/// <param name="filter">Filter for properties to return</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>The stream document</returns>
		[HttpGet]
		[Route("/api/v1/testdata")]
		[ProducesResponseType(typeof(List<GetTestDataResponse>), 200)]
		public async Task<ActionResult<List<object>>> FindTestDataAsync([FromQuery] string? streamId = null, [FromQuery] CommitId? minChange = null, [FromQuery] CommitId? maxChange = null, JobId? jobId = null, JobStepId? jobStepId = null, string? key = null, int index = 0, int count = 10, PropertyFilter? filter = null, CancellationToken cancellationToken = default)
		{
			StreamId? streamIdValue = null;
			if (streamId != null)
			{
				streamIdValue = new StreamId(streamId);
			}

			List<object> results = new List<object>();

			IReadOnlyList<ITestData> documents = await _testDataCollection.FindAsync(streamIdValue, minChange, maxChange, jobId, jobStepId, key, index, count, cancellationToken);
			foreach (ITestData testData in documents)
			{
				if (await _jobService.AuthorizeAsync(testData.JobId, JobAclAction.ViewJob, User, _buildConfig.Value, cancellationToken))
				{
					results.Add(PropertyFilter.Apply(new GetTestDataResponse
					{
						Id = testData.Id.ToString(),
						StreamId = testData.StreamId.ToString(),
						TemplateRefId = testData.TemplateRefId.ToString(),
						JobId = testData.JobId.ToString(),
						StepId = testData.StepId.ToString(),
						CommitId = testData.CommitId,
						Key = testData.Key,
						Data = BsonSerializer.Deserialize<Dictionary<string, object>>(testData.Data)
					}
				, filter));
				}
			}

			return results;
		}

		/// <summary>
		/// Retrieve information about a specific issue
		/// </summary>
		/// <param name="testDataId">Id of the document to get information about</param>
		/// <param name="filter">Filter for the properties to return</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>List of matching agents</returns>
		[HttpGet]
		[Route("/api/v1/testdata/{testDataId}")]
		[ProducesResponseType(typeof(GetTestDataResponse), 200)]
		public async Task<ActionResult<object>> GetTestDataAsync(string testDataId, [FromQuery] PropertyFilter? filter = null, CancellationToken cancellationToken = default)
		{
			ITestData? testData = await _testDataCollection.GetAsync(ObjectId.Parse(testDataId), cancellationToken);
			if (testData == null)
			{
				return NotFound();
			}
			if (!await _jobService.AuthorizeAsync(testData.JobId, JobAclAction.ViewJob, User, _buildConfig.Value, cancellationToken))
			{
				return Forbid();
			}

			return PropertyFilter.Apply(new GetTestDataResponse
			{
				Id = testData.Id.ToString(),
				StreamId = testData.StreamId.ToString(),
				TemplateRefId = testData.TemplateRefId.ToString(),
				JobId = testData.JobId.ToString(),
				StepId = testData.StepId.ToString(),
				CommitId = testData.CommitId,
				Key = testData.Key,
				Data = BsonSerializer.Deserialize<Dictionary<string, object>>(testData.Data)
			}, filter);
		}

		/// <summary>
		/// Retrieve list of testdata ids run within a job or job step
		/// </summary>
		/// <param name="jobId">job Id from which the test was run in</param>
		/// <param name="stepId">step Id from which the test was run in</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>List of testdata ids</returns>
		[HttpGet]
		[Route("/api/v3/testdata/")]
		[ProducesResponseType(typeof(List<GetJobStepTestDataIDResponse>), 200)]
		public async Task<ActionResult<List<GetJobStepTestDataIDResponse>>> GetJobStepTestDataV2Async([FromQuery] string jobId, [FromQuery] string? stepId = null, CancellationToken cancellationToken = default)
		{
			if (!await _jobService.AuthorizeAsync(JobId.Parse(jobId), JobAclAction.ViewJob, User, _buildConfig.Value, cancellationToken))
			{
				return Forbid();
			}

			IReadOnlyList<ITestData> testData = await _testDataService.GetJobStepTestDataV2Async(JobId.Parse(jobId), stepId != null ? JobStepId.Parse(stepId) : null, cancellationToken);
			IReadOnlyList<ITestNameRef> tests = await _testDataService.FindTestNameRefsV2Async(keys: testData.Select(x => x.Key).ToArray(), cancellationToken: cancellationToken);

			return testData.Select(item => new GetJobStepTestDataIDResponse() {
				TestDataId = item.Id.ToString(),
				TestKey = item.Key,
				TestName = tests.FirstOrDefault(t => t.Key == item.Key)?.Name ?? item.Key,
				TestNameRef = tests.FirstOrDefault(t => t.Key == item.Key)?.Id.ToString() ?? item.Id.ToString(),
			}).ToList();
		}

		/// <summary>
		/// Retrieve information about a specific issue
		/// </summary>
		/// <param name="testDataId">Id of the document to get information about</param>
		/// <param name="filter">Filter for the properties to return</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>the testdata information</returns>
		[HttpGet]
		[Route("/api/v3/testdata/{testDataId}")]
		[ProducesResponseType(typeof(GetTestDataResponse), 200)]
		public async Task<ActionResult<object>> GetTestDataV2Async(string testDataId, [FromQuery] PropertyFilter? filter = null, CancellationToken cancellationToken = default)
		{
			ITestData? testData = await _testDataService.GetTestDataV2Async(ObjectId.Parse(testDataId), cancellationToken);
			if (testData == null)
			{
				return NotFound();
			}
			if (!await _jobService.AuthorizeAsync(testData.JobId, JobAclAction.ViewJob, User, _buildConfig.Value, cancellationToken))
			{
				return Forbid();
			}

			return PropertyFilter.Apply(new GetTestDataResponse
			{
				Id = testData.Id.ToString(),
				StreamId = testData.StreamId.ToString(),
				TemplateRefId = testData.TemplateRefId.ToString(),
				JobId = testData.JobId.ToString(),
				StepId = testData.StepId.ToString(),
				CommitId = testData.CommitId,
				PreflightCommitId = testData.PreflightCommitId,
				Key = testData.Key,
				Data = BsonSerializer.Deserialize<Dictionary<string, object>>(testData.Data)
			}, filter);
		}

		/// <summary>
		/// Get stream test data for the provided ids
		/// </summary>
		/// <param name="request"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPost]
		[Route("/api/v3/testdata/streams")]
		[ProducesResponseType(typeof(List<GetTestSessionStreamResponse>), 200)]
		public async Task<ActionResult<List<GetTestSessionStreamResponse>>> GetTestStreamsV2Async([FromBody] GetStreamTestsRequest request, CancellationToken cancellationToken = default)
		{
			StreamId[] streamIdValues = request.StreamIds.Select(x => new StreamId(x)).ToArray();

			List<StreamId> queryStreams = new List<StreamId>();
			List<GetTestSessionStreamResponse> responses = new List<GetTestSessionStreamResponse>();

			// authorize streams
			foreach (StreamId streamId in streamIdValues)
			{
				if (_buildConfig.Value.TryGetStream(streamId, out StreamConfig? streamConfig) && streamConfig.Authorize(JobAclAction.ViewJob, User))
				{
					queryStreams.Add(streamId);
				}
			}

			if (queryStreams.Count == 0)
			{
				return responses;
			}

			IReadOnlyList<ITestSessionStream> streams = await _testDataService.FindTestSessionStreamsV2Async(queryStreams.ToArray(), cancellationToken);

			// flatten requested streams to single service queries		
			HashSet<TestId> testIds = new HashSet<TestId>();
			HashSet<TestMetaId> metaIds = new HashSet<TestMetaId>();
			HashSet<TestTagId> tagIds = new HashSet<TestTagId>();
			foreach (ITestSessionStream stream in streams)
			{
				testIds.UnionWith(stream.Tests);
				metaIds.UnionWith(stream.Metadata);
				tagIds.UnionWith(stream.Tags);
			}

			// Gather all relevant test names
			IReadOnlyList<ITestNameRef> tests = new List<ITestNameRef>();
			if (testIds.Count > 0)
			{
				tests = await _testDataService.FindTestNameRefsV2Async(testIds.ToArray(), null, cancellationToken);
			}

			// Gather all relevant metadata
			IReadOnlyList<ITestMetaRef> metadata = new List<ITestMetaRef>();
			if (metaIds.Count > 0)
			{
				metadata = await _testDataService.FindTestMetaV2Async(metaIds.ToArray(), null, cancellationToken);
			}

			// Gather all relevant tags
			IReadOnlyList<ITestTagRef> tags = new List<ITestTagRef>();
			if (tagIds.Count > 0)
			{
				tags = await _testDataService.FindTestTagsV2Async(tagIds.ToArray(), null, cancellationToken);
			}

			// generate individual stream responses
			foreach (ITestSessionStream s in streams)
			{
				IEnumerable<ITestNameRef> filteredTests = tests.Where(x => s.Tests.Contains(x.Id));
				IEnumerable<ITestMetaRef> filteredMetadata = metadata.Where(x => s.Metadata.Contains(x.Id));
				IEnumerable<ITestTagRef> filteredTags = tags.Where(x => s.Tags.Contains(x.Id));

				responses.Add(new GetTestSessionStreamResponse
				{
					StreamId = s.StreamId.ToString(),
					Tests = filteredTests.Select(test => new GetTestNameResponse
					{
						Id = test.Id.ToString(),
						Name = test.Name,
						Key = test.Key,
						Team = test.Team,
						Harness = test.Harness,
						Profile = test.Profile
						// we purposefully skip Intent has it is not going to be a search-able field for now
					}).ToList(),
					TestMetadata = filteredMetadata.Select(meta => new GetTestMetadataResponse
					{
						Id = meta.Id.ToString(),
						Entries = meta.Entries.ToDictionary(i => i.Key, i => i.Value)
					}).ToList(),
					TestTags = filteredTags.Select(tag => new GetTestTagResponse
					{
						Id = tag.Id.ToString(),
						Name = new(tag.Name)
					}).ToList()
				});
			}

			return responses;
		}

		/// <summary>
		/// Get test names from provided ids
		/// </summary>
		/// <param name="request"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPost]
		[Route("/api/v3/testdata/tests")]
		[ProducesResponseType(typeof(List<GetTestNameResponse>), 200)]
		public async Task<ActionResult<List<GetTestNameResponse>>> GetTestNameRefV2Async([FromBody] GetTestsRequest request, CancellationToken cancellationToken = default)
		{
			HashSet<string> testIds = new HashSet<string>(request.TestIds);

			IReadOnlyList<ITestNameRef> testValues = await _testDataService.FindTestNameRefsV2Async(testIds.Select(x => TestId.Parse(x)).ToArray(), null, cancellationToken);

			return testValues.Select(x => new GetTestNameResponse
			{
				Id = x.Id.ToString(),
				Name = x.Name,
				Key = x.Key,
				Team = x.Team,
				Intent = x.Intent,
				Harness = x.Harness,
				Profile = x.Profile,
			}).ToList();
		}

		/// <summary>
		/// Get test metadata from provided ids
		/// </summary>
		/// <param name="request"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPost]
		[Route("/api/v3/testdata/metadata")]
		[ProducesResponseType(typeof(List<GetTestMetadataResponse>), 200)]
		public async Task<ActionResult<List<GetTestMetadataResponse>>> GetTestMetadataV2Async([FromBody] GetMetadataRequest request, CancellationToken cancellationToken = default)
		{
			TestMetaId[]? metaIds = request.MetadataIds?.Select(x => TestMetaId.Parse(x)).ToHashSet().ToArray();

			IReadOnlyList<ITestMetaRef> metadataValues = await _testDataService.FindTestMetaV2Async(metaIds, request.Entries, cancellationToken);

			return metadataValues.Select(x => new GetTestMetadataResponse
			{
				Id = x.Id.ToString(),
				Entries = x.Entries.ToDictionary(i => i.Key, i => i.Value)
			}).ToList();
		}

		/// <summary>
		/// Get test tags from provided ids
		/// </summary>
		/// <param name="request"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPost]
		[Route("/api/v3/testdata/tags")]
		[ProducesResponseType(typeof(List<GetTestTagResponse>), 200)]
		public async Task<ActionResult<List<GetTestTagResponse>>> GetTestTagRefV2Async([FromBody] GetTestTagRequest request, CancellationToken cancellationToken = default)
		{
			TestTagId[]? tagIds = request.TagIds?.Select(x => TestTagId.Parse(x)).ToHashSet().ToArray();

			IReadOnlyList<ITestTagRef> testValues = await _testDataService.FindTestTagsV2Async(tagIds, request.TagNames?.ToArray(), cancellationToken);

			return testValues.Select(x => new GetTestTagResponse
			{
				Id = x.Id.ToString(),
				Name = x.Name
			}).ToList();
		}

		/// <summary>
		/// Get test recipes from provided ids
		/// </summary>
		/// <param name="request"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPost]
		[Route("/api/v3/testdata/recipes")]
		[ProducesResponseType(typeof(List<GetTestRecipeResponse>), 200)]
		public async Task<ActionResult<List<GetTestRecipeResponse>>> GetTestRecipeRefV2Async([FromBody] GetTestRecipesRequest request, CancellationToken cancellationToken = default)
		{
			TestRecipeId[]? recipeIds = request.RecipeIds?.Select(x => TestRecipeId.Parse(x)).ToHashSet().ToArray();
			TestId[]? testIds = request.TestIds?.Select(x => TestId.Parse(x)).ToHashSet().ToArray();
			StreamId[]? streamIds = request.StreamIds?.Select(x => new StreamId(x)).ToHashSet().ToArray();

			IReadOnlyList<ITestRecipeRef> testValues = await _testDataService.FindTestRecipesV2Async(recipeIds, testIds, streamIds, cancellationToken);

			return testValues.Where(
				x => _buildConfig.Value.TryGetStream(x.StreamId, out StreamConfig? streamConfig) && streamConfig.Authorize(JobAclAction.ViewJob, User)
			).Select(x => new GetTestRecipeResponse
			{
				Id = x.Id.ToString(),
				NameRef = x.NameRef.ToString(),
				StreamId = x.StreamId.ToString(),
				JobTemplateId = x.JobTemplateId.ToString(),
				JobStep = x.JobStep,
				NodeClass = x.NodeClass,
				Version = x.Version,
				TimeoutMinutes = x.TimeoutMinutes,
				WorkflowId = x.WorkflowId?.ToString(),
				Params = x.Params?.ToDictionary(i => i.Key, i => i.Value)
			}).ToList();
		}

		/// <summary>
		/// Get test phases from provide test keys and refs
		/// </summary>
		/// <param name="request"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPost]
		[Route("/api/v3/testdata/phases")]
		[ProducesResponseType(typeof(List<GetTestPhaseResponse>), 200)]
		public async Task<ActionResult<List<GetTestPhaseResponse>>> GetTestPhaseRefFromTestV2Async([FromBody] GetTestPhasesRequest request, CancellationToken cancellationToken = default)
		{
			string[]? testKeys = request.TestKeys?.ToHashSet().ToArray();
			TestId[]? testIds = request.TestIds?.Select(x => TestId.Parse(x)).ToHashSet().ToArray();
			IReadOnlyList<ITestNameRef> testNameRefs = await _testDataService.FindTestNameRefsV2Async(testIds, testKeys, cancellationToken);
			string[]? phaseKeys = request.PhaseKeys?.ToHashSet().ToArray();
			TestPhaseId[]? phaseIds = request.PhaseIds?.Where(x => TestPhaseId.TryParse(x, out _)).Select(x => TestPhaseId.Parse(x)).ToHashSet().ToArray();
			bool noPhaseMatches = request.PhaseIds is { Count: > 0 } && phaseIds is { Length: 0 };
			IReadOnlyList<ITestPhaseRef> phaseValues = noPhaseMatches ? [] : await _testDataService.FindTestPhasesV2Async(testNameRefs.Select(t => t.Id).ToArray(), phaseKeys, phaseIds, cancellationToken);

			List<GetTestPhaseResponse> response = new List<GetTestPhaseResponse>();

			foreach (ITestNameRef test in testNameRefs)
			{
				response.Add(new GetTestPhaseResponse
				{
					TestId = test.Id.ToString(),
					TestKey = test.Key.ToString(),
					TestName = test.Name.ToString(),
					Phases = phaseValues.Where(p => p.TestNameRef == test.Id)
						.Select(p => new GetPhaseResponse
						{
							Id = p.Id.ToString(),
							Key = p.Key,
							Name = p.Name
						}).ToList()
				});
			}

			return response;
		}

		/// <summary>
		/// Gets test data sessions 
		/// </summary>
		/// <param name="request"></param>
		/// <param name="minCreateTime"></param>
		/// <param name="maxCreateTime"></param>
		/// <param name="minChange"></param>
		/// <param name="maxChange"></param>
		/// <param name="maxTestSessionsPerTest">Optional cap on distinct commit orders per (stream, test, metadata) combination - every session at a kept commit is included, so the actual count can exceed this.</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPost]
		[Route("/api/v3/testdata/session/tests")]
		[ProducesResponseType(typeof(List<GetTestSessionResponse>), 200)]
		public async Task<ActionResult<List<GetTestSessionResponse>>> GetTestSessionsV2Async(
			[FromBody] GetTestSessionsRequest request,
			[FromQuery] DateTimeOffset? minCreateTime = null,
			[FromQuery] DateTimeOffset? maxCreateTime = null,
			[FromQuery] CommitId? minChange = null,
			[FromQuery] CommitId? maxChange = null,
			[FromQuery] int? maxTestSessionsPerTest = null,
			CancellationToken cancellationToken = default)
		{
			StreamId[] streamIdValues = request.StreamIds.Select(x => new StreamId(x)).ToArray();

			List<StreamId> queryStreams = new List<StreamId>();
			List<GetTestSessionResponse> responses = new List<GetTestSessionResponse>();

			// authorize streams
			foreach (StreamId streamId in streamIdValues)
			{
				if (_buildConfig.Value.TryGetStream(streamId, out StreamConfig? streamConfig) && streamConfig.Authorize(JobAclAction.ViewJob, User))
				{
					queryStreams.Add(streamId);
				}
			}

			if (queryStreams.Count == 0)
			{
				return responses;
			}

			TestMetaId[]? queryMetaIds = request.MetaIds?.Select(x => TestMetaId.Parse(x)).ToArray();
			TestId[]? queryTestIds = request.TestIds?.Select(x => TestId.Parse(x)).ToArray();

			IReadOnlyList<ITestSession> sessions = await _testDataService.FindTestSessionsV2Async(queryStreams.ToArray(), queryTestIds, queryMetaIds, minCreateTime?.UtcDateTime, maxCreateTime?.UtcDateTime, minChange, maxChange, maxSessionsPerTest: maxTestSessionsPerTest, cancellationToken: cancellationToken);
			foreach (ITestSession testData in sessions)
			{
				responses.Add(new GetTestSessionResponse
				{
					Id = testData.Id.ToString(),
					StreamId = testData.StreamId.ToString(),
					JobId = testData.JobId.ToString(),
					StepId = testData.StepId.ToString(),
					Duration = testData.Duration.TotalSeconds,
					StartDateTime = testData.StartDateTime,
					CommitId = testData.BuildCommitId.ToString(),
					CommitOrder = testData.BuildCommitId.Order,
					MetadataId = testData.Metadata.ToString(),
					NameRef = testData.NameRef.ToString(),
					RecipeId = testData.Recipe?.ToString(),
					TestDataId = testData.TestDataId.ToString(),
					TagIds = testData.Tags?.Select(t => t.ToString()).ToArray(),
					Outcome = testData.Outcome,
					PhasesTotalCount = testData.PhasesTotalCount,
					PhasesSucceededCount = testData.PhasesSucceededCount,
					PhasesUndefinedCount = testData.PhasesUndefinedCount,
					PhasesFailedCount = testData.PhasesFailedCount,
					ErrorFingerprints = testData.ErrorFingerprints?.Select(
						e => new GetErrorFingerprintResponse()
						{
							Key = e.Key,
							Phases = e.Phases.ToList()
						}).ToList()
				});
			}

			return responses;
		}

		/// <summary>
		/// Gets test data phase sessions 
		/// </summary>
		/// <param name="request"></param>
		/// <param name="minCreateTime"></param>
		/// <param name="maxCreateTime"></param>
		/// <param name="minChange"></param>
		/// <param name="maxChange"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPost]
		[Route("/api/v3/testdata/session/phases")]
		[ProducesResponseType(typeof(List<GetTestPhaseSessionResponse>), 200)]
		public async Task<ActionResult<List<GetTestPhaseSessionResponse>>> GetTestPhaseSessionsV2Async(
			[FromBody] GetPhaseSessionsRequest request,
			[FromQuery] DateTimeOffset? minCreateTime = null,
			[FromQuery] DateTimeOffset? maxCreateTime = null,
			[FromQuery] CommitId? minChange = null,
			[FromQuery] CommitId? maxChange = null,
			CancellationToken cancellationToken = default)
		{
			StreamId[] streamIdValues = request.StreamIds.Select(x => new StreamId(x)).ToArray();

			List<StreamId> queryStreams = new List<StreamId>();
			List<GetTestPhaseSessionResponse> responses = new List<GetTestPhaseSessionResponse>();

			// authorize streams
			foreach (StreamId streamId in streamIdValues)
			{
				if (_buildConfig.Value.TryGetStream(streamId, out StreamConfig? streamConfig) && streamConfig.Authorize(JobAclAction.ViewJob, User))
				{
					queryStreams.Add(streamId);
				}
			}

			if (queryStreams.Count == 0)
			{
				return responses;
			}

			TestPhaseId[] queryPhaseIds = request.PhaseIds.Select(x => TestPhaseId.Parse(x)).ToArray();

			IReadOnlyList<ITestPhaseSession> sessions = await _testDataService.FindTestPhaseSessionsV2Async(queryStreams.ToArray(), queryPhaseIds, minCreateTime?.UtcDateTime, maxCreateTime?.UtcDateTime, minChange, maxChange, cancellationToken);
			foreach (ITestPhaseSession testData in sessions)
			{
				responses.Add(new GetTestPhaseSessionResponse
				{
					Id = testData.Id.ToString(),
					StreamId = testData.StreamId.ToString(),
					JobId = testData.JobId.ToString(),
					StepId = testData.StepId.ToString(),
					Duration = testData.Duration.TotalSeconds,
					StartDateTime = testData.StartDateTime,
					CommitId = testData.BuildCommitId.ToString(),
					CommitOrder = testData.BuildCommitId.Order,
					MetadataId = testData.Metadata.ToString(),
					PhaseRef = testData.PhaseRef.ToString(),
					SessionId = testData.SessionId.ToString(),
					Outcome = testData.Outcome,
					HasWarning = testData.HasWarning,
					TagIds = testData.Tags?.Select(t => t.ToString()).ToArray(),
					ErrorFingerprint = testData.ErrorFingerprint,
					EventStreamPath = testData.EventStreamPath
				});
			}

			return responses;
		}

		/// <summary>
		/// Post a test audit
		/// </summary>
		/// <param name="request"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPost]
		[Route("/api/v3/testdata/audit/post")]
		[ProducesResponseType(typeof(GetTestAuditResponse), 200)]
		public async Task<ActionResult<GetTestAuditResponse>> AddTestAuditV2Async([FromBody] AddTestAuditRequest request, CancellationToken cancellationToken = default)
		{
			UserId? userId = User.GetUserId();
			if (userId is null)
			{
				return BadRequest("No user logged in.");
			}

			TestId testId;
			if (request.TestId is null || request.TestId.Length == 0 || !TestId.TryParse(request.TestId, out testId))
			{
				return BadRequest("Invalid test id.");
			}

			ITestAudit? prevAudit = (await _testDataService.FindTestAuditsV2Async([testId], null, cancellationToken)).ToList().FirstOrDefault();

			// add notification settings hidden from user
			Dictionary<string, string>? notificationsHiddenFromUser = prevAudit?.Notifications?
				.Where(n => _buildConfig.Value.TryGetStream(n.Stream, out StreamConfig? streamConfig) && !streamConfig.Authorize(JobAclAction.ViewJob, User))
				.ToDictionary(n => n.Stream.ToString(), n => n.Workflow.ToString());
			if (notificationsHiddenFromUser is not null && notificationsHiddenFromUser.Count > 0)
			{
				request.Notifications = request.Notifications is null ? notificationsHiddenFromUser : request.Notifications.Concat(notificationsHiddenFromUser).ToLookup(n => n.Key, n => n.Value).ToDictionary(n => n.Key, n => n.Last());
			}

			// Muted streams hidden from the user are kept
			if (!TryParseStreamIds(request.MutedNotificationStreams, out List<StreamId>? requestedMutedStreams, out string? mutedStreamsError))
			{
				return BadRequest(mutedStreamsError);
			}
			IEnumerable<StreamId> mutedStreamsHiddenFromUser = (prevAudit?.MutedNotificationStreams ?? [])
				.Where(s => _buildConfig.Value.TryGetStream(s, out StreamConfig? streamConfig) && !streamConfig.Authorize(JobAclAction.ViewJob, User));
			List<StreamId> mutedStreams = (requestedMutedStreams ?? []).Concat(mutedStreamsHiddenFromUser).Distinct().ToList();

			// add audit entry
			TestAuditOptions options = new TestAuditOptions()
			{
				LastAuditDate = request.LastAuditDate?.UtcDateTime,
				IsUnderAudit = request.IsUnderAudit,
				FollowTeamNotifications = request.FollowTeamNotifications ?? false,
				EnableSchedule = request.EnableSchedule ?? true,
				Owners = GetRequestOwners(request),
				Customers = request.Customers?.Where(u => u.Length > 0 && UserId.TryParse(u, out _)).Select(u => UserId.Parse(u)).ToList(),
				Notifications = request.Notifications?.Select(
					n => new TestNotificationSettingsOptions()
					{
						Stream = new StreamId(n.Key),
						Workflow = new WorkflowId(n.Value)
					}).ToList(),
				MutedNotificationStreams = mutedStreams.Count > 0 ? mutedStreams : null,
				Team = request.Team,
				Harness = request.Harness,
				Intent = request.Intent,
				Profile = request.Profile,
				Notes = request.Notes
			};

			ITestAudit audit = await _testDataService.AddTestAuditAsync(userId!.Value, testId, options, cancellationToken);

			// log changes
			await LogAuditChangesAsync(userId!.Value, testId, options, prevAudit, cancellationToken);

			return GetNewTestAutditResponse(audit);
		}

		private static List<UserId>? GetRequestOwners(AddTestAuditRequest request)
		{
			// Owner is the first owner, followed by the alternate ones
			IEnumerable<string>? owners = request.Owner is null ? request.AltOwners : request.AltOwners is null ? [request.Owner] : request.AltOwners.Prepend(request.Owner);
			List<UserId>? result = owners?.Where(o => !String.IsNullOrEmpty(o) && UserId.TryParse(o, out _)).Select(o => UserId.Parse(o)).Distinct().ToList();
			return result?.Count > 0 ? result : null;
		}

		private async Task LogAuditChangesAsync(UserId userId, TestId testId, TestAuditOptions options, ITestAudit? prevAudit, CancellationToken cancellationToken = default)
		{
			string userName = (await _userCollection.GetCachedUserAsync(userId, cancellationToken))?.Name ?? userId.ToString();
			IAuditLogChannel<TestId> logger = _testDataService.GetTestAuditLogger(testId);

			LogOverrideChange(logger, "Team", options.Team, prevAudit?.Team, userName);
			LogOverrideChange(logger, "Intent", options.Intent, prevAudit?.Intent, userName);
			LogOverrideChange(logger, "Harness", options.Harness, prevAudit?.Harness, userName);
			LogOverrideChange(logger, "Profile", options.Profile, prevAudit?.Profile, userName);
			if (options.EnableSchedule != prevAudit?.EnableSchedule)
			{
				logger.LogInformation("Enable Schedule changed to {EnableSchedule} by {UserName}", options.EnableSchedule, userName);
			}
			if (options.LastAuditDate != prevAudit?.LastAuditDate)
			{
				logger.LogInformation("Last Audit Date changed to {LastAuditDate} by {UserName}", options.LastAuditDate?.ToString() ?? "none", userName);
			}
			if (options.IsUnderAudit != prevAudit?.IsUnderAudit)
			{
				logger.LogInformation("Is Under Audit changed to {IsUnderAudit} by {UserName}", options.IsUnderAudit?.ToString() ?? "none", userName);
			}
			if (options.FollowTeamNotifications != (prevAudit?.FollowTeamNotifications ?? false))
			{
				logger.LogInformation("Follow team notifications changed to {FollowTeamNotifications} by {UserName}", options.FollowTeamNotifications, userName);
			}
			string[] mutedStreams = (options.MutedNotificationStreams ?? []).Select(s => s.ToString()).Order().ToArray();
			string[] prevMutedStreams = (prevAudit?.MutedNotificationStreams ?? []).Select(s => s.ToString()).Order().ToArray();
			if (!mutedStreams.SequenceEqual(prevMutedStreams))
			{
				logger.LogInformation("Notifications muted for streams changed to {Streams} by {UserName}", mutedStreams.Length > 0 ? String.Join(", ", mutedStreams) : "none", userName);
			}
			if (options.Owners is null ? prevAudit?.Owners?.Count > 0 : (prevAudit?.Owners is null ? options.Owners.Count > 0 : !options.Owners.SequenceEqual(prevAudit.Owners)))
			{
				string ownerNames = "none";
				if (options.Owners?.Count > 0)
				{
					IEnumerable<Task<IUser?>> tasks = options.Owners.Select(o => _userCollection.GetCachedUserAsync(o, cancellationToken).AsTask());
					ownerNames = String.Join(", ", options.Owners.Zip(await Task.WhenAll(tasks), (id, user) => user?.Name ?? id.ToString()));
				}
				logger.LogInformation("Owners changed to {Owners} by {UserName}", ownerNames, userName);
			}
			if (options.Customers is null && prevAudit?.Customers is not null)
			{
				logger.LogInformation("Customers changed to {Customers} by {UserName}", "none", userName);
			}
			else if (options.Customers is not null && (prevAudit?.Customers is null || !options.Customers.SequenceEqual(prevAudit.Customers)))
			{
				IEnumerable<Task<IUser?>> tasks = options.Customers.Select(c => _userCollection.GetCachedUserAsync(c, cancellationToken).AsTask());
				string[] customerNames = (await Task.WhenAll(tasks)).OfType<IUser>().Select(c => c.Name).ToArray();
				logger.LogInformation("Customers changed to {Customers} by {UserName}", String.Join(", ", customerNames), userName);
			}
			if (options.Notifications is null && prevAudit?.Notifications is not null)
			{
				logger.LogInformation("Notifications changed to {Notifications} by {UserName}", "none", userName);
			}
			else if (options.Notifications is not null
					&& (
						prevAudit?.Notifications is null
						|| options.Notifications.Any(n => !prevAudit.Notifications.Any(p => p.Stream == n.Stream && p.Workflow == n.Workflow))
						|| prevAudit.Notifications.Any(n => !options.Notifications.Any(p => p.Stream == n.Stream && p.Workflow == n.Workflow))
						))
			{
				string[] notifications = options.Notifications.Select(n => $"[{n.Stream}: {n.Workflow}]").ToArray();
				logger.LogInformation("Notifications changed to {Notifications} by {UserName}", String.Join(", ", notifications), userName);
			}
			if (options.Notes != prevAudit?.Notes)
			{
				logger.LogInformation("Notes changed by {UserName} to:\n{Notes}", userName, options.Notes ?? "<none>");
			}
		}

		// "" is an enforced un-assign, null defers to the ingested value
		private static void LogOverrideChange(IAuditLogChannel<TestId> logger, string field, string? value, string? prevValue, string userName)
		{
			string? newText = value?.Trim();
			string? prevText = prevValue?.Trim();
			if (newText == prevText)
			{
				return;
			}
			if (newText == null)
			{
				logger.LogInformation("{Field} reset by {UserName}", field, userName);
			}
			else if (newText.Length == 0)
			{
				logger.LogInformation("{Field} un-assigned by {UserName}", field, userName);
			}
			else
			{
				logger.LogInformation("{Field} changed to {Value} by {UserName}", field, newText, userName);
			}
		}

		/// <summary>
		/// Get test audit history
		/// </summary>
		/// <param name="request"></param>
		/// <param name="minCreateTime"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPost]
		[Route("/api/v3/testdata/audit/history")]
		[ProducesResponseType(typeof(List<GetTestAuditResponse>), 200)]
		public async Task<ActionResult<List<GetTestAuditResponse>>> GetTestAuditsV2Async(
			[FromBody] GetTestAuditRequest request,
			[FromQuery] DateTimeOffset? minCreateTime = null,
			CancellationToken cancellationToken = default)
		{
			TestId[] testIds = request.TestIds.Select(x => TestId.Parse(x)).ToHashSet().ToArray();

			IReadOnlyList<ITestAudit> audits = await _testDataService.FindTestAuditsV2Async(testIds, minCreateTime?.UtcDateTime, cancellationToken);

			return audits.Select(a => GetNewTestAutditResponse(a)).ToList();
		}

		private GetTestAuditResponse GetNewTestAutditResponse(ITestAudit audit)
		{
			return new GetTestAuditResponse()
			{
				TestId = audit.TestId.ToString(),
				EnableSchedule = audit.EnableSchedule,
				UserId = audit.UserId.ToString(),
				UserInputDate = audit.UserInputDate,
				LastAuditDate = audit.LastAuditDate,
				IsUnderAudit = audit.IsUnderAudit,
				FollowTeamNotifications = audit.FollowTeamNotifications,
				Owner = audit.Owners?.Count > 0 ? audit.Owners[0].ToString() : null,
				AltOwners = audit.Owners?.Count > 1 ? audit.Owners.Skip(1).Select(o => o.ToString()).ToList() : null,
				Customers = audit.Customers == null ? null : audit.Customers.Select(c => c.ToString()).ToList(),
				Notifications = audit.Notifications?.Where(
						n => _buildConfig.Value.TryGetStream(n.Stream, out StreamConfig? streamConfig) && streamConfig.Authorize(JobAclAction.ViewJob, User)
					).ToDictionary(n => n.Stream.ToString(), n => n.Workflow.ToString()),
				MutedNotificationStreams = audit.MutedNotificationStreams?.Where(
						s => _buildConfig.Value.TryGetStream(s, out StreamConfig? streamConfig) && streamConfig.Authorize(JobAclAction.ViewJob, User)
					).Select(s => s.ToString()).ToList(),
				Team = audit.Team?.ToString(),
				Harness = audit.Harness?.ToString(),
				Intent = audit.Intent?.ToString(),
				Profile = audit.Profile?.ToString(),
				Notes = audit.Notes?.ToString()
			};
		}

		/// <summary>
		/// Retrieve historical information about a specific test audit
		/// </summary>
		/// <param name="testId"></param>
		/// <param name="minTime">Minimum time for records to return</param>
		/// <param name="maxTime">Maximum time for records to return</param>
		/// <param name="index">Offset of the first result</param>
		/// <param name="count">Number of records to return</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Information about the requested test audit</returns>
		[HttpGet]
		[Route("/api/v3/testdata/audit/log/{testId}")]
		public async Task<ActionResult> GetAuditLogHistoryAsync(string testId, [FromQuery] DateTime? minTime = null, [FromQuery] DateTime? maxTime = null, [FromQuery] int index = 0, [FromQuery] int count = 50, CancellationToken cancellationToken = default)
		{
			TestId test;
			if (String.IsNullOrEmpty(testId) || !TestId.TryParse(testId, out test))
			{
				return BadRequest("Invalid test id");
			}

			Response.ContentType = "application/json";
			Response.StatusCode = 200;
			await Response.StartAsync(cancellationToken);
			await _testDataService.GetTestAuditLogger(test).FindAsync(Response.BodyWriter, minTime, maxTime, index, count, cancellationToken);
			await Response.CompleteAsync();

			return Empty;
		}

		/// <summary>
		/// Retrieve historical information about a specific test team
		/// </summary>
		/// <param name="teamId"></param>
		/// <param name="minTime">Minimum time for records to return</param>
		/// <param name="maxTime">Maximum time for records to return</param>
		/// <param name="index">Offset of the first result</param>
		/// <param name="count">Number of records to return</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Information about the requested test team</returns>
		[HttpGet]
		[Route("/api/v3/testdata/team/log/{teamId}")]
		public async Task<ActionResult> GetTestTeamLogHistoryAsync(string teamId, [FromQuery] DateTime? minTime = null, [FromQuery] DateTime? maxTime = null, [FromQuery] int index = 0, [FromQuery] int count = 50, CancellationToken cancellationToken = default)
		{
			TestTeamId team;
			if (String.IsNullOrEmpty(teamId) || !TestTeamId.TryParse(teamId, out team))
			{
				return BadRequest("Invalid team id");
			}

			Response.ContentType = "application/json";
			Response.StatusCode = 200;
			await Response.StartAsync(cancellationToken);
			await _testDataService.GetTestTeamLogger(team).FindAsync(Response.BodyWriter, minTime, maxTime, index, count, cancellationToken);
			await Response.CompleteAsync();

			return Empty;
		}

		/// <summary>
		/// Get the registered test teams
		/// </summary>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpGet]
		[Route("/api/v3/testdata/teams")]
		[ProducesResponseType(typeof(List<GetTestTeamResponse>), 200)]
		public async Task<ActionResult<List<GetTestTeamResponse>>> GetTestTeamsAsync(CancellationToken cancellationToken = default)
		{
			IReadOnlyList<ITestTeam> teams = await _testDataService.FindTestTeamsAsync(null, null, cancellationToken);
			return teams.Select(t => GetTestTeamResponseFor(t)).ToList();
		}

		/// <summary>
		/// Register a test team, or update it when the request carries an id
		/// </summary>
		/// <param name="request"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPost]
		[Route("/api/v3/testdata/teams")]
		[ProducesResponseType(typeof(GetTestTeamResponse), 200)]
		public async Task<ActionResult<GetTestTeamResponse>> AddTestTeamAsync([FromBody] AddTestTeamRequest request, CancellationToken cancellationToken = default)
		{
			UserId? userId = User.GetUserId();
			if (userId is null)
			{
				return BadRequest("No user logged in.");
			}
			TestTeamId teamId = default;
			ITestTeam? prevTeam = null;
			if (!String.IsNullOrEmpty(request.Id))
			{
				if (!TestTeamId.TryParse(request.Id, out teamId))
				{
					return BadRequest("Invalid team id.");
				}

				IReadOnlyList<ITestTeam> found = await _testDataService.FindTestTeamsAsync([teamId], null, cancellationToken);
				prevTeam = found.Count > 0 ? found[0] : null;
				if (prevTeam is null)
				{
					return NotFound($"Team '{request.Id}' not found.");
				}
				if (!CanManageTeam(prevTeam, userId.Value))
				{
					return Forbid();
				}
			}

			if (!TryParseUserIds(request.Owners, "owner", out List<UserId>? requestedOwners, out string? error) || !TryParseUserIds(request.Members, "member", out List<UserId>? members, out error))
			{
				return BadRequest(error);
			}

			// Owners must exist, except the ones already on the team
			foreach (UserId owner in requestedOwners ?? [])
			{
				if (prevTeam?.Owners?.Contains(owner) != true && await _userCollection.GetCachedUserAsync(owner, cancellationToken) is null)
				{
					return BadRequest($"Unknown owner '{owner}'.");
				}
			}

			// A creator owns the team, an update without owners keeps the previous ones
			List<UserId> owners = requestedOwners ?? [];
			if (prevTeam is null)
			{
				if (!owners.Contains(userId.Value))
				{
					owners.Add(userId.Value);
				}
			}
			else if (owners.Count == 0 && prevTeam.Owners is not null)
			{
				owners.AddRange(prevTeam.Owners);
			}

			if (!TryGetTeamWorkflows(request.Workflows, prevTeam, out List<TestNotificationSettingsOptions>? workflows, out error))
			{
				return BadRequest(error);
			}

			TestTeamOptions options = new TestTeamOptions()
			{
				Name = request.Name,
				Aliases = request.Aliases,
				Category = request.Category,
				Channel = request.Channel,
				NotificationChannel = request.NotificationChannel,
				Owners = owners,
				Members = members,
				Workflows = workflows,
				Color = request.Color
			};

			string userName = (await _userCollection.GetCachedUserAsync(userId.Value, cancellationToken))?.Name ?? userId.ToString()!;
			ITestTeam? team;
			try
			{
				if (prevTeam is null)
				{
					team = await _testDataService.RegisterTestTeamAsync(options, cancellationToken);
					_testDataService.GetTestTeamLogger(team.Id).LogInformation("Team {TeamName} registered by {UserName}", team.Name, userName);
				}
				else
				{
					team = await _testDataService.UpdateTestTeamAsync(teamId, options, cancellationToken);
					if (team is null)
					{
						return NotFound($"Team '{request.Id}' not found.");
					}
					LogTeamChanges(team, prevTeam, userName);
				}
			}
			catch (ArgumentException ex)
			{
				return BadRequest(ex.Message);
			}
			catch (InvalidOperationException ex)
			{
				return Conflict(ex.Message);
			}

			return GetTestTeamResponseFor(team);
		}

		/// <summary>
		/// Delete a test team, the tests keep their team text
		/// </summary>
		/// <param name="id">The team id</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpDelete]
		[Route("/api/v3/testdata/teams/{id}")]
		public async Task<ActionResult> DeleteTestTeamAsync(string id, CancellationToken cancellationToken = default)
		{
			UserId? userId = User.GetUserId();
			if (userId is null)
			{
				return BadRequest("No user logged in.");
			}
			if (!TestTeamId.TryParse(id, out TestTeamId teamId))
			{
				return BadRequest("Invalid team id.");
			}

			IReadOnlyList<ITestTeam> found = await _testDataService.FindTestTeamsAsync([teamId], null, cancellationToken);
			if (found.Count == 0)
			{
				return NotFound($"Team '{id}' not found.");
			}
			if (!CanManageTeam(found[0], userId.Value))
			{
				return Forbid();
			}

			ITestTeam? team = await _testDataService.DeleteTestTeamAsync(teamId, cancellationToken);
			if (team is null)
			{
				return NotFound($"Team '{id}' not found.");
			}

			string userName = (await _userCollection.GetCachedUserAsync(userId.Value, cancellationToken))?.Name ?? userId.ToString()!;
			_testDataService.GetTestTeamLogger(teamId).LogInformation("Team {TeamName} deleted by {UserName}", team.Name, userName);
			return Ok();
		}

		// Admins and TestHealthWrite users manage every team, owners their own
		private bool CanManageTeam(ITestTeam team, UserId userId)
		{
			return CanManageTeams() || (team.Owners?.Contains(userId) ?? false);
		}

		private bool CanManageTeams()
		{
			return _buildConfig.Value.Authorize(AdminAclAction.AdminWrite, User) || _buildConfig.Value.Authorize(TestDataAclAction.TestHealthWrite, User);
		}

		private static bool TryParseStreamIds(List<string>? ids, out List<StreamId>? streamIds, out string? error)
		{
			streamIds = null;
			error = null;
			if (ids is null)
			{
				return true;
			}

			List<StreamId> result = new List<StreamId>();
			foreach (string id in ids)
			{
				try
				{
					result.Add(new StreamId(id));
				}
				catch (ArgumentException)
				{
					error = $"Invalid stream id '{id}'.";
					return false;
				}
			}

			streamIds = result;
			return true;
		}

		private static bool TryParseUserIds(List<string>? ids, string kind, out List<UserId>? userIds, out string? error)
		{
			userIds = null;
			error = null;
			if (ids is null)
			{
				return true;
			}

			List<UserId> result = new List<UserId>();
			foreach (string id in ids)
			{
				if (!UserId.TryParse(id, out UserId userId))
				{
					error = $"Invalid {kind} id '{id}'.";
					return false;
				}
				result.Add(userId);
			}

			userIds = result;
			return true;
		}

		// Keeps the previous pairs of the streams the caller can't view
		private bool TryGetTeamWorkflows(Dictionary<string, string>? requested, ITestTeam? prevTeam, out List<TestNotificationSettingsOptions>? workflows, out string? error)
		{
			workflows = null;
			error = null;

			List<TestNotificationSettingsOptions> result = new List<TestNotificationSettingsOptions>();
			if (requested is not null)
			{
				foreach ((string stream, string workflow) in requested)
				{
					StreamId streamId;
					WorkflowId workflowId;
					try
					{
						streamId = new StreamId(stream);
						workflowId = new WorkflowId(workflow);
					}
					catch (ArgumentException)
					{
						error = $"Invalid stream or workflow id '{stream}': '{workflow}'.";
						return false;
					}

					if (!_buildConfig.Value.TryGetStream(streamId, out StreamConfig? streamConfig))
					{
						error = $"Unknown stream '{stream}'.";
						return false;
					}
					if (!streamConfig.Workflows.Any(w => w.Id == workflowId))
					{
						error = $"Unknown workflow '{workflow}' in stream '{stream}'.";
						return false;
					}

					if (streamConfig.Authorize(JobAclAction.ViewJob, User))
					{
						result.Add(new TestNotificationSettingsOptions() { Stream = streamId, Workflow = workflowId });
					}
				}
			}

			if (prevTeam?.Workflows is not null)
			{
				foreach (ITestNotificationSettings prev in prevTeam.Workflows)
				{
					if (_buildConfig.Value.TryGetStream(prev.Stream, out StreamConfig? streamConfig) && !streamConfig.Authorize(JobAclAction.ViewJob, User))
					{
						result.Add(new TestNotificationSettingsOptions() { Stream = prev.Stream, Workflow = prev.Workflow });
					}
				}
			}

			workflows = result.Count > 0 ? result : null;
			return true;
		}

		private void LogTeamChanges(ITestTeam team, ITestTeam prevTeam, string userName)
		{
			IAuditLogChannel<TestTeamId> logger = _testDataService.GetTestTeamLogger(team.Id);

			if (team.Name != prevTeam.Name)
			{
				logger.LogInformation("Name changed from {PrevName} to {Name} by {UserName}", prevTeam.Name, team.Name, userName);
			}
			if (!(team.Aliases ?? []).SequenceEqual(prevTeam.Aliases ?? []))
			{
				logger.LogInformation("Aliases changed to {Aliases} by {UserName}", team.Aliases?.Count > 0 ? String.Join(", ", team.Aliases) : "none", userName);
			}
			if (team.Category != prevTeam.Category)
			{
				logger.LogInformation("Category changed to {Category} by {UserName}", team.Category ?? "none", userName);
			}
			if (team.Channel != prevTeam.Channel)
			{
				logger.LogInformation("Channel changed to {Channel} by {UserName}", team.Channel ?? "none", userName);
			}
			if (team.NotificationChannel != prevTeam.NotificationChannel)
			{
				logger.LogInformation("Notification channel changed to {NotificationChannel} by {UserName}", team.NotificationChannel ?? "none", userName);
			}
			if (team.Color != prevTeam.Color)
			{
				logger.LogInformation("Color changed to {Color} by {UserName}", team.Color ?? "none", userName);
			}
			if (!(team.Owners ?? []).SequenceEqual(prevTeam.Owners ?? []))
			{
				logger.LogInformation("Owners changed to {Owners} by {UserName}", String.Join(", ", team.Owners ?? []), userName);
			}
			if (!(team.Members ?? []).SequenceEqual(prevTeam.Members ?? []))
			{
				logger.LogInformation("Members changed to {Members} by {UserName}", String.Join(", ", team.Members ?? []), userName);
			}

			string[] workflows = (team.Workflows ?? []).Select(w => $"[{w.Stream}: {w.Workflow}]").Order().ToArray();
			string[] prevWorkflows = (prevTeam.Workflows ?? []).Select(w => $"[{w.Stream}: {w.Workflow}]").Order().ToArray();
			if (!workflows.SequenceEqual(prevWorkflows))
			{
				logger.LogInformation("Workflows changed to {Workflows} by {UserName}", workflows.Length > 0 ? String.Join(", ", workflows) : "none", userName);
			}
		}

		private GetTestTeamResponse GetTestTeamResponseFor(ITestTeam team)
		{
			return new GetTestTeamResponse()
			{
				Id = team.Id.ToString(),
				Name = team.Name,
				Aliases = team.Aliases?.ToList(),
				Category = team.Category,
				Channel = team.Channel,
				NotificationChannel = team.NotificationChannel,
				Owners = team.Owners?.Select(o => o.ToString()).ToList(),
				Members = team.Members?.Select(m => m.ToString()).ToList(),
				Workflows = team.Workflows?.Where(
						w => _buildConfig.Value.TryGetStream(w.Stream, out StreamConfig? streamConfig) && streamConfig.Authorize(JobAclAction.ViewJob, User)
					).ToDictionary(w => w.Stream.ToString(), w => w.Workflow.ToString()),
				Color = team.Color
			};
		}

		/// <summary>
		/// Get test health reports
		/// </summary>
		/// <param name="request"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPost]
		[Route("/api/v3/testdata/health/reports")]
		[ProducesResponseType(typeof(List<GetTestHealthReportResponse>), 200)]
		public async Task<ActionResult<List<GetTestHealthReportResponse>>> GetTestHealthReportsV2Async([FromBody] GetTestHealthReportRequest request, CancellationToken cancellationToken = default)
		{
			StreamId[] streamIdValues = request.StreamIds.Select(x => new StreamId(x)).ToArray();

			List<StreamId> queryStreams = new List<StreamId>();
			List<GetTestHealthReportResponse> responses = new List<GetTestHealthReportResponse>();

			// authorize streams
			foreach (StreamId streamId in streamIdValues)
			{
				if (_buildConfig.Value.TryGetStream(streamId, out StreamConfig? streamConfig) && streamConfig.Authorize(JobAclAction.ViewJob, User))
				{
					queryStreams.Add(streamId);
				}
			}

			if (queryStreams.Count == 0)
			{
				return responses;
			}

			TestId[]? queryTestIds = request.TestIds?.Select(x => TestId.Parse(x)).ToArray();

			IReadOnlyList<ITestHealthReport> reports = await _testDataService.FindTestHealthReportsV2Async(queryStreams.ToArray(), queryTestIds, cancellationToken);

			return reports.Select(report => new GetTestHealthReportResponse()
			{
				Id = report.Id.ToString(),
				TestId = report.TestId.ToString(),
				StreamId = report.StreamId.ToString(),
				LastUpdateDate = report.LastUpdateDateUtc,
				IsHealthy = report.IsHealthy,
				State = report.State,
				SuccessRate = report.SuccessRate,
				FailureRate = report.FailureRate,
				CatastrophicFailureRate = report.CatastrophicFailureRate,
				RedundantErrorRate = report.RedundantErrorRate,
				NotificationLastDate = report.NotificationLastDateUtc
			}).ToList();
		}

		/// <summary>
		/// Get test issues
		/// </summary>
		/// <param name="minCreateTime"></param>
		/// <param name="testIds"></param>
		/// <param name="phaseIds"></param>
		/// <param name="errorFingerprints"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpGet]
		[Route("/api/v3/testdata/issues")]
		[ProducesResponseType(typeof(List<GetTestIssuesResponse>), 200)]
		public async Task<ActionResult<List<GetTestIssuesResponse>>> GetTestIssuesAsync(
			[FromQuery] DateTimeOffset minCreateTime,
			[FromQuery(Name = "Tid")] string[]? testIds = null,
			[FromQuery(Name = "Pid")] string[]? phaseIds = null,
			[FromQuery(Name = "Efp")] string[]? errorFingerprints = null,
			CancellationToken cancellationToken = default)
		{
			TestId[]? cleanTestIds = testIds?.Where(x => TestId.TryParse(x, out _)).Select(x => TestId.Parse(x)).ToHashSet().ToArray();
			TestPhaseId[]? cleanPhaseIds = phaseIds?.Where(x => TestPhaseId.TryParse(x, out _)).Select(x => TestPhaseId.Parse(x)).ToHashSet().ToArray();

			if ((cleanTestIds is null || cleanTestIds.Length == 0) && (cleanPhaseIds is null || cleanPhaseIds.Length == 0) && (errorFingerprints is null || errorFingerprints.Length == 0))
			{
				return BadRequest("Test Ids, phase Ids or error fingerprints must be specified");
			}

			IReadOnlyList<ITestIssue> issues = await _testDataService.FindTestIssuesAsync(minCreateTime.UtcDateTime, cleanTestIds, cleanPhaseIds, errorFingerprints, cancellationToken);
			await _testDataService.ResolveTestIssuePhaseKeysAsync(issues, cancellationToken);

			return issues.Select(i => GetNewTestIssueResponse(i)).ToList();
		}

		private static GetTestIssuesResponse GetNewTestIssueResponse(ITestIssue issue)
		{
			return new GetTestIssuesResponse()
			{
				Id = issue.Id.ToString(),
				ErrorFingerprints = issue.ErrorFingerprints.ToArray(),
				Summary = issue.Summary,
				Notes = issue.Notes,
				JobIssueIds = issue.JobIssueIds?.ToArray(),
				StartDate = issue.StartUtc,
				ExternalIssueKey = issue.ExternalIssueKey,
				Phases = issue.Phases.Select(p => new IssuePhaseOccurenceEntry()
				{
					TestId = p.TestId.ToString(),
					PhaseId = p.PhaseId.ToString(),
					PhaseKey = p.PhaseKey,
				}).ToList()
			};
		}

		/// <summary>
		/// Retrieve a single test issue by id
		/// </summary>
		/// <param name="testIssueId"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpGet]
		[Route("/api/v3/testdata/issue/details/{testIssueId}")]
		[ProducesResponseType(typeof(GetTestIssuesResponse), 200)]
		public async Task<ActionResult<GetTestIssuesResponse>> GetTestIssueAsync(string testIssueId, CancellationToken cancellationToken = default)
		{
			TestIssueId parsedIssueId;
			if (String.IsNullOrEmpty(testIssueId) || !TestIssueId.TryParse(testIssueId, out parsedIssueId))
			{
				return BadRequest("Invalid test issue id");
			}

			ITestIssue? issue = await _testDataService.FindTestIssueAsync(parsedIssueId, cancellationToken);
			if (issue is null || !await IssueBelongsToAuthorizedStreamAsync(issue, cancellationToken))
			{
				return NotFound("Test issue not found");
			}

			await _testDataService.ResolveTestIssuePhaseKeysAsync([issue], cancellationToken);
			return GetNewTestIssueResponse(issue);
		}

		/// <summary>
		/// Checks whether a test issue reproduced on any stream the current user is authorized to view, by
		/// cross-referencing the issue's phases against the tests known to run on each authorized stream
		/// </summary>
		private async Task<bool> IssueBelongsToAuthorizedStreamAsync(ITestIssue issue, CancellationToken cancellationToken)
		{
			HashSet<TestId> issueTestIds = issue.Phases.Select(p => p.TestId).ToHashSet();
			if (issueTestIds.Count == 0)
			{
				return false;
			}

			StreamId[] authorizedStreamIds = _buildConfig.Value.Streams
				.Where(streamConfig => streamConfig.Authorize(StreamAclAction.ViewStream, User))
				.Select(streamConfig => streamConfig.Id)
				.ToArray();
			if (authorizedStreamIds.Length == 0)
			{
				return false;
			}

			IReadOnlyList<ITestSessionStream> streams = await _testDataService.FindTestSessionStreamsV2Async(authorizedStreamIds, cancellationToken);
			return streams.Any(stream => stream.Tests.Any(testId => issueTestIds.Contains(testId)));
		}

		/// <summary>
		/// Link information to a test issue
		/// </summary>
		/// <param name="request"></param>
		/// <param name="issueId"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPatch]
		[Route("/api/v3/testdata/issue/link")]
		[ProducesResponseType(typeof(PatchTestIssueResponse), 200)]
		public async Task<ActionResult<PatchTestIssueResponse>> LinkTestIssuePhaseAsync([FromBody] PatchTestIssueRequest request, [FromQuery(Name = "Iid")] string? issueId = null, CancellationToken cancellationToken = default)
		{
			if (request is null)
			{
				return BadRequest("Missing request");
			}

			// Resolve and validate phases before anything is created
			List<(string TestId, List<ITestPhaseRef> Phases)> resolvedPhases = new List<(string, List<ITestPhaseRef>)>();
			if (request.Phases is not null)
			{
				foreach (IGrouping<string, IssuePhaseOccurenceEntry> group in request.Phases.GroupBy(p => p.TestId))
				{
					if (!TestId.TryParse(group.Key, out TestId parsedTestId))
					{
						return BadRequest($"Bad test id '{group.Key}'");
					}

					IReadOnlyList<ITestPhaseRef> testPhases = await _testDataService.FindTestPhasesV2Async([parsedTestId], null, null, cancellationToken);
					List<ITestPhaseRef> phaseRefs = new List<ITestPhaseRef>();
					foreach (IssuePhaseOccurenceEntry entry in group)
					{
						bool hasId = !String.IsNullOrEmpty(entry.PhaseId);
						bool hasKey = !String.IsNullOrEmpty(entry.PhaseKey);
						if (!hasId && !hasKey)
						{
							return BadRequest($"Phase of test {entry.TestId} has neither phase id nor phase key");
						}

						ITestPhaseRef? phaseRef = null;
						if (hasId)
						{
							if (!TestPhaseId.TryParse(entry.PhaseId, out TestPhaseId parsedPhaseId))
							{
								return BadRequest($"Bad phase id '{entry.PhaseId}' for test {entry.TestId}");
							}
							phaseRef = testPhases.FirstOrDefault(p => p.Id == parsedPhaseId);
						}
						else
						{
							phaseRef = testPhases.FirstOrDefault(p => p.Key == entry.PhaseKey);
						}

						if (phaseRef is null)
						{
							return BadRequest($"Phase '{(hasId ? entry.PhaseId : entry.PhaseKey)}' not found in test {entry.TestId}");
						}
						if (hasId && hasKey && phaseRef.Key != entry.PhaseKey)
						{
							return BadRequest($"Phase id '{entry.PhaseId}' and phase key '{entry.PhaseKey}' disagree in test {entry.TestId}");
						}
						phaseRefs.Add(phaseRef);
					}
					resolvedPhases.Add((group.Key, phaseRefs));
				}
			}

			bool bUpdateOptional = request.Notes is not null || request.Summary is not null || request.ExternalIssueKey is not null || request.JobIssueIds is not null;
			ITestIssue? issue;
			if (String.IsNullOrEmpty(issueId))
			{
				if (request.ErrorFingerprints is null || request.ErrorFingerprints.Length == 0)
				{
					return BadRequest("Missing Error fingerprints or issue id");
				}

				issue = await _testDataService.AddTestIssueAsync(request.ErrorFingerprints, cancellationToken);
				_testDataService.GetTestIssueLogger(issue.Id).LogInformation("Issue error fingerprints acknowledged by user: {User} with: {ErrorFingerprints}", User.GetUser(), String.Join(", ", request.ErrorFingerprints));
				if (!bUpdateOptional && request.Phases is null)
				{
					return new PatchTestIssueResponse() { IssueId = issue.Id.ToString() };
				}
			}
			else
			{
				TestIssueId parsedIssueId;
				if (!TestIssueId.TryParse(issueId, out parsedIssueId))
				{
					return BadRequest("Bad issue id");
				}

				issue = await _testDataService.FindTestIssueAsync(parsedIssueId, cancellationToken);
				bUpdateOptional = bUpdateOptional || request.ErrorFingerprints is not null;
			}

			if (issue is null)
			{
				return NotFound("Test issue not found");
			}

			IAuditLogChannel<TestIssueId> logger = _testDataService.GetTestIssueLogger(issue.Id);

			// Add optional info
			if (bUpdateOptional)
			{
				TestIssueOptionalData data = new TestIssueOptionalData();
				HashSet<string> fingerprints = issue.ErrorFingerprints.ToHashSet();
				if (request.ErrorFingerprints is not null && request.ErrorFingerprints.Length > 0)
				{
					foreach (string fingerprint in request.ErrorFingerprints)
					{
						fingerprints.Add(fingerprint);
					}
					logger.LogInformation("Issue error fingerprints updated by user: {User} linking: {ErrorFingerprints}", User.GetUser(), String.Join(", ", request.ErrorFingerprints));
				}
				data.ErrorFingerprints = fingerprints.ToList();
				data.Summary = issue.Summary;
				if (request.Summary is not null)
				{
					data.Summary = request.Summary;
					logger.LogInformation("Issue summary updated by user: {User} with: {Summary}", User.GetUser(), request.Summary);
				}
				data.Notes = issue.Notes;
				if (request.Notes is not null)
				{
					data.Notes = request.Notes;
					logger.LogInformation("Issue notes updated by user: {User} with: {Notes}", User.GetUser(), request.Notes);
				}
				data.ExternalIssueKey = issue.ExternalIssueKey;
				if (request.ExternalIssueKey is not null)
				{
					data.ExternalIssueKey = request.ExternalIssueKey;
					logger.LogInformation("Issue external issue key updated by user: {User} with: {ExternalIssueKey}", User.GetUser(), request.ExternalIssueKey);
				}
				data.JobIssueIds = issue.JobIssueIds?.ToList();
				if (request.JobIssueIds is not null && request.JobIssueIds.Length > 0)
				{
					HashSet<int> ids = request.JobIssueIds.ToHashSet();
					if (data.JobIssueIds is not null)
					{
						foreach (int jid in data.JobIssueIds)
						{
							ids.Add(jid);
						}
					}
					data.JobIssueIds = ids.ToList();
					logger.LogInformation("Issue job issue ids updated by user: {User} linking: {JobIssueIds}", User.GetUser(), String.Join(", ", request.JobIssueIds));
				}
				await _testDataService.UpdateTestIssueOptionalDataAsync(issue.Id, data, cancellationToken);
			}

			// Update occurences
			foreach ((string testId, List<ITestPhaseRef> phaseRefs) in resolvedPhases)
			{
				await _testDataService.UpdateTestIssueOccurrenceAsync(issue.Id, phaseRefs, cancellationToken);
				logger.LogInformation("Issue associated by user: {User} with test: {TestId} and phases: {PhaseIds}", User.GetUser(), testId, String.Join(", ", phaseRefs.Select(p => p.Id.ToString())));
			}

			return new PatchTestIssueResponse() { IssueId = issue.Id.ToString() };
		}

		/// <summary>
		/// Unlink information of a test issue
		/// </summary>
		/// <param name="issueId"></param>
		/// <param name="request"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPatch]
		[Route("/api/v3/testdata/issue/unlink")]
		[ProducesResponseType(typeof(PatchTestIssueResponse), 200)]
		public async Task<ActionResult<PatchTestIssueResponse>> UnlinkTestIssuePhaseAsync([FromQuery(Name = "Iid")] string issueId, [FromBody] PatchTestIssueRequest request, CancellationToken cancellationToken = default)
		{
			if (request is null)
			{
				return BadRequest("Missing request");
			}

			bool bUpdateOptional = request.Notes is not null || request.Summary is not null || request.ExternalIssueKey is not null || request.JobIssueIds is not null || request.ErrorFingerprints is not null;
			TestIssueId parsedIssueId;
			if (!TestIssueId.TryParse(issueId, out parsedIssueId))
			{
				return BadRequest("Bad issue id");
			}

			ITestIssue? issue = await _testDataService.FindTestIssueAsync(parsedIssueId, cancellationToken);
			if (issue is null)
			{
				return NotFound("Test issue not found");
			}

			IAuditLogChannel<TestIssueId> logger = _testDataService.GetTestIssueLogger(issue.Id);

			// Add optional info
			if (bUpdateOptional)
			{
				TestIssueOptionalData data = new TestIssueOptionalData();
				HashSet<string> fingerprints = issue.ErrorFingerprints.ToHashSet();
				if (request.ErrorFingerprints is not null && request.ErrorFingerprints.Length > 0)
				{
					foreach (string fingerprint in request.ErrorFingerprints)
					{
						fingerprints.Remove(fingerprint);
					}
					logger.LogInformation("Issue error fingerprints updated by user: {User} unlinking: {ErrorFingerprints}", User.GetUser(), String.Join(", ", request.ErrorFingerprints));
				}
				data.ErrorFingerprints = fingerprints.ToList();
				data.Summary = issue.Summary;
				if (request.Summary is not null)
				{
					data.Summary = null;
					logger.LogInformation("Issue summary reseted by user: {User}", User.GetUser());
				}
				data.Notes = issue.Notes;
				if (request.Notes is not null)
				{
					data.Notes = null;
					logger.LogInformation("Issue notes reseted by user: {User}", User.GetUser());
				}
				data.ExternalIssueKey = issue.ExternalIssueKey;
				if (request.ExternalIssueKey is not null && data.ExternalIssueKey == request.ExternalIssueKey)
				{
					data.ExternalIssueKey = null;
					logger.LogInformation("Issue external issue key reseted by user: {User}", User.GetUser());
				}
				data.JobIssueIds = issue.JobIssueIds?.ToList();
				if (data.JobIssueIds is not null && request.JobIssueIds is not null && request.JobIssueIds.Length > 0)
				{
					HashSet<int> ids = data.JobIssueIds.ToHashSet();
					foreach (int jid in request.JobIssueIds)
					{
						ids.Remove(jid);
					}
					data.JobIssueIds = ids.ToList();
					logger.LogInformation("Issue job issue ids updated by user: {User} unlinking: {JobIssueIds}", User.GetUser(), String.Join(", ", request.JobIssueIds));
				}
				await _testDataService.UpdateTestIssueOptionalDataAsync(issue.Id, data, cancellationToken);
			}

			// Update occurences
			if (request.Phases is not null && request.Phases.Length > 0)
			{
				TestPhaseId[] parsedPhaseIds = request.Phases.Where(p => TestPhaseId.TryParse(p.PhaseId, out _)).Select(p => TestPhaseId.Parse(p.PhaseId)).ToArray();
				if (parsedPhaseIds.Length > 0)
				{
					ITestIssue? updatedIssue = await _testDataService.UnlinkTestIssuePhaseAsync(issue.Id, parsedPhaseIds, cancellationToken);
					_testDataService.GetTestIssueLogger(issue.Id).LogInformation("Issue updated by user: {User} unlinking phases: {PhaseIds}", User.GetUser(), String.Join(", ", parsedPhaseIds.Select(p => p.ToString())));
					if (updatedIssue is null)
					{
						return new PatchTestIssueResponse();
					}
				}
			}

			return new PatchTestIssueResponse() { IssueId = issue.Id.ToString() };
		}

		/// <summary>
		/// Create a new issue on the external issue tracker for a test issue
		/// </summary>
		/// <param name="request"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpPost]
		[Route("/api/v3/testdata/issue/external")]
		[ProducesResponseType(typeof(CreateExternalIssueResponse), 200)]
		public async Task<ActionResult<CreateExternalIssueResponse>> CreateTestIssueExternalIssueAsync([FromBody] CreateTestIssueExternalIssueRequest request, CancellationToken cancellationToken)
		{
			if (_externalIssueService is DefaultExternalIssueService)
			{
				return NotFound();
			}

			TestIssueId parsedIssueId;
			if (!TestIssueId.TryParse(request.TestIssueId, out parsedIssueId))
			{
				return BadRequest("Bad issue id");
			}

			StreamId streamIdValue = new StreamId(request.StreamId);
			if (!_buildConfig.Value.TryGetStream(streamIdValue, out StreamConfig? streamConfig))
			{
				return NotFound(streamIdValue);
			}
			if (!streamConfig.Authorize(StreamAclAction.ViewStream, User))
			{
				return Forbid();
			}

			// ViewStream only authorizes reading this stream's data - it says nothing about which Jira project
			List<IExternalIssueProject> allowedProjects = await _externalIssueService.GetProjectsAsync(streamConfig, cancellationToken);
			IExternalIssueProject? allowedProject = allowedProjects.FirstOrDefault(p => p.Id == request.ProjectId);
			if (allowedProject == null || !allowedProject.Components.ContainsKey(request.ComponentId) || !allowedProject.IssueTypes.ContainsKey(request.IssueTypeId))
			{
				return BadRequest("Project, component, or issue type is not configured for this stream");
			}

			ITestIssue? issue = await _testDataService.FindTestIssueAsync(parsedIssueId, cancellationToken);
			if (issue is null || !await IssueBelongsToStreamAsync(issue, streamIdValue, cancellationToken))
			{
				return NotFound("Test issue not found");
			}

			if (!String.IsNullOrEmpty(issue.ExternalIssueKey))
			{
				return Conflict($"Test issue is already linked to external issue {issue.ExternalIssueKey}");
			}

			IUser? user = await _userCollection.GetUserAsync(User, cancellationToken);
			if (user == null)
			{
				return BadRequest($"Missing user for {User.GetUserId()}");
			}

			(string? key, string? url) = await _externalIssueService.CreateIssueAsync(user, User.GetExternalIssueUser(), request.Summary, request.ProjectId, request.ComponentId, request.IssueTypeId, request.Description, $"Test Issue {issue.Id}", request.HordeIssueLink, cancellationToken);

			if (key == null)
			{
				return BadRequest("Unable to create external issue");
			}

			TestIssueOptionalData data = new TestIssueOptionalData();
			data.ErrorFingerprints = issue.ErrorFingerprints.ToList();
			data.JobIssueIds = issue.JobIssueIds?.ToList();
			data.Summary = issue.Summary;
			data.Notes = issue.Notes;
			data.ExternalIssueKey = key;
			await _testDataService.UpdateTestIssueOptionalDataAsync(issue.Id, data, cancellationToken);

			_testDataService.GetTestIssueLogger(issue.Id).LogInformation("Jira issue {ExternalIssueKey} created by user: {User}", key, User.GetUser());

			return new CreateExternalIssueResponse(key, url);
		}

		/// <summary>
		/// Checks whether a test issue actually reproduced on the given stream, by cross-referencing the issue's
		/// phases against the tests known to run on that stream
		/// </summary>
		private async Task<bool> IssueBelongsToStreamAsync(ITestIssue issue, StreamId streamId, CancellationToken cancellationToken)
		{
			IReadOnlyList<ITestSessionStream> streams = await _testDataService.FindTestSessionStreamsV2Async(new[] { streamId }, cancellationToken);
			ITestSessionStream? stream = streams.Count > 0 ? streams[0] : null;
			if (stream == null)
			{
				return false;
			}
			return issue.Phases.Any(phase => stream.Tests.Contains(phase.TestId));
		}

		/// <summary>
		/// Retrieve historical information about a specific test issue
		/// </summary>
		/// <param name="testIssueId"></param>
		/// <param name="minTime">Minimum time for records to return</param>
		/// <param name="maxTime">Maximum time for records to return</param>
		/// <param name="index">Offset of the first result</param>
		/// <param name="count">Number of records to return</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Information about the requested test issue</returns>
		[HttpGet]
		[Route("/api/v3/testdata/issue/log/{testIssueId}")]
		public async Task<ActionResult> GetIssueLogHistoryAsync(string testIssueId, [FromQuery] DateTime? minTime = null, [FromQuery] DateTime? maxTime = null, [FromQuery] int index = 0, [FromQuery] int count = 50, CancellationToken cancellationToken = default)
		{
			TestIssueId issue;
			if (String.IsNullOrEmpty(testIssueId) || !TestIssueId.TryParse(testIssueId, out issue))
			{
				return BadRequest("Invalid test issue id");
			}

			Response.ContentType = "application/json";
			Response.StatusCode = 200;
			await Response.StartAsync(cancellationToken);
			await _testDataService.GetTestIssueLogger(issue).FindAsync(Response.BodyWriter, minTime, maxTime, index, count, cancellationToken);
			await Response.CompleteAsync();

			return Empty;
		}

		/// <summary>
		/// Gets latest test phase session outcomes across stream 
		/// </summary>
		/// <param name="inStreamId"></param>
		/// <param name="inPhaseId"></param>
		/// <param name="minCreateTime"></param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		[HttpGet]
		[Route("/api/v3/testdata/outcome/phases")]
		[ProducesResponseType(typeof(List<GetStreamPhaseLatestStateChainResponse>), 200)]
		public async Task<ActionResult<List<GetStreamPhaseLatestStateChainResponse>>> GetTestPhaseOutcomesCrossStreamAsync(
			[FromQuery(Name = "Sid")] string inStreamId,
			[FromQuery(Name = "Pid")] string inPhaseId,
			[FromQuery] DateTimeOffset? minCreateTime = null,
			CancellationToken cancellationToken = default)
		{
			StreamId streamId = new StreamId(inStreamId);
			if (!_buildConfig.Value.TryGetStream(streamId, out StreamConfig? streamConfig) || !streamConfig.Authorize(JobAclAction.ViewJob, User))
			{
				return Forbid();
			}
			TestPhaseId phaseId;
			if (!TestPhaseId.TryParse(inPhaseId, out phaseId))
			{
				return BadRequest("Bad phase id");
			}

			List<StreamId> chain = GetCrossStreams(streamId) ?? [streamId];

			IReadOnlyList<ITestPhaseSession> sessions = await _testDataService.FindTestPhaseSessionsV2Async(chain.ToArray(), [phaseId], minCreateTime?.UtcDateTime, cancellationToken: cancellationToken);
			List<ITestPhaseSession> sessionsByMeta = sessions.GroupBy(s => new { s.StreamId, s.Metadata })
				.Select(g => g.OrderByDescending(s => s.BuildCommitId.Order).ThenByDescending(s => s.Id.Id).First()!).ToList();
			TestSessionId[] sessionIds = sessionsByMeta.Select(s => s.SessionId).Distinct().ToArray();
			IReadOnlyList<ITestSession> testSessions = await _testDataService.FindTestSessionsV2Async(sessionIds, cancellationToken: cancellationToken);
			Dictionary<TestSessionId, ObjectId> testDataIdBySession = testSessions.GroupBy(t => t.Id).ToDictionary(g => g.Key, g => g.First().TestDataId);

			return sessionsByMeta.DistinctBy(s => s.Metadata)
				.Select(s => new GetStreamPhaseLatestStateChainResponse()
				{
					StreamId = streamId.ToString(),
					PhaseId = phaseId.ToString(),
					MetaId = s.Metadata.ToString(),
					Chain = chain.Select(c => sessionsByMeta
						.Where(sp => sp.Metadata == s.Metadata && sp.StreamId == c)
						.Select(sp => new GetTestPhaseLatestStateEntry()
						{
							StreamId = c.ToString(),
							Outcome = sp.Outcome,
							ErrorFingerprint = sp.ErrorFingerprint,
							CommitId = sp.BuildCommitId.Name,
							TestDataId = testDataIdBySession.TryGetValue(sp.SessionId, out ObjectId dataId) ? dataId.ToString() : null
						}).FirstOrDefault()
						?? new GetTestPhaseLatestStateEntry() { StreamId = c.ToString(), Outcome = TestPhaseOutcome.Unknown })
					.ToList()
				}).ToList();
		}

		private List<StreamId>? GetCrossStreams(StreamId streamId)
		{
			try
			{
				// Resolve current stream's path
				StreamConfig? currentStreamConfig;
				if (!_buildConfig.Value.TryGetStream(streamId, out currentStreamConfig))
				{
					return null;
				}

				string currentStreamPath = currentStreamConfig.Name;
				IReadOnlyList<MergeGraphBranchRef> branchRefs = _mergeGraphService.FindBranchesForStreamPath(currentStreamPath);
				if (branchRefs.Count == 0)
				{
					return null;
				}

				string botName = branchRefs[0].BotName;
				MergeChain? chain = _mergeGraphService.GetMergeChain(botName);
				if (chain == null || chain.Entries.Count == 0)
				{
					return null;
				}

				// Build StreamPath to StreamId lookup from BuildConfig
				Dictionary<string, StreamId> streamPathToId = new(StringComparer.OrdinalIgnoreCase);
				foreach (StreamConfig sc in _buildConfig.Value.Streams)
				{
					streamPathToId.TryAdd(sc.Name, sc.Id);
				}

				// Collect sibling streams
				List<StreamId> resolvedEntries = new();
				foreach (MergeChainEntry entry in chain.Entries)
				{
					if (streamPathToId.TryGetValue(entry.StreamPath, out StreamId streamPathId))
					{
						resolvedEntries.Add(streamPathId);
					}
				}

				if (resolvedEntries.Count == 0)
				{
					return null;
				}

				return resolvedEntries;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to fetch cross-stream chain for {StreamId}", streamId);
				return null;
			}
		}
	}
}
