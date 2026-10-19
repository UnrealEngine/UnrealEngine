// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Threading.Tasks;
using System.Diagnostics;
using System.IO;
using System.Text.Encodings.Web;
using System.Text.Json;
using CSVStats;

namespace CSVInfo
{
    class Version
    {
        private static string VersionString = "1.09";

        public static string Get() { return VersionString; }
    };

    class Program : CommandLineTool
    {
        static int Main(string[] args)
        {
            Program program = new Program();
            if (Debugger.IsAttached)
            {
                program.Run(args);
            }
            else
            {
                try
                {
                    program.Run(args);
                }
                catch (System.Exception e)
                {
                    Console.Error.WriteLine("[ERROR] " + e.Message);
                    return 1;
                }
            }

            return 0;
        }

		static void WriteNumberOrNull(Utf8JsonWriter writer, double value)
		{
			if (double.IsFinite(value))
			{
				writer.WriteNumberValue(value);
			}
			else
			{
				writer.WriteNullValue();
			}
		}

		static void WriteNumberOrNull(Utf8JsonWriter writer, float value)
		{
			if (float.IsFinite(value))
			{
				writer.WriteNumberValue(value);
			}
			else
			{
				writer.WriteNullValue();
			}
		}

        void Run(string[] args)
        {
            string formatString =
                "Format: \n" +
                "  <csvfilename>\n"+
				"  [-showaverages] Output stat averages.\n" +
				"  [-showmin] Output stat min values.\n" +
				"  [-showmax] Output stat max values.\n" +
				"  [-showTotals] Output stat totals.\n" +
				"  [-showAllStats] Output stat values from all frames.\n" +
				"  [-showEvents] Output CSV Events and the frame they occured on.\n" +
				"  [-showMetadata] Output CSV Metadata (default: true).\n" +
				"  [-forceFullRead] (always reads the full CSV)\n" +
				"  [-quiet] (no logging. Just throws returns a non-zero error code if the CSV is bad)\n" +
				"  [-toJson <filename>] Output to a json file instead of stdout.\n" +
				"  [-statFilters <stat list>] Comma separated list of stats to output values for. Wildcards are supported (eg. LLM/*)";

			// Read the command line
			if (args.Length < 1)
            {
				WriteLine("CsvInfo " + Version.Get());
                WriteLine(formatString);
                return;
            }

            string csvFilename = args[0];

            ReadCommandLine(args);

            bool showAverages = GetBoolArg("showAverages");
            bool showMin = GetBoolArg("showMin");
            bool showMax = GetBoolArg("showMax");
			bool showTotals= GetBoolArg("showTotals");
			bool showAllStats = GetBoolArg("showAllStats");
			bool showEvents = GetBoolArg("showEvents");
			bool showMetdata = GetBoolArg("showMetadata", true);
			string jsonFilename = GetArg("toJson",false);
			string statFilterString = GetArg("statFilters",false);
			bool bReadJustHeader = !GetBoolArg("forceFullRead") && !showAverages && !showTotals && !showMin && !showMax && !showEvents && !showAllStats
								   && (statFilterString.Length == 0);

			string[] statFilters = statFilterString.Length > 0 ? statFilterString.Split(',') : null;

			CSVStats.CsvFileInfo fileInfo = new CsvFileInfo();
			CsvStats csvStats = CsvStats.ReadCSVFile(csvFilename, statFilters, 0, false, fileInfo, bReadJustHeader);

			if ( GetBoolArg("quiet") )
			{
				return;
			}

			if (jsonFilename != "")
			{
				List<string> statLines = new List<string>();
				foreach (StatSamples stat in csvStats.Stats.Values.ToArray())
				{
					statLines.Add(stat.Name);
				}
				statLines.Sort();

				// Write to a temp file and move it into place so an interrupted run never leaves a partial file
				string tempFilename = jsonFilename + ".tmp";
				try
				{
					using (FileStream stream = File.Create(tempFilename))
					using (var writer = new Utf8JsonWriter(stream, new JsonWriterOptions { Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping }))
					{
						writer.WriteStartObject();
						writer.WriteNumber("sampleCount", fileInfo.SampleCount);

						if (showMetdata && csvStats.metaData != null)
						{
							writer.WriteStartObject("metadata");
							foreach (KeyValuePair<string, string> pair in csvStats.metaData.Values)
							{
								writer.WriteString(pair.Key, pair.Value);
							}
							writer.WriteEndObject();
						}

						if (showEvents)
						{
							writer.WriteStartArray("events");
							foreach (CsvEvent csvEvent in csvStats.Events)
							{
								writer.WriteStartObject();
								writer.WriteString("EventName", csvEvent.Name);
								writer.WriteNumber("Frame", csvEvent.Frame);
								writer.WriteEndObject();
							}
							writer.WriteEndArray();
						}

						if (showTotals || showAverages || showMin || showMax || showAllStats)
						{
							writer.WriteStartObject("stats");
							foreach (string statName in statLines)
							{
								StatSamples stat = csvStats.GetStat(statName);
								// Min/max of an empty stat are sentinels, not data
								bool hasSamples = stat.samples.Count > 0;
								writer.WriteStartObject(statName);
								if (showTotals)
								{
									writer.WritePropertyName("total");
									WriteNumberOrNull(writer, stat.total);
								}
								if (showAverages)
								{
									writer.WritePropertyName("average");
									WriteNumberOrNull(writer, stat.average);
								}
								if (showMin)
								{
									writer.WritePropertyName("min");
									WriteNumberOrNull(writer, hasSamples ? stat.ComputeMinValue() : float.NaN);
								}
								if (showMax)
								{
									writer.WritePropertyName("max");
									WriteNumberOrNull(writer, hasSamples ? stat.ComputeMaxValue() : float.NaN);
								}
								if (showAllStats)
								{
									writer.WriteStartArray("all");
									foreach (float sample in stat.samples)
									{
										WriteNumberOrNull(writer, sample);
									}
									writer.WriteEndArray();
								}
								writer.WriteEndObject();
								// Utf8JsonWriter buffers everything in memory until flushed
								if (writer.BytesPending > 65536)
								{
									writer.Flush();
								}
							}
							writer.WriteEndObject();
						}
						else
						{
							// Just output stats as an array if totals/averages were not requested
							writer.WriteStartArray("stats");
							foreach (string statName in statLines)
							{
								writer.WriteStringValue(statName);
							}
							writer.WriteEndArray();
						}

						writer.WriteEndObject();
					}
					File.Move(tempFilename, jsonFilename, true);
				}
				catch
				{
					File.Delete(tempFilename);
					throw;
				}
				Console.Out.WriteLine("Wrote csv info to " + jsonFilename);
			}
			else
			{
				// Write out the sample count
				Console.Out.WriteLine("Sample Count: " + fileInfo.SampleCount);

				List<string> statLines = new List<string>();
				foreach (StatSamples stat in csvStats.Stats.Values.ToArray())
				{
					string statLine = stat.Name;
					if (showAverages)
					{
						statLine += " (" + stat.average.ToString() + ") ";
					}
					if (showTotals)
					{
						statLine += " (Total: " + stat.total.ToString()+") ";
					}
					if (showMin)
					{
						statLine += " (Min: " + stat.ComputeMinValue().ToString()+") ";
					}
					if (showMax)
					{
						statLine += " (Max: " + stat.ComputeMaxValue().ToString()+") ";
					}
					if (showAllStats)
					{
						statLine += " (All: [" + String.Join(",", stat.samples) + "]) ";
					}
					statLines.Add(statLine);
				}
				statLines.Sort();

				if (showEvents)
				{
					Console.Out.WriteLine("Events:");
					foreach (CsvEvent csvEvent in csvStats.Events)
					{
						Console.Out.WriteLine($"{csvEvent.Name}: {csvEvent.Frame}");
					}
				}

				// Write out the sorted stat names
				if (statLines.Count > 0)
				{
					Console.Out.WriteLine("Stats:");
					foreach (string statLine in statLines)
					{
						Console.Out.WriteLine("  " + statLine);
					}
				}

				if (showMetdata && csvStats.metaData != null)
				{
					// Write out the metadata, if it exists
					Console.Out.WriteLine("\nMetadata:");
					foreach (KeyValuePair<string, string> pair in csvStats.metaData.Values.ToArray())
					{
						string key = pair.Key.PadRight(20);
						Console.Out.WriteLine("  " + key + ": " + pair.Value);
					}
				}

			}
		}
    }
}
