// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using HordeCommon.Rpc.Messages;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using OpenTelemetry.Trace;
using LoreDriver.Execution;

namespace LoreDriver.Tests.Execution
{
	[TestClass]
	public class LoreMaterializerTests
	{
		private static readonly TracerProvider s_tracerProvider = OpenTelemetry.Sdk.CreateTracerProviderBuilder().Build();
		private static readonly Tracer s_tracer = s_tracerProvider.GetTracer("LoreDriver.Tests");
		private static readonly ILogger<LoreMaterializer> s_logger = NullLogger<LoreMaterializer>.Instance;

		#region Property Tests

		[TestMethod]
		public void Name_ReturnsLore()
		{
			// Arrange
			using LoreMaterializer materializer = CreateMaterializer();

			// Act
			string name = materializer.Name;

			// Assert
			Assert.AreEqual("Lore", name);
		}

		[TestMethod]
		public void IsPerforceWorkspace_ReturnsFalse()
		{
			// Arrange
			using LoreMaterializer materializer = CreateMaterializer();

			// Act
			bool isPerforce = materializer.IsPerforceWorkspace;

			// Assert
			Assert.IsFalse(isPerforce);
		}

		[TestMethod]
		public void SyncDir_ReturnsWorkspaceDir()
		{
			// Arrange
			using LoreMaterializer materializer = CreateMaterializer("/test/workspace", "test-id");

			// Act
			string syncDir = materializer.SyncDir.FullName;

			// Assert
			Assert.IsTrue(syncDir.Contains("test-id", StringComparison.Ordinal), "SyncDir should contain workspace identifier");
			Assert.IsTrue(syncDir.EndsWith("Sync", StringComparison.Ordinal) || syncDir.Contains("Sync", StringComparison.Ordinal), "SyncDir should be the Sync subdirectory");
		}

		[TestMethod]
		public void BaseDir_ReturnsMetadataDir()
		{
			// Arrange
			using LoreMaterializer materializer = CreateMaterializer("/test/workspace", "test-id");

			// Act
			string baseDir = materializer.BaseDir.FullName;

			// Assert
			Assert.IsTrue(baseDir.Contains("test-id", StringComparison.Ordinal), "BaseDir should contain workspace identifier");
		}

		[TestMethod]
		public void Identifier_MatchesWorkspaceIdentifier()
		{
			// Arrange
			string expectedId = "my-workspace-id";
			using LoreMaterializer materializer = CreateMaterializer("/test", expectedId);

			// Act
			string identifier = materializer.Identifier;

			// Assert
			Assert.AreEqual(expectedId, identifier);
		}

		#endregion

		#region TypeName Constant Tests

		[TestMethod]
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Design", "MSTEST0032:Assertion condition is always true", Justification = "")]
		public void TypeName_IsLore()
		{
			// Assert
			Assert.AreEqual("Lore", LoreMaterializer.TypeName);
		}

		#endregion

		#region NormalizeServerUrl Tests

		[TestMethod]
		public void NormalizeServerUrl_StripsProtocol_Https()
		{
			// Act
			string result = LoreMaterializer.NormalizeServerUrl("https://lore.example.com");

			// Assert
			Assert.AreEqual("lore.example.com", result);
		}

		[TestMethod]
		public void NormalizeServerUrl_StripsProtocol_Http()
		{
			// Act
			string result = LoreMaterializer.NormalizeServerUrl("http://lore.example.com");

			// Assert
			Assert.AreEqual("lore.example.com", result);
		}

		[TestMethod]
		public void NormalizeServerUrl_StripsPort()
		{
			// Act
			string result = LoreMaterializer.NormalizeServerUrl("https://lore.example.com:8080");

			// Assert
			Assert.AreEqual("lore.example.com", result);
		}

		[TestMethod]
		public void NormalizeServerUrl_StripsPath()
		{
			// Act
			string result = LoreMaterializer.NormalizeServerUrl("https://lore.example.com/api/v1");

			// Assert
			Assert.AreEqual("lore.example.com", result);
		}

		[TestMethod]
		public void NormalizeServerUrl_HandlesHostnameOnly()
		{
			// Act
			string result = LoreMaterializer.NormalizeServerUrl("lore.example.com");

			// Assert
			Assert.AreEqual("lore.example.com", result);
		}

		[TestMethod]
		public void NormalizeServerUrl_HandlesGrpcProtocol()
		{
			// Act
			string result = LoreMaterializer.NormalizeServerUrl("grpc://lore.example.com");

			// Assert
			Assert.AreEqual("lore.example.com", result);
		}

		[TestMethod]
		public void NormalizeServerUrl_HandlesGrpcsProtocol()
		{
			// Act
			string result = LoreMaterializer.NormalizeServerUrl("grpcs://lore.example.com");

			// Assert
			Assert.AreEqual("lore.example.com", result);
		}

		[TestMethod]
		public void NormalizeServerUrl_HandlesComplexUrl()
		{
			// Act
			string result = LoreMaterializer.NormalizeServerUrl("https://lore.example.com:443/v1/api");

			// Assert
			Assert.AreEqual("lore.example.com", result);
		}

		#endregion

		#region RedactArguments Tests

		[TestMethod]
		public void RedactArguments_HidesToken()
		{
			// Arrange
			string args = "login server.com --token-type api-key --token super-secret-key-12345 --no-browser";

			// Act
			string result = LoreMaterializer.RedactArguments(args);

			// Assert
			Assert.IsFalse(result.Contains("super-secret-key-12345", StringComparison.Ordinal), "Token should be redacted");
			Assert.IsTrue(result.Contains("[REDACTED]", StringComparison.Ordinal), "Should contain [REDACTED] placeholder");
			Assert.IsTrue(result.Contains("--token ", StringComparison.Ordinal), "Should preserve --token flag name");
			Assert.IsTrue(result.Contains("--token-type api-key", StringComparison.Ordinal), "Should preserve --token-type value (not sensitive)");
		}

		[TestMethod]
		public void RedactArguments_HidesLegacyApiKey()
		{
			// Arrange
			string args = "login server.com --api-key super-secret-key-12345 --no-browser";

			// Act
			string result = LoreMaterializer.RedactArguments(args);

			// Assert
			Assert.IsFalse(result.Contains("super-secret-key-12345", StringComparison.Ordinal), "API key should be redacted");
			Assert.IsTrue(result.Contains("[REDACTED]", StringComparison.Ordinal), "Should contain [REDACTED] placeholder");
			Assert.IsTrue(result.Contains("--api-key", StringComparison.Ordinal), "Should preserve --api-key flag name");
		}

		[TestMethod]
		public void RedactArguments_RedactsFullLoginCommandLine()
		{
			// Mirrors the exact command lines built by LoginAsync, with the secret inline.
			// (Production passes the secret via the LORE_API_KEY environment variable, so this
			// is the worst case - e.g. if a shell ever expanded the variable before logging.)
			string unixArgs = "'lore login --debug lore.example.com --token-type api-key --token secret-token-value --no-browser'";
			string windowsArgs = "\"lore.exe\" login --debug lore.example.com --token-type api-key --token secret-token-value --no-browser";

			// Act
			string unixResult = LoreMaterializer.RedactArguments(unixArgs);
			string windowsResult = LoreMaterializer.RedactArguments(windowsArgs);

			// Assert
			Assert.IsFalse(unixResult.Contains("secret-token-value", StringComparison.Ordinal), "Token should be redacted in Unix command line");
			Assert.IsTrue(unixResult.Contains("--token [REDACTED]", StringComparison.Ordinal), "Unix command line should contain redaction placeholder");
			Assert.IsFalse(windowsResult.Contains("secret-token-value", StringComparison.Ordinal), "Token should be redacted in Windows command line");
			Assert.IsTrue(windowsResult.Contains("--token [REDACTED]", StringComparison.Ordinal), "Windows command line should contain redaction placeholder");
		}

		[TestMethod]
		public void RedactArguments_PreservesOtherArgs()
		{
			// Arrange
			string args = "repository clone server.com/repo /path/to/dir --token secret --revision abc123";

			// Act
			string result = LoreMaterializer.RedactArguments(args);

			// Assert
			Assert.IsTrue(result.Contains("repository clone", StringComparison.Ordinal), "Should preserve command");
			Assert.IsTrue(result.Contains("server.com/repo", StringComparison.Ordinal), "Should preserve repo URL");
			Assert.IsTrue(result.Contains("/path/to/dir", StringComparison.Ordinal), "Should preserve path");
			Assert.IsTrue(result.Contains("--revision abc123", StringComparison.Ordinal), "Should preserve revision");
		}

		[TestMethod]
		public void RedactArguments_HandlesNoApiKey()
		{
			// Arrange
			string args = "sync --force --reset";

			// Act
			string result = LoreMaterializer.RedactArguments(args);

			// Assert
			Assert.AreEqual(args, result, "Should return unchanged when no API key");
		}

		#endregion

		#region State Tests

		[TestMethod]
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Design", "MSTEST0032:Assertion condition is always true", Justification = "")]
		public void CurrentStateVersion_Is3()
		{
			Assert.AreEqual(3, LoreMaterializer.CurrentStateVersion, "CurrentStateVersion should be 3");
		}

		[TestMethod]
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Design", "MSTEST0032:Assertion condition is always true", Justification = "")]
		public void TransactionStatus_HasCleanAndDirty()
		{
			// Verify enum values exist and have expected int values
			Assert.AreEqual(0, (int)LoreMaterializer.TransactionStatus.Clean);
			Assert.AreEqual(1, (int)LoreMaterializer.TransactionStatus.Dirty);
		}

		#endregion

		#region Dispose Tests

		[TestMethod]
		public void Dispose_DoesNotThrow()
		{
			// Arrange
			LoreMaterializer materializer = CreateMaterializer();

			// Act & Assert - Should not throw
			materializer.Dispose();
		}

		[TestMethod]
		public void Dispose_CanBeCalledMultipleTimes()
		{
			// Arrange
			LoreMaterializer materializer = CreateMaterializer();

			// Act & Assert - Should not throw on multiple calls
			materializer.Dispose();
			materializer.Dispose();
		}

		#endregion

		#region GetLogger Tests

		[TestMethod]
		public void GetLogger_ReturnsInputLogger()
		{
			// Arrange
			using LoreMaterializer materializer = CreateMaterializer();
			ILogger inputLogger = NullLogger.Instance;

			// Act
			ILogger result = materializer.GetLogger(inputLogger);

			// Assert - Lore returns logger as-is (no Perforce metadata wrapper)
			Assert.AreSame(inputLogger, result);
		}

		#endregion

		#region ComputeViewHash Tests

		[TestMethod]
		public void ComputeViewHash_EmptyList_ReturnsEmptyString()
		{
			// Act
			string hash = LoreMaterializer.ComputeViewHash(Array.Empty<string>());

			// Assert
			Assert.AreEqual(String.Empty, hash);
		}

		[TestMethod]
		public void ComputeViewHash_SingleEntry_ReturnsSha256Hex()
		{
			// Act
			string hash = LoreMaterializer.ComputeViewHash(new[] { "Engine/..." });

			// Assert
			Assert.IsFalse(String.IsNullOrEmpty(hash), "Hash should not be empty");
			Assert.AreEqual(64, hash.Length, "SHA256 hex string should be 64 characters");
			Assert.IsTrue(System.Text.RegularExpressions.Regex.IsMatch(hash, "^[0-9A-F]+$"), "Hash should be uppercase hex");
		}

		[TestMethod]
		public void ComputeViewHash_SameEntries_ReturnsSameHash()
		{
			// Arrange
			string[] entries1 = { "Engine/...", "!Engine/Intermediate/..." };
			string[] entries2 = { "Engine/...", "!Engine/Intermediate/..." };

			// Act
			string hash1 = LoreMaterializer.ComputeViewHash(entries1);
			string hash2 = LoreMaterializer.ComputeViewHash(entries2);

			// Assert
			Assert.AreEqual(hash1, hash2, "Identical view entries should produce identical hashes");
		}

		[TestMethod]
		public void ComputeViewHash_DifferentEntries_ReturnsDifferentHash()
		{
			// Arrange
			string[] entries1 = { "Engine/..." };
			string[] entries2 = { "Engine/...", "!Engine/Intermediate/..." };

			// Act
			string hash1 = LoreMaterializer.ComputeViewHash(entries1);
			string hash2 = LoreMaterializer.ComputeViewHash(entries2);

			// Assert
			Assert.AreNotEqual(hash1, hash2, "Different view entries should produce different hashes");
		}

		[TestMethod]
		public void ComputeViewHash_OrderMatters()
		{
			// Arrange
			string[] entries1 = { "A/...", "B/..." };
			string[] entries2 = { "B/...", "A/..." };

			// Act
			string hash1 = LoreMaterializer.ComputeViewHash(entries1);
			string hash2 = LoreMaterializer.ComputeViewHash(entries2);

			// Assert
			Assert.AreNotEqual(hash1, hash2, "Entry order should affect hash");
		}

		#endregion

		#region State ViewHash Persistence Tests

		[TestMethod]
		public async Task State_ViewHash_PersistedAndLoadedCorrectlyAsync()
		{
			// Arrange - create materializer with a real temp directory so state I/O works
			string tempDir = Path.Combine(Path.GetTempPath(), "LoreMaterializerTests_" + Guid.NewGuid().ToString("N"));
			try
			{
				string[] viewEntries = { "Engine/...", "!Engine/Intermediate/..." };
				RpcAgentWorkspace workspace = new RpcAgentWorkspace
				{
					Identifier = "state-test",
					Stream = "/Test/Main"
				};
				workspace.View.AddRange(viewEntries);

				LoreMaterializerOptions options = new LoreMaterializerOptions(tempDir, workspace);
				using LoreMaterializer materializer = new LoreMaterializer(options, s_tracer, s_logger);

				string expectedHash = LoreMaterializer.ComputeViewHash(viewEntries);

				// Act - trigger a state save via ConformAsync (doesn't need Lore binary)
				await materializer.ConformAsync(false, CancellationToken.None);

				// Assert - load state and verify ViewHash was persisted
				LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(CancellationToken.None);
				Assert.IsNotNull(state, "State should be persisted after ConformAsync");
				Assert.AreEqual(expectedHash, state.ViewHash, "ViewHash should match computed hash of view entries");
			}
			finally
			{
				if (Directory.Exists(tempDir))
				{
					Directory.Delete(tempDir, recursive: true);
				}
			}
		}

		[TestMethod]
		public async Task State_ViewHash_NullWhenNoViewEntriesAsync()
		{
			// Arrange - workspace with empty view
			string tempDir = Path.Combine(Path.GetTempPath(), "LoreMaterializerTests_" + Guid.NewGuid().ToString("N"));
			try
			{
				RpcAgentWorkspace workspace = new RpcAgentWorkspace
				{
					Identifier = "state-empty-view-test",
					Stream = "/Test/Main"
				};
				// No view entries added

				LoreMaterializerOptions options = new LoreMaterializerOptions(tempDir, workspace);
				using LoreMaterializer materializer = new LoreMaterializer(options, s_tracer, s_logger);

				// Act
				await materializer.ConformAsync(false, CancellationToken.None);

				// Assert
				LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(CancellationToken.None);
				Assert.IsNotNull(state, "State should be persisted");
				Assert.AreEqual(String.Empty, state.ViewHash, "ViewHash should be empty string for empty view");
			}
			finally
			{
				if (Directory.Exists(tempDir))
				{
					Directory.Delete(tempDir, recursive: true);
				}
			}
		}

		#endregion

		#region Helper Methods

		private static LoreMaterializer CreateMaterializer(string dirPath = "/test/workspace", string identifier = "test-workspace")
		{
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Identifier = identifier,
				Stream = "/Test/Main"
			};

			LoreMaterializerOptions options = new LoreMaterializerOptions(dirPath, workspace);
			return new LoreMaterializer(options, s_tracer, s_logger);
		}

		#endregion
	}
}
