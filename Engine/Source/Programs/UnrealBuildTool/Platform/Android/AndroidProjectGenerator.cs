// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Base class for platform-specific project generators
	/// </summary>
	class AndroidProjectGenerator : PlatformProjectGenerator
	{
		/// <summary>
		/// Whether Android Game Development Extension is installed in the system. See https://developer.android.com/games/agde for more details.
		/// May be disabled by using -noagde on commandline
		/// </summary>
		private bool AGDEInstalled => _agdeInstalledTask.Result;

		private readonly Task<bool> _agdeInstalledTask;

		public AndroidProjectGenerator(CommandLineArguments arguments, ILogger logger)
			: base(logger)
		{
			_agdeInstalledTask = Task.Run(() =>
			{
				if (OperatingSystem.IsWindows() && !arguments.HasOption("-noagde"))
				{
					if (Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"SOFTWARE\WOW6432Node\Google\AndroidGameDevelopmentExtension")?.ValueCount > 0)
					{
						return true;
					}

					try
					{
						string? programFiles86 = Environment.GetEnvironmentVariable("ProgramFiles(x86)");
						if (programFiles86 != null)
						{
							string vswhereExe = Path.Join(programFiles86, @"Microsoft Visual Studio\Installer\vswhere.exe");
							if (File.Exists(vswhereExe))
							{
								using (Process p = new())
								{
									ProcessStartInfo info = new()
									{
										FileName = vswhereExe,
										Arguments = @"-find Common7\IDE\Extensions\*\Google.VisualStudio.Android.dll",
										RedirectStandardOutput = true,
										UseShellExecute = false
									};
									p.StartInfo = info;
									p.Start();
									return p.StandardOutput.ReadToEnd().Contains("Google.VisualStudio.Android.dll", StringComparison.Ordinal);
								}
							}
						}
					}
					catch (Exception ex)
					{
						logger.LogInformation("Failed to identify AGDE installation status: {Message}", ex.Message);
					}
				}
				return false;
			});
		}

		/// <summary>
		/// Enumerate all the platforms that this generator supports
		/// </summary>
		public override IEnumerable<UnrealTargetPlatform> GetPlatforms()
		{
			yield return UnrealTargetPlatform.Android;
		}

		/// <inheritdoc/>
		public override bool HasVisualStudioSupport(VSSettings inVSSettings)
		{
			// Debugging, etc. are dependent on the TADP being installed
			return AGDEInstalled;
		}

		/// <inheritdoc/>
		public override string GetVisualStudioPlatformName(VSSettings inVSSettings)
		{
			string platformName = inVSSettings.Platform.ToString();

			if (inVSSettings.Platform == UnrealTargetPlatform.Android && AGDEInstalled)
			{
				string longAbi = GetLongAbi(inVSSettings);
				platformName = $"Android-{longAbi}";
			}

			return platformName;
		}

		/// <inheritdoc/>
		public override void GetAdditionalVisualStudioPropertyGroups(VSSettings inVSSettings, StringBuilder projectFileBuilder)
		{
			if (AGDEInstalled)
			{
				base.GetAdditionalVisualStudioPropertyGroups(inVSSettings, projectFileBuilder);
			}
		}

		private static string GetShortAbi(VSSettings inVSSettings)
		{
			if (inVSSettings.Architecture == null)
			{
				throw new BuildException("Architecture cannot be null");
			}
			else if (inVSSettings.Architecture == UnrealArch.Arm64)
			{
				return "arm64";
			}
			else if (inVSSettings.Architecture == UnrealArch.X64)
			{
				return "x64";
			}
			else
			{
				throw new BuildException($"Unexpected architecture: {inVSSettings.Architecture}");
			}
		}

		private static string GetLongAbi(VSSettings inVSSettings)
		{
			if (inVSSettings.Architecture == null)
			{
				throw new BuildException("Architecture cannot be null");
			}
			else if (inVSSettings.Architecture == UnrealArch.Arm64)
			{
				return "arm64-v8a";
			}
			else if (inVSSettings.Architecture == UnrealArch.X64)
			{
				return "x86_64";
			}
			else
			{
				throw new BuildException($"Unexpected architecture: {inVSSettings.Architecture}");
			}
		}

		/// <inheritdoc/>
		public override void GetVisualStudioPathsEntries(VSSettings inVSSettings, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath, StringBuilder projectFileBuilder)
		{
			if (AGDEInstalled)
			{
				string shortAbi = GetShortAbi(inVSSettings);
				string longAbi = GetLongAbi(inVSSettings);

				string apkLocation = Path.Combine(
					Path.GetDirectoryName(nmakeOutputPath.FullName)!,
					Path.GetFileNameWithoutExtension(nmakeOutputPath.FullName) + $"-{shortAbi}.apk");

				projectFileBuilder.AppendLine($"    <AndroidApkLocation>{MSBuildEscaping.EscapeLiteralText(apkLocation)}</AndroidApkLocation>");
				string intermediateRootPath = Path.GetFullPath(Path.GetDirectoryName(nmakeOutputPath.FullName) + @"\..\..\Intermediate\Android\");
				List<string> symbolLocations =
				[
					Path.Combine(intermediateRootPath, shortAbi, "jni", longAbi),
					Path.Combine(intermediateRootPath, shortAbi, "libs", longAbi),
					Path.Combine(intermediateRootPath, "LLDBSymbolsLibs", shortAbi) // support bDontBundleLibrariesInAPK
				];
				projectFileBuilder.AppendLine($"    <AndroidSymbolDirectories>{String.Join(";", symbolLocations.Select(MSBuildEscaping.EscapeLiteralText))}</AndroidSymbolDirectories>");
			}
			else
			{
				base.GetVisualStudioPathsEntries(inVSSettings, targetType, targetRulesPath, projectFilePath, nmakeOutputPath, projectFileBuilder);
			}
		}

		public override string GetExtraBuildArguments(VSSettings inVSSettings)
		{
			if (AGDEInstalled)
			{
				return $" -ForceAPKGeneration -FastIterate" + base.GetExtraBuildArguments(inVSSettings);
			}
			else
			{
				return base.GetExtraBuildArguments(inVSSettings);
			}
		}

		public override string GetVisualStudioUserFileStrings(VisualStudioUserFileSettings vcUserFileSettings, VSSettings inVSSettings, string inConditionString, TargetRules inTargetRules, FileReference targetRulesPath, FileReference projectFilePath, FileReference? nmakeOutputPath, string projectName, string uprojectPath, string? foreignUProjectPath)
		{
			if (AGDEInstalled
				&& (inVSSettings.Platform == UnrealTargetPlatform.Android)
				&& ((inTargetRules.Type == TargetRules.TargetType.Client) || (inTargetRules.Type == TargetRules.TargetType.Game)))
			{
				StringBuilder output = new();
				output.AppendLine("  <PropertyGroup " + inConditionString + ">");

				UnrealArchitectures? architectures = inVSSettings.Architecture != null ? new UnrealArchitectures(inVSSettings.Architecture.Value) : null;
				Dictionary<DirectoryReference, DirectoryReference> sourceFileMap = ProjectFileGenerator.GenerateSourceMap(inTargetRules, inTargetRules.ProjectFile, inVSSettings.Platform, architectures);
				output.Append("    <AndroidLldbStartupCommands>");
				output.Append($"command script import \"{MSBuildEscaping.EscapeLiteralText(Path.Combine(Unreal.EngineDirectory.FullName, "Extras", "LLDBDataFormatters", "UEDataFormatters_2ByteChars.py"))}\";");
				output.AppendJoin(';', sourceFileMap.Select(from_to => $"setting append target.source-map {MSBuildEscaping.EscapeLiteralText(from_to.Key.FullName)} {MSBuildEscaping.EscapeLiteralText(from_to.Value.FullName)}"));
				output.Append(sourceFileMap.Count != 0 ? ";" : "");
				output.AppendLine($"$(AndroidLldbStartupCommands)</AndroidLldbStartupCommands>");
				vcUserFileSettings.PatchProperty("AndroidLldbStartupCommands");

				if (nmakeOutputPath != null)
				{
					// It's critical to have AndroidDebugTarget here and for it to be before properties that use it (e.g. AndroidPostApkInstallCommands), otherwise MSBuild will evaluate it to empty string.
					output.AppendLine("    <AndroidDebugTarget />");

					string uatPath = MSBuildEscaping.EscapeLiteralText(Path.Combine(Unreal.RootDirectory.FullName, "Engine", "Build", "BatchFiles", "RunUAT.bat"));
					string shortAbi = GetShortAbi(inVSSettings);

					// AGDE specifies current debug target in AndroidDebugTarget property in a form of "model:serial:arch".
					// AndroidDebugTarget is a special property and needs to be evaluated in-line. And the push script needs the device serial as first argument to push to the correct device. 
					// MSBuild Property Functions allow to invoke limited C# expression from with-in MSBuild, see https://learn.microsoft.com/en-us/visualstudio/msbuild/property-functions?view=vs-2022
					// They lack conditional statements, so this expression makes a branch-less variant by always appending "::" to AndroidDebugTarget,
					// so regardless of what value it has, Split(':')[1] will never throw an exception.
					if (uprojectPath.Length > 0)
					{
						string clientParam = inTargetRules.Type == TargetRules.TargetType.Client ? "-client" : "";
						string getTargetDeviceSerial = "$([System.String]::Concat($(AndroidDebugTarget), \"::\").Split(':')[1])";
						output.AppendLine(
							$"    <AndroidPostApkInstallCommands>CALL \"{uatPath}\" BuildCookRun -project=\"{MSBuildEscaping.EscapeText(uprojectPath.Replace("\"", "", StringComparison.Ordinal))}\" -FastIterate -FromMsBuild {clientParam} -skipbuild -skipcook -skipstage -deploy -config={inVSSettings.Configuration} -platform={inVSSettings.Platform} -clientarchitecture={shortAbi} -device=\"{getTargetDeviceSerial}\";$(AndroidPostApkInstallCommands)</AndroidPostApkInstallCommands>");
					}
					else
					{
						// UAT deploy can only be called with a project file. Fallback to Push_..._so.bat script
						string pushSOScript = MSBuildEscaping.EscapeLiteralText(Path.Combine(
							Path.GetDirectoryName(nmakeOutputPath.FullName)!,
							"Push_" + Path.GetFileNameWithoutExtension(nmakeOutputPath.FullName) + $"-{shortAbi}_so.bat"));
						string getTargetDeviceSerial = "$([System.String]::Concat($(AndroidDebugTarget), \"::\").Split(':')[1])";
						output.AppendLine(
							$"    <AndroidPostApkInstallCommands>IF EXIST {pushSOScript} {pushSOScript} {getTargetDeviceSerial};$(AndroidPostApkInstallCommands)</AndroidPostApkInstallCommands>");
					}

					// Ensure the following properties are up to date even if .vcxproj.user already exists and are in correct order between each other.
					vcUserFileSettings.PatchProperty("AndroidDebugTarget", true);
					vcUserFileSettings.PatchProperty("AndroidPostApkInstallCommands");
				}

				output.AppendLine("  </PropertyGroup>");
				return output.ToString();
			}

			return String.Empty;
		}
		
		public override IReadOnlyList<string> GetSystemIncludeSearchPaths(UEBuildTarget inTarget)
		{
			UnrealArch architecture = inTarget.Architectures.Architectures.Count >= 1 ? inTarget.Architectures.Architectures[0] : UnrealArch.X64;
			string ndkArch = UEDeployAndroid.GetNDKArch(architecture);
			string ndkTargetTripletName = (ndkArch == "x86_64") ? "x86_64-linux-android" : "aarch64-linux-android";
			string platformNDKHostName = UEDeployAndroid.GetPlatformNDKHostName();
			string llvmRoot = Path.Combine(Environment.ExpandEnvironmentVariables("%NDKROOT%"), "toolchains", "llvm", "prebuilt",
				platformNDKHostName);
			string sysRootInclude = Path.Combine(llvmRoot, "sysroot", "usr", "include");

			List<string> result =
			[
				sysRootInclude,
				Path.Combine(sysRootInclude, "c++", "v1"),
				Path.Combine(sysRootInclude, ndkTargetTripletName),
			];

			try
			{
				string versionFileName = Path.Combine(llvmRoot, "AndroidVersion.txt");
				using StreamReader versionFile = new(versionFileName);
				string libsVersion = versionFile.ReadLine()!;
				int majorVersionIndex = libsVersion.IndexOf('.', StringComparison.Ordinal);
				if (majorVersionIndex != -1)
				{
					libsVersion = libsVersion.Substring(0, majorVersionIndex);
				}
				
				string clangIncludePath = Path.Combine(llvmRoot, "lib", "clang", libsVersion, "include");
				result.Add(clangIncludePath);
			}
			catch (Exception e)
			{
				Logger.LogWarning(e, "{Message}", e.Message);
			}
			
			return result;
		}
	}
}
