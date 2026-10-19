// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using CSVStats;
using PerfReportTool.Tests.TestHelpers;
using Xunit;

namespace PerfReportTool.Tests.Integration
{
	[Trait("Category", "Integration")]
	[Collection("EndToEnd")]
	public class CsvInfoJsonTests : IClassFixture<TestDataFixture>, IDisposable
	{
		const string AwkwardText = "q\"b\\t\tcr\rlf\né日本";

		private readonly TestDataFixture _fixture;
		private readonly string _outputDir;
		private readonly string _toolPath;
		private readonly string _jsonPath;

		public CsvInfoJsonTests(TestDataFixture fixture)
		{
			_fixture = fixture;
			_outputDir = Path.Combine(Path.GetTempPath(), "CsvInfoJsonTests_" + Path.GetRandomFileName());
			Directory.CreateDirectory(_outputDir);
			_toolPath = Path.Combine(AppContext.BaseDirectory, "CsvInfo.dll");
			_jsonPath = Path.Combine(_outputDir, "out.json");
		}

		public void Dispose()
		{
			if (Directory.Exists(_outputDir))
			{
				try { Directory.Delete(_outputDir, true); } catch { }
			}
		}

		private (int exitCode, string output) RunTool(string arguments)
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
			string output = process.StandardOutput.ReadToEnd() + process.StandardError.ReadToEnd();
			process.WaitForExit();
			return (process.ExitCode, output);
		}

		/// <summary>
		/// Runs -toJson over a pre-existing stale target.
		/// </summary>
		private (int exitCode, string output, byte[] bytes) RunToJson(string csvPath, string flags)
		{
			File.WriteAllText(_jsonPath, "stale");
			var (exitCode, output) = RunTool($"\"{csvPath}\" {flags} -toJson \"{_jsonPath}\"");
			Assert.False(File.Exists(_jsonPath + ".tmp"), "Temp file was left behind");
			byte[] bytes = File.ReadAllBytes(_jsonPath);
			return (exitCode, output, bytes);
		}

		private string WriteBin(string name, params StatSamples[] stats)
		{
			var csvStats = new CsvStats();
			foreach (StatSamples stat in stats)
			{
				csvStats.AddStat(stat);
			}
			string path = Path.Combine(_outputDir, name);
			csvStats.WriteBinFile(path);
			return path;
		}

		private string AwkwardBin()
		{
			var csvStats = new CsvStats();
			csvStats.AddStat(CsvTestHelper.CreateStatSamples("Stat" + AwkwardText, new float[] { 1, 2, 3 }));
			csvStats.metaData = CsvTestHelper.CreateMetadata(("key" + AwkwardText, "value" + AwkwardText));
			csvStats.Events.Add(new CsvEvent("Event" + AwkwardText, 1, 0.5));
			string path = Path.Combine(_outputDir, "awkward.csv.bin");
			csvStats.WriteBinFile(path);
			return path;
		}

		private static JsonElement Parse(byte[] bytes)
		{
			return JsonDocument.Parse(bytes).RootElement;
		}

		[Theory]
		[InlineData("")]
		[InlineData("-showMetadata 0 -showAverages")]
		[InlineData("-showTotals -showMin -showMax -showAllStats -showEvents")]
		public void AwkwardStrings_ProduceValidJsonThatRoundTrips(string flags)
		{
			var (exitCode, output, bytes) = RunToJson(AwkwardBin(), flags);
			Assert.True(exitCode == 0, output);

			Assert.False(bytes[0] == 0xEF, "Output starts with a BOM");
			string text = new UTF8Encoding(false, true).GetString(bytes);
			Assert.Contains("é日本", text);

			JsonElement root = Parse(bytes);
			Assert.Equal(3, root.GetProperty("sampleCount").GetInt32());

			if (flags.Contains("-showMetadata 0"))
			{
				Assert.False(root.TryGetProperty("metadata", out _));
			}
			else
			{
				Assert.Equal("value" + AwkwardText, root.GetProperty("metadata").GetProperty("key" + AwkwardText).GetString());
			}

			if (flags.Contains("-showEvents"))
			{
				JsonElement ev = root.GetProperty("events")[0];
				Assert.Equal("Event" + AwkwardText, ev.GetProperty("EventName").GetString());
				Assert.Equal(1, ev.GetProperty("Frame").GetInt32());
			}

			JsonElement stats = root.GetProperty("stats");
			if (flags == "")
			{
				Assert.Equal("Stat" + AwkwardText, stats[0].GetString());
			}
			else
			{
				Assert.True(stats.TryGetProperty("Stat" + AwkwardText, out _));
			}
		}

		[Fact]
		public void NonFiniteValues_AreWrittenAsNull()
		{
			StatSamples bad = CsvTestHelper.CreateStatSamples("Bad", new float[] { 1, float.NaN, float.PositiveInfinity, float.NegativeInfinity });
			bad.average = float.NaN;
			bad.total = double.PositiveInfinity;

			var (exitCode, output, bytes) = RunToJson(WriteBin("nonfinite.csv.bin", bad), "-showAverages -showTotals -showMin -showMax -showAllStats");
			Assert.True(exitCode == 0, output);

			JsonElement stat = Parse(bytes).GetProperty("stats").GetProperty("Bad");
			Assert.Equal(JsonValueKind.Null, stat.GetProperty("average").ValueKind);
			Assert.Equal(JsonValueKind.Null, stat.GetProperty("total").ValueKind);
			Assert.Equal(JsonValueKind.Null, stat.GetProperty("min").ValueKind);
			Assert.Equal(JsonValueKind.Null, stat.GetProperty("max").ValueKind);

			JsonElement[] all = stat.GetProperty("all").EnumerateArray().ToArray();
			Assert.Equal(4, all.Length);
			Assert.Equal(1.0, all[0].GetDouble());
			Assert.All(all.Skip(1), e => Assert.Equal(JsonValueKind.Null, e.ValueKind));
		}

		[Fact]
		public void ZeroSampleStats_WriteNullAverageMinMax()
		{
			string csv = Path.Combine(_outputDir, "empty.csv");
			File.WriteAllText(csv, "StatA,StatB\n");

			var (exitCode, output, bytes) = RunToJson(csv, "-showAverages -showMin -showMax");
			Assert.True(exitCode == 0, output);

			JsonElement root = Parse(bytes);
			Assert.Equal(0, root.GetProperty("sampleCount").GetInt32());
			JsonElement stat = root.GetProperty("stats").GetProperty("StatA");
			Assert.Equal(JsonValueKind.Null, stat.GetProperty("average").ValueKind);
			Assert.Equal(JsonValueKind.Null, stat.GetProperty("min").ValueKind);
			Assert.Equal(JsonValueKind.Null, stat.GetProperty("max").ValueKind);
		}

		[Fact]
		public void Numbers_RoundTripExactly()
		{
			float[] samples = { 0.1f, 16.666666f, -3.5e-7f, 123456.79f };
			string csv = WriteBin("numbers.csv.bin", CsvTestHelper.CreateStatSamples("Num", samples));

			var (exitCode, output, bytes) = RunToJson(csv, "-showAllStats -showMin -showMax");
			Assert.True(exitCode == 0, output);

			JsonElement stat = Parse(bytes).GetProperty("stats").GetProperty("Num");
			float[] all = stat.GetProperty("all").EnumerateArray().Select(e => e.GetSingle()).ToArray();
			Assert.Equal(samples, all);
			Assert.Equal(samples.Min(), stat.GetProperty("min").GetSingle());
			Assert.Equal(samples.Max(), stat.GetProperty("max").GetSingle());
		}

		[Fact]
		public void NormalCapture_KeepsShape()
		{
			_fixture.RequireTestData();
			string csv = Directory.GetFiles(_fixture.GetPerfCsvDir(), "Perf_*.csv.bin").First();
			var (exitCode, output, bytes) = RunToJson(csv, "-showAverages -showEvents");
			Assert.True(exitCode == 0, output);

			JsonElement root = Parse(bytes);
			Assert.True(root.GetProperty("sampleCount").GetInt32() > 0);
			Assert.Equal(JsonValueKind.Object, root.GetProperty("metadata").ValueKind);
			JsonElement firstEvent = root.GetProperty("events")[0];
			Assert.Equal(JsonValueKind.String, firstEvent.GetProperty("EventName").ValueKind);
			Assert.Equal(JsonValueKind.Number, firstEvent.GetProperty("Frame").ValueKind);
			JsonElement firstStat = root.GetProperty("stats").EnumerateObject().First().Value;
			Assert.Equal(JsonValueKind.Number, firstStat.GetProperty("average").ValueKind);
		}
	}
}
