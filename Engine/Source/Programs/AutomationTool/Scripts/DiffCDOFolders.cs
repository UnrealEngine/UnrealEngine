// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Text;
using System.Text.Json;

namespace AutomationTool
{
	public class DiffCDOFolders : BuildCommand
	{
		public override void ExecuteBuild()
		{
			string firstRunPath = ParseParamValue("FirstRunFolder") ?? "";
			string secondRunPath = ParseParamValue("SecondRunFolder") ?? "";

			if (string.IsNullOrEmpty(firstRunPath) || string.IsNullOrEmpty(secondRunPath))
			{
				throw new AutomationException("Usage: FirstRunFolder=\"PATH from root of the project\" SecondRunFolder=\"PATH from root of the project\"");
			}

			firstRunPath = Path.Combine(Directory.GetCurrentDirectory(), firstRunPath);
			secondRunPath = Path.Combine(Directory.GetCurrentDirectory(), secondRunPath);

			if (!Directory.Exists(firstRunPath) || !Directory.Exists(secondRunPath))
			{
				throw new AutomationException("Both paths must exist. FirstRunFolder: " + firstRunPath + " SecondRunFolder: " + secondRunPath);
			}

			string[] firstRunFiles = Directory.GetFiles(firstRunPath, "*", SearchOption.AllDirectories);
			string[] secondRunFiles = Directory.GetFiles(secondRunPath, "*", SearchOption.AllDirectories);

			StringBuilder textDiff = new StringBuilder();

			for (int i = 0; i < firstRunFiles.Length; i++)
			{
				string firstFileText = File.ReadAllText(firstRunFiles[i]);
				string secondFileText = File.ReadAllText(secondRunFiles[i]);

				if (!string.Equals(firstFileText, secondFileText, StringComparison.Ordinal))
				{
					using (JsonDocument firstFileJson = JsonDocument.Parse(firstFileText))
					{
						using (JsonDocument secondFileJson = JsonDocument.Parse(secondFileText))
						{
							foreach (JsonProperty property in firstFileJson.RootElement.EnumerateObject())
							{
								JsonElement secondFileValue = secondFileJson.RootElement.GetProperty(property.Name);
								if (!string.Equals(property.Value.ToString(), secondFileValue.ToString(), StringComparison.Ordinal))
								{
									textDiff.AppendLine("Diff at: " + Path.GetRelativePath(firstRunPath, firstRunFiles[i]) + " Property: " + property.Name);
									StringBuilder propertyDiff = new StringBuilder();
									string[] firstLines = property.Value.ToString().Split(new[] { "\n" }, StringSplitOptions.None);
									string[] secondLines = secondFileValue.ToString().Split(new[] { "\n" }, StringSplitOptions.None);

									for (int lineIdx = 0; lineIdx < firstLines.Length; lineIdx++)
									{
										string firstLine = firstLines[lineIdx];
										string secondLine = secondLines[lineIdx];

										if (!string.Equals(firstLine, secondLine, StringComparison.Ordinal))
										{
											propertyDiff.AppendLine("iter 1: >>> " + firstLine);
											propertyDiff.AppendLine("iter 2: <<< " + secondLine);
										}
										else
										{
											propertyDiff.AppendLine(firstLine);
										}
									}
									textDiff.Append(propertyDiff);
									textDiff.AppendLine("--------------------------------");
								}
							}
						}
					}
				}
			}
			if (textDiff.Length > 0)
			{
				throw new AutomationException("Diff was detected.\n" + textDiff.ToString() + "\n To run locally, run Engine\\Source\\Programs\\AutomationTool\\Scripts\\diffCDOs.bat (from the root of the depot)");
			}
		}
	}
}
