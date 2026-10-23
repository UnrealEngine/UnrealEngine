// Copyright Epic Games, Inc. All Rights Reserved.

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
		public override bool HasVisualStudioSupport(VSSettings InVSSettings)
		{
			// Debugging, etc. are dependent on the TADP being installed
			return AGDEInstalled;
		}

		/// <inheritdoc/>
		public override string GetVisualStudioPlatformName(VSSettings InVSSettings)
		{
			string platformName = InVSSettings.Platform.ToString();

			if (InVSSettings.Platform == UnrealTargetPlatform.Android && AGDEInstalled)
			{
				string longAbi = GetLongAbi(InVSSettings);
				platformName = $"Android-{longAbi}";
			}

			return platformName;
		}

		/// <inheritdoc/>
		public override void GetAdditionalVisualStudioPropertyGroups(VSSettings InVSSettings, StringBuilder ProjectFileBuilder)
		{
			if (AGDEInstalled)
			{
				base.GetAdditionalVisualStudioPropertyGroups(InVSSettings, ProjectFileBuilder);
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
		public override void GetVisualStudioPathsEntries(VSSettings InVSSettings, TargetType TargetType, FileReference TargetRulesPath, FileReference ProjectFilePath, FileReference NMakeOutputPath, StringBuilder ProjectFileBuilder)
		{
			if (AGDEInstalled)
			{
				string shortAbi = GetShortAbi(InVSSettings);
				string longAbi = GetLongAbi(InVSSettings);

				string apkLocation = Path.Combine(
					Path.GetDirectoryName(NMakeOutputPath.FullName)!,
					Path.GetFileNameWithoutExtension(NMakeOutputPath.FullName) + $"-{shortAbi}.apk");

				ProjectFileBuilder.AppendLine($"    <AndroidApkLocation>{apkLocation}</AndroidApkLocation>");
				string intermediateRootPath = Path.GetFullPath(Path.GetDirectoryName(NMakeOutputPath.FullName) + @"\..\..\Intermediate\Android\");
				List<string> symbolLocations =
				[
					Path.Combine(intermediateRootPath, shortAbi, "jni", longAbi),
					Path.Combine(intermediateRootPath, shortAbi, "libs", longAbi),
					Path.Combine(intermediateRootPath, "LLDBSymbolsLibs", shortAbi) // support bDontBundleLibrariesInAPK
				];
				ProjectFileBuilder.AppendLine($"    <AndroidSymbolDirectories>{String.Join(";", symbolLocations)}</AndroidSymbolDirectories>");
			}
			else
			{
				base.GetVisualStudioPathsEntries(InVSSettings, TargetType, TargetRulesPath, ProjectFilePath, NMakeOutputPath, ProjectFileBuilder);
			}
		}

		public override string GetExtraBuildArguments(VSSettings InVSSettings)
		{
			if (AGDEInstalled)
			{
				return $" -ForceAPKGeneration -FastIterate" + base.GetExtraBuildArguments(InVSSettings);
			}
			else
			{
				return base.GetExtraBuildArguments(InVSSettings);
			}
		}

		public override string GetVisualStudioUserFileStrings(VisualStudioUserFileSettings VCUserFileSettings, VSSettings InVSSettings, string InConditionString, TargetRules InTargetRules, FileReference TargetRulesPath, FileReference ProjectFilePath, FileReference? NMakeOutputPath, string ProjectName, string UProjectPath, string? ForeignUProjectPath)
		{
			if (AGDEInstalled
				&& (InVSSettings.Platform == UnrealTargetPlatform.Android)
				&& ((InTargetRules.Type == TargetRules.TargetType.Client) || (InTargetRules.Type == TargetRules.TargetType.Game)))
			{
				StringBuilder output = new();
				output.AppendLine("  <PropertyGroup " + InConditionString + ">");

				Dictionary<DirectoryReference, DirectoryReference> sourceFileMap = ProjectFileGenerator.GenerateSourceMap(InTargetRules, InTargetRules.ProjectFile);
				output.Append("    <AndroidLldbStartupCommands>");
				output.Append($"command script import \"{Path.Combine(Unreal.EngineDirectory.FullName, "Extras", "LLDBDataFormatters", "UEDataFormatters_2ByteChars.py")}\";");
				output.AppendJoin(';', sourceFileMap.Select(from_to => $"setting append target.source-map {from_to.Key} {from_to.Value}"));
				output.Append(sourceFileMap.Count != 0 ? ";" : "");
				output.AppendLine($"$(AndroidLldbStartupCommands)</AndroidLldbStartupCommands>");
				VCUserFileSettings.PatchProperty("AndroidLldbStartupCommands");

				if (NMakeOutputPath != null)
				{
					// It's critical to have AndroidDebugTarget here and for it to be before properties that use it (e.g. AndroidPostApkInstallCommands), otherwise MSBuild will evaluate it to empty string.
					output.AppendLine("    <AndroidDebugTarget></AndroidDebugTarget>");

					string uatPath = Path.Combine(Unreal.RootDirectory.FullName, "Engine", "Build", "BatchFiles", "RunUAT.bat");
					string shortAbi = GetShortAbi(InVSSettings);

					// AGDE specifies current debug target in AndroidDebugTarget property in a form of "model:serial:arch".
					// AndroidDebugTarget is a special property and needs to be evaluated in-line. And the push script needs the device serial as first argument to push to the correct device. 
					// MSBuild Property Functions allow to invoke limited C# expression from with-in MSBuild, see https://learn.microsoft.com/en-us/visualstudio/msbuild/property-functions?view=vs-2022
					// They lack conditional statements, so this expression makes a branch-less variant by always appending "::" to AndroidDebugTarget,
					// so regardless of what value it has, Split(':')[1] will never throw an exception.
					if (UProjectPath.Length > 0)
					{
						string clientParam = InTargetRules.Type == TargetRules.TargetType.Client ? "-client" : "";
						string getTargetDeviceSerial = "$([System.String]::Concat($(AndroidDebugTarget), \"::\").Split(':')[1])";
						output.AppendLine(
							$"    <AndroidPostApkInstallCommands>CALL \"{uatPath}\" BuildCookRun -project=\"{UProjectPath.Replace("\"", "", StringComparison.Ordinal)}\" -FastIterate -FromMsBuild {clientParam} -skipbuild -skipcook -skipstage -deploy -config={InVSSettings.Configuration} -platform={InVSSettings.Platform} -clientarchitecture={shortAbi} -device=\"{getTargetDeviceSerial}\";$(AndroidPostApkInstallCommands)</AndroidPostApkInstallCommands>");
					}
					else
					{
						// UAT deploy can only be called with a project file. Fallback to Push_..._so.bat script
						string pushSOScript = Path.Combine(
							Path.GetDirectoryName(NMakeOutputPath.FullName)!,
							"Push_" + Path.GetFileNameWithoutExtension(NMakeOutputPath.FullName) + $"-{shortAbi}_so.bat");
						string getTargetDeviceSerial = "$([System.String]::Concat($(AndroidDebugTarget), \"::\").Split(':')[1])";
						output.AppendLine(
							$"    <AndroidPostApkInstallCommands>IF EXIST {pushSOScript} {pushSOScript} {getTargetDeviceSerial};$(AndroidPostApkInstallCommands)</AndroidPostApkInstallCommands>");
					}

					// Ensure the following properties are up to date even if .vcxproj.user already exists and are in correct order between each other.
					VCUserFileSettings.PatchProperty("AndroidDebugTarget", true);
					VCUserFileSettings.PatchProperty("AndroidPostApkInstallCommands");
				}

				output.AppendLine("  </PropertyGroup>");
				return output.ToString();
			}

			return String.Empty;
		}
		
		public override IList<string> GetSystemIncludePaths(UEBuildTarget InTarget)
		{
			UnrealArch architecture = InTarget.Architectures.Architectures.Count >= 1 ? InTarget.Architectures.Architectures[0] : UnrealArch.X64;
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
