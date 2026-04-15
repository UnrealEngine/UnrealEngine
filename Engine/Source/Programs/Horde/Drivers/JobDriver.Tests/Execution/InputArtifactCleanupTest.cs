// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Jobs;
using JobDriver.Execution;
using Horde.Common.Rpc;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using OpenTelemetry.Trace;
using HordeCommon.Rpc.Tasks;

namespace JobDriver.Tests.Execution
{
	/// <summary>
	/// Test executor that exposes the internal _extractedInputArtifactFiles field for testing
	/// </summary>
	class InputArtifactCleanupTestExecutor : JobExecutor
	{
		public InputArtifactCleanupTestExecutor(JobExecutorOptions options)
			: base(options, TracerProvider.Default.GetTracer("Test"), NullLogger.Instance)
		{
		}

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
		/// Simulate adding extracted input artifact files
		/// </summary>
		public void SimulateExtractedFiles(IEnumerable<FileReference> files)
		{
			foreach (FileReference file in files)
			{
				_extractedInputArtifactFiles.Add(file);
			}
		}
	}

	[TestClass]
	public class InputArtifactCleanupTest
	{
		private DirectoryReference? _testDir;
		private ILogger<InputArtifactCleanupTest>? _logger;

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

			_logger = loggerFactory.CreateLogger<InputArtifactCleanupTest>();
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
		public async Task TestInputArtifactFilesTrackedAsync()
		{
			// Arrange
			JobExecutorOptions options = new JobExecutorOptions(
				null!,
				_testDir!,
				null,
				default,
				default,
				default,
				new RpcJobOptions()
			);

			using InputArtifactCleanupTestExecutor executor = new(options);

			// Create test files
			FileReference file1 = FileReference.Combine(_testDir!, "input1.txt");
			FileReference file2 = FileReference.Combine(_testDir!, "input2.txt");
			await File.WriteAllTextAsync(file1.FullName, "test content 1");
			await File.WriteAllTextAsync(file2.FullName, "test content 2");

			// Act - Simulate files being extracted from input artifacts
			executor.SimulateExtractedFiles(new[] { file1, file2 });

			// Assert - Verify files are tracked
			HashSet<FileReference> trackedFiles = executor._extractedInputArtifactFiles;
			Assert.HasCount(2, trackedFiles);
			Assert.Contains(file1, trackedFiles);
			Assert.Contains(file2, trackedFiles);
		}

		[TestMethod]
		public async Task TestInputArtifactFilesCleanedUpAsync()
		{
			// Arrange
			JobExecutorOptions options = new JobExecutorOptions(
				null!,
				_testDir!,
				null,
				default,
				default,
				default,
				new RpcJobOptions()
			);

			using InputArtifactCleanupTestExecutor executor = new(options);

			// Create test files
			FileReference file1 = FileReference.Combine(_testDir!, "artifact_input1.dat");
			FileReference file2 = FileReference.Combine(_testDir!, "artifact_input2.dat");
			FileReference file3 = FileReference.Combine(_testDir!, "should_remain.txt");

			await File.WriteAllTextAsync(file1.FullName, "artifact 1");
			await File.WriteAllTextAsync(file2.FullName, "artifact 2");
			await File.WriteAllTextAsync(file3.FullName, "this should not be deleted");

			// Simulate files being extracted from input artifacts
			executor.SimulateExtractedFiles(new[] { file1, file2 });

			// Act - Call FinalizeAsync which should clean up tracked files
			await executor.FinalizeAsync(_logger!, CancellationToken.None);

			// Assert - Verify tracked files are deleted and untracked files remain
			Assert.IsFalse(File.Exists(file1.FullName), "file1 should have been deleted");
			Assert.IsFalse(File.Exists(file2.FullName), "file2 should have been deleted");
			Assert.IsTrue(File.Exists(file3.FullName), "file3 should still exist");

			// Verify the tracking set is cleared
			HashSet<FileReference> trackedFiles = executor._extractedInputArtifactFiles;
			Assert.HasCount(0, trackedFiles, "Tracked files should be cleared after cleanup");
		}

		[TestMethod]
		public async Task TestCleanupHandlesMissingFilesAsync()
		{
			// Arrange
			JobExecutorOptions options = new JobExecutorOptions(
				null!,
				_testDir!,
				null,
				default,
				default,
				default,
				new RpcJobOptions()
			);

			using InputArtifactCleanupTestExecutor executor = new(options);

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

			HashSet<FileReference> trackedFiles = executor._extractedInputArtifactFiles;
			Assert.HasCount(0, trackedFiles);
		}

		[TestMethod]
		public async Task TestCleanupHandlesReadOnlyFilesAsync()
		{
			// Arrange
			JobExecutorOptions options = new JobExecutorOptions(
				null!,
				_testDir!,
				null,
				default,
				default,
				default,
				new RpcJobOptions()
			);

			using InputArtifactCleanupTestExecutor executor = new(options);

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

			HashSet<FileReference> trackedFiles = executor._extractedInputArtifactFiles;
			Assert.HasCount(0, trackedFiles);
		}

		[TestMethod]
		public async Task TestMultipleBatchCleanupAsync()
		{
			// Arrange
			JobExecutorOptions options = new JobExecutorOptions(
				null!,
				_testDir!,
				null,
				default,
				default,
				default,
				new RpcJobOptions()
			);

			using InputArtifactCleanupTestExecutor executor = new(options);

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

			HashSet<FileReference> trackedFiles = executor._extractedInputArtifactFiles;
			Assert.HasCount(0, trackedFiles);
		}
	}
}
