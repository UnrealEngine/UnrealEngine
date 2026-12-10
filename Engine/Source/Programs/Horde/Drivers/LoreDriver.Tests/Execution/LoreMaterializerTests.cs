// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using HordeCommon.Rpc.Messages;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using JobDriver.Execution;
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
		[DataRow("https://lore.example.com", "lore.example.com")]
		[DataRow("http://lore.example.com", "lore.example.com")]
		[DataRow("https://lore.example.com:8080", "lore.example.com")]
		[DataRow("https://lore.example.com/api/v1", "lore.example.com")]
		[DataRow("lore.example.com", "lore.example.com")]
		[DataRow("grpc://lore.example.com", "lore.example.com")]
		[DataRow("grpcs://lore.example.com", "lore.example.com")]
		[DataRow("https://lore.example.com:443/v1/api", "lore.example.com")]
		[DataRow("lore://127.0.0.1:41337", "127.0.0.1")]
		[DataRow("lores://lore.example.com:41337/some/repo", "lore.example.com")]
		public void NormalizeServerUrl_ReturnsHostOnly(string serverUrl, string expected)
		{
			Assert.AreEqual(expected, LoreMaterializer.NormalizeServerUrl(serverUrl));
		}

		[TestMethod]
		[DynamicData(nameof(ServerUrlCombinations))]
		public void NormalizeServerUrl_Combinations_ReturnsHostOnly(string scheme, string host, string port, string path)
		{
			Assert.AreEqual(host, LoreMaterializer.NormalizeServerUrl(BuildServerUrl(scheme, host, port, path)));
		}

		#endregion

		#region GetCliServerAddress Tests

		[TestMethod]
		[DataRow("lore://127.0.0.1:41337", "lore://127.0.0.1:41337")]
		[DataRow("lores://lore.example.com:41337", "lores://lore.example.com:41337")]
		[DataRow("lores://lore.example.com", "lores://lore.example.com")]
		[DataRow("lore://127.0.0.1:41337/some/repo", "lore://127.0.0.1:41337")]
		[DataRow("LORE://127.0.0.1:41337", "lore://127.0.0.1:41337")]
		[DataRow("https://lore.example.com:8080/api", "lore.example.com")]
		[DataRow("grpcs://lore.example.com", "lore.example.com")]
		[DataRow("lore.example.com", "lore.example.com")]
		public void GetCliServerAddress_ReturnsWhatTheCliReceives(string serverUrl, string expected)
		{
			Assert.AreEqual(expected, LoreMaterializer.GetCliServerAddress(serverUrl));
		}

		[TestMethod]
		[DynamicData(nameof(ServerUrlCombinations))]
		public void GetCliServerAddress_Combinations_KeepsLoreUrlsAndReducesOthersToHost(string scheme, string host, string port, string path)
		{
			// The URI parser lower-cases the scheme
			string expectedScheme = scheme == "LORE" ? "lore" : scheme;
			string expected = expectedScheme is "lore" or "lores"
				? $"{expectedScheme}://{host}{(port.Length > 0 ? ":" + port : String.Empty)}"
				: host;
			Assert.AreEqual(expected, LoreMaterializer.GetCliServerAddress(BuildServerUrl(scheme, host, port, path)));
		}

		private static IEnumerable<object[]> ServerUrlCombinations()
		{
			foreach (string scheme in new[] { "https", "http", "grpc", "grpcs", "", "lore", "lores", "LORE" })
			{
				foreach (string host in new[] { "lore.example.com", "127.0.0.1" })
				{
					foreach (string port in new[] { "", "8080", "41337" })
					{
						foreach (string path in new[] { "", "/", "/a/b" })
						{
							// A host name with a port and no scheme parses as a URI whose scheme is the host name, and both methods return an empty string
							if (scheme.Length == 0 && port.Length > 0 && host != "127.0.0.1")
							{
								continue;
							}

							yield return new object[] { scheme, host, port, path };
						}
					}
				}
			}
		}

		private static string BuildServerUrl(string scheme, string host, string port, string path)
			=> $"{(scheme.Length > 0 ? scheme + "://" : String.Empty)}{host}{(port.Length > 0 ? ":" + port : String.Empty)}{path}";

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
		public void CurrentStateVersion_Is4()
		{
			Assert.AreEqual(4, LoreMaterializer.CurrentStateVersion, "CurrentStateVersion should be 4");
		}

		[TestMethod]
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Design", "MSTEST0032:Assertion condition is always true", Justification = "")]
		public void TransactionStatus_HasCleanAndDirty()
		{
			// Verify enum values exist and have expected int values
			Assert.AreEqual(0, (int)LoreMaterializer.TransactionStatus.Clean);
			Assert.AreEqual(1, (int)LoreMaterializer.TransactionStatus.Dirty);
		}

		[TestMethod]
		[DataRow("main@5", false, "sync main@5 --force")]
		[DataRow("main@5", true, "sync main@5 --force --reset")]
		[DataRow("abc123def", false, "sync abc123def --force")]
		[DataRow("abc123def", true, "sync abc123def --force --reset")]
		public void GetSyncArguments_BuildsCommand(string revision, bool reset, string expected)
		{
			Assert.AreEqual(expected, LoreMaterializer.GetSyncArguments(revision, reset));
		}

		[TestMethod]
		[DataRow("clone")]
		[DataRow("sync")]
		public void State_Operation_RoundTripsAsString(string operation)
		{
			LoreMaterializer.State state = new(4, LoreMaterializer.TransactionStatus.Dirty, "id", "stream", 1, 0, [], "hash", Operation: operation);

			string json = JsonSerializer.Serialize(state);
			LoreMaterializer.State? loaded = JsonSerializer.Deserialize<LoreMaterializer.State>(json);

			Assert.IsTrue(json.Contains($"\"Operation\":\"{operation}\"", StringComparison.Ordinal));
			Assert.AreEqual(operation, loaded?.Operation);
		}

		[TestMethod]
		public void State_WithoutOperation_ReadsAsMissing()
		{
			LoreMaterializer.State state = new(4, LoreMaterializer.TransactionStatus.Dirty, "id", "stream", 1, 0, [], "hash");

			string json = JsonSerializer.Serialize(state);
			LoreMaterializer.State? loaded = JsonSerializer.Deserialize<LoreMaterializer.State>(json);

			Assert.IsFalse(json.Contains("Operation", StringComparison.Ordinal));
			Assert.IsNull(loaded?.Operation);
		}

		#endregion

		private const string FileInfoUntracked = """
		{"tagName":"fileInfo","data":{"path":"untracked.txt","context":"00000000000000000000000000000000","hash":"0000000000000000000000000000000000000000000000000000000000000000","isFile":true,"isDir":false,"flagModified":false,"flagDeleted":false,"flagAdded":true,"flagConflict":false,"mode":0,"size":0,"localSize":3,"localHash":"0000000000000000000000000000000000000000000000000000000000000000","filterSize":0}}
		""";
		private const string FileInfoIgnored = """
		{"tagName":"fileInfo","data":{"path":"Logs/a.log","context":"00000000000000000000000000000000","hash":"0000000000000000000000000000000000000000000000000000000000000000","isFile":true,"isDir":false,"flagModified":false,"flagDeleted":false,"flagAdded":true,"flagConflict":false,"mode":0,"size":0,"localSize":3,"localHash":"0000000000000000000000000000000000000000000000000000000000000000","filterSize":0}}
		""";
		private const string FileInfoModified = """
		{"tagName":"fileInfo","data":{"path":"main.cpp","context":"01a1ea6a7a577441a7ed0e21ade894c6","hash":"f6b606a721263a692ced681eedcd3a77d8ad49cac062f5c48ebdbe6ce6a1b5e5","isFile":true,"isDir":false,"flagModified":true,"flagDeleted":false,"flagAdded":false,"flagConflict":false,"mode":0,"size":20,"localSize":2,"localHash":"0000000000000000000000000000000000000000000000000000000000000000","filterSize":0}}
		""";
		private const string FileInfoDeleted = """
		{"tagName":"fileInfo","data":{"path":"shared.h","context":"01a1ea6a7a577441a7ed0e1efe816b1b","hash":"9922eb79c83999fdcdaa82fbd2c4c06a3871fa61e2b1eb3e9ebd2ba221966ecb","isFile":true,"isDir":false,"flagModified":false,"flagDeleted":true,"flagAdded":false,"flagConflict":false,"mode":0,"size":20,"localSize":0,"localHash":"0000000000000000000000000000000000000000000000000000000000000000","filterSize":0}}
		""";
		private const string FileInfoDirectory = """
		{"tagName":"fileInfo","data":{"path":"Source","context":"00000000000000000000000000000000","hash":"b0167b8dac027dbdc7836c68549f170ad7bbcc711b17fea08f2c99cd4c7e237a","isFile":false,"isDir":true,"flagModified":false,"flagDeleted":false,"flagAdded":false,"flagConflict":false,"mode":0,"size":28,"localSize":0,"localHash":"0000000000000000000000000000000000000000000000000000000000000000","filterSize":0}}
		""";
		private const string FileInfoLogError = """
		{"tagName":"log","data":{"level":"error","category":0,"timestamp":1794943550365,"location":"lore_revision::relay","message":"invalid path: /tmp/out.txt"}}
		""";
		private const string FileInfoComplete = """
		{"tagName":"complete","data":{"status":0,"error":{"errorCode":0,"message":"","traceLocations":[]}}}
		""";
		private const string FileInfoCompleteFailed = """
		{"tagName":"complete","data":{"status":4,"error":{"errorCode":4,"message":"invalid path: /tmp/out.txt","traceLocations":[{"file":"path.rs","line":1307,"column":14,"context":""}]}}}
		""";

		[TestMethod]
		[DataRow(FileInfoUntracked, new[] { "untracked.txt" }, DisplayName = "Untracked file")]
		[DataRow(FileInfoIgnored, new[] { "Logs/a.log" }, DisplayName = "Ignored file")]
		[DataRow(FileInfoModified, new string[0], DisplayName = "Tracked file that is modified")]
		[DataRow(FileInfoDeleted, new string[0], DisplayName = "Tracked file that is deleted locally")]
		[DataRow(FileInfoDirectory, new string[0], DisplayName = "Directory")]
		[DataRow(FileInfoLogError, new string[0], DisplayName = "Log event")]
		[DataRow("Not JSON at all", new string[0], DisplayName = "Line that is not JSON")]
		[DataRow("{ broken json", new string[0], DisplayName = "Line that starts like JSON and is not")]
		[DataRow("[1, 2]", new string[0], DisplayName = "Line that is not an object")]
		[DataRow("", new string[0], DisplayName = "No output for a missing path")]
		public void ParseFileInfo_ReportsOnlyFilesTheRevisionDoesNotHold(string output, string[] expected)
		{
			CollectionAssert.AreEqual(expected, LoreMaterializer.ParseFileInfo(output).AddedFiles);
		}

		[TestMethod]
		public void ParseFileInfo_MixedOutputInAnyOrder_ReturnsTheAddedFilesAndTheStatus()
		{
			string output = String.Join("\r\n", FileInfoModified, "warning: something else", FileInfoUntracked, FileInfoDirectory, FileInfoLogError, FileInfoDeleted, FileInfoIgnored, FileInfoComplete);

			LoreMaterializer.LoreFileInfoResult result = LoreMaterializer.ParseFileInfo(output);

			CollectionAssert.AreEqual(new[] { "untracked.txt", "Logs/a.log" }, result.AddedFiles);
			Assert.AreEqual(0, result.Status);
			Assert.AreEqual(String.Empty, result.Error);
		}

		[TestMethod]
		public void ParseFileInfo_CompleteWithFailure_ReturnsTheStatusAndMessage()
		{
			LoreMaterializer.LoreFileInfoResult result = LoreMaterializer.ParseFileInfo(String.Join("\n", FileInfoLogError, FileInfoCompleteFailed));

			Assert.AreEqual(4, result.Status);
			Assert.AreEqual("invalid path: /tmp/out.txt", result.Error);
			Assert.AreEqual(0, result.AddedFiles.Count);
		}

		[TestMethod]
		public void ParseFileInfo_NoCompleteEvent_HasNoStatus()
		{
			Assert.IsNull(LoreMaterializer.ParseFileInfo(FileInfoUntracked).Status);
		}

		[TestMethod]
		public async Task PreserveTrackedFiles_Swfs_TakesEveryFileOutOfTheSet_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer("/test/workspace", "test-id");
			materializer.Mode = LoreVfsMode.Swfs;
			HashSet<FileReference> files = [new FileReference("/test/workspace/a.txt"), new FileReference("/elsewhere/b.txt")];

			int count = await materializer.PreserveTrackedFilesAsync(files, s_logger, CancellationToken.None);

			Assert.AreEqual(2, count);
			Assert.AreEqual(0, files.Count);
		}

		[TestMethod]
		public async Task PreserveTrackedFiles_NoFilesInWorkspace_LeavesSetAndRunsNothing_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer("/test/workspace", "test-id");
			List<string> commands = [];
			materializer.OnCommand = commands.Add;
			HashSet<FileReference> files = [new FileReference("/elsewhere/b.txt")];

			int count = await materializer.PreserveTrackedFilesAsync(files, s_logger, CancellationToken.None);

			Assert.AreEqual(0, count);
			Assert.AreEqual(1, files.Count);
			Assert.AreEqual(0, commands.Count);
		}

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

				// Act - conform syncs to the branch head; without a repository configured the sync
				// fails, but only after the state (including ViewHash) has been persisted
				await Assert.ThrowsExactlyAsync<WorkspaceMaterializationException>(() => materializer.ConformAsync(false, CancellationToken.None));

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

				// Act - conform syncs to the branch head; without a repository configured the sync
				// fails, but only after the state (including ViewHash) has been persisted
				await Assert.ThrowsExactlyAsync<WorkspaceMaterializationException>(() => materializer.ConformAsync(false, CancellationToken.None));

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

		#region GetCliRevision Tests

		private const string Signature = "a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2";

		[TestMethod]
		[DataRow(IWorkspaceMaterializer.LatestChangeNumber, null, null, "main@HEAD")]
		[DataRow(IWorkspaceMaterializer.LatestChangeNumber, null, "release", "release@HEAD")]
		[DataRow(IWorkspaceMaterializer.LatestChangeNumber, "451126", null, "main@HEAD")]
		[DataRow(IWorkspaceMaterializer.LatestChangeNumber, Signature, "release", "release@HEAD")]
		[DataRow(451126, "451126", null, "main@451126")]
		[DataRow(451126, "451126", "release", "release@451126")]
		[DataRow(123, Signature, null, Signature)]
		[DataRow(123, Signature, "release", Signature)]
		[DataRow(12345, null, null, "main@12345")]
		[DataRow(12345, "", "release", "release@12345")]
		[DataRow(12345, null, "", "main@12345")]
		public void GetCliRevision_Table(int changeNum, string? revisionHash, string? branch, string expected)
		{
			Assert.AreEqual(expected, LoreMaterializer.GetCliRevision(changeNum, revisionHash, branch));
		}

		[TestMethod]
		[DataRow(0, null, null)]
		[DataRow(-1, "", "main")]
		public void GetCliRevision_NothingUsable_Throws(int changeNum, string? revisionHash, string? branch)
		{
			Assert.ThrowsExactly<WorkspaceMaterializationException>(() => LoreMaterializer.GetCliRevision(changeNum, revisionHash, branch));
		}

		[TestMethod]
		public void GetCliRevision_LatestChangeNumber_ReturnsBranchHead()
		{
			Assert.AreEqual("main@HEAD", LoreMaterializer.GetCliRevision(IWorkspaceMaterializer.LatestChangeNumber, null, null));
			Assert.AreEqual("release@HEAD", LoreMaterializer.GetCliRevision(IWorkspaceMaterializer.LatestChangeNumber, null, "release"));
		}

		[TestMethod]
		public void GetCliRevision_LatestChangeNumber_IgnoresRevisionHash()
		{
			// A conform syncs the branch head even when the workspace message carries a stale revision
			Assert.AreEqual("main@HEAD", LoreMaterializer.GetCliRevision(IWorkspaceMaterializer.LatestChangeNumber, "451126", null));
		}

		[TestMethod]
		public void GetCliRevision_HashRevision_PassedRaw()
		{
			string hash = "a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2";
			Assert.AreEqual(hash, LoreMaterializer.GetCliRevision(123, hash, null));
			// The branch does not qualify a hash - a hash may live on any branch
			Assert.AreEqual(hash, LoreMaterializer.GetCliRevision(123, hash, "release"));
		}

		[TestMethod]
		public void GetCliRevision_NumericRevision_QualifiedByBranch()
		{
			// Revision numbers are per-branch, so the CLI needs the branch to resolve them
			Assert.AreEqual("main@451126", LoreMaterializer.GetCliRevision(451126, "451126", null));
			Assert.AreEqual("release@451126", LoreMaterializer.GetCliRevision(451126, "451126", "release"));
		}

		[TestMethod]
		public void GetCliRevision_LegacyNumericRevision_DoesNotThrow()
		{
			// The server now sends a revision signature, so a bare number means the job was created
			// before commit identity moved off the per-branch number. Accepting it is DELIBERATE:
			// rejecting a number would turn every replay of such a job into a hard lease failure.
			// The caller logs a warning naming the branch the number is resolved against.
			//
			// This test exists because the method's own remarks used to say the opposite - that once
			// identity moved to the signature this should require one and throw on a number. Do not
			// "fix" it to throw.
			Assert.AreEqual("main@451126", LoreMaterializer.GetCliRevision(451126, "451126", null));

			string hash = "a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2";
			Assert.AreEqual(hash, LoreMaterializer.GetCliRevision(451126, hash, "release"), "a signature wins over the change number and is not branch-qualified");
		}

		[TestMethod]
		public void GetCliRevision_EmptyHashWithChangeNumber_UsesChangeNumber()
		{
			Assert.AreEqual("main@12345", LoreMaterializer.GetCliRevision(12345, null, null));
			Assert.AreEqual("release@12345", LoreMaterializer.GetCliRevision(12345, String.Empty, "release"));
		}

		[TestMethod]
		public void GetCliRevision_NoUsableRevision_Throws()
		{
			Assert.ThrowsExactly<WorkspaceMaterializationException>(() => LoreMaterializer.GetCliRevision(0, null, null));
			Assert.ThrowsExactly<WorkspaceMaterializationException>(() => LoreMaterializer.GetCliRevision(-1, String.Empty, "main"));
		}

		#endregion

		#region Workspace Validity Tests

		[TestMethod]
		public void HasKnownMetadataDir_RecognizesEitherCliGeneration()
		{
			// The CLI's metadata directory renamed across generations (".urc", then ".lore" since
			// 0.8.x). Recognizing only one makes every conform and job sync silently degrade to a
			// full clean clone - the workspace looks invalid and gets wiped.
			string tempDir = Path.Combine(Path.GetTempPath(), "lore-materializer-test-" + Guid.NewGuid().ToString("N"));
			try
			{
				using LoreMaterializer materializer = CreateMaterializer(tempDir, "marker-test");
				string syncDir = materializer.SyncDir.FullName;

				// No metadata dir: not a repository
				Directory.CreateDirectory(syncDir);
				Assert.IsFalse(materializer.HasKnownMetadataDir(), "Empty workspace should not be a valid repository");

				// ".lore" (CLI 0.8.x and later): valid
				Directory.CreateDirectory(Path.Combine(syncDir, ".lore"));
				Assert.IsTrue(materializer.HasKnownMetadataDir(), "Workspace with .lore should be a valid repository");

				// ".urc" alone (older CLI generations): still valid
				Directory.Delete(Path.Combine(syncDir, ".lore"));
				Directory.CreateDirectory(Path.Combine(syncDir, ".urc"));
				Assert.IsTrue(materializer.HasKnownMetadataDir(), "Workspace with .urc should be a valid repository");
			}
			finally
			{
				if (Directory.Exists(tempDir))
				{
					Directory.Delete(tempDir, true);
				}
			}
		}

		[TestMethod]
		public async Task IsValidLoreRepositoryAsync_CliUnavailable_FallsBackToMetadataDirAsync()
		{
			// The CLI probe is the authority; when the CLI cannot run at all, validity falls back
			// to the metadata directory check rather than condemning the workspace to a re-clone.
			string tempDir = Path.Combine(Path.GetTempPath(), "lore-materializer-test-" + Guid.NewGuid().ToString("N"));
			try
			{
				string missingCli = Path.Combine(tempDir, "no-such-lore");
				using LoreMaterializer materializer = CreateMaterializer(tempDir, "probe-test", missingCli);
				string syncDir = materializer.SyncDir.FullName;

				// No workspace directory at all: invalid without running anything
				Assert.IsFalse(await materializer.IsValidLoreRepositoryAsync(CancellationToken.None), "Missing workspace should not be a valid repository");

				// CLI unavailable, no metadata dir: invalid
				Directory.CreateDirectory(syncDir);
				Assert.IsFalse(await materializer.IsValidLoreRepositoryAsync(CancellationToken.None), "Empty workspace should not be a valid repository");

				// CLI unavailable, metadata dir present: fallback accepts it
				Directory.CreateDirectory(Path.Combine(syncDir, ".lore"));
				Assert.IsTrue(await materializer.IsValidLoreRepositoryAsync(CancellationToken.None), "Fallback should accept a workspace with a metadata dir");
			}
			finally
			{
				if (Directory.Exists(tempDir))
				{
					Directory.Delete(tempDir, true);
				}
			}
		}

		#endregion

		#region Helper Methods

		private static LoreMaterializer CreateMaterializer(string dirPath = "/test/workspace", string identifier = "test-workspace", string? loreExecutablePath = null)
		{
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Identifier = identifier,
				Stream = "/Test/Main"
			};

			LoreMaterializerOptions options = new LoreMaterializerOptions(dirPath, workspace, loreExecutablePath: loreExecutablePath);
			return new LoreMaterializer(options, s_tracer, s_logger);
		}

		#endregion
	}
}
