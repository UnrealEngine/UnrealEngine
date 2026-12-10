// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Public Apple functions exposed to UAT
	/// </summary>
	public static class AppleExports
	{
#pragma warning disable CA1823 // unused private fields - This will be removed in a future version
#pragma warning disable IDE0052 //  unused private member - This will be removed in a future version
		[Obsolete("Deprecated in UE5.8. Modern Xcode is now the only option")]
		private static readonly bool s_forceModernXcode = Environment.CommandLine.Contains("-modernxcode", StringComparison.OrdinalIgnoreCase);
		[Obsolete("Deprecated in UE5.8. Legacy Xcode is no longer supported")]
		private static readonly bool s_forceLegacyXcode = Environment.CommandLine.Contains("-legacy xcode", StringComparison.OrdinalIgnoreCase);
#pragma warning restore IDE0052
#pragma warning restore CA1823

		private static readonly bool s_noEntitlements = Environment.CommandLine.Contains("-noEntitlements", StringComparison.OrdinalIgnoreCase);

		private static DirectoryReference? s_mobileProvisionDir;

		/// <summary>
		///  True if we should force disable entitlements based on "-noEntitlements"
		/// </summary>
		/// <returns>bool</returns>
		public static bool ForceNoEntitlements()
		{
			return s_noEntitlements;
		}

		/// <summary>
		/// Is the current project using modern xcode?
		/// </summary>
		/// <param name="projectFile"></param>
		/// <returns></returns>
		[Obsolete("Deprecated in UE5.8. Use !CreatingAppOnWindows")]
		public static bool UseModernXcode(FileReference? projectFile)
		{
			return !CreatingAppOnWindows(projectFile);
		}

		/// <summary>
		/// Is the current project being built in Apple on Windows mode?
		/// </summary>
		/// <param name="projectFile"></param>
		/// <returns></returns>
		public static bool CreatingAppOnWindows(FileReference? projectFile)
		{
			if (OperatingSystem.IsWindows())
			{
				Log.TraceInformationOnce("Building in Apple on Windows mode because the host machine is running Windows...");
				return true;
			}
			
			Log.TraceVerboseOnce("Building in Xcode Mode...");
			return false;
		}

		/// <summary>
		/// Get the given project's Swift settings
		/// </summary>
		/// <param name="projectFile"></param>
		/// <param name="targetType"></param>
		/// <param name="platform"></param>
		/// <param name="useSwiftUIMain"></param>
		/// <param name="createBridgingHeader"></param>
		public static void GetSwiftIntegrationSettings(FileReference? projectFile, TargetType targetType, UnrealTargetPlatform platform, out bool useSwiftUIMain, out bool createBridgingHeader)
		{
			if (targetType == TargetType.Editor)
			{
				useSwiftUIMain = false;
			}
			else
			{
				ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, projectFile?.Directory, platform);
				ini.TryGetValue("/Script/MacTargetPlatform.XcodeProjectSettings", "bUseSwiftUIMain", out useSwiftUIMain);
			}
			// for now always create bridging headers (which let's cpp call into swift)
			createBridgingHeader = true;
		}

		/// <summary>
		///  This is a FilePath from UE settings, like /Game/Foo/Bar.txt
		/// </summary>
		/// <param name="productDirectory">Directory to use for /Game paths</param>
		/// <param name="filePath"></param>
		/// <returns></returns>
		public static FileReference ConvertFilePath(DirectoryReference? productDirectory, string filePath)
		{
			// for FilePath params, pull the path out of the struct
			if (filePath.StartsWith("(FilePath=", StringComparison.OrdinalIgnoreCase))
			{
				string? readPath = ConfigHierarchy.GetStructEntry(filePath, "FilePath", false);
				if (readPath == null)
				{
					throw new Exception(" Failed to read file path from config");
				}
	
				filePath = readPath;
			}

			if (filePath.StartsWith("/Engine/", StringComparison.OrdinalIgnoreCase))
			{
				return FileReference.Combine(Unreal.EngineDirectory, filePath.Substring(8));
			}
			else if (productDirectory != null && filePath.StartsWith("/Game/", StringComparison.OrdinalIgnoreCase))
			{
				return FileReference.Combine(productDirectory, filePath.Substring(6));
			}
			else if (filePath.StartsWith('/'))
			{
				// Absolute path
				return new FileReference(filePath);
			}
			else
			{
				// UE-193103, using the file selector in UE will set the path relative to /Engine/Binaries/Mac
				return FileReference.Combine(Unreal.EngineDirectory, "Binaries", "Mac", filePath);
			}
		}

		/// <summary>
		/// Convert UnrealTargetPlatform to the platform that Xcode uses for -destination
		/// </summary>
		/// <param name="platform"></param>
		/// <param name="architectures">The architecture we are targeting (really, this is for Simulators)</param>
		/// <returns></returns>
		public static string GetDestinationPlatform(UnrealTargetPlatform platform, UnrealArchitectures architectures)
		{
			if (platform == UnrealTargetPlatform.Mac)
			{
				return "macOS";
			}
			else if (platform == UnrealTargetPlatform.IOS)
			{
				return architectures.SingleArchitecture == UnrealArch.IOSSimulator ? "iOS Simulator" : "iOS";
			}
			else if (platform == UnrealTargetPlatform.TVOS)
			{
				return architectures.SingleArchitecture == UnrealArch.TVOSSimulator ? "tvOS Simulator" : "tvOS";
			}
			else if (platform == UnrealTargetPlatform.VisionOS)
			{
				return architectures.SingleArchitecture == UnrealArch.IOSSimulator ? "visionOS Simulator" : "visionOS";
			}

			throw new BuildException($"Unknown plaform {platform}");
		}

		/// <summary>
		/// Different ways that xcodebuild is run, so the scripts can behave appropriately
		/// </summary>
		public enum XcodeBuildMode
		{
			/// <summary>
			/// This is when hitting Build from in Xcode
			/// </summary>
			Default = 0,
			/// <summary>
			/// This runs after building when building on commandline directly with UBT
			/// </summary>
			PostBuildSync = 1,
			/// <summary>
			/// This runs when making a fully made .app in the Staged directory
			/// </summary>
			Stage = 2,
			/// <summary>
			/// This runs when packaging a full made .app into Project/Binaries
			/// </summary>
			Package = 3,
			/// <summary>
			/// This runs when packaging a .xcarchive for distribution
			/// </summary>
			Distribute = 4,
		}

		/// <summary>
		/// Gets the AppStoreConnect auth options for a given project. Will return empty string if the project isn't set up to use ASC
		/// </summary>
		/// <param name="projectFile"></param>
		/// <returns></returns>
		public static string GetXcodeBuildAuthOptions(FileReference? projectFile)
		{
			string options = "";
			
			// handle AppStore Connect settings
			bool useAppStoreConnect;
		
			ConfigHierarchy sharedPlatformIni = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, projectFile?.Directory, UnrealTargetPlatform.Mac);
			sharedPlatformIni.TryGetValue("/Script/MacTargetPlatform.XcodeProjectSettings", "bUseAppStoreConnect", out useAppStoreConnect);
			if (useAppStoreConnect)
			{
				string? issuerID, keyID, keyPath;
				if (sharedPlatformIni.TryGetValue("/Script/MacTargetPlatform.XcodeProjectSettings", "AppStoreConnectIssuerID", out issuerID) &&
					sharedPlatformIni.TryGetValue("/Script/MacTargetPlatform.XcodeProjectSettings", "AppStoreConnectKeyID", out keyID) &&
					sharedPlatformIni.TryGetValue("/Script/MacTargetPlatform.XcodeProjectSettings", "AppStoreConnectKeyPath", out keyPath))
				{
					FileReference keyFile = ConvertFilePath(projectFile?.Directory, keyPath);
					options += $" -authenticationKeyIssuerID {issuerID}";
					options += $" -authenticationKeyID {keyID}";
					options += $" -authenticationKeyPath \"{keyFile}\"";
				}
			}

			return options;
		}

		/// <summary>
		/// Generates a stub xcode project for the given project/platform/target combo, then builds or archives it
		/// </summary>
		/// <param name="projectFile">Project to build</param>
		/// <param name="platform">Platform to build</param>
		/// <param name="architectures">The architecture we are targeting (really, this is for Simulator to pass in the -destination field)</param>
		/// <param name="configuration">Configuration to build</param>
		/// <param name="targetName">Target to build</param>
		/// <param name="buildMode">Sets an envvar used inside the xcode project to control certain features</param>
		/// <param name="logger"></param>
		/// <param name="extraOptions">Any extra options to pass to xcodebuild</param>
		/// <param name="forceDummySigning">If true, force signing with the - identity</param>
		/// <param name="destinationIds">Optional list of devices to target, mainly for adding to provision if needed</param>
		/// <returns>xcode's exit code</returns>
		public static int BuildWithStubXcodeProject(FileReference? projectFile, UnrealTargetPlatform platform, UnrealArchitectures architectures, UnrealTargetConfiguration configuration,
			string targetName, XcodeBuildMode buildMode, ILogger logger, string extraOptions = "", bool forceDummySigning = false, List<string>? destinationIds = null)
		{
			DirectoryReference? generatedProjectFile;
			// we don't use distro flag when making a modern project
			AppleExports.GenerateRunOnlyXcodeProject(projectFile, platform, targetName, forDistribution: false, noEntitlements: s_noEntitlements, logger, out generatedProjectFile);

			if (generatedProjectFile == null)
			{
				return 1;
			}

			bool useAutomaticCodeSigning = false;
			if (forceDummySigning)
			{
				extraOptions += " CODE_SIGN_STYLE=Manual CODE_SIGN_IDENTITY= PROVISIONING_PROFILE_SPECIFIER=";
			}
			else
			{
				// look for the special app store connect key information
				ConfigHierarchy sharedPlatformIni = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, projectFile?.Directory, UnrealTargetPlatform.Mac);
				sharedPlatformIni.TryGetValue("/Script/MacTargetPlatform.XcodeProjectSettings", "bUseAutomaticCodeSigning", out useAutomaticCodeSigning);

				// disable automatic signing, if some extra options imply manual
				if (extraOptions.Contains("CODE_SIGN_IDENTITY", StringComparison.Ordinal))
				{
					useAutomaticCodeSigning = false;
				}

				if (useAutomaticCodeSigning)
				{
					extraOptions += " -allowProvisioningUpdates";

					extraOptions += GetXcodeBuildAuthOptions(projectFile);

				}
			}

			// run xcodebuild on the generated project to make the .app
			string xcodeBuildAction = buildMode == XcodeBuildMode.Distribute ? "archive" : "build";
			return AppleExports.FinalizeAppWithXcode(generatedProjectFile!, platform, architectures, useAutomaticCodeSigning, targetName, configuration.ToString(), xcodeBuildAction, extraOptions + $" UE_XCODE_BUILD_MODE={buildMode}", logger, destinationIds);
		}

		/// <summary>
		/// Genearate an run-only Xcode project, that is not meant to be used for anything else besides code-signing/running/etc of the native .app bundle
		/// </summary>
		/// <param name="uprojectFile">Location of .uproject file (or null for the engine project</param>
		/// <param name="platform">The platform to generate a project for</param>
		/// <param name="targetName">The name of the target being built, so we can generate a more minimal project</param>
		/// <param name="forDistribution">True if this is making a bild for uploading to app store</param>
		/// <param name="noEntitlements">True if we should disable entitlements</param>
		/// <param name="logger">Logging object</param>
		/// <param name="generatedProjectFile">Returns the .xcworkspace that was made</param>
		public static void GenerateRunOnlyXcodeProject(FileReference? uprojectFile, UnrealTargetPlatform platform, string targetName, bool forDistribution, bool noEntitlements, ILogger logger, out DirectoryReference? generatedProjectFile)
		{
			generatedProjectFile = AppleToolChain.GenerateRunOnlyXcodeProjectAsync(uprojectFile, platform, targetName, forDistribution, noEntitlements, logger).GetAwaiter().GetResult();
		}

		/// <summary>
		/// Version of FinalizeAppWithXcode that is meant for modern xcode mode, where we assume all codesigning is setup already in the project, so nothing else is needed
		/// </summary>
		/// <param name="xcodeProject">The .xcworkspace file to build</param>
		/// <param name="platform">THe platform to make the .app for</param>
		/// <param name="architectures">The architecture we are targeting (really, this is for Simulator to pass in the -destination field)</param>
		/// <param name="useAutomaticCodeSigning">True when using automatic codesigning via xcodebuild</param>
		/// <param name="schemeName">The name of the scheme (basically the target on the .xcworkspace)</param>
		/// <param name="configuration">Which configuration to make (Debug, etc)</param>
		/// <param name="action">Action (build, archive, etc)</param>
		/// <param name="extraOptions">Extra options to pass to xcodebuild</param>
		/// <param name="logger">Logging object</param>
		/// <param name="destinationIds">Optional list of devices to target, mainly for adding to provision if needed</param>
		/// <returns>xcode's exit code</returns>
		public static int FinalizeAppWithXcode(DirectoryReference xcodeProject, UnrealTargetPlatform platform, UnrealArchitectures architectures, bool useAutomaticCodeSigning, string schemeName, string configuration, string action, string extraOptions, ILogger logger, List<string>? destinationIds=null)
		{
			return AppleToolChain.FinalizeAppWithXcode(xcodeProject, platform, architectures, useAutomaticCodeSigning, schemeName, configuration, action, extraOptions, logger, destinationIds);
		}

		/// <summary>
		/// Pass along the call to UEBuildTarget.MakeBinaryFileName, but taking an extension instead of a binary type, since the type is hidden
		/// </summary>
		/// <param name="binaryName"></param>
		/// <param name="separator"></param>
		/// <param name="platform"></param>
		/// <param name="configuration"></param>
		/// <param name="architectures"></param>
		/// <param name="undecoratedConfiguration"></param>
		/// <param name="extension"></param>
		/// <returns></returns>
		public static string MakeBinaryFileName(string binaryName, string separator, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, UnrealArchitectures architectures, UnrealTargetConfiguration undecoratedConfiguration, string? extension)
		{
			string standardBinaryName = UEBuildTarget.MakeBinaryFileName(binaryName, separator, platform, configuration, architectures, undecoratedConfiguration, UEBuildBinaryType.Executable);
			return System.IO.Path.ChangeExtension(standardBinaryName, extension);
		}

		/// <summary>
		/// Finds the latest .xcarchive for a given Target name (the .xcarchive will start with this name then have a data appended)
		/// </summary>
		/// <param name="targetName">Name of the target to look for, this will be the prefix for the .xcarchive to search for</param>
		/// <param name="searchPath">If null, look in Xcode Archives library, otherwiwse, look here</param>
		/// <returns></returns>
		public static DirectoryReference? FindLatestXcArchive(string targetName, DirectoryReference? searchPath=null)
		{
			DirectoryReference userDir = new(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile));
			DirectoryReference library = searchPath ?? DirectoryReference.Combine(userDir, "Library/Developer/Xcode/Archives");

			// order date named folders (use creating data, not name, but same thing)
			List<DirectoryReference> dateDirs = [.. DirectoryReference.EnumerateDirectories(library)];
			dateDirs.SortBy(x => Directory.GetCreationTime(x.FullName));
			dateDirs.Reverse();

			// go through each folder, starting at most recent, looking for an archive for the target
			string wildcard = $"{targetName} *.xcarchive";
			foreach (DirectoryReference dateDir in dateDirs)
			{
				List<DirectoryReference> xcArchives = [.. DirectoryReference.EnumerateDirectories(dateDir, wildcard)];
				if (xcArchives.Count > 0)
				{
					xcArchives.SortBy(x => Directory.GetCreationTime(x.FullName));
					DirectoryReference xcArchive = xcArchives.Last();

					return xcArchive;
				}
			}

			return null;
		}
		
		/// <summary>
		/// Returns the location of the Mobile Provisioning directory. Handles Mac and Windows.
		/// On mac, this value changed starting with Xcode16
		/// </summary>
		/// <returns>The location of the Mobile Provisioning directory</returns>
		public static DirectoryReference GetProvisionDirectory()
		{
			if (!String.IsNullOrEmpty(s_mobileProvisionDir?.FullName))
			{
				return s_mobileProvisionDir!;
			}
			
			if (OperatingSystem.IsMacOS())
			{
				// Default to the Xcode15 and less location
				string mobileProvisionDir = "/Library/MobileDevice/Provisioning Profiles/";
				
				// Find out the version number in Xcode.app/Contents/Info.plist
				int exitCode;
				string xcodeVersion = Utils.RunLocalProcessAndReturnStdOut("/bin/sh",
					$"-c 'plutil -extract CFBundleShortVersionString raw $(xcode-select -p)/../Info.plist'", out exitCode);
				if (exitCode == 0 && xcodeVersion != null)
				{
					// Parse the major version, we don't need the minor version.
					int major = 15;
					try
					{
						string[] tokens = xcodeVersion!.Split(".".ToCharArray());
						if (tokens.Length >= 2)
						{
							major = Int32.Parse(tokens[0]);
						}
					}
					catch (Exception)
					{
					}

					if (major >= 16)
					{
						mobileProvisionDir = "/Library/Developer/Xcode/UserData/Provisioning Profiles/";
					}
				}

				s_mobileProvisionDir = new DirectoryReference(Environment.GetEnvironmentVariable("HOME") + mobileProvisionDir);
				Console.WriteLine(" Setting Mobile Provision Profile Dir: {0}", s_mobileProvisionDir.FullName ?? "Not set");
				return s_mobileProvisionDir!;
			}
			else
			{
				s_mobileProvisionDir = new DirectoryReference(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData) + "/Apple Computer/MobileDevice/Provisioning Profiles/");
				Console.WriteLine(" Setting Mobile Provision Profile Dir: {0}", s_mobileProvisionDir.FullName ?? "Not set");
				return s_mobileProvisionDir!;
			}
		}
	}
}
