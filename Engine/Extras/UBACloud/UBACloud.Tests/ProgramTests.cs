// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.RegularExpressions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UBACloud.Tests
{
	[TestClass]
	public class ProgramTests
	{
		[TestMethod]
		public async Task Unknown_subcommand_prints_usage_and_exits_2()
		{
			StringWriter error = new StringWriter();

			int exitCode = await Program.RunAsync(new[] { "bogus" }, error);

			Assert.AreEqual(2, exitCode);
			StringAssert.Contains(error.ToString(), "serve|agent|worker");
		}

		[TestMethod]
		public async Task Serve_routes_to_serve_command()
		{
			StringWriter error = new StringWriter();

			int exitCode = await Program.RunAsync(new[] { "serve", "--bogus" }, error);

			Assert.AreEqual(2, exitCode);
			StringAssert.Contains(error.ToString(), "ubacloud serve [--config");
		}

		[TestMethod]
		public async Task No_subcommand_prints_usage_and_exits_2()
		{
			int exitCode = await Program.RunAsync(Array.Empty<string>(), new StringWriter());

			Assert.AreEqual(2, exitCode);
		}

		[TestMethod]
		public async Task Agent_subcommand_reports_invalid_flags_and_exits_2()
		{
			StringWriter error = new StringWriter();

			int exitCode = await Program.RunAsync(new[] { "agent", "--cloud", "bogus" }, error);

			Assert.AreEqual(2, exitCode);
			StringAssert.Contains(error.ToString(), "Unknown cloud 'bogus'");
		}

		[TestMethod]
		public async Task Worker_subcommand_with_missing_flags_exits_2()
		{
			int exitCode = await Program.RunAsync(new[] { "worker", "--cores", "4" }, new StringWriter());

			Assert.AreEqual(2, exitCode);
		}

		[TestMethod]
		public void Main_assembly_contains_no_test_types()
		{
			string[] offenders = typeof(Program).Assembly.GetTypes()
				.Where(t => t.Namespace != null && t.Namespace.Contains("Tests", StringComparison.Ordinal))
				.Select(t => t.FullName ?? t.Name)
				.ToArray();

			Assert.AreEqual(0, offenders.Length, string.Join(", ", offenders));
		}

		[TestMethod]
		public void Sdk_namespaces_only_under_Providers()
		{
			DirectoryInfo? root = new DirectoryInfo(AppContext.BaseDirectory);
			while (root != null && !File.Exists(Path.Combine(root.FullName, "UBACloud.sln")))
			{
				root = root.Parent;
			}
			Assert.IsNotNull(root, "UBACloud.sln not found above the test binary");

			string source = Path.Combine(root.FullName, "UBACloud");
			Regex sdkUsing = new Regex(@"^\s*using\s+(Google|Amazon|Azure)\.", RegexOptions.Multiline);
			Regex allowed = new Regex(@"[\\/]Providers[\\/](Gcp|Aws|Azure)[\\/]");

			List<string> offenders = new List<string>();
			foreach (string file in Directory.EnumerateFiles(source, "*.cs", SearchOption.AllDirectories))
			{
				if (file.Contains($"{Path.DirectorySeparatorChar}obj{Path.DirectorySeparatorChar}", StringComparison.Ordinal)
					|| file.Contains($"{Path.DirectorySeparatorChar}bin{Path.DirectorySeparatorChar}", StringComparison.Ordinal))
				{
					continue;
				}
				if (!allowed.IsMatch(file) && sdkUsing.IsMatch(File.ReadAllText(file)))
				{
					offenders.Add(file);
				}
			}

			Assert.AreEqual(0, offenders.Count, string.Join(", ", offenders));
		}
	}
}
