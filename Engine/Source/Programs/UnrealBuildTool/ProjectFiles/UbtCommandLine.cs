// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics.CodeAnalysis;
using System.Text;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Kinds of script in Engine/Build/BatchFiles
/// </summary>
internal enum BuildScriptKind
{
	/// <summary>
	/// Builds a target
	/// </summary>
	Build,

	/// <summary>
	/// Rebuilds a target. Only Windows hosts have this script.
	/// </summary>
	Rebuild,

	/// <summary>
	/// Cleans a target. Only Windows hosts have this script.
	/// </summary>
	Clean,

	/// <summary>
	/// Runs UnrealBuildTool with any arguments
	/// </summary>
	RunUBT,

	/// <summary>
	/// Runs AutomationTool
	/// </summary>
	RunUAT,
}

/// <summary>
/// Finds the scripts in Engine/Build/BatchFiles that run UnrealBuildTool and AutomationTool on a host platform
/// </summary>
internal static class BuildScriptResolver
{
	/// <summary>
	/// Gets the script of a kind for a host platform
	/// </summary>
	/// <param name="kind">Kind of script</param>
	/// <param name="hostPlatform">The host platform: Win64, Mac or Linux</param>
	/// <param name="script">Receives the script, or null if the host has no script of this kind</param>
	/// <returns>True if the host has a script of this kind</returns>
	public static bool TryGetScript(BuildScriptKind kind, UnrealTargetPlatform hostPlatform, [NotNullWhen(true)] out FileReference? script)
	{
		string[]? pathFragments = null;
		if (hostPlatform == UnrealTargetPlatform.Win64)
		{
			pathFragments = kind switch
			{
				BuildScriptKind.Build => ["Build.bat"],
				BuildScriptKind.Rebuild => ["Rebuild.bat"],
				BuildScriptKind.Clean => ["Clean.bat"],
				BuildScriptKind.RunUBT => ["RunUBT.bat"],
				BuildScriptKind.RunUAT => ["RunUAT.bat"],
				_ => null,
			};
		}
		else if (hostPlatform == UnrealTargetPlatform.Mac || hostPlatform == UnrealTargetPlatform.Linux)
		{
			pathFragments = kind switch
			{
				BuildScriptKind.Build => [hostPlatform.ToString(), "Build.sh"],
				BuildScriptKind.RunUBT => ["RunUBT.sh"],
				BuildScriptKind.RunUAT => ["RunUAT.sh"],
				_ => null,
			};
		}

		script = pathFragments == null ? null : FileReference.Combine(DirectoryReference.Combine(Unreal.EngineDirectory, "Build", "BatchFiles"), pathFragments);
		return script != null;
	}

	/// <summary>
	/// Gets the script of a kind for a host platform that has one
	/// </summary>
	/// <param name="kind">Kind of script</param>
	/// <param name="hostPlatform">The host platform: Win64, Mac or Linux</param>
	/// <returns>The script</returns>
	/// <exception cref="ArgumentException">The host has no script of this kind</exception>
	public static FileReference GetScript(BuildScriptKind kind, UnrealTargetPlatform hostPlatform)
	{
		if (!TryGetScript(kind, hostPlatform, out FileReference? script))
		{
			throw new ArgumentException($"{hostPlatform} hosts have no {kind} script", nameof(kind));
		}
		return script;
	}
}

/// <summary>
/// Builds the UnrealBuildTool command line that builds one target for one platform and configuration
/// </summary>
internal class BuildCommandBuilder
{
	/// <summary>
	/// Whether building an editor target also builds ShaderCompileWorker
	/// </summary>
	public bool EditorDependsOnShaderCompileWorker = true;

	/// <summary>
	/// Whether building a target with live coding also builds LiveCodingConsole
	/// </summary>
	public bool BuildLiveCodingConsole;

	/// <summary>
	/// Whether to pass -FastPDB
	/// </summary>
	public bool AddFastPDBToProjects;

	/// <summary>
	/// Whether the target belongs to a project outside the engine directory
	/// </summary>
	public bool IsForeignProject;

	/// <summary>
	/// Whether to pass -UsePrecompiled and build no extra targets
	/// </summary>
	public bool UsePrecompiled;

	/// <summary>
	/// Whether to pass -FromMsBuild
	/// </summary>
	public bool IsFromMSBuild;

	/// <summary>
	/// Generator of the target platform, which can add arguments, or null
	/// </summary>
	public PlatformProjectGenerator? ProjectGenerator;

	/// <summary>
	/// The Windows build script, on every host
	/// </summary>
	public FileReference BuildScript { get; }

	/// <summary>
	/// The Windows rebuild script, on every host
	/// </summary>
	public FileReference RebuildScript { get; }

	/// <summary>
	/// The Windows clean script, on every host
	/// </summary>
	public FileReference CleanScript { get; }

	private readonly string? _buildToolOverride;

	private readonly string _uprojectPath;

	private readonly PlatformProjectGenerator.VSSettings _vsSettings;
	private readonly ProjectTarget _projectTarget;

	/// <summary>
	/// Creates a builder for one target, platform and configuration
	/// </summary>
	/// <param name="inVSSettings">Platform, configuration, project file format and architecture to build</param>
	/// <param name="inProjectTarget">The target to build</param>
	/// <param name="inUProjectPath">The quoted .uproject path to pass with -Project=, or an empty string for none</param>
	/// <param name="inBuildToolOverride">Argument that selects the compiler, such as -2026, or null for none</param>
	public BuildCommandBuilder(PlatformProjectGenerator.VSSettings inVSSettings, ProjectTarget inProjectTarget, string inUProjectPath, string? inBuildToolOverride = null)
	{
		_vsSettings = inVSSettings;
		_projectTarget = inProjectTarget;
		_uprojectPath = inUProjectPath;
		_buildToolOverride = inBuildToolOverride;

		BuildScript = BuildScriptResolver.GetScript(BuildScriptKind.Build, UnrealTargetPlatform.Win64);
		RebuildScript = BuildScriptResolver.GetScript(BuildScriptKind.Rebuild, UnrealTargetPlatform.Win64);
		CleanScript = BuildScriptResolver.GetScript(BuildScriptKind.Clean, UnrealTargetPlatform.Win64);
	}

	/// <summary>
	/// Gets the arguments that follow the script on the command line
	/// </summary>
	/// <param name="allowExtraTargets">Whether to also build ShaderCompileWorker and LiveCodingConsole when the settings ask for them</param>
	/// <returns>The arguments</returns>
	public string GetBuildArguments(bool allowExtraTargets = true)
	{
		string targetName = _projectTarget.TargetFilePath.GetFileNameWithoutAnyExtensions();

		StringBuilder buildArguments = new();

		buildArguments.AppendFormat("{0} {1} {2}", targetName, _vsSettings.Platform.ToString(), _vsSettings.Configuration.ToString());
		if (_uprojectPath.Length > 0)
		{
			buildArguments.AppendFormat(" -Project={0}", _uprojectPath);
		}

		List<string> extraTargets = [];
		if (!UsePrecompiled && allowExtraTargets)
		{
			TargetRules targetRulesObject = _projectTarget.TargetRules ?? throw new BuildException("Target {0} has no rules", _projectTarget.TargetFilePath);
			if (targetRulesObject.Type == TargetType.Editor && EditorDependsOnShaderCompileWorker && !Unreal.IsEngineInstalled())
			{
				string projParam = _uprojectPath.Length > 0 ? $" -Project=\\\"{_uprojectPath.Trim('"')}\\\"" : "";
				extraTargets.Add($"ShaderCompileWorker Win64 Development{projParam}");
			}
			if (targetRulesObject.bWithLiveCoding && BuildLiveCodingConsole && !Unreal.IsEngineInstalled() && targetRulesObject.Name != "LiveCodingConsole")
			{
				extraTargets.Add(targetRulesObject.bUseDebugLiveCodingConsole ? "LiveCodingConsole Win64 Debug" : "LiveCodingConsole Win64 Development");
			}
		}

		if (extraTargets.Count > 0)
		{
			buildArguments.Replace("\"", "\\\"");
			buildArguments.Insert(0, "-Target=\"");
			buildArguments.Append('"');
			foreach (string extraTarget in extraTargets)
			{
				buildArguments.AppendFormat(" -Target=\"{0} -Quiet\"", extraTarget);
			}
		}

		if (UsePrecompiled)
		{
			buildArguments.Append(" -UsePrecompiled");
		}

		// Always wait for the mutex between UBT invocations, so that building the whole solution doesn't fail.
		buildArguments.Append(" -WaitMutex");

		if (IsFromMSBuild)
		{
			buildArguments.Append(" -FromMsBuild");
		}

		if (AddFastPDBToProjects)
		{
			// Pass Fast PDB option to make use of Visual Studio's /DEBUG:FASTLINK option
			buildArguments.Append(" -FastPDB");
		}

		if (_buildToolOverride != null)
		{
			buildArguments.AppendFormat(" {0}", _buildToolOverride);
		}

		if (ProjectGenerator != null)
		{
			buildArguments.Append(ProjectGenerator.GetExtraBuildArguments(_vsSettings));
		}

		if (_vsSettings.Architecture != null)
		{
			buildArguments.AppendFormat(" -architecture={0}", _vsSettings.Architecture);
		}

		return buildArguments.ToString();
	}
}
