// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Generate a clang compile_commands file for a target
	/// </summary>
	internal sealed class InlineGeneratedCpps : IToolMode<InlineGeneratedCpps>
	{
		public static string Name => "InlineGeneratedCpps";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatforms | ToolModeOptions.SingleInstance | ToolModeOptions.StartPrefetchingEngine | ToolModeOptions.ShowExecutionTime;

		/// <summary>
		/// Regex that matches #include statements.
		/// </summary>
		static readonly Regex s_includeRegex = new("^[ \t]*#[ \t]*include[ \t]*[\"](?<HeaderFile>[^\"]*)[\"]", RegexOptions.Compiled | RegexOptions.Singleline | RegexOptions.ExplicitCapture);

		/// <summary>
		/// Regex that matches #include generated header statements.
		/// </summary>
		static readonly Regex s_includeGenHeaderRegex = new("^[ \t]*#[ \t]*include[ \t]*[\"](?<HeaderFile>[^\"]*)\\.generated\\.h[\"]", RegexOptions.Compiled | RegexOptions.Multiline | RegexOptions.ExplicitCapture);

		/// <summary>
		/// Regex that matches inline macro.
		/// </summary>
		static readonly Regex s_inlineReflectionMarkupRegex = new(@"UE_INLINE_GENERATED_CPP_BY_NAME\((.+)\)", RegexOptions.Compiled | RegexOptions.Multiline);

		static readonly Regex s_enumRegex = new(@"\s*UENUM.*(\r\n?|\n)\s*enum\s+\w+\s*$", RegexOptions.Compiled | RegexOptions.Multiline);
		static readonly Regex s_sameLineCommentRegex = new(@"/\*.*\*/", RegexOptions.Compiled | RegexOptions.Singleline);
		static readonly Regex s_beginningCommentRegex = new(@"/\*.*", RegexOptions.Compiled | RegexOptions.Singleline);
		static readonly Regex s_endingCommentRegex = new(@".*\*/", RegexOptions.Compiled | RegexOptions.Singleline);
		static readonly Regex s_ifRegex = new(@"^[ \t]*#[ \t]*if.*", RegexOptions.Compiled | RegexOptions.Singleline);
		static readonly Regex s_endIfRegex = new(@"^[ \t]*#[ \t]*endif.*", RegexOptions.Compiled | RegexOptions.Singleline);

		[CommandLine("-Filter=", Description = "Set of filters for files to include in the database. Relative to the root directory, or to the project file.")]
		public List<string> FilterRules = [];

		[CommandLine("-CheckoutWithP4", Description = "Flags that this task should use p4 to check out the file before updating it.")]
		public bool CheckoutWithP4 = false;

		[CommandLine("-NoOutput", Description = "Flags that the updated files shouldn't be saved.")]
		public bool NoOutput = false;

		/// <summary>
		/// Execute the command
		/// </summary>
		/// <param name="arguments">Command line arguments</param>
		/// <returns>Exit code</returns>
		/// <param name="logger"></param>
		public async Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			arguments.ApplyTo(this);

			// Create the build configuration object, and read the settings
			BuildConfiguration buildConfiguration = new();
			XmlConfig.ApplyTo(buildConfiguration);
			arguments.ApplyTo(buildConfiguration);

			// Parse the filter argument
			FileFilter? fileFilter = null;
			if (FilterRules.Count > 0)
			{
				fileFilter = new FileFilter(FileFilterType.Exclude);
				foreach (string filterRule in FilterRules)
				{
					fileFilter.AddRules(filterRule.Split(';'));
				}
			}

			// Force C++ modules to always include their generated code directories
			UEBuildModuleCPP.ForceAddGeneratedCodeIncludePath = true;

			// Parse all the target descriptors
			List<TargetDescriptor> targetDescriptors = TargetDescriptor.ParseCommandLine(arguments, buildConfiguration, logger);

			// Generate the compile DB for each target
			using (ISourceFileWorkingSet workingSet = new EmptySourceFileWorkingSet())
			{
				// Find the compile commands for each file in the target
				Dictionary<FileReference, string> fileToCommand = [];
				foreach (TargetDescriptor targetDescriptor in targetDescriptors)
				{
					// Create a makefile for the target
					UEBuildTarget target = UEBuildTarget.Create(targetDescriptor, buildConfiguration, logger);

					// Create all the binaries and modules
					CppCompileEnvironment globalCompileEnvironment = target.CreateCompileEnvironmentForProjectFiles(logger);
					foreach (UEBuildBinary binary in target.Binaries)
					{
						CppCompileEnvironment binaryCompileEnvironment = binary.CreateBinaryCompileEnvironment(globalCompileEnvironment);

						foreach (UEBuildModuleCPP module in binary.Modules.OfType<UEBuildModuleCPP>())
						{
							UEBuildModuleCPP.InputFileCollection inputFileCollection = module.FindInputFiles(target.Platform, [], logger);

							List<FileItem> fileList = [];
							foreach (FileItem inputFile in inputFileCollection.CPPFiles)
							{
								if (fileFilter == null || fileFilter.Matches(inputFile.Location.MakeRelativeTo(Unreal.RootDirectory)))
								{
									fileList.Add(inputFile);
								}
							}

							if (fileList.Count != 0)
							{
								CppCompileEnvironment env = module.CreateCompileEnvironmentForIntellisense(target.Rules, binaryCompileEnvironment, logger);

								foreach (FileItem inputFile in fileList)
								{
									if (binaryCompileEnvironment.MetadataCache.GetListOfInlinedGeneratedCppFiles(inputFile).Any())
									{
										continue;
									}

									// Search for a header that matches this source file
									string inputFilenameWithoutCpp = inputFile.Location.GetFileName().Replace(".cpp", String.Empty, StringComparison.Ordinal);
									FileItem? foundHeader = inputFileCollection.HeaderFiles.FirstOrDefault(hf => hf.Name.Replace(".h", String.Empty, StringComparison.Ordinal) == inputFilenameWithoutCpp);
									if (foundHeader == null)
									{
										continue;
									}
									else
									{
										string headerText = await FileReference.ReadAllTextAsync(foundHeader.Location);
										if (!s_includeGenHeaderRegex.IsMatch(headerText))
										{
											continue;
										}
										else
										{
											// We can't inline the gen.cpp when the header is using an enum
											if (s_enumRegex.IsMatch(headerText))
											{
												continue;
											}
										}
									}

									List<string> textLines = [.. await FileReference.ReadAllLinesAsync(inputFile.Location)];
									if (textLines.Any(text => s_inlineReflectionMarkupRegex.IsMatch(text)))
									{
										continue;
									}

									List<string> cleanTextLines = new(textLines.Count);

									bool inComment = false;
									for (int i = 0; i < textLines.Count; i++)
									{
										string line = textLines[i];

										if (line.Contains("//", StringComparison.InvariantCultureIgnoreCase))
										{
											line = line.Substring(0, line.IndexOf("//", StringComparison.Ordinal));
										}

										if (s_sameLineCommentRegex.IsMatch(line))
										{
											line = s_sameLineCommentRegex.Replace(line, String.Empty);
										}

										if (s_beginningCommentRegex.IsMatch(line))
										{
											line = s_beginningCommentRegex.Replace(line, String.Empty);
											inComment = true;
										}

										if (s_endingCommentRegex.IsMatch(line))
										{
											line = s_endingCommentRegex.Replace(line, String.Empty);
											inComment = false;
										}

										if (inComment)
										{
											line = String.Empty;
										}

										cleanTextLines.Add(line);
									}

									Stack<int> ifEndBlocks = new();
									int lastLineOfInclude = -1;
									for (int i = 0; i < cleanTextLines.Count; i++)
									{
										string line = cleanTextLines[i];

										if (ifEndBlocks.Count == 0 && s_includeRegex.IsMatch(line))
										{
											lastLineOfInclude = i;
											continue;
										}

										if (s_ifRegex.IsMatch(line))
										{
											ifEndBlocks.Push(i);
										}
										else if (s_endIfRegex.IsMatch(line))
										{
											ifEndBlocks.Pop();
										}
									}

									try
									{
										// add the include
										{
											if (lastLineOfInclude == -1)
											{
												lastLineOfInclude = textLines.Count - 1;
												textLines.Add(String.Empty);
											}
											else if (lastLineOfInclude + 1 == textLines.Count || !String.IsNullOrEmpty(textLines[lastLineOfInclude + 1]))
											{
												textLines.Insert(lastLineOfInclude + 1, String.Empty);
											}

											textLines.Insert(lastLineOfInclude + 1, String.Format("#include UE_INLINE_GENERATED_CPP_BY_NAME({0})", foundHeader.Name.Replace(".h", String.Empty, StringComparison.Ordinal)));
											textLines.Insert(lastLineOfInclude + 1, String.Empty);
										}

										logger.LogInformation("Updating {IncludePath}", inputFile.FullName);

										if (!NoOutput)
										{
											if (CheckoutWithP4 && LoreWorkspace.IsLore)
											{
												LoreWorkspace.MakeWritable(inputFile.Location);
											}
											else if (CheckoutWithP4)
											{
												using System.Diagnostics.Process process = new();
												process.StartInfo.WindowStyle = System.Diagnostics.ProcessWindowStyle.Hidden;
												process.StartInfo.FileName = "p4.exe";
												process.StartInfo.Arguments = $"edit {inputFile.FullName}";
												process.Start();
												await process.WaitForExitAsync();
											}
											await System.IO.File.WriteAllLinesAsync(inputFile.FullName, textLines);
										}
									}
									catch (Exception ex)
									{
										logger.LogWarning("Failed to write to file: {Exception}", ex);
									}
								}
							}
						}
					}

					SourceFileMetadataCache.SaveAll();
				}
			}

			return 0;
		}
	}
}
