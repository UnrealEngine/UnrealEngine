// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Helper functionality for optionally auditing the GDK edition on any used lib and dll files
	/// </summary>
	public static class GDKEditionAudit
	{
		private class Config
		{
			/// <summary>
			/// Whether to verify that any libs the application links to are using the same GDK edition
			/// </summary>
			[XmlConfigFile(Category = "GDKPlatform", Name = "bVerifyLibGDKEditions")]
			public bool VerifyLibGDKEditions = false;

			/// <summary>
			/// Whether to verify that any DLLs the application links to are using the same GDK edition
			/// </summary>
			[XmlConfigFile(Category = "GDKPlatform", Name = "bVerifyDLLGDKEditions")]
			public bool VerifyDLLGDKEditions = false;

			public Config()
			{
				XmlConfig.ApplyTo(this);

				VerifyLibGDKEditions |= Environment.GetCommandLineArgs().Contains("-VerifyLibGDKEditions", StringComparer.InvariantCultureIgnoreCase);
				VerifyDLLGDKEditions |= Environment.GetCommandLineArgs().Contains("-VerifyDLLGDKEditions", StringComparer.InvariantCultureIgnoreCase);
			}
		};

		/// <summary>
		/// Submission validator xml report can suggest multiple GDK editions for a single executable - the additional ones come from the libs that are linked to.
		/// This function checks all the libs we are planning to link against and warns if they were built against a different GDK
		/// </summary>
		internal static void VerifyLinkEnvironment(VCEnvironment envVars, LinkEnvironment linkEnvironment, bool buildImportLibraryOnly, ILogger logger)
		{
			Config config = new();
			if (linkEnvironment.IsBuildingLibrary || buildImportLibraryOnly || !config.VerifyLibGDKEditions)
			{
				return;
			}

			logger.LogInformation("Verifying GDK editions from linked libs...");

			// locate dumpbin
			string dumpBinPath = DirectoryReference.Combine(envVars.CompilerDir, "bin", "Hostx64", "x64", "dumpbin.exe").ToString();
			if (!File.Exists(dumpBinPath))
			{
				logger.LogWarning("Cannot verify the GDK edition of any libs because dumpbin cannot be found at {DumpBinPath}", dumpBinPath);
				return;
			}

			// collect as many libraries as we can
			List<FileReference> allLibraries = [];
			foreach (FileReference library in linkEnvironment.Libraries)
			{
				if (FileReference.Exists(library))
				{
					allLibraries.Add(library);
				}
			}
			foreach (string systemLibrary in linkEnvironment.SystemLibraries)
			{
				FileReference library = new(systemLibrary);
				if (FileReference.Exists(library))
				{
					allLibraries.Add(library);
				}
				else
				{
					foreach (DirectoryReference systemLibraryDir in linkEnvironment.SystemLibraryPaths)
					{
						library = FileReference.Combine(systemLibraryDir, systemLibrary);
						if (FileReference.Exists(library))
						{
							allLibraries.Add(library);
							break;
						}
					}
				}
			}

			// check the GDK edition for all libraries and log out any libraries that have a different GDK edition (if they have one)
			string? currentGDKEdition = UEBuildPlatformSDK.GetSDKForPlatform(linkEnvironment.Platform.ToString())!.GetInstalledVersion();
			foreach (FileReference library in allLibraries)
			{
				// skip libs that should be excluded
				if (linkEnvironment.ExcludedLibraries.Contains(library.GetFileNameWithoutExtension()))
				{
					continue;
				}

				// run DUMPBIN /SYMBOLS <lib> and parse the output for a _XBLD_GRDK_EDITION_* declaration
				string stdOutString = Utils.RunLocalProcessAndReturnStdOut(dumpBinPath, String.Format("/symbols \"{0}\"", library.FullName), null, out int exitCode);
				if (exitCode != 0)
				{
					logger.LogError("{Error}", stdOutString);
					continue;
				}
				string[] results = stdOutString.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries);
				string? gdkEdition = System.Linq.Enumerable.FirstOrDefault(results, s => s.Contains("_XBLD_GRDK_EDITION_", StringComparison.Ordinal));
				if (gdkEdition != null)
				{
					gdkEdition = gdkEdition.Substring(gdkEdition.Length - 6, 6); //take last 6 characters   _XBLD_GRDK_EDITION_YYMMQQ -> YYMMQQ
					if (gdkEdition != currentGDKEdition)
					{
						logger.LogWarning("Library {LibraryFullName} was built against GDK edition {GDKEdition}. The current GDK edition is {CurrentGDKEdition}.", library.FullName, gdkEdition, currentGDKEdition);
					}
				}
			}
		}

		/// <summary>
		/// Optionally verify that any DLLs the application links to are using the same GDK edition
		/// </summary>
		internal static void VerifyRuntimeDependencies(VCEnvironment envVars, UnrealTargetPlatform platform, IEnumerable<FileReference> runtimeFileDependencies, ILogger logger)
		{
			Config config = new();
			if (!config.VerifyDLLGDKEditions)
			{
				return;
			}
			logger.LogInformation("Verifying GDK editions from DLL dependencies...");

			// locate dumpbin
			string dumpBinPath = DirectoryReference.Combine(envVars.CompilerDir, "bin", "Hostx64", "x64", "dumpbin.exe").ToString();
			if (!File.Exists(dumpBinPath))
			{
				logger.LogWarning("Cannot verify the GDK edition of any DLLs because dumpbin cannot be found at {DumpBinPath}", dumpBinPath);
				return;
			}

			// iterate all DLLs
			string? currentGDKEdition = UEBuildPlatformSDK.GetSDKForPlatform(platform.ToString())!.GetInstalledVersion();
			foreach (FileReference fileDependency in runtimeFileDependencies)
			{
				// skip anything that's not a DLL
				if (!fileDependency.HasExtension("dll"))
				{
					continue;
				}

				try
				{
					// run DUMPBIN /SECTION:.xbld /RAWDATA:1,10000 to get the .xbld section contents. The 10000 hopefully means the entire block will be printed one one line so it's easier to parse
					string stdOutString = Utils.RunLocalProcessAndReturnStdOut(dumpBinPath, String.Format($"/NOLOGO /SECTION:.xbld /RAWDATA:1,10000 \"{fileDependency.FullName}\""), null, out int exitCode);
					if (exitCode != 0)
					{
						logger.LogError("{Error}", stdOutString);
						continue;
					}
					string[] results = stdOutString.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries);

					// parse the result.
					// Step 1: find the start of the raw data
					int startIndex = results.FindIndex(s => s.StartsWith("RAW DATA #", StringComparison.Ordinal));
					if (startIndex != -1 && startIndex < results.Length)
					{
						// Step 2: raw data is formatted <base address>:<hex data>  - separate it
						string[] rawData = results[startIndex + 1].Split([':'], StringSplitOptions.RemoveEmptyEntries);
						if (rawData.Length == 2)
						{
							// Step 3: get each byte of the hex data
							byte[] sectionBytes = [.. rawData[1].Split([' '], StringSplitOptions.RemoveEmptyEntries).Select(s => Convert.ToByte(s, 16))];
							// Step 4: convert the bytes into string table. The bytes contain a series of null-terminated strings
							string[] xbldStrings = System.Text.Encoding.ASCII.GetString(sectionBytes).Split(['\0'], StringSplitOptions.RemoveEmptyEntries);

							// find the string we're interested in
							List<string> foundGDKEditions = [];
							foreach (string xbldString in xbldStrings)
							{
								if (xbldString.StartsWith("_xbld_edition_sdktype=", StringComparison.Ordinal))
								{
									string gdkEdition = xbldString.Substring(xbldString.Length - 6, 6); // check last 6 characters - YYMMQQ
									if (gdkEdition != currentGDKEdition && !foundGDKEditions.Contains(gdkEdition))
									{
										foundGDKEditions.Add(gdkEdition);
										logger.LogWarning("Runtime dependency {FileDependency} was built against GDK edition {GDKEdition}. The current GDK edition is {CurrentGDKEdition}", fileDependency, gdkEdition, currentGDKEdition);
									}
								}
							}
						}
					}
				}
				catch (Exception)
				{
				}
			}
		}
	}
}
