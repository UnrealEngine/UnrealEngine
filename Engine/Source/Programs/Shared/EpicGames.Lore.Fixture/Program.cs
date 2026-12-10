// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading.Tasks;

namespace EpicGames.Lore.Fixture;

/// <summary>
/// Generates snapshot.json from a running fixture server. The project is a library, so run it as an executable:
/// dotnet run --project EpicGames.Lore.Fixture.csproj -p:OutputType=Exe -- [output path]
/// </summary>
public static class Program
{
	public static async Task<int> Main(string[] args)
	{
		Console.WriteLine("Generate snapshot data from the Lore fixture server for use in tests");

		string? serverUrl = Environment.GetEnvironmentVariable(BaseLoreFixtureTest.EnvVar);
		if (String.IsNullOrEmpty(serverUrl))
		{
			Console.WriteLine($"Set env var {BaseLoreFixtureTest.EnvVar} to the fixture server, such as lore://127.0.0.1:41337");
			return 1;
		}

		string? cli;
		try
		{
			cli = LoreFixture.FindCli();
		}
		catch (FileNotFoundException ex)
		{
			Console.WriteLine(ex.Message);
			return 1;
		}
		if (cli == null)
		{
			Console.WriteLine($"No lore CLI found. Put it on PATH or set env var {LoreFixture.CliEnvVar}.");
			return 1;
		}

		string outputFile = args.Length > 0 ? args[0] : LoreFixture.SnapshotJsonFile;
		string tempDir = Path.Join(Path.GetTempPath(), "lore-snapshot-" + Guid.NewGuid().ToString()[..8]);
		string workspace = Path.Join(tempDir, "workspace");
		Directory.CreateDirectory(workspace);

		Environment.SetEnvironmentVariable("LORE_GLOBAL_PATH", Path.Join(tempDir, "lore-global"));
		Environment.SetEnvironmentVariable("LORE_AUTH_PATH", Path.Join(tempDir, "lore-auth"));
		Environment.SetEnvironmentVariable("LORE_USE_SERVICE", "0");

		try
		{
			List<LoreRevisionSnapshot> revisions = [];
			bool first = true;
			foreach ((string branch, int number) in LoreFixture.AllRevisions())
			{
				string spec = LoreFixture.Spec(branch, number);
				Console.WriteLine($"Syncing {spec} ...");

				string[] command = first
					? ["repository", "clone", $"{serverUrl.TrimEnd('/')}/{LoreFixture.RepositoryName}", workspace, "--revision", spec]
					: ["sync", spec, "--force", "--reset"];
				(int exitCode, string output) = await LoreFixture.RunCliAsync(cli, workspace, command);
				if (exitCode != 0)
				{
					Console.WriteLine($"lore {String.Join(' ', command)} failed with exit code {exitCode}:\n{output}");
					return 1;
				}
				first = false;

				// Lore tracks directories as nodes of their own, so ask it rather than deriving them from the files
				(exitCode, output) = await LoreFixture.RunCliAsync(cli, workspace, ["repository", "dump", "--revision", spec]);
				if (exitCode != 0)
				{
					Console.WriteLine($"lore repository dump --revision {spec} failed with exit code {exitCode}:\n{output}");
					return 1;
				}

				List<LoreFixtureFile> files = LoreFixture.GetLocalFiles(workspace);
				List<string> directories = LoreFixture.ParseTrackedDirectories(output);
				string? missing = LoreFixture.FindMissingParentDirectory(files, directories);
				if (missing != null)
				{
					Console.WriteLine($"The dump of {spec} lists no directory {missing}, which holds a file. Has the lore repository dump layout changed?\n{output}");
					return 1;
				}

				revisions.Add(new LoreRevisionSnapshot(branch, number, files, directories));
			}

			LoreFixture.WriteSnapshot(outputFile, new LoreSnapshot(revisions));
			Console.WriteLine($"Wrote {Path.GetFullPath(outputFile)}");
			return 0;
		}
		finally
		{
			LoreFixture.TryDeleteDirectory(tempDir, Console.WriteLine);
		}
	}
}
