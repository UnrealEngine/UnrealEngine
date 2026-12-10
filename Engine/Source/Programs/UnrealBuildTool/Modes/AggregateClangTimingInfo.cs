// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.IO.Compression;
using System.Text.Json;
using System.Text.Json.Serialization;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Aggregates clang timing information files together into one monolithic breakdown file.
	/// </summary>
	internal sealed class AggregateClangTimingInfo : IToolMode<AggregateClangTimingInfo>
	{
		public static string Name => "AggregateClangTimingInfo";
		public static ToolModeOptions Options => ToolModeOptions.None;

		// The JSON property names are the keys clang writes for -ftime-trace
		public class ClangTrace
		{
			public class TraceEvent
			{
				[JsonPropertyName("pid")]
				public long ProcessId { get; set; }
				[JsonPropertyName("tid")]
				public long ThreadId { get; set; }
				[JsonPropertyName("ph")]
				public string? Phase { get; set; }
				[JsonPropertyName("ts")]
				public long Timestamp { get; set; }
				[JsonPropertyName("dur")]
				public long Duration { get; set; }
				[JsonPropertyName("name")]
				public string? Name { get; set; }
				[JsonPropertyName("args")]
				public Dictionary<string, object>? Arguments { get; set; }
			}

			[JsonPropertyName("traceEvents")]
			public List<TraceEvent>? TraceEvents { get; set; }
			[JsonPropertyName("beginningOfTime")]
			public long BeginningOfTime { get; set; }
		}

		public class TraceData
		{
			FileReference SourceFile { get; init; }
			public string Module => SourceFile.Directory.GetDirectoryName();
			public string Name => SourceFile.GetFileName();

			public long TotalExecuteCompiler { get; init; }

			// Subset of execute compiler
			public long TotalFrontend { get; init; }
			public long TotalBackend { get; init; }

			// Subset of frontend
			public long TotalSource { get; init; }
			public long TotalInstantiateFunction { get; init; }
			public long TotalCodeGenFunction { get; init; }

			// Subset of backend
			public long TotalModuleToFunctionPassAdaptor { get; init; }
			public long TotalModuleInlinerWrapperPass { get; init; }
			public long TotalOptModule { get; init; }

			// Frontend entry counts
			public long SourceEntries { get; init; }
			public long InstantiateFunctionEntries { get; init; }
			public long CodeGenFunctionEntries { get; init; }

			// Other
			public long ObjectBytes { get; init; }
			public long DependencyIncludes { get; init; }

			public TraceData(FileReference inputFile, ClangTrace? trace)
			{
				SourceFile = inputFile;

				TotalExecuteCompiler = trace?.TraceEvents?.FindLast(x => String.Equals(x.Name, "Total ExecuteCompiler", StringComparison.Ordinal))?.Duration ?? 0;

				// Subset of execute compiler
				TotalFrontend = trace?.TraceEvents?.FindLast(x => String.Equals(x.Name, "Total Frontend", StringComparison.Ordinal))?.Duration ?? 0;
				TotalBackend = trace?.TraceEvents?.FindLast(x => String.Equals(x.Name, "Total Backend", StringComparison.Ordinal))?.Duration ?? 0;

				// Subset of frontend
				TotalSource = trace?.TraceEvents?.FindLast(x => String.Equals(x.Name, "Total Source", StringComparison.Ordinal))?.Duration ?? 0;
				TotalInstantiateFunction = trace?.TraceEvents?.FindLast(x => String.Equals(x.Name, "Total InstantiateFunction", StringComparison.Ordinal))?.Duration ?? 0;
				TotalCodeGenFunction = trace?.TraceEvents?.FindLast(x => String.Equals(x.Name, "Total CodeGen Function", StringComparison.Ordinal))?.Duration ?? 0;

				// Subset of backend
				TotalModuleToFunctionPassAdaptor = trace?.TraceEvents?.FindLast(x => String.Equals(x.Name, "Total ModuleToFunctionPassAdaptor", StringComparison.Ordinal))?.Duration ?? 0;
				TotalModuleInlinerWrapperPass = trace?.TraceEvents?.FindLast(x => String.Equals(x.Name, "Total ModuleInlinerWrapperPass", StringComparison.Ordinal))?.Duration ?? 0;
				TotalOptModule = trace?.TraceEvents?.FindLast(x => String.Equals(x.Name, "Total OptModule", StringComparison.Ordinal))?.Duration ?? 0;

				// Frontend entry counts
				SourceEntries = trace?.TraceEvents?.Where(x => String.Equals(x.Name, "Source", StringComparison.Ordinal)).LongCount() ?? 0;
				InstantiateFunctionEntries = trace?.TraceEvents?.Where(x => String.Equals(x.Name, "InstantiateFunction", StringComparison.Ordinal)).LongCount() ?? 0;
				CodeGenFunctionEntries = trace?.TraceEvents?.Where(x => String.Equals(x.Name, "CodeGen Function", StringComparison.Ordinal)).LongCount() ?? 0;

				// Other
				ObjectBytes = GetObjectSize();
				DependencyIncludes = CountIncludes();
			}

			static readonly string[] s_csvColumns = [
				"Module",
				"Name",

				"TotalExecuteCompiler",

				// Subset of execute compiler
				"TotalFrontend",
				"TotalBackend",

				// Subset of frontend
				"TotalSource",
				"TotalInstantiateFunction",
				"TotalCodeGenFunction",

				// Subset of backend
				"TotalModuleToFunctionPassAdaptor",
				"TotalModuleInlinerWrapperPass",
				"TotalOptModule",

				// Frontend entry counts
				"SourceEntries",
				"InstantiateFunctionEntries",
				"CodeGenFunctionEntries",

				// Other
				"ObjectBytes",
				"DependencyIncludes",
			];

			static readonly string[] s_objectExtensions =
			[
				".o",
				".obj",
				".gch",
				".pch",
			];

			public static string CsvHeader => String.Join(',', s_csvColumns);
			public string CsvLine => String.Join(',', s_csvColumns.Select(x => GetType().GetProperty(x)!.GetValue(this)!.ToString()));

			private long GetObjectSize()
			{
				foreach (string extension in s_objectExtensions)
				{
					FileReference objectFile = new($"{SourceFile.FullName}{extension}");
					if (FileReference.Exists(objectFile))
					{
						return objectFile.ToFileInfo().Length;
					}
				}
				return 0;
			}

			private long CountIncludes()
			{
				FileReference dependsFile = new($"{SourceFile.FullName}.d");
				if (!FileReference.Exists(dependsFile))
				{
					dependsFile = new FileReference($"{SourceFile.FullName}.txt"); // ispc depends
				}
				if (!FileReference.Exists(dependsFile))
				{
					return 0;
				}
				// Subtract 1 for the header line
				return Math.Max(0, File.ReadLines(dependsFile.FullName).Count() - 1);
			}
		}

		private readonly ConcurrentDictionary<FileReference, ClangTrace> _clangTraceCache = new();

		public async Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			FileReference manifestFile = arguments.GetFileReference("-ManifestFile=");
			IEnumerable<FileReference> sourceFiles = (await FileReference.ReadAllLinesAsync(manifestFile)).Select(x => new FileReference(x));

			// Create aggregate summary.
			FileReference? aggregateFile = arguments.GetFileReferenceOrDefault("-AggregateFile=", null);
			FileReference? headersFile = arguments.GetFileReferenceOrDefault("-HeadersFile=", null);

			if (aggregateFile != null)
			{
				Task<TraceData[]> tasks = Task.WhenAll(sourceFiles.Select(x => GetTraceDataAsync(x, logger)));
				TraceData[] rawTraceData = await tasks;
				List<TraceData> traceDatas = [.. rawTraceData.OrderBy(x => x.Module).ThenBy(x => x.Name)];

				string tempFilePath = Path.Join(Path.GetTempPath(), aggregateFile.GetFileName() + ".tmp");
				using (StreamWriter writer = new(tempFilePath))
				{
					await writer.WriteLineAsync(TraceData.CsvHeader);
					foreach (TraceData data in traceDatas)
					{
						await writer.WriteLineAsync(data.CsvLine);
					}
				}
				File.Move(tempFilePath, aggregateFile.FullName, true);
			}

			if (headersFile != null)
			{
				Task<ClangTrace[]> tasks = Task.WhenAll(sourceFiles.Select(x => ParseTimingDataFileAsync(x, logger)));
				ClangTrace[] rawTraceData = await tasks;
				List<ClangTrace> clangTraces = [.. rawTraceData];

				Dictionary<FileReference, List<long>> sources = [];
				foreach (ClangTrace clangTrace in clangTraces.Where(x => x.TraceEvents != null))
				{
					foreach (ClangTrace.TraceEvent traceEvent in clangTrace.TraceEvents!.Where(x => String.Equals(x.Name, "Source", StringComparison.Ordinal) && x.Arguments?.ContainsKey("detail") == true))
					{
						FileReference sourceFile = new(traceEvent.Arguments!["detail"].ToString()!);
						if (!sources.TryGetValue(sourceFile, out List<long>? value))
						{
							value = [];
							sources.Add(sourceFile, value);
						}

						value.Add(traceEvent.Duration);
					}
				}

				string tempFilePath = Path.Join(Path.GetTempPath(), headersFile.GetFileName() + ".tmp");
				using (StreamWriter writer = new(tempFilePath))
				{
					await writer.WriteLineAsync("Source,Count,Total,Min,Max,Average");
					foreach (KeyValuePair<FileReference, List<long>> data in sources.OrderBy(x => x.Key.FullName).Where(x => x.Key.HasExtension(".h") || x.Key.HasExtension(".inl")))
					{
						await writer.WriteLineAsync($"{data.Key.FullName},{data.Value.Count},{data.Value.Sum()},{data.Value.Min()},{data.Value.Max()},{data.Value.Average()}");
					}
				}
				File.Move(tempFilePath, headersFile.FullName, true);
			}

			// Write out aggregate archive if requested.
			FileReference? archiveFile = arguments.GetFileReferenceOrDefault("-ArchiveFile=", null);
			if (archiveFile != null)
			{
				logger.LogDebug("Writing {OutputFile} Archive", archiveFile);
				string tempFilePath = Path.Join(Path.GetTempPath(), archiveFile.GetFileName() + ".tmp");
				using (ZipArchive zipArchive = new(File.Open(tempFilePath, FileMode.Create), ZipArchiveMode.Create))
				{
					if (aggregateFile != null)
					{
						zipArchive.CreateEntryFromFile_CrossPlatform(aggregateFile.FullName, aggregateFile.GetFileName(), CompressionLevel.Optimal);
					}
					if (headersFile != null)
					{
						zipArchive.CreateEntryFromFile_CrossPlatform(headersFile.FullName, headersFile.GetFileName(), CompressionLevel.Optimal);
					}
					foreach (FileReference sourceFile in sourceFiles)
					{
						FileReference jsonFile = new($"{sourceFile.FullName}.json");
						string entryName = $"{jsonFile.Directory.GetDirectoryName()}/{jsonFile.GetFileName()}";
						zipArchive.CreateEntryFromFile_CrossPlatform(jsonFile.FullName, entryName, CompressionLevel.Optimal);
					}
				}
				File.Move(tempFilePath, archiveFile.FullName, true);
			}

			return 0;
		}

		private async Task<ClangTrace> ParseTimingDataFileAsync(FileReference sourceFile, ILogger logger)
		{
			if (!_clangTraceCache.TryGetValue(sourceFile, out ClangTrace? value))
			{
				logger.LogDebug("Parsing {SourceFile}", sourceFile.FullName);
				FileReference jsonFile = new($"{sourceFile.FullName}.json");
				await using FileStream jsonStream = File.OpenRead(jsonFile.FullName);
				ClangTrace? trace = await JsonSerializer.DeserializeAsync<ClangTrace>(jsonStream);
				if (trace == null)
				{
					throw new NullReferenceException($"Unable to deserialize {jsonFile}");
				}

				value = trace;
				_clangTraceCache[sourceFile] = value;
			}

			return value;
		}

		private async Task<TraceData> GetTraceDataAsync(FileReference sourceFile, ILogger logger)
		{
			ClangTrace trace = await ParseTimingDataFileAsync(sourceFile, logger);
			return new TraceData(sourceFile, trace);
		}
	}
}
