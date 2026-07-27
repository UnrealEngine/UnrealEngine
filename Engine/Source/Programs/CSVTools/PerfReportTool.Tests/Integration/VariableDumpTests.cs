// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.Json;
using Xunit;

namespace PerfReportTool.Tests.Integration
{
	// End-to-end coverage for the variable dump args: -dumpVariablesOutputFormats (json|log),
	// -dumpVariablesJsonPath, -dumpVariablesIncludeMetadata and -dumpVariablesJsonNoIndent. The json
	// output is a single object keyed by csvid across all processed inputs, and works for csvs as well
	// as .prc files (fed via -prcList / -summaryTableCacheIn), reconstructing variables from metadata.
	[Trait("Category", "Integration")]
	[Collection("EndToEnd")]
	public class VariableDumpTests : IClassFixture<TestDataFixture>, IDisposable
	{
		private readonly TestDataFixture _fixture;
		private readonly string _outputDir;
		private readonly string _toolPath;

		public VariableDumpTests(TestDataFixture fixture)
		{
			_fixture = fixture;
			_outputDir = Path.Combine(Path.GetTempPath(), "VariableDumpTests_" + Path.GetRandomFileName());
			Directory.CreateDirectory(_outputDir);

			string assemblyDir = Path.GetDirectoryName(typeof(PerfReportTool.Version).Assembly.Location);
			_toolPath = Path.Combine(assemblyDir, "PerfreportTool.dll");
		}

		public void Dispose()
		{
			if (Directory.Exists(_outputDir))
			{
				try { Directory.Delete(_outputDir, true); } catch { }
			}
		}

		private (int exitCode, string output) RunTool(string arguments, int timeoutMs = 120000)
		{
			var psi = new ProcessStartInfo
			{
				FileName = "dotnet",
				Arguments = $"\"{_toolPath}\" {arguments}",
				RedirectStandardOutput = true,
				RedirectStandardError = true,
				UseShellExecute = false,
				CreateNoWindow = true
			};

			using var process = Process.Start(psi);
			string stdout = process.StandardOutput.ReadToEnd();
			string stderr = process.StandardError.ReadToEnd();
			if (!process.WaitForExit(timeoutMs))
			{
				try { process.Kill(); } catch { }
				return (-1, stdout + stderr + "\n[ERROR] Process timed out");
			}

			return (process.ExitCode, stdout + stderr);
		}

		// Builds the json-dump args. includeMetadata adds meta.* variables; extra appends further flags.
		private string DumpJsonArgs(string jsonPath, bool includeMetadata, string extra = "")
		{
			string args = $"-dumpVariablesOutputFormats json -dumpVariablesJsonPath \"{jsonPath}\"";
			if (includeMetadata)
			{
				args += " -dumpVariablesIncludeMetadata";
			}
			return $"{args} {extra}".Trim();
		}

		private JsonElement ParseObject(string path, string output)
		{
			Assert.DoesNotContain("[ERROR]", output);
			Assert.True(File.Exists(path), $"Expected variable dump at {path}. Output: {output.Substring(0, Math.Min(600, output.Length))}");
			using var stream = File.OpenRead(path);
			var doc = JsonDocument.Parse(stream);
			var root = doc.RootElement.Clone();
			Assert.Equal(JsonValueKind.Object, root.ValueKind);
			return root;
		}

		// Generates a summary-table cache (.prc files) for the Perf test CSVs and returns its directory.
		private string GeneratePrcCache()
		{
			string cacheDir = Path.Combine(_outputDir, "prccache_" + Path.GetRandomFileName());
			Directory.CreateDirectory(cacheDir);
			var (_, output) = RunTool(
				$"-csvdir \"{_fixture.GetPerfCsvDir()}\" -searchpattern Perf_*.csv.bin " +
				$"-summaryTableCache \"{cacheDir}\" -summarytable default -nowatermarks -o \"{Path.Combine(_outputDir, "prcgen")}\"");
			string[] prcs = Directory.GetFiles(cacheDir, "*.prc");
			Assert.True(prcs.Length > 0, $"Expected .prc files to be generated. Output: {output.Substring(0, Math.Min(600, output.Length))}");
			return cacheDir;
		}

		[Fact]
		public void DumpVariablesJson_SingleCsv_KeyedByCsvId()
		{
			_fixture.RequireTestData();
			string csv = Directory.GetFiles(_fixture.GetPerfCsvDir(), "Perf_*.csv.bin")[0];
			string outPath = Path.Combine(_outputDir, "single.json");

			var (_, output) = RunTool($"-csv \"{csv}\" {DumpJsonArgs(outPath, includeMetadata: true)} -nowatermarks -o \"{Path.Combine(_outputDir, "r1")}\"");
			var root = ParseObject(outPath, output);

			// Exactly one input => exactly one csvid key, whose value is the variables object.
			Assert.Equal(1, root.EnumerateObject().Count());
			var entry = root.EnumerateObject().First();
			Assert.Equal(JsonValueKind.Object, entry.Value.ValueKind);

			// The top-level key is the csvid, which must match the meta.csvid inside the entry.
			Assert.True(entry.Value.TryGetProperty("meta.csvid", out var metaCsvId));
			Assert.Equal(entry.Name, metaCsvId.GetString());
		}

		[Fact]
		public void DumpVariablesJson_MultipleCsvs_KeyedByCsvId()
		{
			_fixture.RequireTestData();
			int csvCount = Directory.GetFiles(_fixture.GetPerfCsvDir(), "Perf_*.csv.bin").Length;
			Assert.True(csvCount >= 2, "This test needs at least two Perf test CSVs");
			string outPath = Path.Combine(_outputDir, "multi.json");

			var (_, output) = RunTool(
				$"-csvdir \"{_fixture.GetPerfCsvDir()}\" -searchpattern Perf_*.csv.bin " +
				$"{DumpJsonArgs(outPath, includeMetadata: true)} -nowatermarks -o \"{Path.Combine(_outputDir, "r2")}\"");
			var root = ParseObject(outPath, output);

			// One csvid key per input, each mapping to its variables object.
			Assert.Equal(csvCount, root.EnumerateObject().Count());
			foreach (var entry in root.EnumerateObject())
			{
				Assert.Equal(JsonValueKind.Object, entry.Value.ValueKind);
				Assert.True(entry.Value.TryGetProperty("meta.csvid", out var metaCsvId));
				Assert.Equal(entry.Name, metaCsvId.GetString());
			}
		}

		[Fact]
		public void DumpVariablesJson_FromPrcs_ReconstructsFromMetadata()
		{
			_fixture.RequireTestData();
			string cacheDir = GeneratePrcCache();
			int prcCount = Directory.GetFiles(cacheDir, "*.prc").Length;
			string outPath = Path.Combine(_outputDir, "fromprc.json");

			// .prc files have no xmlVariableMappings at load time; the dump must reconstruct them
			// from the cached metadata. Fed via -summaryTableCacheIn (the supported prc input path).
			var (_, output) = RunTool($"-summaryTableCacheIn \"{cacheDir}\" {DumpJsonArgs(outPath, includeMetadata: true)} -nowatermarks");
			var root = ParseObject(outPath, output);

			Assert.Equal(prcCount, root.EnumerateObject().Count());
			foreach (var entry in root.EnumerateObject())
			{
				Assert.Equal(JsonValueKind.Object, entry.Value.ValueKind);
				// Reconstruction recovers metadata-derived variables, so meta.csvid must be present
				// and must match the top-level csvid key.
				Assert.True(entry.Value.TryGetProperty("meta.csvid", out var metaCsvId));
				Assert.Equal(entry.Name, metaCsvId.GetString());
			}
		}

		[Fact]
		public void DumpVariablesJson_ExcludeMetadata_OmitsMetaVars()
		{
			_fixture.RequireTestData();
			string csv = Directory.GetFiles(_fixture.GetPerfCsvDir(), "Perf_*.csv.bin")[0];
			string outPath = Path.Combine(_outputDir, "nometa.json");

			// Without -dumpVariablesIncludeMetadata, meta.* variables are excluded. The file is still
			// written and keyed by csvid; each entry contains no meta.* keys (only non-meta variables,
			// which may be empty for the test data + default report XML).
			var (_, output) = RunTool($"-csv \"{csv}\" {DumpJsonArgs(outPath, includeMetadata: false)} -nowatermarks -o \"{Path.Combine(_outputDir, "r3")}\"");
			var root = ParseObject(outPath, output);

			Assert.Equal(1, root.EnumerateObject().Count());
			foreach (var entry in root.EnumerateObject())
			{
				Assert.Equal(JsonValueKind.Object, entry.Value.ValueKind);
				foreach (var variable in entry.Value.EnumerateObject())
				{
					Assert.False(variable.Name.StartsWith("meta."), $"meta variable '{variable.Name}' should be excluded");
				}
			}
		}

		[Fact]
		public void DumpVariablesJson_NoIndent_ProducesCompactJson()
		{
			_fixture.RequireTestData();
			string csv = Directory.GetFiles(_fixture.GetPerfCsvDir(), "Perf_*.csv.bin")[0];
			string outPath = Path.Combine(_outputDir, "compact.json");

			var (_, output) = RunTool(
				$"-csv \"{csv}\" {DumpJsonArgs(outPath, includeMetadata: true, extra: "-dumpVariablesJsonNoIndent")} -nowatermarks -o \"{Path.Combine(_outputDir, "r4")}\"");
			// Still valid, keyed-by-csvid json...
			ParseObject(outPath, output);
			// ...but written on a single line (no pretty-print newlines).
			Assert.DoesNotContain("\n", File.ReadAllText(outPath));
		}

		[Fact]
		public void DumpVariablesLog_WritesToStdout()
		{
			_fixture.RequireTestData();
			string csv = Directory.GetFiles(_fixture.GetPerfCsvDir(), "Perf_*.csv.bin")[0];

			// 'log' output needs no json path. It prints a per-csv header plus each variable to stdout.
			var (_, output) = RunTool($"-csv \"{csv}\" -dumpVariablesOutputFormats log -dumpVariablesIncludeMetadata -nowatermarks -o \"{Path.Combine(_outputDir, "r5")}\"");

			Assert.DoesNotContain("[ERROR]", output);
			Assert.Contains("Dumping variables for:", output);
			Assert.Contains("meta.csvid", output);
		}
	}
}
