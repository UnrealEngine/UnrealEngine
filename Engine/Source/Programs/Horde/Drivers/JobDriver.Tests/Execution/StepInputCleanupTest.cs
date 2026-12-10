// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Jobs;
using Horde.Common.Rpc;
using HordeCommon.Rpc.Messages;
using HordeCommon.Rpc.Tasks;
using JobDriver.Execution;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using OpenTelemetry.Trace;

namespace JobDriver.Tests.Execution
{
	/// <summary>
	/// Test executor that exposes the internal _extractedStepInputFiles field for testing
	/// </summary>
	class StepInputCleanupTestExecutor : JobExecutor
	{
		public const string Name = "StepInput";
		public StepInputCleanupTestExecutor()
			: base(new JobExecutorOptions(null!, null!, [], default, default, default, default, default, new RpcJobOptions { Executor = Name, Container = new RpcJobContainerOptions() }), SimpleTestExecutor.NoOpTracer, NullLogger.Instance)
		{
		}

		// This executor exists specifically to exercise the cleanup/delete path.
		protected override bool ShouldTrackStepInputs => true;

		public override Task InitializeAsync(RpcBeginBatchResponse batch, ILogger logger, CancellationToken cancellationToken)
		{
			return Task.CompletedTask;
		}

		public override Task<JobStepOutcome> RunAsync(JobStepInfo step, ILogger logger, CancellationToken cancellationToken)
		{
			return Task.FromResult(JobStepOutcome.Success);
		}

		protected override Task<bool> SetupAsync(JobStepInfo step, ILogger logger, CancellationToken cancellationToken)
		{
			return Task.FromResult(true);
		}

		protected override Task<bool> ExecuteAsync(JobStepInfo step, ILogger logger, CancellationToken cancellationToken)
		{
			return Task.FromResult(true);
		}

		/// <summary>
		/// Simulate adding extracted step input files
		/// </summary>
		public void SimulateExtractedFiles(IEnumerable<FileReference> files)
		{
			foreach (FileReference file in files)
			{
				_extractedStepInputFiles.Add(file);
			}
		}
	}

	[TestClass]
	public class StepInputCleanupTest
	{
		private DirectoryReference? _testDir;
		private ILogger<StepInputCleanupTest>? _logger;

		[TestInitialize]
		public void Setup()
		{
			// Create a unique temp directory for each test
			_testDir = DirectoryReference.Combine(new DirectoryReference(Path.GetTempPath()), $"horde-test-{Guid.NewGuid():N}");
			Directory.CreateDirectory(_testDir.FullName);

			using ILoggerFactory loggerFactory = LoggerFactory.Create(builder =>
			{
				builder.SetMinimumLevel(LogLevel.Debug);
				builder.AddSimpleConsole(options => { options.SingleLine = true; });
			});

			_logger = loggerFactory.CreateLogger<StepInputCleanupTest>();
		}

		[TestCleanup]
		public void Cleanup()
		{
			if (_testDir != null && Directory.Exists(_testDir.FullName))
			{
				try
				{
					Directory.Delete(_testDir.FullName, true);
				}
				catch
				{
					// Ignore cleanup errors
				}
			}
		}

		[TestMethod]
		public async Task TestStepInputFilesTrackedAsync()
		{
			// Arrange
			using StepInputCleanupTestExecutor executor = new();

			// Create test files
			FileReference file1 = FileReference.Combine(_testDir!, "input1.txt");
			FileReference file2 = FileReference.Combine(_testDir!, "input2.txt");
			await File.WriteAllTextAsync(file1.FullName, "test content 1");
			await File.WriteAllTextAsync(file2.FullName, "test content 2");

			// Act - Simulate files being extracted from step inputs
			executor.SimulateExtractedFiles(new[] { file1, file2 });

			// Assert - Verify files are tracked
			HashSet<FileReference> trackedFiles = executor._extractedStepInputFiles;
			Assert.HasCount(2, trackedFiles);
			Assert.Contains(file1, trackedFiles);
			Assert.Contains(file2, trackedFiles);
		}

		[TestMethod]
		public async Task TestStepInputFilesCleanedUpAsync()
		{
			// Arrange
			using StepInputCleanupTestExecutor executor = new();

			// Create test files
			FileReference file1 = FileReference.Combine(_testDir!, "artifact_input1.dat");
			FileReference file2 = FileReference.Combine(_testDir!, "artifact_input2.dat");
			FileReference file3 = FileReference.Combine(_testDir!, "should_remain.txt");

			await File.WriteAllTextAsync(file1.FullName, "artifact 1");
			await File.WriteAllTextAsync(file2.FullName, "artifact 2");
			await File.WriteAllTextAsync(file3.FullName, "this should not be deleted");

			// Simulate files being extracted from step inputs
			executor.SimulateExtractedFiles(new[] { file1, file2 });

			// Act - Call FinalizeAsync which should clean up tracked files
			await executor.FinalizeAsync(_logger!, CancellationToken.None);

			// Assert - Verify tracked files are deleted and untracked files remain
			Assert.IsFalse(File.Exists(file1.FullName), "file1 should have been deleted");
			Assert.IsFalse(File.Exists(file2.FullName), "file2 should have been deleted");
			Assert.IsTrue(File.Exists(file3.FullName), "file3 should still exist");

			// Verify the tracking set is cleared
			HashSet<FileReference> trackedFiles = executor._extractedStepInputFiles;
			Assert.HasCount(0, trackedFiles, "Tracked files should be cleared after cleanup");
		}

		[TestMethod]
		public async Task TestCleanupHandlesMissingFilesAsync()
		{
			// Arrange
			using StepInputCleanupTestExecutor executor = new();

			// Create one file, but track two (one doesn't exist)
			FileReference existingFile = FileReference.Combine(_testDir!, "exists.txt");
			FileReference missingFile = FileReference.Combine(_testDir!, "missing.txt");

			await File.WriteAllTextAsync(existingFile.FullName, "exists");

			executor.SimulateExtractedFiles(new[] { existingFile, missingFile });

			// Act - FinalizeAsync should handle missing files gracefully
			await executor.FinalizeAsync(_logger!, CancellationToken.None);

			// Assert - Should complete without exceptions
			Assert.IsFalse(File.Exists(existingFile.FullName), "Existing file should be deleted");
			Assert.IsFalse(File.Exists(missingFile.FullName), "Missing file should not cause errors");

			HashSet<FileReference> trackedFiles = executor._extractedStepInputFiles;
			Assert.HasCount(0, trackedFiles);
		}

		[TestMethod]
		public async Task TestCleanupHandlesReadOnlyFilesAsync()
		{
			// Arrange
			using StepInputCleanupTestExecutor executor = new();

			// Create a read-only file
			FileReference readOnlyFile = FileReference.Combine(_testDir!, "readonly.txt");
			await File.WriteAllTextAsync(readOnlyFile.FullName, "read-only content");

			FileInfo fileInfo = new FileInfo(readOnlyFile.FullName);
			fileInfo.IsReadOnly = true;

			executor.SimulateExtractedFiles(new[] { readOnlyFile });

			// Act - FinalizeAsync should handle read-only files using FileUtils.ForceDeleteFile
			await executor.FinalizeAsync(_logger!, CancellationToken.None);

			// Assert - Read-only file should be deleted
			Assert.IsFalse(File.Exists(readOnlyFile.FullName), "Read-only file should be deleted using ForceDeleteFile");

			HashSet<FileReference> trackedFiles = executor._extractedStepInputFiles;
			Assert.HasCount(0, trackedFiles);
		}

		[TestMethod]
		public async Task TestMultipleBatchCleanupAsync()
		{
			// Arrange
			using StepInputCleanupTestExecutor executor = new();

			// Simulate files from multiple steps in a batch
			List<FileReference> allFiles = new();
			for (int i = 0; i < 10; i++)
			{
				FileReference file = FileReference.Combine(_testDir!, $"step_input_{i}.txt");
				await File.WriteAllTextAsync(file.FullName, $"content {i}");
				allFiles.Add(file);
			}

			executor.SimulateExtractedFiles(allFiles);

			// Verify all files exist before cleanup
			Assert.IsTrue(allFiles.All(f => File.Exists(f.FullName)), "All files should exist before cleanup");

			// Act
			await executor.FinalizeAsync(_logger!, CancellationToken.None);

			// Assert - All files should be cleaned up
			Assert.IsTrue(allFiles.All(f => !File.Exists(f.FullName)), "All files should be deleted after cleanup");

			HashSet<FileReference> trackedFiles = executor._extractedStepInputFiles;
			Assert.HasCount(0, trackedFiles);
		}

		/// <summary>
		/// Mock materializer for testing tracked file filtering and dirty file marking
		/// </summary>
		class MockMaterializerWithTracking : IWorkspaceMaterializer
		{
			private readonly DirectoryReference _syncDir;
			private readonly HashSet<FileReference> _trackedFiles = new();

			/// <summary>Files this materializer preserved (and would mark dirty) on the last PreserveTrackedFilesAsync call.</summary>
			public List<FileReference> MarkedDirtyFiles { get; } = new();

			public MockMaterializerWithTracking(DirectoryReference syncDir)
			{
				_syncDir = syncDir;
			}

			public void AddTrackedFile(FileReference file)
			{
				_trackedFiles.Add(file);
			}

			public string Name => "MockMaterializer";
			public DirectoryReference SyncDir => _syncDir;
			public DirectoryReference BaseDir => _syncDir;
			public string Identifier => "mock-id";
			public IReadOnlyDictionary<string, string> EnvironmentVariables => new Dictionary<string, string>();
			public bool IsPerforceWorkspace => false;
			public ILogger GetLogger(ILogger logger) => logger;
			public void Dispose() { }

			public Task SyncAsync(int changeNum, int shelveChangeNum, JobDriver.Execution.SyncOptions options, CancellationToken cancellationToken)
				=> Task.CompletedTask;
			public Task FinalizeAsync(CancellationToken cancellationToken) => Task.CompletedTask;
			public Task ConformAsync(bool removeUntrackedFiles, CancellationToken cancellationToken) => Task.CompletedTask;

			public Task<int> PreserveTrackedFilesAsync(HashSet<FileReference> files, ILogger logger, CancellationToken cancellationToken)
			{
				List<FileReference> preserved = files.Where(_trackedFiles.Contains).ToList();
				files.ExceptWith(preserved);
				MarkedDirtyFiles.AddRange(preserved);
				return Task.FromResult(preserved.Count);
			}
		}

		/// <summary>
		/// Test executor that exposes WorkspaceExecutor's FilterExtractedFilesAsync logic
		/// </summary>
		class WorkspaceExecutorTestWrapper : WorkspaceExecutor
		{
			public WorkspaceExecutorTestWrapper(MockMaterializerWithTracking materializer, string method = "cleanupStepInputs=true")
				: base(new JobExecutorOptions(null!, null!, [], default, default, default, default, default, new RpcJobOptions { Executor = Name, Container = new RpcJobContainerOptions() }), materializer, null, new RpcAgentWorkspace { Method = method }, TracerProvider.Default.GetTracer("Test"), NullLogger.Instance)
			{
			}

			/// <summary>Exposes the protected feature-flag property for assertions.</summary>
			public bool CleanupEnabled => ShouldTrackStepInputs;

			public async Task<int> TestFilterExtractedFilesAsync(IEnumerable<FileReference> extractedFiles)
			{
				// Simulate extracted files
				foreach (FileReference file in extractedFiles)
				{
					_extractedStepInputFiles.Add(file);
				}

				int beforeCount = _extractedStepInputFiles.Count;
				await FilterExtractedFilesAsync(NullLogger.Instance, CancellationToken.None);
				int afterCount = _extractedStepInputFiles.Count;

				return beforeCount - afterCount; // Return number of filtered files
			}
		}

		[TestMethod]
		public async Task TestTrackedFilesAreFilteredFromCleanupAsync()
		{
			// Arrange
			DirectoryReference syncDir = DirectoryReference.Combine(_testDir!, "workspace");
			Directory.CreateDirectory(syncDir.FullName);

			using MockMaterializerWithTracking materializer = new(syncDir);

			// Create files: some tracked in SCM, some not
			FileReference trackedFile1 = FileReference.Combine(syncDir, "tracked1.cpp");
			FileReference trackedFile2 = FileReference.Combine(syncDir, "tracked2.h");
			FileReference untrackedFile = FileReference.Combine(syncDir, "artifact.dat");

			await File.WriteAllTextAsync(trackedFile1.FullName, "tracked source");
			await File.WriteAllTextAsync(trackedFile2.FullName, "tracked header");
			await File.WriteAllTextAsync(untrackedFile.FullName, "artifact data");

			// Mark files as tracked in the mock materializer
			materializer.AddTrackedFile(trackedFile1);
			materializer.AddTrackedFile(trackedFile2);

			using WorkspaceExecutorTestWrapper executor = new(materializer);

			// Act - Simulate temp storage extraction and filtering
			int filteredCount = await executor.TestFilterExtractedFilesAsync(new[] { trackedFile1, trackedFile2, untrackedFile });

			// Assert
			Assert.AreEqual(2, filteredCount, "Two tracked files should be filtered from cleanup");
			Assert.Contains(untrackedFile, executor._extractedStepInputFiles, "Untracked file should remain in cleanup list");
			Assert.DoesNotContain(trackedFile1, executor._extractedStepInputFiles, "Tracked file1 should be removed from cleanup list");
			Assert.DoesNotContain(trackedFile2, executor._extractedStepInputFiles, "Tracked file2 should be removed from cleanup list");

			// The executor must drive the materializer's preserve/mark-dirty path for the tracked files
			CollectionAssert.AreEquivalent(new[] { trackedFile1, trackedFile2 }, materializer.MarkedDirtyFiles, "Preserved files should be marked for restoration");
		}

		[TestMethod]
		public async Task TestCleanupDisabledPreservesAllFilesAsync()
		{
			// Arrange
			DirectoryReference syncDir = DirectoryReference.Combine(_testDir!, "workspace");
			Directory.CreateDirectory(syncDir.FullName);

			using MockMaterializerWithTracking materializer = new(syncDir);

			FileReference artifact1 = FileReference.Combine(syncDir, "artifact1.bin");
			FileReference artifact2 = FileReference.Combine(syncDir, "artifact2.bin");
			await File.WriteAllTextAsync(artifact1.FullName, "data1");
			await File.WriteAllTextAsync(artifact2.FullName, "data2");

			// Feature flag off (no cleanupStepInputs in the method string)
			using WorkspaceExecutorTestWrapper executor = new(materializer, method: "");

			// Assert the flag gate reports disabled
			Assert.IsFalse(executor.CleanupEnabled, "Cleanup should be disabled when the flag is absent");

			// Act - even if files were somehow tracked, the disabled gate means FinalizeAsync deletes nothing
			executor._extractedStepInputFiles.Add(artifact1);
			executor._extractedStepInputFiles.Add(artifact2);
			await executor.FinalizeAsync(NullLogger.Instance, CancellationToken.None);

			// Assert - the extracted files are still on disk (not deleted) and the materializer was not asked to preserve
			Assert.IsTrue(File.Exists(artifact1.FullName), "artifact1 must not be deleted when cleanup is disabled");
			Assert.IsTrue(File.Exists(artifact2.FullName), "artifact2 must not be deleted when cleanup is disabled");
			Assert.AreEqual(0, materializer.MarkedDirtyFiles.Count, "Materializer should not be invoked when cleanup is disabled");
		}

		[TestMethod]
		public async Task TestAllUntrackedFilesRemainInCleanupListAsync()
		{
			// Arrange
			DirectoryReference syncDir = DirectoryReference.Combine(_testDir!, "workspace");
			Directory.CreateDirectory(syncDir.FullName);

			using MockMaterializerWithTracking materializer = new(syncDir);

			FileReference artifact1 = FileReference.Combine(syncDir, "artifact1.bin");
			FileReference artifact2 = FileReference.Combine(syncDir, "artifact2.bin");

			await File.WriteAllTextAsync(artifact1.FullName, "data1");
			await File.WriteAllTextAsync(artifact2.FullName, "data2");

			// Don't mark any files as tracked

			using WorkspaceExecutorTestWrapper executor = new(materializer);

			// Act
			int filteredCount = await executor.TestFilterExtractedFilesAsync(new[] { artifact1, artifact2 });

			// Assert
			Assert.AreEqual(0, filteredCount, "No files should be filtered");
			Assert.AreEqual(2, executor._extractedStepInputFiles.Count, "Both artifacts should remain for cleanup");
		}

		[TestMethod]
		public async Task TestEmptyExtractedFilesListAsync()
		{
			// Arrange
			DirectoryReference syncDir = DirectoryReference.Combine(_testDir!, "workspace");
			Directory.CreateDirectory(syncDir.FullName);

			using MockMaterializerWithTracking materializer = new(syncDir);
			using WorkspaceExecutorTestWrapper executor = new(materializer);

			// Act - Filter with no extracted files
			int filteredCount = await executor.TestFilterExtractedFilesAsync(Array.Empty<FileReference>());

			// Assert
			Assert.AreEqual(0, filteredCount, "No files to filter");
			Assert.AreEqual(0, executor._extractedStepInputFiles.Count, "List should be empty");
		}
	}
}
