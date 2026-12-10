// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Fixes the include paths found in a header and source file
	/// </summary>
	internal sealed class FixIncludePathsMode : IToolMode<FixIncludePathsMode>
	{
		public static string Name => "FixIncludePaths";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatforms | ToolModeOptions.SingleInstance | ToolModeOptions.StartPrefetchingEngine | ToolModeOptions.ShowExecutionTime;

		/// <summary>
		/// Regex that matches #include statements.
		/// </summary>
		static readonly Regex s_includeRegex = new("^[ \t]*#[ \t]*include[ \t]*[<\"](?<HeaderFile>[^\">]*)[\">]", RegexOptions.Compiled | RegexOptions.Singleline | RegexOptions.ExplicitCapture);

		static readonly string s_unrealRootDirectory = Unreal.RootDirectory.FullName.Replace('\\', '/');
		static readonly string[] s_preferredPaths = ["/Public/", "/Private/", "/Classes/", "/Internal/", "/UHT/", "/VNI/"];
		static readonly string[] s_publicDirectories = ["Public", "Classes"];

#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by command-line parsing.
		[CommandLine("-Filter=", Description = "Set of filters for files to include in the database. Relative to the root directory, or to the project file.")]
		List<string> _filterRules = [];

		[CommandLine("-IncludeFilter=", Description = "Set of filters for #include'd lines to allow updating. Relative to the root directory, or to the project file.")]
		List<string> _includeFilterRules = [];
#pragma warning restore IDE0044

		[CommandLine("-CheckoutWithP4", Description = "Flags that this task should use p4 to check out the file before updating it.")]
		public bool CheckoutWithP4 = false;

		[CommandLine("-NoOutput", Description = "Flags that the updated files shouldn't be saved.")]
		public bool NoOutput = false;

		[CommandLine("-NoIncludeSorting", Description = "Flags that includes should not be sorted.")]
		public bool NoIncludeSorting = false;

		[CommandLine("-ForceUpdate", Description = "Forces updating and sorting the includes.")]
		public bool ForceUpdate = false;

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
			if (_filterRules.Count > 0)
			{
				fileFilter = new FileFilter(FileFilterType.Exclude);
				foreach (string filterRule in _filterRules)
				{
					fileFilter.AddRules(filterRule.Split(';'));
				}
			}

			// Parse the include filter argument
			FileFilter? includeFilter = null;
			if (_includeFilterRules.Count > 0)
			{
				includeFilter = new FileFilter(FileFilterType.Exclude);
				foreach (string filterRule in _includeFilterRules)
				{
					includeFilter.AddRules(filterRule.Split(';'));
				}
			}

			// Force C++ modules to always include their generated code directories
			UEBuildModuleCPP.ForceAddGeneratedCodeIncludePath = true;

			// Parse all the target descriptors
			List<TargetDescriptor> targetDescriptors = TargetDescriptor.ParseCommandLine(arguments, buildConfiguration, logger);

			// Generate the compile DB for each target
			using (ISourceFileWorkingSet workingSet = new EmptySourceFileWorkingSet())
			{
				HashSet<UEBuildModule> scannedModules = [];

				// Find the compile commands for each file in the target
				Dictionary<FileReference, string> fileToCommand = [];
				foreach (TargetDescriptor targetDescriptor in targetDescriptors)
				{
					// Create a makefile for the target
					UEBuildTarget target = UEBuildTarget.Create(targetDescriptor, buildConfiguration, logger);

					// Get InputLists and build Include Filter if necessary
					HashSet<FileReference> includeFileList = [];
					Dictionary<UEBuildModuleCPP, List<FileReference>> moduleToFiles = [];
					foreach (UEBuildBinary binary in target.Binaries)
					{
						foreach (UEBuildModuleCPP module in binary.Modules.OfType<UEBuildModuleCPP>())
						{
							UEBuildModuleCPP.InputFileCollection inputFileCollection = module.FindInputFiles(target.Platform, [], logger);
							List<FileItem> inputFiles =
							[
								.. inputFileCollection.HeaderFiles,
								.. inputFileCollection.CPPFiles,
								.. inputFileCollection.CCFiles,
								.. inputFileCollection.CFiles,
							];

							List<FileReference> fileList = [];
							foreach (FileItem inputFile in inputFiles)
							{
								if (fileFilter == null || fileFilter.Matches(inputFile.Location.MakeRelativeTo(Unreal.RootDirectory)))
								{
									FileReference fileRef = new(inputFile.AbsolutePath);
									fileList.Add(fileRef);
								}
							}
							moduleToFiles[module] = fileList;

							foreach (FileItem inputFile in inputFiles)
							{
								if (includeFilter == null || includeFilter.Matches(inputFile.Location.MakeRelativeTo(Unreal.RootDirectory)))
								{
									FileReference fileRef = new(inputFile.AbsolutePath);
									includeFileList.Add(fileRef);
								}
							}
						}
					}

					// List of modules that are allowed to be processed (not ThirdParty and have unfiltered files)
					HashSet<UEBuildModuleCPP> allModules = [.. moduleToFiles.Where(item => !item.Key.RulesFile.ContainsName("ThirdParty", Unreal.RootDirectory) && item.Value.Count != 0).Select(item => item.Key)];

					// Keep track of progress
					int index = 0;
					int total = allModules.Count;

					// Create the global compile environment for this target
					CppCompileEnvironment globalCompileEnvironment = target.CreateCompileEnvironmentForProjectFiles(logger);

					// Create all the binaries and modules
					foreach (UEBuildBinary binary in target.Binaries)
					{
						CppCompileEnvironment binaryCompileEnvironment = binary.CreateBinaryCompileEnvironment(globalCompileEnvironment);

						foreach (UEBuildModuleCPP module in binary.Modules.OfType<UEBuildModuleCPP>().Where(module => allModules.Contains(module)))
						{
							List<FileReference> fileList = moduleToFiles[module];

							Dictionary<string, string?> preferredPathCache = [];
							CppCompileEnvironment env = module.CreateCompileEnvironmentForIntellisense(target.Rules, binaryCompileEnvironment, logger);

							foreach (FileReference inputFile in fileList)
							{
								List<int> linesUpdated = [];
								string[] text = await FileReference.ReadAllLinesAsync(inputFile);
								bool updatedText = false;

								for (int i = 0; i < text.Length; i++)
								{
									string line = text[i];
									int lineNumber = i + 1;
									Match includeMatch = s_includeRegex.Match(line);
									if (includeMatch.Success)
									{
										string include = includeMatch.Groups[1].Value;

										char pathSep = System.IO.Path.DirectorySeparatorChar;
										if (include.Contains("/Private/", StringComparison.Ordinal) && s_publicDirectories.Any(dir => inputFile.FullName.Contains($"{pathSep}{dir}{pathSep}", StringComparison.Ordinal)))
										{
											logger.LogError("{FileName}({LineNumber}): Can not update #include '{Include}' in the public file because it may break external code that uses it.", inputFile.FullName, lineNumber, include);
											continue;
										}

										if (include.Contains("..", StringComparison.Ordinal))
										{
											logger.LogError("{FileName}({LineNumber}): Can not update #include '{Include}', relative pathing is not currently handled.", inputFile.FullName, lineNumber, include);
											continue;
										}

										//Debugger.Launch();

										string? preferredInclude = null;
										if (!preferredPathCache.TryGetValue(include, out preferredInclude))
										{
											List<DirectoryReference> includePaths =
											[
												new DirectoryReference(System.IO.Directory.GetParent(inputFile.FullName)!),
												.. env.UserIncludePaths,
												.. env.SystemIncludePaths,
											];

											// search include paths
											FileReference? foundIncludeFile = null;
											DirectoryReference? foundIncludePath = null;
											foreach (DirectoryReference includePath in includePaths)
											{
												string path = System.IO.Path.GetFullPath(System.IO.Path.Combine(includePath.FullName, include));
												if (System.IO.File.Exists(path))
												{
													foundIncludeFile = new(path);
													foundIncludePath = includePath;
													break;
												}
											}

											if (foundIncludeFile != null && !includeFileList.Contains(foundIncludeFile))
											{
												logger.LogInformation("{FileName}({LineNumber}): Skipping '{Include}' because it is filtered out.", inputFile.FullName, lineNumber, include);
												preferredInclude = include;
												preferredPathCache[include] = preferredInclude;
												continue;
											}

											if (foundIncludeFile != null)
											{
												string fullPath = foundIncludeFile.FullName.Replace('\\', '/');
												if (fullPath.Contains("ThirdParty", StringComparison.Ordinal))
												{
													logger.LogInformation("{FileName}({LineNumber}): Skipping '{Include}' because it is a third party header.", inputFile.FullName, lineNumber, include);
													preferredInclude = include;
													preferredPathCache[include] = preferredInclude;
													continue;
												}

												// if the include and the source file live in the same directory then it is OK to be relative
												if (String.Equals(System.IO.Directory.GetParent(fullPath)?.FullName, System.IO.Directory.GetParent(inputFile.FullName)?.FullName, StringComparison.OrdinalIgnoreCase) &&
													String.Equals(include, System.IO.Path.GetFileName(fullPath), StringComparison.OrdinalIgnoreCase))
												{
													logger.LogInformation("{FileName}({LineNumber}): Using '{Include}' because it is in the same directory.", inputFile.FullName, lineNumber, include);
													preferredInclude = include;
												}
												else
												{
													if (!fullPath.Contains(s_unrealRootDirectory, StringComparison.Ordinal))
													{
														logger.LogInformation("{FileName}({LineNumber}): Skipping '{Include}' because it isn't under the Unreal root directory.", inputFile.FullName, lineNumber, include);
													}
													else
													{
														string? foundPreferredPath = s_preferredPaths.FirstOrDefault(path => fullPath.Contains(path, StringComparison.Ordinal));
														if (foundPreferredPath != null)
														{
															int end = fullPath.LastIndexOf(foundPreferredPath, StringComparison.Ordinal) + foundPreferredPath.Length;
															preferredInclude = fullPath.Substring(end);

															// Is the current include a shortened version of the preferred include path?
															if (preferredInclude != include && preferredInclude.Contains(include, StringComparison.Ordinal))
															{
																logger.LogInformation("{FileName}({LineNumber}): Using '{Include}' because it is shorter than '{PreferredInclude}'.", inputFile.FullName, lineNumber, include, preferredInclude);
																preferredInclude = include;
															}
														}
														else
														{
															preferredInclude = null;

															string modulePath = fullPath;
															FileReference includeFileReference = new(fullPath);
															DirectoryReference? tempDirectory = includeFileReference.Directory;
															DirectoryReference? foundDirectory = null;
															// find the module this include is part of
															while (tempDirectory != null)
															{
																if (DirectoryReference.EnumerateFiles(tempDirectory, $"*.build.cs").Any())
																{
																	foundDirectory = tempDirectory;
																	break;
																}

																tempDirectory = tempDirectory.ParentDirectory;
															}

															if (foundDirectory != null)
															{
																preferredInclude = fullPath.Substring(foundDirectory.FullName.Length + 1);
															}
														}
													}

													preferredPathCache[include] = preferredInclude;
												}
											}

											if (preferredInclude == null)
											{
												logger.LogInformation("{FileName}({LineNumber}): Could not find path to '{IncludePath}'", inputFile.FullName, lineNumber, include);
												continue;
											}
										}

										if (ForceUpdate || (preferredInclude != null && include != preferredInclude))
										{
											logger.LogInformation("{FileName}({LineNumber}): Updated '{OldInclude}' -> '{NewInclude}'", inputFile.FullName, lineNumber, include, preferredInclude);
											text[i] = line.Replace(include, preferredInclude, StringComparison.Ordinal);
											updatedText = true;
											linesUpdated.Add(i);
										}
									}
								}

								if (updatedText)
								{
									if (!NoIncludeSorting)
									{
										SortIncludes(inputFile, linesUpdated, text);
									}

									if (!NoOutput)
									{
										logger.LogInformation("Updating {IncludePath}", inputFile.FullName);
										try
										{
											if (CheckoutWithP4 && LoreWorkspace.IsLore)
											{
												LoreWorkspace.MakeWritable(inputFile);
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
											System.IO.File.WriteAllLines(inputFile.FullName, text);
										}
										catch (Exception ex)
										{
											logger.LogWarning("Failed to write to file: {Exception}", ex);
										}
									}
								}
							}

							logger.LogInformation("[{Index}/{Total}] Processed Module {Name} ({Files} files)", ++index, total, module.Name, fileList.Count);

							scannedModules.Add(module);
						}
					}
				}
			}

			return 0;
		}

		class HeaderSortComparison : IComparer<string>
		{
			private readonly string _iwyuFileName;

			public HeaderSortComparison(string iwyuFileName)
			{
				_iwyuFileName = iwyuFileName;
			}

			public int Compare(string? x, string? y)
			{
				if (String.IsNullOrEmpty(x) && String.IsNullOrEmpty(y))
				{
					return 0;
				}

				if (String.IsNullOrEmpty(y))
				{
					return -1;
				}

				if (String.IsNullOrEmpty(x))
				{
					return 1;
				}

				// IWYU header
				if (x.Contains(_iwyuFileName, StringComparison.Ordinal))
				{
					return -1;
				}
				if (y.Contains(_iwyuFileName, StringComparison.Ordinal))
				{
					return 1;
				}

				// system includes
				if (x.Contains('<', StringComparison.Ordinal))
				{
					return 1;
				}
				if (y.Contains('<', StringComparison.Ordinal))
				{
					return -1;
				}

				// generated header
				if (x.Contains(".generated.h", StringComparison.Ordinal))
				{
					return 1;
				}
				if (y.Contains(".generated.h", StringComparison.Ordinal))
				{
					return -1;
				}

				return String.Compare(x, y, StringComparison.Ordinal);
			}
		}

		private static void SortIncludes(FileReference file, List<int> linesUpdated, string[] text)
		{
			HeaderSortComparison headerSort = new(file.GetFileNameWithoutExtension() + ".h");
			foreach (int lineIndex in linesUpdated)
			{
				int firstIncludeIndex = lineIndex;
				for (int i = lineIndex - 1; i >= 0; i--)
				{
					Match includeMatch = s_includeRegex.Match(text[i]);
					if (includeMatch.Success)
					{
						firstIncludeIndex = i;
					}
					else
					{
						break;
					}
				}

				int lastIncludeIndex = lineIndex;
				for (int i = lineIndex + 1; i < text.Length; i++)
				{
					Match includeMatch = s_includeRegex.Match(text[i]);
					if (includeMatch.Success)
					{
						lastIncludeIndex = i;
					}
					else
					{
						break;
					}
				}
				Array.Sort(text, firstIncludeIndex, lastIncludeIndex - firstIncludeIndex + 1, headerSort);
			}
		}
	}
}
