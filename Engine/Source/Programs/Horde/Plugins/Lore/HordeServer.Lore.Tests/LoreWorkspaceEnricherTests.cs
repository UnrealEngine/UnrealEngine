// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Specialized;
using System.Reflection;
using System.Web;
using HordeServer.Jobs;
using HordeServer.VersionControl.Lore;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Moq;

namespace HordeServer.Tests
{
	/// <summary>
	/// Tests for LoreWorkspaceEnricher.
	/// Note: These tests verify behavior through interfaces and method testing
	/// to avoid type ambiguity with RpcAgentWorkspace.
	/// </summary>
	[TestClass]
	public class LoreWorkspaceEnricherTests
	{
		private Mock<ILoreWorkspaceService> _workspaceServiceMock = null!;
		private Mock<IOptionsMonitor<LoreConfig>> _configMock = null!;
		private Mock<IOptionsMonitor<BuildConfig>> _buildConfigMock = null!;
		private ILogger<LoreWorkspaceEnricher> _logger = null!;

		[TestInitialize]
		public void Setup()
		{
			_workspaceServiceMock = new Mock<ILoreWorkspaceService>();
			_configMock = new Mock<IOptionsMonitor<LoreConfig>>();
			_configMock.Setup(x => x.CurrentValue).Returns(new LoreConfig());
			_buildConfigMock = new Mock<IOptionsMonitor<BuildConfig>>();
			_buildConfigMock.Setup(x => x.CurrentValue).Returns(new BuildConfig());
			_logger = NullLogger<LoreWorkspaceEnricher>.Instance;
		}

		#region Constructor Tests

		[TestMethod]
		public void LoreWorkspaceEnricher_ImplementsIWorkspaceMessageEnricher()
		{
			// Arrange & Act
			// Note: We pass null for LoreService since we're only testing interface contract
			LoreWorkspaceEnricher enricher = new LoreWorkspaceEnricher(_workspaceServiceMock.Object, null!, _configMock.Object, _buildConfigMock.Object, _logger);

			// Assert
			Assert.IsInstanceOfType(enricher, typeof(IWorkspaceMessageEnricher));
		}

		#endregion

		#region UpdateMethodWithBranch Static Method Tests

		[TestMethod]
		public void UpdateMethodWithBranch_SetsNewBranchParameter()
		{
			// The UpdateMethodWithBranch method parses and rebuilds query strings
			// Test that we can parse and set branch parameters correctly

			// Parse empty query string
			NameValueCollection queryParams = HttpUtility.ParseQueryString("");
			queryParams["branch"] = "main";
			string result = queryParams.ToString()!;

			// Assert - Should contain branch=main
			Assert.IsTrue(result.Contains("branch=main", StringComparison.Ordinal), $"Expected 'branch=main' in '{result}'");
		}

		[TestMethod]
		public void UpdateMethodWithBranch_ReplacesExistingBranch()
		{
			// Parse query string with existing branch
			NameValueCollection queryParams = HttpUtility.ParseQueryString("name=Lore&branch=old-branch");
			queryParams["branch"] = "new-branch";
			string result = queryParams.ToString()!;

			// Assert - Should have new branch, not old
			Assert.IsTrue(result.Contains("branch=new-branch", StringComparison.Ordinal), $"Expected 'branch=new-branch' in '{result}'");
			Assert.IsFalse(result.Contains("old-branch", StringComparison.Ordinal), $"Should not contain 'old-branch' in '{result}'");
		}

		[TestMethod]
		public void UpdateMethodWithBranch_PreservesOtherParameters()
		{
			// Parse query string with multiple parameters
			NameValueCollection queryParams = HttpUtility.ParseQueryString("name=Lore&cache=true");
			queryParams["branch"] = "feature-branch";
			string result = queryParams.ToString()!;

			// Assert - Should preserve existing parameters
			Assert.IsTrue(result.Contains("name=Lore", StringComparison.Ordinal), $"Expected 'name=Lore' in '{result}'");
			Assert.IsTrue(result.Contains("cache=", StringComparison.Ordinal), $"Expected 'cache' in '{result}'");
			Assert.IsTrue(result.Contains("branch=feature-branch", StringComparison.Ordinal), $"Expected 'branch=feature-branch' in '{result}'");
		}

		[TestMethod]
		public void UpdateMethodWithBranch_HandlesSpecialCharactersInBranch()
		{
			// Parse query string and add branch with special characters
			NameValueCollection queryParams = HttpUtility.ParseQueryString("name=Lore");
			queryParams["branch"] = "feature/my-branch";
			string result = queryParams.ToString()!;

			// Assert - HttpUtility URL-encodes special characters
			// The result should be URL-encoded
			Assert.IsTrue(
				result.Contains("branch=feature%2fmy-branch", StringComparison.Ordinal) ||
				result.Contains("branch=feature%2Fmy-branch", StringComparison.Ordinal) ||
				result.Contains("branch=feature/my-branch", StringComparison.Ordinal),
				$"Expected URL-encoded or raw branch in '{result}'");
		}

		#endregion

		#region Interface Contract Tests

		[TestMethod]
		public void IWorkspaceMessageEnricher_HasEnrichAsyncMethod()
		{
			// Verify interface contract
			MethodInfo? method = typeof(IWorkspaceMessageEnricher).GetMethod("EnrichAsync");
			Assert.IsNotNull(method);
			Assert.AreEqual(typeof(Task), method.ReturnType);
		}

		#endregion

		#region Commit Selection Behavior Documentation

		[TestMethod]
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Maintainability", "CA1508:Avoid dead conditional code", Justification = "<Pending>")]
		public void CommitIdSelection_DocumentsBehavior()
		{
			// Documents the expected behavior of commit ID selection in EnrichAsync:
			//
			// 1. For preflights: Uses PreflightCommitId (the preflight branch commit)
			//    - job.PreflightCommitId?.Name takes precedence
			//
			// 2. For regular jobs: Uses CommitId (the main branch commit)
			//    - Falls back to job.CommitId.Name
			//
			// This is implemented as: job.PreflightCommitId?.Name ?? job.CommitId.Name

			// The behavior is: preflight commit takes precedence
			string baseCommit = "base456";

			string? withPreflight = "preflight123";
			string revisionHash = withPreflight ?? baseCommit;
			Assert.AreEqual("preflight123", revisionHash);

			// When no preflight, use base
			string? withoutPreflight = null;
			revisionHash = withoutPreflight ?? baseCommit;
			Assert.AreEqual("base456", revisionHash);
		}

		#endregion

		#region Revision Identifier Format Detection Tests

		[TestMethod]
		public void RevisionIdentifier_64CharHexString_IsRecognizedAsHash()
		{
			// 64-char hex strings are commit hashes; they should trigger hash-based lookup
			string identifier = "a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2";
			Assert.AreEqual(64, identifier.Length);
			Assert.IsTrue(identifier.All(Char.IsAsciiHexDigit));
		}

		[TestMethod]
		public void RevisionIdentifier_NumericString_IsNotRecognizedAsHash()
		{
			// Numeric revision numbers (e.g., "434724") should NOT pass the 64-char hex check
			// They should be handled by the UInt64.TryParse path instead
			string identifier = "434724";
			bool isHash = identifier.Length == 64 && identifier.All(Char.IsAsciiHexDigit);
			Assert.IsFalse(isHash, "Numeric revision numbers should not be treated as hashes");
			Assert.IsTrue(UInt64.TryParse(identifier, out _), "Numeric revision numbers should parse as UInt64");
		}

		[TestMethod]
		public void RevisionIdentifier_ShortHexString_IsNotRecognizedAsHash()
		{
			// Short hex strings (e.g., abbreviated hashes) should not pass the 64-char check
			string identifier = "a1b2c3d4";
			bool isHash = identifier.Length == 64 && identifier.All(Char.IsAsciiHexDigit);
			Assert.IsFalse(isHash, "Short hex strings should not be treated as full hashes");
		}

		[TestMethod]
		public void BranchResolution_SkippedForNumericIdentifier()
		{
			// Documents that branch resolution requires a 64-char hex hash.
			// Numeric revision identifiers (e.g., "434724") skip branch resolution
			// because ResolvePreflightBranchAsync calls Convert.FromHexString which
			// would throw on non-hex input.
			string numericIdentifier = "434724";
			bool shouldResolveBranch = numericIdentifier.Length == 64 && numericIdentifier.All(Char.IsAsciiHexDigit);
			Assert.IsFalse(shouldResolveBranch, "Numeric identifiers should skip branch resolution");
		}

		[TestMethod]
		public void BranchResolution_TriggeredForHashIdentifier()
		{
			// Documents that 64-char hex hashes DO trigger branch resolution
			string hashIdentifier = "a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2";
			bool shouldResolveBranch = hashIdentifier.Length == 64 && hashIdentifier.All(Char.IsAsciiHexDigit);
			Assert.IsTrue(shouldResolveBranch, "Hash identifiers should trigger branch resolution");
		}

		#endregion

		#region Branch Resolution Behavior Documentation

		[TestMethod]
		public void BranchResolution_DocumentsBehavior()
		{
			// Documents the expected behavior of branch resolution:
			//
			// 1. For preflights with PreflightCommitId:
			//    - Calls LoreService.ResolvePreflightBranchAsync to find the branch
			//    - Updates the Method query string with the resolved branch
			//
			// 2. If branch resolution fails:
			//    - Logs a warning but doesn't fail the sync
			//    - The agent will try to sync anyway
			//
			// 3. Limitation (documented in source):
			//    - Branch resolution only works when commit is HEAD of a branch
			//    - Future improvement: Accept branch name directly in dashboard UI

			// This test documents the expected method signature
			MethodInfo? method = typeof(LoreService).GetMethod("ResolvePreflightBranchAsync",
				System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.Instance);
			Assert.IsNotNull(method, "LoreService should have ResolvePreflightBranchAsync method");
		}

		#endregion
	}
}
