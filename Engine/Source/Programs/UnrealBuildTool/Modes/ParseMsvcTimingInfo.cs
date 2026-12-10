// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Parses an MSVC timing info file generated from parsing output to turn it into a form that can be used by other tooling.
	/// This is implemented as a separate mode to allow it to be done as part of the action graph.
	/// </summary>
	internal sealed class ParseMsvcTimingInfoMode : IToolMode<ParseMsvcTimingInfoMode>
	{
		public static string Name => "ParseMsvcTimingInfo";
		public static ToolModeOptions Options => ToolModeOptions.None;

		const string TimingDataRegex = @"^\t\t(?<Indent>\t*)(?<Name>[^\t]+):\s*(?<Duration>[0-9\.]+)s$";

		public async Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			FileReference inputFile = arguments.GetFileReference("-TimingFile=");
			string[] allLines = await FileReference.ReadAllLinesAsync(inputFile);

			// If the tracing argument was passed, hand off to the logic to generate a JSON file compatible with 
			// chrome://tracing
			if (arguments.HasOption("-Tracing"))
			{
				ParseTimingDataToTracingFiles(inputFile, allLines);
			}

			// Break the input file into the various sections for processing.
			List<string> includes = [];
			List<string> classes = [];
			List<string> functions = [];
			TimingDataType currentType = TimingDataType.None;
			foreach (string line in allLines)
			{
				if (String.IsNullOrWhiteSpace(line))
				{
					continue;
				}

				// Check for a change of type.
				if (line.StartsWith("Include Headers:", StringComparison.OrdinalIgnoreCase))
				{
					currentType = TimingDataType.Include;
					continue;
				}
				else if (line.StartsWith("Class Definitions:", StringComparison.OrdinalIgnoreCase))
				{
					currentType = TimingDataType.Class;
					continue;
				}
				else if (line.StartsWith("Function Definitions:", StringComparison.OrdinalIgnoreCase))
				{
					currentType = TimingDataType.Function;
					continue;
				}

				// Skip the count line, we don't need it.
				if (Regex.IsMatch(line, @"^\tCount\:\s*\d*$"))
				{
					continue;
				}

				// If we didn't change types and this isn't the count line and it doesn't match the expected output,
				//  clear the current type and move on.
				Match timingDataMatch = Regex.Match(line, TimingDataRegex);
				if (!timingDataMatch.Success)
				{
					currentType = TimingDataType.None;
					continue;
				}

				// If we get to here this is a line we want to parse. Add it to the correct collection.
				switch (currentType)
				{
					case TimingDataType.Include:
						{
							includes.Add(line);
							break;
						}

					case TimingDataType.Class:
						{
							classes.Add(line);
							break;
						}

					case TimingDataType.Function:
						{
							functions.Add(line);
							break;
						}
				}
			}

			// Build the summary.
			TimingData summary = new(inputFile.FullName.Replace(".timing.txt", String.Empty, StringComparison.Ordinal), TimingDataType.Summary);
			summary.AddChild(SummarizeParsedTimingData("IncludeTimings", TimingDataType.Include, includes));
			summary.AddChild(SummarizeParsedTimingData("ClassTimings", TimingDataType.Class, classes));
			summary.AddChild(SummarizeParsedTimingData("FunctionTimings", TimingDataType.Function, functions));

			// Write out the timing binary file.
			using (BinaryWriter writer = new(File.Open(inputFile.ChangeExtension(".cta").FullName, FileMode.Create)))
			{
				writer.Write(summary);
			}

			return 0;
		}

		private static TimingData SummarizeParsedTimingData(string summaryName, TimingDataType timingType, IEnumerable<string> lines)
		{
			TimingData summary = new(summaryName, TimingDataType.Summary);
			List<TimingData> parsedTimingData = ParseTimingDataFromLines(timingType, lines);
			foreach (TimingData data in parsedTimingData)
			{
				// See if we've already added a child that matches this data's name. If so, just add to the duration.
				TimingData? matchedData;
				if (summary.Children.TryGetValue(data.Name, out matchedData))
				{
					matchedData.Count += 1;
					matchedData.ExclusiveDuration += data.ExclusiveDuration;
				}
				else
				{
					summary.AddChild(data);
				}
			}

			return summary;
		}

		private static List<TimingData> ParseTimingDataFromLines(TimingDataType timingType, IEnumerable<string> lines)
		{
			List<TimingData> parsedTimingData = [];
			int lastDepth = 0;
			TimingData? lastTimingData = null;
			foreach (string line in lines)
			{
				int lineDepth;
				TimingData currentTimingData = ParseTimingDataFromLine(timingType, line, out lineDepth)!;
				if (lineDepth == 0)
				{
					parsedTimingData.Add(currentTimingData);
				}
				else
				{
					while (lineDepth < lastDepth)
					{
						lastTimingData = lastTimingData!.Parent;
						--lastDepth;
					}

					// If this timing data would have a parent, add the data to that parent and reduce its exclusive
					// duration by this data's inclusive duration.
					TimingData? parentData = null;
					if (lineDepth == lastDepth)
					{
						currentTimingData.Parent = lastTimingData!.Parent;
						parentData = lastTimingData.Parent;

					}
					else if (lineDepth > lastDepth)
					{
						currentTimingData.Parent = lastTimingData;
						parentData = lastTimingData;
					}

					if (parentData != null)
					{
						parentData.AddChild(currentTimingData);
						parentData.ExclusiveDuration -= currentTimingData.InclusiveDuration;
					}
				}

				lastTimingData = currentTimingData;
				lastDepth = lineDepth;
			}

			return parsedTimingData;
		}

		private static TimingData? ParseTimingDataFromLine(TimingDataType timingType, string line, out int lineDepth)
		{
			Match timingDataMatch = Regex.Match(line, TimingDataRegex);
			if (!timingDataMatch.Success)
			{
				lineDepth = -1;
				return null;
			}

			lineDepth = timingDataMatch.Groups["Indent"].Success ? timingDataMatch.Groups["Indent"].Value.Length : 0;

			TimingData parsedTimingData = new(timingDataMatch.Groups["Name"].Value, timingType);
			parsedTimingData.ExclusiveDuration = Single.Parse(timingDataMatch.Groups["Duration"].Value);

			return parsedTimingData;
		}

		#region "Chrome Tracing Parsing"

		private static void ParseTimingDataToTracingFiles(FileReference inputFile, string[] lines)
		{
			for (int lineIdx = 0; lineIdx < lines.Length;)
			{
				string line = lines[lineIdx];
				if (line.StartsWith("Include Headers:", StringComparison.Ordinal))
				{
					lineIdx = ParseIncludeHeadersToTraces(lines, lineIdx + 1, inputFile.ChangeExtension(".json"));
				}
				else if (line.StartsWith("Class Definitions:", StringComparison.Ordinal))
				{
					lineIdx = ParseDefinitions(lines, lineIdx + 1, inputFile.ChangeExtension(".classes.txt"));
				}
				else if (line.StartsWith("Function Definitions:", StringComparison.Ordinal))
				{
					lineIdx = ParseDefinitions(lines, lineIdx + 1, inputFile.ChangeExtension(".functions.txt"));
				}
				else
				{
					lineIdx++;
				}
			}
		}

		private static int ParseIncludeHeadersToTraces(string[] lines, int lineIdx, FileReference outputFile)
		{
			if (lineIdx < lines.Length && lines[lineIdx].StartsWith("\tCount:", StringComparison.Ordinal))
			{
				lineIdx++;
			}

			using (JsonWriter writer = new(outputFile))
			{
				writer.WriteObjectStart();
				writer.WriteArrayStart("traceEvents");

				Stack<float> finishTimesForIndent = new();
				finishTimesForIndent.Push(0.0f);

				float startTime = 0.0f;
				for (; lineIdx < lines.Length; lineIdx++)
				{
					Match match = Regex.Match(lines[lineIdx], "^\t\t(\t*)([^\t]+):\\s*([0-9\\.]+)s$");
					if (!match.Success)
					{
						break;
					}

					int indent = match.Groups[1].Length;
					string fileName = match.Groups[2].Value;
					float duration = Single.Parse(match.Groups[3].Value);

					while (indent <= finishTimesForIndent.Count - 1)
					{
						startTime = finishTimesForIndent.Pop();
					}

					writer.WriteObjectStart();
					writer.WriteValue("pid", 1);
					writer.WriteValue("tid", 1);
					writer.WriteValue("ts", (long)(startTime * 1000.0f * 1000.0f));
					writer.WriteValue("dur", (long)(duration * 1000.0f * 1000.0f));
					writer.WriteValue("ph", "X");
					writer.WriteValue("name", Path.GetFileName(fileName));
					writer.WriteObjectStart("args");
					writer.WriteValue("path", fileName);
					writer.WriteObjectEnd();
					writer.WriteObjectEnd();

					while (indent >= finishTimesForIndent.Count)
					{
						finishTimesForIndent.Push(startTime + duration);
					}
				}

				writer.WriteArrayEnd();
				writer.WriteObjectEnd();
			}
			return lineIdx;
		}

		private static int ParseDefinitions(string[] lines, int lineIdx, FileReference outputFile)
		{
			if (lineIdx < lines.Length && lines[lineIdx].StartsWith("\tCount:", StringComparison.Ordinal))
			{
				lineIdx++;
			}

			Dictionary<string, float> classNameToTime = [];
			for (; lineIdx < lines.Length; lineIdx++)
			{
				Match match = Regex.Match(lines[lineIdx], "^\t\t\t*([^\t]+):\\s*([0-9\\.]+)s$");
				if (!match.Success)
				{
					break;
				}

				string className = match.Groups[1].Value;

				int templateIdx = className.IndexOf('<', StringComparison.Ordinal);
				if (templateIdx != -1)
				{
					className = String.Concat(className.AsSpan(0, templateIdx), "<>");
				}

				float time;
				classNameToTime.TryGetValue(className, out time);

				time += Single.Parse(match.Groups[2].Value);
				classNameToTime[className] = time;
			}

			using (StreamWriter writer = new(outputFile.FullName))
			{
				foreach (KeyValuePair<string, float> pair in classNameToTime.OrderByDescending(x => x.Value))
				{
					writer.WriteLine("{0,7:0.000}: {1}", pair.Value, pair.Key);
				}
			}

			return lineIdx;
		}

		#endregion
	}
}
