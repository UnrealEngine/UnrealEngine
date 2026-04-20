// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Analytics;
using EpicGames.Analytics.PerformanceTrends;
using EpicGames.Horde.PerformanceTrends;
using HordeServer.PerformanceTrends;
using HordeServer.PerformanceTrends.Responses;
using HordeServer.Streams;
using HordeServer.Users;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.Options;
using Moq;

namespace HordeServer.Epic.EpicSandbox.Tests.PerformanceTrends
{
	[TestClass]
	public class PerformanceTrendsControllerTests
	{
		private Mock<IPerformanceTrendsService> _mockService = null!;
		private Mock<IPerformanceBudgetCollection> _mockBudgetCollection = null!;
		private Mock<IUserCollection> _mockUserCollection = null!;
		private Mock<IOptionsSnapshot<BuildConfig>> _mockBuildConfig = null!;
		private PerformanceTrendsController _controller = null!;

		[TestInitialize]
		public void Setup()
		{
			_mockService = new Mock<IPerformanceTrendsService>();
			_mockBudgetCollection = new Mock<IPerformanceBudgetCollection>();
			_mockUserCollection = new Mock<IUserCollection>();
			_mockBuildConfig = new Mock<IOptionsSnapshot<BuildConfig>>();
			_mockBuildConfig.Setup(x => x.Value).Returns(new BuildConfig());

			_controller = new PerformanceTrendsController(
				_mockService.Object,
				_mockBudgetCollection.Object,
				_mockUserCollection.Object,
				_mockBuildConfig.Object);
		}

		#region -- GetPerformanceMetricsAsync Tests --

		[TestMethod]
		public async Task GetPerformanceMetricsAsync_ReturnsOkWithTelemetryAsync()
		{
			// Arrange
			List<PerformanceTrendTelemetry> expectedTelemetry = new List<PerformanceTrendTelemetry>();
			_mockService.Setup(s => s.GetPerformanceSummaryRecordsAsync(
				It.IsAny<PerformanceTrendFilter>(),
				It.Is<string>(t => t == "KeyStats"),
				It.IsAny<CancellationToken>()))
				.ReturnsAsync(expectedTelemetry);

			// Act
			IActionResult result = await _controller.GetPerformanceMetricsAsync("KeyStats");

			// Assert
			Assert.IsInstanceOfType(result, typeof(OkObjectResult));
		}

		[TestMethod]
		public async Task GetPerformanceMetricsAsync_PassesCorrectFilterToServiceAsync()
		{
			// Arrange
			PerformanceTrendFilter capturedFilter = default;
			_mockService.Setup(s => s.GetPerformanceSummaryRecordsAsync(
				It.IsAny<PerformanceTrendFilter>(),
				It.IsAny<string>(),
				It.IsAny<CancellationToken>()))
				.Callback<PerformanceTrendFilter, string, CancellationToken>((f, t, c) => capturedFilter = f)
				.ReturnsAsync(new List<PerformanceTrendTelemetry>());

			// Act
			await _controller.GetPerformanceMetricsAsync(
				type: "KeyStats",
				count: 500,
				testProject: "TestProject1",
				testIdentity: "TestIdentity1",
				platforms: new[] { "Windows" },
				streams: new[] { "++Fortnite+Main" },
				startCommitIdOrdered: 10000,
				endCommitIdOrdered: 20000);

			// Assert
			Assert.AreEqual(500, capturedFilter.RecordCount);
			Assert.AreEqual("TestProject1", capturedFilter.TestProject);
			Assert.AreEqual("TestIdentity1", capturedFilter.TestIdentity);
			Assert.AreEqual("++Fortnite+Main", capturedFilter.ComputedStreams![0]);
			Assert.AreEqual("Windows", capturedFilter.Platforms![0]);
			Assert.AreEqual(10000, capturedFilter.MinChangelist);
			Assert.AreEqual(20000, capturedFilter.MaxChangelist);
		}

		[TestMethod]
		public async Task GetPerformanceMetricsAsync_WithNullOptionalParams_DoesNotSetFiltersAsync()
		{
			// Arrange
			PerformanceTrendFilter capturedFilter = default;
			_mockService.Setup(s => s.GetPerformanceSummaryRecordsAsync(
				It.IsAny<PerformanceTrendFilter>(),
				It.IsAny<string>(),
				It.IsAny<CancellationToken>()))
				.Callback<PerformanceTrendFilter, string, CancellationToken>((f, t, c) => capturedFilter = f)
				.ReturnsAsync(new List<PerformanceTrendTelemetry>());

			// Act
			await _controller.GetPerformanceMetricsAsync(type: "KeyStats");

			// Assert
			Assert.IsNull(capturedFilter.TestProject);
			Assert.IsNull(capturedFilter.TestIdentity);
			Assert.IsNull(capturedFilter.ComputedStreams);
			Assert.IsNull(capturedFilter.Platforms);
			Assert.IsNull(capturedFilter.MinChangelist);
			Assert.IsNull(capturedFilter.MaxChangelist);
		}

		[TestMethod]
		public async Task GetPerformanceMetricsAsync_WithEmptyPlatformArray_DoesNotSetPlatformAsync()
		{
			// Arrange
			PerformanceTrendFilter capturedFilter = default;
			_mockService.Setup(s => s.GetPerformanceSummaryRecordsAsync(
				It.IsAny<PerformanceTrendFilter>(),
				It.IsAny<string>(),
				It.IsAny<CancellationToken>()))
				.Callback<PerformanceTrendFilter, string, CancellationToken>((f, t, c) => capturedFilter = f)
				.ReturnsAsync(new List<PerformanceTrendTelemetry>());

			// Act
			await _controller.GetPerformanceMetricsAsync(type: "KeyStats", platforms: Array.Empty<string>());

			// Assert
			Assert.IsNull(capturedFilter.Platforms);
		}

		[TestMethod]
		public async Task GetPerformanceMetricsAsync_WithMultiplePlatforms_UsesFirstPlatformOnlyAsync()
		{
			// Arrange
			PerformanceTrendFilter capturedFilter = default;
			_mockService.Setup(s => s.GetPerformanceSummaryRecordsAsync(
				It.IsAny<PerformanceTrendFilter>(),
				It.IsAny<string>(),
				It.IsAny<CancellationToken>()))
				.Callback<PerformanceTrendFilter, string, CancellationToken>((f, t, c) => capturedFilter = f)
				.ReturnsAsync(new List<PerformanceTrendTelemetry>());

			// Act
			await _controller.GetPerformanceMetricsAsync(type: "KeyStats", platforms: new[] { "Windows", "Linux" });

			// Assert
			Assert.AreEqual("Windows", capturedFilter.Platforms?[0]);
		}

		#endregion -- GetPerformanceMetricsAsync Tests --

		#region -- GetPerformanceTestProjectsAsync Tests --

		[TestMethod]
		public async Task GetPerformanceTestProjectsAsync_ReturnsTestProjectResponsesAsync()
		{
			// Arrange
			_mockService.Setup(s => s.GetPerformanceTrendTestProjectsAsync(
				It.IsAny<bool>(),
				It.IsAny<CancellationToken>()))
				.ReturnsAsync(new List<PerformanceTrendTelemetry>());

			// Act
			List<TestProjectResponse> result = await _controller.GetPerformanceTestProjectsAsync();

			// Assert
			Assert.IsNotNull(result);
			Assert.AreEqual(0, result.Count);
		}

		[TestMethod]
		public async Task GetPerformanceTestProjectsAsync_PassesExcludeOrphanedFlagAsync()
		{
			// Arrange
			bool capturedExcludeFlag = false;
			_mockService.Setup(s => s.GetPerformanceTrendTestProjectsAsync(
				It.IsAny<bool>(),
				It.IsAny<CancellationToken>()))
				.Callback<bool, CancellationToken>((exclude, ct) => capturedExcludeFlag = exclude)
				.ReturnsAsync(new List<PerformanceTrendTelemetry>());

			// Act
			await _controller.GetPerformanceTestProjectsAsync(excludeOrphanedSummaryTypes: false);

			// Assert
			Assert.IsFalse(capturedExcludeFlag);
		}

		[TestMethod]
		public async Task GetPerformanceTestProjectsAsync_DefaultsToExcludeOrphanedAsync()
		{
			// Arrange
			bool capturedExcludeFlag = false;
			_mockService.Setup(s => s.GetPerformanceTrendTestProjectsAsync(
				It.IsAny<bool>(),
				It.IsAny<CancellationToken>()))
				.Callback<bool, CancellationToken>((exclude, ct) => capturedExcludeFlag = exclude)
				.ReturnsAsync(new List<PerformanceTrendTelemetry>());

			// Act
			await _controller.GetPerformanceTestProjectsAsync();

			// Assert
			Assert.IsTrue(capturedExcludeFlag);
		}

		#endregion -- GetPerformanceTestProjectsAsync Tests --

		#region -- GetPlatformsAsync Tests --

		[TestMethod]
		public async Task GetPlatformsAsync_WithValidSummaryType_ReturnsPlatformsAsync()
		{
			// Arrange
			_mockService.Setup(s => s.GetPerformanceSummaryPlatformsAsync(
				It.IsAny<PerformanceTrendFilter>(),
				It.IsAny<CancellationToken>()))
				.ReturnsAsync(new List<PerformanceTrendTelemetry>
				{
					new KeyStatTelemetryRecord { Platform = "Windows", ComputedStream = "++Fortnite+Main" },
					new KeyStatTelemetryRecord { Platform = "Linux", ComputedStream = "++Fortnite+Main" }
				});

			// Act
			ActionResult<List<TestProjectPlatformResponse>> result = await _controller.GetPlatformsAsync("KeyStats");

			// Assert
			Assert.IsNotNull(result.Value);
			Assert.AreEqual(1, result.Value.Count); // Grouped by stream
			CollectionAssert.AreEquivalent(new[] { "Windows", "Linux" }, result.Value[0].Platforms);
		}

		[TestMethod]
		public async Task GetPlatformsAsync_WithValidSummaryType_AndMultiStream_ReturnsPlatformsAsync()
		{
			// Arrange
			_mockService.Setup(s => s.GetPerformanceSummaryPlatformsAsync(
				It.IsAny<PerformanceTrendFilter>(),
				It.IsAny<CancellationToken>()))
				.ReturnsAsync(new List<PerformanceTrendTelemetry>
				{
					new KeyStatTelemetryRecord { Platform = "Windows", ComputedStream = "++Fortnite+Main" },
					new KeyStatTelemetryRecord { Platform = "Windows", ComputedStream = "++Fortnite+Release" },
					new KeyStatTelemetryRecord { Platform = "Linux", ComputedStream = "++Fortnite+Release" }
				});

			// Act
			ActionResult<List<TestProjectPlatformResponse>> result = await _controller.GetPlatformsAsync("KeyStats");

			// Assert
			Assert.IsNotNull(result.Value);
			Assert.AreEqual(2, result.Value.Count); // Grouped by stream
			CollectionAssert.AreEquivalent(new[] { "Windows" }, result.Value[0].Platforms);
			Assert.IsTrue(result.Value[1].Platforms.Contains("Windows") && result.Value[1].Platforms.Contains("Linux"));

		}

		[TestMethod]
		public async Task GetPlatformsAsync_WithEmptySummaryType_ReturnsBadRequestAsync()
		{
			// Act
			ActionResult<List<TestProjectPlatformResponse>> result = await _controller.GetPlatformsAsync("");

			// Assert
			Assert.IsInstanceOfType(result.Result, typeof(BadRequestObjectResult));
		}

		[TestMethod]
		public async Task GetPlatformsAsync_PassesCorrectFilterToServiceAsync()
		{
			// Arrange
			PerformanceTrendFilter capturedFilter = default;
			_mockService.Setup(s => s.GetPerformanceSummaryPlatformsAsync(
				It.IsAny<PerformanceTrendFilter>(),
				It.IsAny<CancellationToken>()))
				.Callback<PerformanceTrendFilter, CancellationToken>((f, c) => capturedFilter = f)
				.ReturnsAsync(new List<PerformanceTrendTelemetry>());

			// Act
			await _controller.GetPlatformsAsync(
				metricSummaryType: "KeyStats",
				testProject: "TestProject1",
				testIdentity: "TestIdentity1",
				testTypes: new[] { "PerfTest" });

			// Assert
			Assert.AreEqual("KeyStats", capturedFilter.SummaryName);
			Assert.AreEqual("TestProject1", capturedFilter.TestProject);
			Assert.AreEqual("TestIdentity1", capturedFilter.TestIdentity);
			Assert.AreEqual("PerfTest", capturedFilter.TestTypes![0]);
		}

		[TestMethod]
		public async Task GetPlatformsAsync_ResponseContainsCorrectOwningTestProjectAsync()
		{
			// Arrange
			_mockService.Setup(s => s.GetPerformanceSummaryPlatformsAsync(
				It.IsAny<PerformanceTrendFilter>(),
				It.IsAny<CancellationToken>()))
				.ReturnsAsync(new List<PerformanceTrendTelemetry>
				{
					new KeyStatTelemetryRecord { Platform = "Windows", ComputedStream = "++Fortnite+Main" }
				});

			// Act
			ActionResult<List<TestProjectPlatformResponse>> result = await _controller.GetPlatformsAsync(
				metricSummaryType: "KeyStats",
				testProject: "TestProject1",
				testIdentity: "TestIdentity1");

			// Assert
			Assert.IsNotNull(result.Value);
			Assert.AreEqual(1, result.Value.Count);
			Assert.AreEqual("KeyStats", result.Value[0].OwningTestProject.SummaryType);
			Assert.AreEqual("TestProject1", result.Value[0].OwningTestProject.TestName);
			Assert.AreEqual("TestIdentity1", result.Value[0].OwningTestProject.TestIdentity);
			CollectionAssert.Contains(result.Value[0].Platforms, "Windows");
		}

		#endregion -- GetPlatformsAsync Tests --

		#region -- GetCommitsAsync Tests --

		[TestMethod]
		public async Task GetCommitsAsync_WithValidSummaryType_ReturnsCommitsAsync()
		{
			// Arrange
			_mockService.Setup(s => s.GetPerformanceSummaryCommitsAsync(
				It.IsAny<PerformanceTrendFilter>(),
				It.IsAny<CancellationToken>()))
				.ReturnsAsync(new List<PerformanceTrendTelemetry>
				{
					new KeyStatTelemetryRecord { CommitIdOrdered = 10000, ComputedStream = "++Fortnite+Main" },
					new KeyStatTelemetryRecord { CommitIdOrdered = 10001, ComputedStream = "++Fortnite+Main" },
					new KeyStatTelemetryRecord { CommitIdOrdered = 10002, ComputedStream = "++Fortnite+Main" }
				});

			// Act
			ActionResult<List<TestProjectCommitResponse>> result = await _controller.GetCommitsAsync("KeyStats");

			// Assert
			Assert.IsNotNull(result.Value);
			Assert.AreEqual(1, result.Value.Count); // Grouped by stream
			CollectionAssert.AreEquivalent(new[] { 10000, 10001, 10002 }, result.Value[0].CommitIds);
		}

		[TestMethod]
		public async Task GetCommitsAsync_WithValidSummaryType_AndMultiStream_ReturnsCommitsAsync()
		{
			// Arrange
			_mockService.Setup(s => s.GetPerformanceSummaryCommitsAsync(
				It.IsAny<PerformanceTrendFilter>(),
				It.IsAny<CancellationToken>()))
				.ReturnsAsync(new List<PerformanceTrendTelemetry>
				{
					new KeyStatTelemetryRecord { CommitIdOrdered = 10000, ComputedStream = "++Fortnite+Main" },
					new KeyStatTelemetryRecord { CommitIdOrdered = 10001, ComputedStream = "++Fortnite+Release" },
					new KeyStatTelemetryRecord { CommitIdOrdered = 10002, ComputedStream = "++Fortnite+Release" }
				});

			// Act
			ActionResult<List<TestProjectCommitResponse>> result = await _controller.GetCommitsAsync("KeyStats");

			// Assert
			Assert.IsNotNull(result.Value);
			Assert.AreEqual(2, result.Value.Count); // Grouped by stream
			CollectionAssert.AreEquivalent(new[] { 10000 }, result.Value[0].CommitIds);
			CollectionAssert.AreEquivalent(new[] { 10001, 10002 }, result.Value[1].CommitIds);
		}

		[TestMethod]
		public async Task GetCommitsAsync_WithEmptySummaryType_ReturnsBadRequestAsync()
		{
			// Act
			ActionResult<List<TestProjectCommitResponse>> result = await _controller.GetCommitsAsync("");

			// Assert
			Assert.IsInstanceOfType(result.Result, typeof(BadRequestObjectResult));
		}

		[TestMethod]
		public async Task GetCommitsAsync_PassesCorrectFilterToServiceAsync()
		{
			// Arrange
			PerformanceTrendFilter capturedFilter = default;
			_mockService.Setup(s => s.GetPerformanceSummaryCommitsAsync(
				It.IsAny<PerformanceTrendFilter>(),
				It.IsAny<CancellationToken>()))
				.Callback<PerformanceTrendFilter, CancellationToken>((f, c) => capturedFilter = f)
				.ReturnsAsync(new List<PerformanceTrendTelemetry>());

			// Act
			await _controller.GetCommitsAsync(
				metricSummaryType: "KeyStats",
				testProject: "TestProject1",
				testIdentity: "TestIdentity1",
				platforms: ["Windows"]);

			// Assert
			Assert.AreEqual("KeyStats", capturedFilter.SummaryName);
			Assert.AreEqual("TestProject1", capturedFilter.TestProject);
			Assert.AreEqual("TestIdentity1", capturedFilter.TestIdentity);
			Assert.AreEqual("Windows", capturedFilter.Platforms![0]);
		}

		[TestMethod]
		public async Task GetCommitsAsync_ResponseContainsCorrectOwningTestProjectPlatformAsync()
		{
			// Arrange
			_mockService.Setup(s => s.GetPerformanceSummaryCommitsAsync(
				It.IsAny<PerformanceTrendFilter>(),
				It.IsAny<CancellationToken>()))
				.ReturnsAsync(new List<PerformanceTrendTelemetry>
				{
					new KeyStatTelemetryRecord { CommitIdOrdered = 12345, ComputedStream = "++Fortnite+Main" }
				});

			// Act
			ActionResult<List<TestProjectCommitResponse>> result = await _controller.GetCommitsAsync(
				metricSummaryType: "KeyStats",
				testProject: "TestProject1",
				testIdentity: "TestIdentity1",
				platforms: ["Windows"]);

			// Assert
			Assert.IsNotNull(result.Value);
			Assert.AreEqual(1, result.Value.Count);
			TestProjectCommitResponse response = result.Value[0];
			Assert.AreEqual("KeyStats", response.OwningTestProject.SummaryType);
			Assert.AreEqual("TestProject1", response.OwningTestProject.TestName);
			Assert.AreEqual("TestIdentity1", response.OwningTestProject.TestIdentity);
			CollectionAssert.Contains(response.CommitIds, 12345);
		}

		#endregion -- GetCommitsAsync Tests --

		#region -- GetPerformanceTrendTypes Tests --

		[TestMethod]
		public void GetPerformanceTrendTypes_ReturnsTypes()
		{
			// Arrange
			_mockService.Setup(s => s.GetPerformanceTrendTypes())
				.Returns(new List<string> { "KeyStats", "FrameTime" });

			// Act
			ActionResult<List<string>> result = _controller.GetPerformanceTrendTypes();

			// Assert
			Assert.IsNotNull(result.Value);
			Assert.AreEqual(2, result.Value.Count);
			Assert.AreEqual("KeyStats", result.Value[0]);
			Assert.AreEqual("FrameTime", result.Value[1]);
		}

		[TestMethod]
		public void GetPerformanceTrendTypes_WhenNoTypes_ReturnsEmptyList()
		{
			// Arrange
			_mockService.Setup(s => s.GetPerformanceTrendTypes())
				.Returns(new List<string>());

			// Act
			ActionResult<List<string>> result = _controller.GetPerformanceTrendTypes();

			// Assert
			Assert.IsNotNull(result.Value);
			Assert.AreEqual(0, result.Value.Count);
		}

		#endregion -- GetPerformanceTrendTypes Tests --
	}
}
