// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// How the root output directory of an executable is found
/// </summary>
internal enum ExecutableRootDirectory
{
	/// <summary>
	/// The output directory for the target file under the .uproject directory for a monolithic or unique target in it, else the engine directory for an executable in the engine binaries, else the output directory for the target file under the engine directory
	/// </summary>
	OutputDirectoryForExecutable,

	/// <summary>
	/// The .uproject directory for a program, or for a monolithic or unique target, else the engine directory
	/// </summary>
	ProjectOrEngine,
}

/// <summary>
/// Which executable file path is made
/// </summary>
internal enum ExecutableFileKind
{
	/// <summary>
	/// No file
	/// </summary>
	None,

	/// <summary>
	/// The NMake output of a Visual Studio project: the output file of the rules, else the base name under the binaries directory with its suffixes and the executable extension
	/// </summary>
	VisualStudio,

	/// <summary>
	/// The build product of a Visual Studio Code workspace: the binary file name of the base name under the binaries directory, inside the app bundle on Mac
	/// </summary>
	VisualStudioCode,
}

/// <summary>
/// The choices of a project generator for the executable path of a combination
/// </summary>
internal sealed record ExecutablePathPolicy
{
	/// <summary>
	/// Whether the path reads the combination rules, or the default rules when there are none. Otherwise it reads the default rules, and the combination rules only for the link type and bForceTargetNameAsExeName.
	/// </summary>
	public bool RulesFromCombination { get; init; }

	/// <summary>
	/// How the root directory is found
	/// </summary>
	public ExecutableRootDirectory RootDirectory { get; init; }

	/// <summary>
	/// Whether the base name is the name of the rules instead of the target name
	/// </summary>
	public bool BaseNameFromRulesName { get; init; }

	/// <summary>
	/// Whether a shared target takes the shared name only when it is modular and its executable is not in the engine binaries
	/// </summary>
	public bool SharedNameOnlyForModularOutsideEngineBinaries { get; init; }

	/// <summary>
	/// Whether a shared game target takes the shared name
	/// </summary>
	public bool SharedNameForGame { get; init; }

	/// <summary>
	/// Whether bForceTargetNameAsExeName of the combination rules keeps the target name
	/// </summary>
	public bool ForceTargetNameAsExeName { get; init; }

	/// <summary>
	/// Which executable file path is made
	/// </summary>
	public ExecutableFileKind FileKind { get; init; }

	/// <summary>
	/// The NMake output of a Visual Studio project
	/// </summary>
	public static ExecutablePathPolicy VCProject { get; } = new()
	{
		RulesFromCombination = true,
		RootDirectory = ExecutableRootDirectory.OutputDirectoryForExecutable,
		BaseNameFromRulesName = true,
		SharedNameOnlyForModularOutsideEngineBinaries = true,
		SharedNameForGame = true,
		ForceTargetNameAsExeName = false,
		FileKind = ExecutableFileKind.VisualStudio,
	};

	/// <summary>
	/// The build product of a Visual Studio Code workspace
	/// </summary>
	public static ExecutablePathPolicy VSCode { get; } = new()
	{
		RulesFromCombination = false,
		RootDirectory = ExecutableRootDirectory.ProjectOrEngine,
		BaseNameFromRulesName = false,
		SharedNameOnlyForModularOutsideEngineBinaries = false,
		SharedNameForGame = true,
		ForceTargetNameAsExeName = false,
		FileKind = ExecutableFileKind.VisualStudioCode,
	};

	/// <summary>
	/// The root directory and executable name of an Xcode build configuration
	/// </summary>
	public static ExecutablePathPolicy Xcode { get; } = new()
	{
		RulesFromCombination = false,
		RootDirectory = ExecutableRootDirectory.OutputDirectoryForExecutable,
		BaseNameFromRulesName = false,
		SharedNameOnlyForModularOutsideEngineBinaries = true,
		SharedNameForGame = false,
		ForceTargetNameAsExeName = true,
		FileKind = ExecutableFileKind.None,
	};

	/// <summary>
	/// The root directory and executable name of a legacy Xcode build configuration
	/// </summary>
	public static ExecutablePathPolicy XcodeLegacy { get; } = new()
	{
		RulesFromCombination = false,
		RootDirectory = ExecutableRootDirectory.OutputDirectoryForExecutable,
		BaseNameFromRulesName = false,
		SharedNameOnlyForModularOutsideEngineBinaries = true,
		SharedNameForGame = false,
		ForceTargetNameAsExeName = false,
		FileKind = ExecutableFileKind.None,
	};
}

/// <summary>
/// The executable of a combination
/// </summary>
/// <param name="RootDirectory">The root output directory</param>
/// <param name="BaseName">The executable name without platform, configuration or architecture suffixes. With a Visual Studio output file of the rules, the name before the shared name test.</param>
/// <param name="File">The executable file, or null for <see cref="ExecutableFileKind.None"/></param>
internal readonly record struct CombinationExecutable(DirectoryReference RootDirectory, string BaseName, FileReference? File);

/// <summary>
/// The target rules, executable path and build command of one entry of a project target matrix, with an optional architecture
/// </summary>
internal sealed class CombinationFacts
{
	/// <summary>
	/// The entry
	/// </summary>
	public ProjectTargetMatrixEntry Entry { get; }

	/// <summary>
	/// The architecture of the combination, or null for none
	/// </summary>
	public UnrealArch? Architecture { get; }

	/// <summary>
	/// The rules created for the platform, configuration and architecture, or null when their creation threw a BuildException
	/// </summary>
	public TargetRules? Rules { get; }

	/// <summary>
	/// Creates the facts of an entry
	/// </summary>
	/// <param name="entry">The entry</param>
	/// <param name="architecture">The architecture of the combination, or null for none</param>
	/// <param name="rules">The rules created for the combination, or null</param>
	private CombinationFacts(ProjectTargetMatrixEntry entry, UnrealArch? architecture, TargetRules? rules)
	{
		Entry = entry;
		Architecture = architecture;
		Rules = rules;
	}

	/// <summary>
	/// Creates the rules of an entry once, with the delegate for the architecture when one is given
	/// </summary>
	/// <param name="entry">The entry</param>
	/// <param name="architecture">The architecture of the combination, or null for none</param>
	/// <returns>The facts</returns>
	public static CombinationFacts Create(ProjectTargetMatrixEntry entry, UnrealArch? architecture = null)
	{
		TargetRules? rules;
		try
		{
			rules = architecture != null ? entry.Target.CreateRulesDelegateWithArch(entry.Platform, entry.Configuration, architecture.Value) : entry.Target.CreateRulesDelegate(entry.Platform, entry.Configuration);
		}
		catch (BuildException)
		{
			rules = null;
		}
		return new CombinationFacts(entry, architecture, rules);
	}

	/// <summary>
	/// Gets the executable of the combination as one project generator finds it
	/// </summary>
	/// <param name="policy">The policy of the generator</param>
	/// <returns>The root directory, the base name and the file of the policy</returns>
	public CombinationExecutable GetExecutable(ExecutablePathPolicy policy)
	{
		ProjectTarget target = Entry.Target;
		TargetRules rules = (policy.RulesFromCombination ? Rules ?? target.TargetRules : target.TargetRules) ?? throw new BuildException("Target {0} has no rules", target.Name);
		UnrealTargetPlatform platform = Entry.Platform;

		UEBuildPlatform buildPlatform = UEBuildPlatform.GetBuildPlatform(platform);
		bool monolithic = buildPlatform.ShouldCompileMonolithicBinary(platform) | (policy.RulesFromCombination ? rules.LinkType == TargetLinkType.Monolithic : Rules != null && Rules.LinkType == TargetLinkType.Monolithic);

		bool inEngineBinaries = false;
		if (policy.RootDirectory == ExecutableRootDirectory.OutputDirectoryForExecutable || policy.SharedNameOnlyForModularOutsideEngineBinaries)
		{
			inEngineBinaries = UEBuildTarget.ShouldOutputExecutableToEngineBinaries(new ReadOnlyTargetRules(rules), monolithic);
		}

		DirectoryReference rootDirectory = policy.RootDirectory == ExecutableRootDirectory.ProjectOrEngine ? GetProjectOrEngineDirectory(rules, monolithic) : GetOutputDirectoryForExecutable(rules, monolithic, inEngineBinaries);

		string baseName = policy.BaseNameFromRulesName ? rules.Name : target.Name;
		if (policy.FileKind == ExecutableFileKind.VisualStudio && rules.OutputFile != null)
		{
			return new CombinationExecutable(rootDirectory, baseName, FileReference.Combine(rootDirectory, rules.OutputFile));
		}

		if (UsesSharedName(policy, rules, monolithic, inEngineBinaries))
		{
			baseName = UEBuildTarget.GetAppNameForTargetType(rules.Type);
		}

		FileReference? file = policy.FileKind switch
		{
			ExecutableFileKind.VisualStudio => GetVisualStudioFile(rules, buildPlatform, rootDirectory, baseName),
			ExecutableFileKind.VisualStudioCode => GetVisualStudioCodeFile(rules, rootDirectory, baseName),
			_ => null,
		};
		return new CombinationExecutable(rootDirectory, baseName, file);
	}

	/// <summary>
	/// Creates the builder of the build command of the combination, without its flags
	/// </summary>
	/// <param name="projectFileFormat">The Visual Studio project file format</param>
	/// <param name="uprojectPath">The quoted .uproject path to pass with -Project=, or an empty string for none</param>
	/// <param name="buildToolOverride">Argument that selects the compiler, or null for none</param>
	/// <returns>The builder</returns>
	public BuildCommandBuilder CreateBuildCommandBuilder(VCProjectFileFormat projectFileFormat, string uprojectPath, string? buildToolOverride)
	{
		return new BuildCommandBuilder(new PlatformProjectGenerator.VSSettings(Entry.Platform, Entry.Configuration, projectFileFormat, Architecture), Entry.Target, uprojectPath, buildToolOverride);
	}

	/// <summary>
	/// Gets the output directory for the executable of the target file
	/// </summary>
	/// <param name="rules">The rules of the path</param>
	/// <param name="monolithic">Whether the target is monolithic</param>
	/// <param name="inEngineBinaries">Whether the executable is in the engine binaries</param>
	/// <returns>The root directory</returns>
	private DirectoryReference GetOutputDirectoryForExecutable(TargetRules rules, bool monolithic, bool inEngineBinaries)
	{
		DirectoryReference? uprojectDirectory = DirectoryReference.FromFile(Entry.Target.UnrealProjectFilePath);
		if (uprojectDirectory != null && (monolithic || rules.BuildEnvironment == TargetBuildEnvironment.Unique) && GetRulesFile(rules).IsUnderDirectory(uprojectDirectory))
		{
			return UEBuildTarget.GetOutputDirectoryForExecutable(uprojectDirectory, GetRulesFile(rules));
		}
		if (inEngineBinaries)
		{
			return Unreal.EngineDirectory;
		}
		return UEBuildTarget.GetOutputDirectoryForExecutable(Unreal.EngineDirectory, GetRulesFile(rules));
	}

	/// <summary>
	/// Gets the .uproject directory for a program, or for a monolithic or unique target, else the engine directory
	/// </summary>
	/// <param name="rules">The rules of the path</param>
	/// <param name="monolithic">Whether the target is monolithic</param>
	/// <returns>The root directory</returns>
	private DirectoryReference GetProjectOrEngineDirectory(TargetRules rules, bool monolithic)
	{
		FileReference? uprojectFile = Entry.Target.UnrealProjectFilePath;
		if ((rules.Type == TargetType.Program || monolithic || rules.BuildEnvironment == TargetBuildEnvironment.Unique) && uprojectFile != null)
		{
			return uprojectFile.Directory;
		}
		return Unreal.EngineDirectory;
	}

	/// <summary>
	/// Checks whether the base name is the shared name of the target type
	/// </summary>
	/// <param name="policy">The policy of the generator</param>
	/// <param name="rules">The rules of the path</param>
	/// <param name="monolithic">Whether the target is monolithic</param>
	/// <param name="inEngineBinaries">Whether the executable is in the engine binaries</param>
	/// <returns>True for the shared name</returns>
	private bool UsesSharedName(ExecutablePathPolicy policy, TargetRules rules, bool monolithic, bool inEngineBinaries)
	{
		bool forceTargetName = policy.ForceTargetNameAsExeName && Rules != null && Rules.MacPlatform.bForceTargetNameAsExeName;
		// Each policy keeps the operand order of its generator, because BuildEnvironment throws for an unresolved UniqueIfNeeded
		if (policy.SharedNameOnlyForModularOutsideEngineBinaries)
		{
			if (policy.SharedNameForGame)
			{
				return !monolithic && rules.Type != TargetType.Program && !forceTargetName && rules.BuildEnvironment == TargetBuildEnvironment.Shared && !inEngineBinaries;
			}
			return !monolithic && rules.Type != TargetType.Program && !forceTargetName && !inEngineBinaries && rules.Type != TargetType.Game && rules.BuildEnvironment == TargetBuildEnvironment.Shared;
		}
		return rules.BuildEnvironment == TargetBuildEnvironment.Shared && rules.Type != TargetType.Program && (policy.SharedNameForGame || rules.Type != TargetType.Game) && !forceTargetName;
	}

	/// <summary>
	/// Gets the NMake output of a Visual Studio project for rules without an output file
	/// </summary>
	/// <param name="rules">The rules of the path</param>
	/// <param name="buildPlatform">The build platform of the entry</param>
	/// <param name="rootDirectory">The root directory</param>
	/// <param name="baseName">The base name</param>
	/// <returns>The executable file</returns>
	private FileReference GetVisualStudioFile(TargetRules rules, UEBuildPlatform buildPlatform, DirectoryReference rootDirectory, string baseName)
	{
		UnrealTargetPlatform platform = Entry.Platform;
		string platformName = platform.ToString();
		DirectoryReference outputDirectory = DirectoryReference.Combine(rootDirectory, "Binaries", platformName);
		if (!String.IsNullOrEmpty(rules.ExeBinariesSubFolder))
		{
			outputDirectory = DirectoryReference.Combine(outputDirectory, rules.ExeBinariesSubFolder);
		}

		FileReference file = FileReference.Combine(outputDirectory, baseName);
		if (Entry.Configuration != rules.UndecoratedConfiguration)
		{
			file += rules.DecoratedSeparator + platformName + rules.DecoratedSeparator + Entry.Configuration.ToString();
		}
		if (UnrealArchitectureConfig.ForPlatform(platform).RequiresArchitectureFilenames(rules.Architectures))
		{
			file += rules.Architecture.ToString();
		}
		else if (Architecture != null && UnrealArchitectureConfig.ForPlatform(platform).RequiresArchitectureFilenames(new UnrealArchitectures(Architecture.Value)))
		{
			file += Architecture.Value.ToString();
		}
		return file + buildPlatform.GetBinaryExtension(UEBuildBinaryType.Executable);
	}

	/// <summary>
	/// Gets the build product of a Visual Studio Code workspace
	/// </summary>
	/// <param name="rules">The rules of the path</param>
	/// <param name="rootDirectory">The root directory</param>
	/// <param name="baseName">The base name</param>
	/// <returns>The executable file</returns>
	private FileReference GetVisualStudioCodeFile(TargetRules rules, DirectoryReference rootDirectory, string baseName)
	{
		UnrealTargetPlatform platform = Entry.Platform;
		DirectoryReference outputDirectory = DirectoryReference.Combine(rootDirectory, "Binaries", platform.ToString());
		string binaryFileName = UEBuildTarget.MakeBinaryFileName(baseName, rules.DecoratedSeparator, platform, Entry.Configuration, rules.Architectures, rules.UndecoratedConfiguration, UEBuildBinaryType.Executable);
		string executableFilename = FileReference.Combine(outputDirectory, binaryFileName).FullName;

		// Include the path to the actual executable for a Mac app bundle
		if (platform == UnrealTargetPlatform.Mac && !rules.bIsBuildingConsoleApplication)
		{
			executableFilename += ".app/Contents/MacOS/" + Path.GetFileName(executableFilename);
		}
		return new FileReference(executableFilename);
	}

	/// <summary>
	/// Gets the file of rules that the path reads
	/// </summary>
	/// <param name="rules">The rules of the path</param>
	/// <returns>The target file of the rules</returns>
	private FileReference GetRulesFile(TargetRules rules)
	{
		return rules.File ?? throw new BuildException("Target {0} has rules without a file", Entry.Target.Name);
	}
}
