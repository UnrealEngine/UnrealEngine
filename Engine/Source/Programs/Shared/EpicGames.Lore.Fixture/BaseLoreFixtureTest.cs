// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Lore.Fixture;

/// <summary>
/// Base test class for tests that use the Lore fixture server (see start.sh).
/// Every test checks for <see cref="EnvVar" /> and for a lore CLI (see <see cref="LoreFixture.FindCli" />).
/// If either is missing the test is marked as inconclusive, which is safe to ignore and doesn't fail the test suite.
/// Each test gets its own temporary directory with its own Lore global and auth
/// directories inside it, so that tests never touch the user's Lore state or the shared store.
/// <para>
/// The CLI reads LORE_GLOBAL_PATH, LORE_AUTH_PATH and LORE_USE_SERVICE from its environment, and code under test
/// (such as LoreMaterializer) passes the environment of its own process on to the CLI. So they are set
/// in the environment of the test process and restored after the test. That is only correct when no two
/// fixture tests run at the same time in one process: derived classes must be marked
/// <see cref="DoNotParallelizeAttribute" />, and an assembly that uses them must not run other classes that
/// need a different Lore environment in parallel with them.
/// </para>
/// </summary>
[TestClass]
[DoNotParallelize]
public abstract class BaseLoreFixtureTest
{
	public const string EnvVar = "EPICGAMES_LORE_FIXTURE_SERVER_URL";

	private static readonly string[] s_envVarsToIsolate = ["LORE_GLOBAL_PATH", "LORE_AUTH_PATH", "LORE_USE_SERVICE"];
	private readonly Dictionary<string, string?> _savedEnvironment = [];

	// Signatures resolved from the running fixture server, per server and revision. Not stored in snapshot.json,
	// because they change when the fixture image is rebuilt.
	private static readonly ConcurrentDictionary<string, string> s_signatures = new();

	public TestContext TestContext { get; set; } = null!;

#pragma warning disable CA1056 // URLs are passed to the CLI as strings
	/// <summary>
	/// Server URL from the environment, such as lore://127.0.0.1:41337
	/// </summary>
	protected string ServerUrl { get; private set; } = String.Empty;

	/// <summary>
	/// URL of the fixture repository
	/// </summary>
	protected string RepositoryUrl => $"{ServerUrl}/{LoreFixture.RepositoryName}";
#pragma warning restore CA1056

	/// <summary>
	/// Path of the lore executable
	/// </summary>
	protected string LoreCli { get; private set; } = String.Empty;

	/// <summary>
	/// Temporary scratch dir of this test, deleted afterwards
	/// </summary>
	protected string TempDir { get; private set; } = String.Empty;

	[TestInitialize]
	public async Task SetUpLoreFixtureAsync()
	{
		// Assert.Inconclusive cannot be raised in the constructor, hence this method.
		// Only the first ~120 chars of the message is printed by the MSTest runner.
		string? serverUrl = Environment.GetEnvironmentVariable(EnvVar);
		if (String.IsNullOrEmpty(serverUrl))
		{
			Assert.Inconclusive($"Lore fixture server not configured. Set env var {EnvVar} to enable. See {nameof(BaseLoreFixtureTest)}.");
		}

		string? cli = null;
		try
		{
			cli = LoreFixture.FindCli();
		}
		catch (FileNotFoundException ex)
		{
			Assert.Fail(ex.Message);
		}
		if (cli == null)
		{
			Assert.Inconclusive($"No lore CLI found. Put it on PATH or set env var {LoreFixture.CliEnvVar}.");
		}

		ServerUrl = serverUrl!.TrimEnd('/');
		LoreCli = cli!;

		TempDir = Path.Join(Path.GetTempPath(), "lore-fixture-" + Guid.NewGuid().ToString()[..8]);
		Directory.CreateDirectory(TempDir);

		foreach (string name in s_envVarsToIsolate)
		{
			_savedEnvironment[name] = Environment.GetEnvironmentVariable(name);
		}
		Environment.SetEnvironmentVariable("LORE_GLOBAL_PATH", Path.Join(TempDir, "lore-global"));
		Environment.SetEnvironmentVariable("LORE_AUTH_PATH", Path.Join(TempDir, "lore-auth"));
		Environment.SetEnvironmentVariable("LORE_USE_SERVICE", "0");

		(int exitCode, string output) = await RunLoreAsync(TempDir, "repository", "info", RepositoryUrl);
		if (exitCode != 0)
		{
			Assert.Fail($"Repository {LoreFixture.RepositoryName} not found on {ServerUrl}: rebuild the fixture and restart it with EpicGames.Lore.Fixture/start.sh. lore output: {output}");
		}

		// A container built from an older history has the repository but not its newest revision
		if (await TryGetSignatureAsync(LoreFixture.MainBranch, LoreFixture.LastMainRevision) == null)
		{
			Assert.Fail($"Revision {LoreFixture.Spec(LoreFixture.MainBranch, LoreFixture.LastMainRevision)} not found on {ServerUrl}: the fixture is older than the tests, rebuild the fixture and restart it with EpicGames.Lore.Fixture/start.sh.");
		}
	}

	[TestCleanup]
	public void CleanUpLoreFixture()
	{
		foreach ((string name, string? value) in _savedEnvironment)
		{
			Environment.SetEnvironmentVariable(name, value);
		}
		_savedEnvironment.Clear();

		if (TempDir.Length > 0 && Directory.Exists(TempDir))
		{
			LoreFixture.TryDeleteDirectory(TempDir, TestContext.WriteLine);
		}
	}

	/// <summary>
	/// Asserts that the workspace holds exactly the files of the revision (see <see cref="LoreFixture.AssertWorkspace" />),
	/// and writes the difference to the test output when it does not
	/// </summary>
	protected void AssertWorkspace(string root, string branch, int number, string? excludedDirectory = null)
		=> LoreFixture.AssertWorkspace(root, branch, number, excludedDirectory, TestContext.WriteLine);

	/// <summary>
	/// Gets the signature (commit hash) of a revision of the fixture repository, which the agent passes to the CLI as the
	/// revision. It is read from the running fixture server and cached for the test run.
	/// </summary>
	protected async Task<string> GetSignatureAsync(string branch, int number)
	{
		string? signature = await TryGetSignatureAsync(branch, number);
		if (signature == null)
		{
			Assert.Fail($"Unable to read the signature of {LoreFixture.Spec(branch, number)}");
		}
		return signature!;
	}

	private async Task<string?> TryGetSignatureAsync(string branch, int number)
	{
		string spec = LoreFixture.Spec(branch, number);
		string key = $"{ServerUrl}|{spec}";
		if (s_signatures.TryGetValue(key, out string? cached))
		{
			return cached;
		}

		// Any clone can resolve revisions of any branch. A bare one has no files to fetch.
		string lookupDir = Path.Join(TempDir, "signature-lookup");
		if (!Directory.Exists(lookupDir))
		{
			(int cloneExitCode, string cloneOutput) = await RunLoreAsync(TempDir, "repository", "clone", RepositoryUrl, lookupDir, "--bare");
			if (cloneExitCode != 0)
			{
				Assert.Fail($"Unable to clone {RepositoryUrl} to look up signatures: {cloneOutput}");
			}
		}

		(int exitCode, string output) = await RunLoreAsync(lookupDir, "revision", "info", spec);
		Match match = Regex.Match(output, @"^Signature\s*:\s*([0-9a-f]{64})\s*$", RegexOptions.Multiline);
		if (exitCode != 0 || !match.Success)
		{
			return null;
		}
		return s_signatures.GetOrAdd(key, match.Groups[1].Value);
	}

	/// <summary>
	/// Runs the lore CLI in the given directory, with the isolated environment of this test
	/// </summary>
	protected async Task<(int ExitCode, string Output)> RunLoreAsync(string workingDir, params string[] args)
	{
		return await LoreFixture.RunCliAsync(LoreCli, workingDir, args, TestContext.CancellationTokenSource.Token);
	}
}
