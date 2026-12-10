// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.IO.Compression;
using System.Text.Json;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Aggregates parsed Visual C++ timing information files together into one monolithic breakdown file.
	/// </summary>
	internal sealed class AggregateParsedTimingInfo : IToolMode<AggregateParsedTimingInfo>
	{
		public static string Name => "AggregateParsedTimingInfo";
		public static ToolModeOptions Options => ToolModeOptions.None;

		private TimingData? _fileTimingData;
		private readonly ConcurrentDictionary<string, int> _decompressedFileSizes = new();
		private readonly ConcurrentDictionary<string, byte[]> _compressedFiles = new();
		private readonly ConcurrentBag<TimingData> _aggregateIncludes = [];
		private readonly ConcurrentBag<TimingData> _aggregateClasses = [];
		private readonly ConcurrentBag<TimingData> _aggregateFunctions = [];
		private readonly Lock _addFileLock = new();

		public async Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			FileReference manifestFile = arguments.GetFileReference("-ManifestFile=");
			string[] parsedFileNames = await FileReference.ReadAllLinesAsync(manifestFile);

			// Load all the file timing data and summarize them for the aggregate.
			_fileTimingData = new TimingData("Files", TimingDataType.Summary);
			Parallel.ForEach(parsedFileNames, new ParallelOptions() { MaxDegreeOfParallelism = 4 }, x => ParseTimingDataFile(x, logger));

			// Create aggregate summary. Duration is the duration of the files in the aggregate.
			string aggregateName = arguments.GetString("-Name=");
			TimingData aggregateData = new(aggregateName, TimingDataType.Aggregate);
			aggregateData.AddChild(_fileTimingData);

			// Group the includes, classes, and functions by name and sum them up then add to the aggregate.
			GroupTimingDataOnName(aggregateData, "Include Timings", _aggregateIncludes);
			GroupTimingDataOnName(aggregateData, "Class Timings", _aggregateClasses);
			GroupTimingDataOnName(aggregateData, "Function Timings", _aggregateFunctions);

			// Write out aggregate summary.
			string outputFile = Path.Combine(manifestFile.Directory.FullName, String.Format("{0}.cta", aggregateName));
			logger.LogDebug("Writing {OutputFile}", outputFile);
			using (BinaryWriter writer = new(File.Open(outputFile, FileMode.Create)))
			{
				// Write out the aggregate data.
				writer.Write(aggregateData);

				// Write the look up table for the compressed binary blobs.
				int offset = 0;
				writer.Write(_compressedFiles.Count);
				foreach (KeyValuePair<string, byte[]> compressedFile in _compressedFiles)
				{
					writer.Write(compressedFile.Key);
					writer.Write(offset);
					writer.Write(compressedFile.Value.Length);
					writer.Write(_decompressedFileSizes[compressedFile.Key]);
					offset += compressedFile.Value.Length;
				}

				// Write the compressed binary blobs.
				foreach (KeyValuePair<string, byte[]> compressedFile in _compressedFiles)
				{
					writer.Write(compressedFile.Value);
				}
			}

			if (arguments.HasValue("-CompileTimingFile="))
			{
				FileReference compileTimingFile = arguments.GetFileReference("-CompileTimingFile=");
				Dictionary<string, double> compileTimes = [];
				foreach (KeyValuePair<string, TimingData> timingData in _fileTimingData.Children)
				{
					compileTimes.Add(JsonWriter.EscapeString(timingData.Key), timingData.Value.InclusiveDuration);
				}
				string jsonCompileTimes = JsonSerializer.Serialize(compileTimes);
				await FileReference.WriteAllTextAsync(compileTimingFile, jsonCompileTimes);
			}

			return 0;
		}

		private static void GroupTimingDataOnName(TimingData aggregateData, string timingName, IEnumerable<TimingData> ungroupedData)
		{
			string groupName = timingName;
			TimingData groupedTimingData = new(groupName, TimingDataType.Summary);
			IEnumerable<IGrouping<string, TimingData>> groups = [.. ungroupedData.GroupBy(i => i.Name).OrderByDescending(g => g.Sum(d => d.ExclusiveDuration))];
			foreach (IGrouping<string, TimingData> group in groups)
			{
				TimingData groupedData = new(group.Key, TimingDataType.None) { ExclusiveDuration = group.Sum(d => d.ExclusiveDuration), Count = group.Sum(d => d.Count) };
				groupedTimingData.Children.Add(group.Key, groupedData);
			}

			aggregateData.AddChild(groupedTimingData);
			aggregateData.ExclusiveDuration -= groupedTimingData.InclusiveDuration;
		}

		private void ParseTimingDataFile(string parsedFileName, ILogger logger)
		{
			logger.LogDebug("Parsing {ParsedFileName}", parsedFileName);
			// Convert input file back into summary objects.
			using (BinaryReader reader = new(File.Open(parsedFileName, FileMode.Open, FileAccess.Read)))
			{
				TimingData parsedTimingData = new(reader);

				Task compressDataTask = Task.Run(() =>
				{
					reader.BaseStream.Seek(0, SeekOrigin.Begin);
					using (MemoryStream compressedMemoryStream = new())
					{
						using (GZipStream compressionStream = new(compressedMemoryStream, CompressionMode.Compress))
						{
							reader.BaseStream.CopyTo(compressionStream);
						}

						_compressedFiles.TryAdd(parsedTimingData.Name, compressedMemoryStream.ToArray());
						_decompressedFileSizes.TryAdd(parsedTimingData.Name, (int)reader.BaseStream.Length);
					}
				});

				TimingData summarizedTimingData = new(parsedTimingData.Name, TimingDataType.Summary) { Parent = _fileTimingData };
				foreach (TimingData include in parsedTimingData.Children["IncludeTimings"].Children.Values)
				{
					summarizedTimingData.AddChild(include.Clone());
				}
				summarizedTimingData.ExclusiveDuration += parsedTimingData.Children["ClassTimings"].Children.Values.Sum(d => d.InclusiveDuration);
				summarizedTimingData.ExclusiveDuration += parsedTimingData.Children["FunctionTimings"].Children.Values.Sum(d => d.InclusiveDuration);

				// Gather and update child timing data.
				Task queueIncludesTask = Task.Run(() =>
				{
					// Flatten the includes for aggregation.
					IEnumerable<TimingData> includes = parsedTimingData.Children["IncludeTimings"].Children.Values;
					Dictionary<string, TimingData> flattenedIncludes = [];
					FlattenIncludes(flattenedIncludes, includes);
					foreach (TimingData include in flattenedIncludes.Values)
					{
						_aggregateIncludes.Add(include);
					}
				});

				Task queueClassesTask = Task.Run(() =>
				{
					// Collapse templates into single entries.
					IEnumerable<TimingData> collapsedClasses = GroupChildren(parsedTimingData.Children["ClassTimings"].Children.Values, TimingDataType.Class);
					foreach (TimingData classData in collapsedClasses)
					{
						_aggregateClasses.Add(new TimingData(classData.Name, TimingDataType.Class) { ExclusiveDuration = classData.InclusiveDuration });
					}
				});

				Task queueFunctionsTask = Task.Run(() =>
				{
					// Collapse templates into single entries.
					IEnumerable<TimingData> collapsedFunctions = GroupChildren(parsedTimingData.Children["FunctionTimings"].Children.Values, TimingDataType.Function);
					foreach (TimingData function in collapsedFunctions)
					{
						_aggregateFunctions.Add(new TimingData(function.Name, TimingDataType.Function) { ExclusiveDuration = function.InclusiveDuration });
					}
				});

				while (!compressDataTask.IsCompleted || !queueIncludesTask.IsCompleted || !queueClassesTask.IsCompleted || !queueFunctionsTask.IsCompleted)
				{
					Thread.Sleep(TimeSpan.FromMilliseconds(50));
				}

				lock (_addFileLock)
				{
					_fileTimingData!.AddChild(summarizedTimingData);
				}
			}
		}

		private static void FlattenIncludes(Dictionary<string, TimingData> includes, IEnumerable<TimingData> includeData)
		{
			foreach (TimingData include in includeData)
			{
				TimingData? aggregatedInclude;
				if (includes.TryGetValue(include.Name, out aggregatedInclude))
				{
					aggregatedInclude.ExclusiveDuration += include.ExclusiveDuration;
					aggregatedInclude.Count += 1;
				}
				else
				{
					includes.Add(include.Name, new TimingData(include.Name, TimingDataType.Include) { ExclusiveDuration = include.ExclusiveDuration });
				}

				FlattenIncludes(includes, include.Children.Values);
			}
		}

		private static IEnumerable<TimingData> GroupChildren(IEnumerable<TimingData> children, TimingDataType type)
		{
			List<TimingData> groupedChildren = [];
			Dictionary<string, List<TimingData>> childGroups = [];
			foreach (TimingData child in children)
			{
				// See if this is a templated class. If not, add it as is.
				Match match = Regex.Match(child.Name, @"^([^<]*)(?<Template><.*>)");
				if (!match.Success)
				{
					groupedChildren.Add(child);
				}
				else
				{
					// Generate group name from template.
					int templateParamCount = match.Groups["Template"].Value.Count(c => c == ',') + 1;
					List<string> templateParamSig = new(templateParamCount);
					for (int i = 0; i < templateParamCount; ++i)
					{
						templateParamSig.Add("...");
					}
					string groupName = child.Name.Replace(match.Groups["Template"].Value, String.Format("<{0}>", String.Join(", ", templateParamSig)), StringComparison.Ordinal);

					// See if we have a group for this template already. If not, add it.
					if (!childGroups.TryGetValue(groupName, out List<TimingData>? value))
					{
						value = [];
						childGroups.Add(groupName, value);
					}

					value.Add(child);
				}
			}

			// Add grouped children.
			foreach (KeyValuePair<string, List<TimingData>> group in childGroups)
			{
				if (group.Value.Count == 1)
				{
					groupedChildren.Add(group.Value.First());
					continue;
				}

				TimingData newViewModel = new(group.Key, type);

				foreach (TimingData child in group.Value)
				{
					TimingData newChild = new(child.Name, child.Type) { Parent = newViewModel, ExclusiveDuration = child.ExclusiveDuration };
					newViewModel.AddChild(newChild);
				}

				groupedChildren.Add(newViewModel);
			}

			return groupedChildren;
		}
	}
}
