// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildTool.Configuration.CompileWarnings;

namespace UnrealBuildTool
{
	/// <summary>
	/// C++ compiler warning settings -- rules-validation warnings (partial of <see cref="CppCompileWarnings"/>).
	/// </summary>
	public partial class CppCompileWarnings
	{
		/// <summary>
		/// How to treat module unsupported validation messages
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine]
		[BasicWarningLevelDefault(WarningLevel.Warning)]
		public WarningLevel ModuleUnsupportedWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.ModuleUnsupportedWarningLevel, _moduleUnsupportedWarningLevel);
			set => _moduleUnsupportedWarningLevel = value;
		}
		private WarningLevel _moduleUnsupportedWarningLevel;

		/// <summary>
		/// How to treat plugin specific module unsupported validation messages
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine]
		[BasicWarningLevelDefault(WarningLevel.Off)]
		public WarningLevel PluginModuleUnsupportedWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.PluginModuleUnsupportedWarningLevel, _pluginModuleUnsupportedWarningLevel);
			set => _pluginModuleUnsupportedWarningLevel = value;
		}
		private WarningLevel _pluginModuleUnsupportedWarningLevel;

		/// <summary>
		/// How to treat general module include path validation messages
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine]
		[BasicWarningLevelDefault(WarningLevel.Off)]
		public WarningLevel ModuleIncludePathWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.ModuleIncludePathWarningLevel, _moduleIncludePathWarningLevel);
			set => _moduleIncludePathWarningLevel = value;
		}
		private WarningLevel _moduleIncludePathWarningLevel;

		/// <summary>
		/// How to treat private module include path validation messages, where a module is adding an include path that exposes private headers
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine]
		[BasicWarningLevelDefault(WarningLevel.Off)]
		public WarningLevel ModuleIncludePrivateWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.ModuleIncludePrivateWarningLevel, _moduleIncludePrivateWarningLevel);
			set => _moduleIncludePrivateWarningLevel = value;
		}
		private WarningLevel _moduleIncludePrivateWarningLevel;

		/// <summary>
		/// How to treat unnecessary module sub-directory include path validation messages
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine]
		[BasicWarningLevelDefault(WarningLevel.Off)]
		public WarningLevel ModuleIncludeSubdirectoryWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.ModuleIncludeSubdirectoryWarningLevel, _moduleIncludeSubdirectoryWarningLevel);
			set => _moduleIncludeSubdirectoryWarningLevel = value;
		}
		private WarningLevel _moduleIncludeSubdirectoryWarningLevel;

		/// <summary>
		/// How to treat conflicts when a disabled plugin is being enabled by another plugin referencing it
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine]
		[BasicWarningLevelDefault(WarningLevel.Default)]
		public WarningLevel DisablePluginsConflictWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.DisablePluginsConflictWarningLevel, _disablePluginsConflictWarningLevel);
			set => _disablePluginsConflictWarningLevel = value;
		}
		private WarningLevel _disablePluginsConflictWarningLevel;

		/// <summary>
		/// Enable warnings for when there are .gen.cpp files that could be inlined in a matching handwritten cpp file
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine]
		[BasicWarningLevelDefault(WarningLevel.Off)]
		public WarningLevel NonInlinedGenCppWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.NonInlinedGenCppWarningLevel, _nonInlinedGenCppWarningLevel);
			set => _nonInlinedGenCppWarningLevel = value;
		}
		private WarningLevel _nonInlinedGenCppWarningLevel;

		/// <summary>
		/// What to do when PGO Optimize is requested but the profile data is missing, ambiguous, or stale.
		/// If not an error PGO will be disabled, optionally force enabling LTCG based on platform settings.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine]
		[BasicWarningLevelDefault(WarningLevel.Warning)]
		public WarningLevel UnusablePGODataWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.UnusablePGODataWarningLevel, _unusablePGODataWarningLevel);
			set => _unusablePGODataWarningLevel = value;
		}
		private WarningLevel _unusablePGODataWarningLevel;

		/// <summary>
		/// How to treat circular dependencies for modules
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine]
		[BasicWarningLevelDefault(WarningLevel.Warning)]
		public WarningLevel CircularDependencyWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.CircularDependencyWarningLevel, _circularDependencyWarningLevel);
			set => _circularDependencyWarningLevel = value;
		}
		private WarningLevel _circularDependencyWarningLevel;

		/// <summary>
		/// How to treat a source file whose first include is not its matching header. Only checked in modules using
		/// PCHUsageMode.UseExplicitOrSharedPCHs with IWYUSupport enabled, in targets with bEnforceIWYU. Under -WarningsAsErrors, Warning is reported as Error.
		/// Errors fail the build until the file is fixed; queries, exports, project generation and IWYU mode only log them.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine]
		[BasicWarningLevelDefault(WarningLevel.Error)]
		public WarningLevel FirstIncludeWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.FirstIncludeWarningLevel, _firstIncludeWarningLevel);
			set => _firstIncludeWarningLevel = value;
		}
		private WarningLevel _firstIncludeWarningLevel;

		/// <summary>
		/// Gets the level to report a rules-validation message at. <see cref="WarningLevel.Warning"/> becomes <see cref="WarningLevel.Error"/> when the target, or the module
		/// the message is about, treats warnings as errors. Generating project files never promotes, so a warning doesn't stop the IDE from getting project files.
		/// </summary>
		/// <param name="level">The warning level of a single rules-validation setting.</param>
		/// <param name="target">The target being built.</param>
		/// <param name="module">The module the message is about, if any.</param>
		/// <returns>The warning level to report at.</returns>
		internal static WarningLevel GetRulesValidationLevel(WarningLevel level, ReadOnlyTargetRules target, ModuleRules? module = null)
		{
			bool warningsAsErrors = (target.bWarningsAsErrors || (module?.bWarningsAsErrors ?? false)) && !target.bGenerateProjectFiles;
			return PromoteWarningLevel(level, warningsAsErrors);
		}
	}
}
