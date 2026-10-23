// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Concurrent;
using System.IO.Compression;
using System.Text.Json;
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

		public class ClangTrace
		{
			public class TraceEvent
			{
				public long pid { get; set; }
				public long tid { get; set; }
				public string? ph { get; set; }
				public long ts { get; set; }
				public long dur { get; set; }
				public string? name { get; set; }
				public Dictionary<string, object>? args { get; set; }
			}

			public List<TraceEvent>? traceEvents { get; set; }
			public long beginningOfTime { get; set; }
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

				TotalExecuteCompiler = trace?.traceEvents?.FindLast(x => String.Equals(x.name, "Total ExecuteCompiler", StringComparison.Ordinal))?.dur ?? 0;

				// Subset of execute compiler
				TotalFrontend = trace?.traceEvents?.FindLast(x => String.Equals(x.name, "Total Frontend", StringComparison.Ordinal))?.dur ?? 0;
				TotalBackend = trace?.traceEvents?.FindLast(x => String.Equals(x.name, "Total Backend", StringComparison.Ordinal))?.dur ?? 0;

				// Subset of frontend
				TotalSource = trace?.traceEvents?.FindLast(x => String.Equals(x.name, "Total Source", StringComparison.Ordinal))?.dur ?? 0;
				TotalInstantiateFunction = trace?.traceEvents?.FindLast(x => String.Equals(x.name, "Total InstantiateFunction", StringComparison.Ordinal))?.dur ?? 0;
				TotalCodeGenFunction = trace?.traceEvents?.FindLast(x => String.Equals(x.name, "Total CodeGen Function", StringComparison.Ordinal))?.dur ?? 0;

				// Subset of backend
				TotalModuleToFunctionPassAdaptor = trace?.traceEvents?.FindLast(x => String.Equals(x.name, "Total ModuleToFunctionPassAdaptor", StringComparison.Ordinal))?.dur ?? 0;
				TotalModuleInlinerWrapperPass = trace?.traceEvents?.FindLast(x => String.Equals(x.name, "Total ModuleInlinerWrapperPass", StringComparison.Ordinal))?.dur ?? 0;
				TotalOptModule = trace?.traceEvents?.FindLast(x => String.Equals(x.name, "Total OptModule", StringComparison.Ordinal))?.dur ?? 0;

				// Frontend entry counts
				SourceEntries = trace?.traceEvents?.Where(x => String.Equals(x.name, "Source", StringComparison.Ordinal)).LongCount() ?? 0;
				InstantiateFunctionEntries = trace?.traceEvents?.Where(x => String.Equals(x.name, "InstantiateFunction", StringComparison.Ordinal)).LongCount() ?? 0;
				CodeGenFunctionEntries = trace?.traceEvents?.Where(x => String.Equals(x.name, "CodeGen Function", StringComparison.Ordinal)).LongCount() ?? 0;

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

		public async Task<int> ExecuteAsync(CommandLineArguments Arguments, ILogger Logger)
		{
			FileReference manifestFile = Arguments.GetFileReference("-ManifestFile=");
			IEnumerable<FileReference> sourceFiles = (await FileReference.ReadAllLinesAsync(manifestFile)).Select(x => new FileReference(x));

			// Create aggregate summary.
			FileReference? aggregateFile = Arguments.GetFileReferenceOrDefault("-AggregateFile=", null);
			FileReference? headersFile = Arguments.GetFileReferenceOrDefault("-HeadersFile=", null);

			if (aggregateFile != null)
			{
				Task<TraceData[]> tasks = Task.WhenAll(sourceFiles.Select(x => GetTraceDataAsync(x, Logger)));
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
				Task<ClangTrace[]> tasks = Task.WhenAll(sourceFiles.Select(x => ParseTimingDataFileAsync(x, Logger)));
				ClangTrace[] rawTraceData = await tasks;
				List<ClangTrace> clangTraces = [.. rawTraceData];

				Dictionary<FileReference, List<long>> sources = [];
				foreach (ClangTrace clangTrace in clangTraces.Where(x => x.traceEvents != null))
				{
					foreach (ClangTrace.TraceEvent Event in clangTrace.traceEvents!.Where(x => String.Equals(x.name, "Source", StringComparison.Ordinal) && x.args?.ContainsKey("detail") == true))
					{
						FileReference sourceFile = new(Event.args!["detail"].ToString()!);
						if (!sources.TryGetValue(sourceFile, out List<long>? value))
						{
							value = [];
							sources.Add(sourceFile, value);
						}

						value.Add(Event.dur);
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
			FileReference? archiveFile = Arguments.GetFileReferenceOrDefault("-ArchiveFile=", null);
			if (archiveFile != null)
			{
				Logger.LogDebug("Writing {OutputFile} Archive", archiveFile);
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
