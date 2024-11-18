// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System;

namespace UnrealBuildTool
{
	internal static class WarningLevelExtensions
	{
		/// <summary>
		/// Applies a warning on top of another, given the new <paramref name="appliedWarningLevel"/> has a value, and it is not the <see cref="WarningLevel.Default"/>.
		/// </summary>
		/// <param name="inSourceWarningLevel">The source warning level to override.</param>
		/// <param name="appliedWarningLevel">The warning level to apply to the source.</param>
		/// <remarks>If <paramref name="appliedWarningLevel"/> with value of null or <see cref="WarningLevel.Default"/> will be ignored as an override.</remarks>
		internal static void ApplyWarning(this ref WarningLevel inSourceWarningLevel, WarningLevel? appliedWarningLevel)
		{
			if (appliedWarningLevel.HasValue && appliedWarningLevel.Value != WarningLevel.Default)
			{
				inSourceWarningLevel = appliedWarningLevel.Value;
			}
		}
	}

	/// <summary>
	/// Container class used for C++ compiler warning settings.
	/// </summary>
	public class CppCompileWarnings
	{
		/*
		 * To add a new compiler warning, you need to do the following:
		 * 1. Copy the following stub code:
		 *		public WarningLevel NEW_WARNING_LEVEL_NAME
		 *		{
		 *			get => ResolveWarning(null, ParentCppCompileWarnings?.NEW_WARNING_LEVEL_NAME, _NEW_WARNING_LEVEL_NAME);
		 *			set => _NEW_WARNING_LEVEL_NAME = value;
		 *		}
		 *		private WarningLevel _NEW_WARNING_LEVEL_NAME;
		 * 2. Update the ReadOnlyCppCompileWarnings class to include a forwarding property:
		 *		public WarningLevel NEW_WARNING_LEVEL_NAME => _inner.NEW_WARNING_LEVEL_NAME;
		 * 3. Set your default WarningLevel within appropraite ApplyDefaults(...) setting
		 *		For Target defaults				- private void ApplyTargetDefaults()
		 *		For CompileEnvironment defaults	- private void ApplyDefaults()
		 * 4. Access the new property through the (TargetRules|ModuleRules|CppCompileEnvironment).CppCompileWarnings as needed
		 */
		#region -- Compiler Warning Settings --

		/// <summary>
		/// Forces shadow variable warnings to be treated as errors on platforms that support it.
		/// </summary>
		[CommandLine("-ShadowVariableErrors", Value = nameof(WarningLevel.Error))]
		[RequiresUniqueBuildEnvironment]
		public WarningLevel ShadowVariableWarningLevel
		{
			get => ResolveWarning((BuildSettingsVersion x) => (x >= BuildSettingsVersion.V2) ? WarningLevel.Error : (ParentCppCompileWarnings != null ? ParentCppCompileWarnings.ShadowVariableWarningLevel : WarningLevel.Default), ParentCppCompileWarnings?.ShadowVariableWarningLevel, _shadowVariableWarningLevel);
			set => _shadowVariableWarningLevel = value;
		}
		private WarningLevel _shadowVariableWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat unsafe type casts as on platforms that support it (e.g., double->float or int64->int32)
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[RequiresUniqueBuildEnvironment]
		public WarningLevel UnsafeTypeCastWarningLevel
		{
			get => ResolveWarning(null, ParentCppCompileWarnings?.UnsafeTypeCastWarningLevel, _unsafeTypeCastWarningLevel);
			set => _unsafeTypeCastWarningLevel = value;
		}
		private WarningLevel _unsafeTypeCastWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat undefined identifiers in conditional expressions.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine("-UndefinedIdentifierWarningLevel=")]
		[RequiresUniqueBuildEnvironment]
		public WarningLevel UndefinedIdentifierWarningLevel
		{
			get => ResolveWarning(null, ParentCppCompileWarnings?.UndefinedIdentifierWarningLevel, _undefinedIdentifierWarningLevel);
			set => _undefinedIdentifierWarningLevel = value;
		}
		private WarningLevel _undefinedIdentifierWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat unhandled enumerators in switches on enumeration-typed values.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine("-SwitchUnhandledEnumeratorWarningLevel=")]
		[RequiresUniqueBuildEnvironment]
		public WarningLevel SwitchUnhandledEnumeratorWarningLevel
		{
			get => ResolveWarning(null, ParentCppCompileWarnings?.SwitchUnhandledEnumeratorWarningLevel, _switchUnhandledEnumeratorWarningLevel);
			set => _switchUnhandledEnumeratorWarningLevel = value;
		}
		private WarningLevel _switchUnhandledEnumeratorWarningLevel;

		#endregion -- Compiler Warning Settings --

		#region -- Performance Warning Settings --

		/// <summary>
		/// Indicates what warning/error level to treat potential PCH performance issues.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine("-PCHPerformanceIssueWarningLevel=")]
		public WarningLevel PCHPerformanceIssueWarningLevel
		{
			get => ResolveWarning(null, ParentCppCompileWarnings?.PCHPerformanceIssueWarningLevel, _pchPerformanceIssueWarningLevel);
			set => _pchPerformanceIssueWarningLevel = value;
		}
		private WarningLevel _pchPerformanceIssueWarningLevel;

		#endregion -- Performance Warning Settings --

		#region -- Rules Validation Warning Settings --

		/// <summary>
		/// How to treat module unsupported validation messages
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine("-ModuleUnsupportedWarningLevel=")]
		public WarningLevel ModuleUnsupportedWarningLevel
		{
			get => ResolveWarning(null, ParentCppCompileWarnings?.ModuleUnsupportedWarningLevel, _moduleUnsupportedWarningLevel);
			set => _moduleUnsupportedWarningLevel = value;
		}
		private WarningLevel _moduleUnsupportedWarningLevel;

		/// <summary>
		/// How to treat plugin specific module unsupported validation messages
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine("-PluginModuleUnsupportedWarningLevel=")]
		public WarningLevel PluginModuleUnsupportedWarningLevel
		{
			get => ResolveWarning(null, ParentCppCompileWarnings?.PluginModuleUnsupportedWarningLevel, _pluginModuleUnsupportedWarningLevel);
			set => _pluginModuleUnsupportedWarningLevel = value;
		}
		private WarningLevel _pluginModuleUnsupportedWarningLevel;

		/// <summary>
		/// How to treat general module include path validation messages
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine("-ModuleIncludePathWarningLevel=")]
		public WarningLevel ModuleIncludePathWarningLevel
		{
			get => ResolveWarning(null, ParentCppCompileWarnings?.ModuleIncludePathWarningLevel, _moduleIncludePathWarningLevel);
			set => _moduleIncludePathWarningLevel = value;
		}
		private WarningLevel _moduleIncludePathWarningLevel;

		/// <summary>
		/// How to treat private module include path validation messages, where a module is adding an include path that exposes private headers
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine("-ModuleIncludePrivateWarningLevel=")]
		public WarningLevel ModuleIncludePrivateWarningLevel
		{
			get => ResolveWarning(null, ParentCppCompileWarnings?.ModuleIncludePrivateWarningLevel, _moduleIncludePrivateWarningLevel);
			set => _moduleIncludePrivateWarningLevel = value;
		}
		private WarningLevel _moduleIncludePrivateWarningLevel;

		/// <summary>
		/// How to treat unnecessary module sub-directory include path validation messages
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine("-ModuleIncludeSubdirectoryWarningLevel=")]
		public WarningLevel ModuleIncludeSubdirectoryWarningLevel
		{
			get => ResolveWarning(null, ParentCppCompileWarnings?.ModuleIncludeSubdirectoryWarningLevel, _moduleIncludeSubdirectoryWarningLevel);
			set => _moduleIncludePrivateWarningLevel = value;
		}
		private WarningLevel _moduleIncludeSubdirectoryWarningLevel;

		/// <summary>
		/// How to treat conflicts when a disabled plugin is being enabled by another plugin referencing it
		/// </summary>
		public WarningLevel DisablePluginsConflictWarningLevel
		{
			get => ResolveWarning(null, ParentCppCompileWarnings?.DisablePluginsConflictWarningLevel, _disablePluginsConflictWarningLevel);
			set => _disablePluginsConflictWarningLevel = value;
		}
		private WarningLevel _disablePluginsConflictWarningLevel;

		/// <summary>
		/// Enable warnings for when there are .gen.cpp files that could be inlined in a matching handwritten cpp file
		/// </summary>
		public WarningLevel NonInlinedGenCppWarningLevel
		{
			get => ResolveWarning(null, ParentCppCompileWarnings?.NonInlinedGenCppWarningLevel, _nonInlinedGenCppWarningLevel);
			set => _nonInlinedGenCppWarningLevel = value;
		}
		private WarningLevel _nonInlinedGenCppWarningLevel;

		#endregion -- Rules Validation Warning Settings --

		#region -- Constructors --

		/// <summary>
		/// CppCompilerWarnings constructor based off of <see cref="TargetRules"/> context.
		/// </summary>
		/// <param name="targetRulesContextObject">The <see cref="TargetRules"/> context to construct the warnings object from.</param>
		/// <param name="logger">Logger for output.</param>
		/// <remarks>The <see cref="TargetRules"/> implicitly has no default parent context.</remarks>
		public CppCompileWarnings(TargetRules targetRulesContextObject, ILogger? logger)
		{
			BuildContextProvider = new BuildSystemContext(new TargetRulesBuildSettingsProvider(targetRulesContextObject), targetRulesContextObject, null);
			ParentCppCompileWarnings = null;
			_logger = logger;

			ApplyTargetDefaults();
		}

		/// <summary>
		/// CppCompilerWarnings constructor based off of <see cref="ModuleRules"/> context.
		/// </summary>
		/// <param name="moduleRulesContextObject">The <see cref="ModuleRules"/> context to construct the warnings object from.</param>
		/// <param name="logger">Logger for output.</param>
		/// <remarks>The provided module implicitly has a child relationship to it's <see cref="ModuleRules.Target"/>, and will yield to it's warning specifications unless overridden.</remarks>
		public CppCompileWarnings(ModuleRules moduleRulesContextObject, ILogger? logger)
		{
			BuildContextProvider = new BuildSystemContext(new ModuleRulesBuildSettingsProvider(moduleRulesContextObject), null, moduleRulesContextObject);
			ParentCppCompileWarnings = moduleRulesContextObject.Target.CppCompileWarningSettings;
			_logger = logger;
		}

		/// <summary>
		/// CppCompilerWarnings constructor based off of the explicit relationship between the newly constructed <see cref="CppCompileWarnings"/> object, and the provided parent <see cref="IBuildContextProvider"/> object.
		/// </summary>
		/// <param name="contextObject">The parent context which will be used as the default.</param>
		/// <param name="logger">Logger for output.</param>
		/// <param name="parentCompilerWarnings">The parent compiler warnings to associated with this new compiler warnings instance.</param>
		public CppCompileWarnings(IBuildContextProvider contextObject, ILogger? logger, ReadOnlyCppCompileWarnings? parentCompilerWarnings = null)
		{
			BuildContextProvider = new BuildSystemContext(contextObject);
			ParentCppCompileWarnings = parentCompilerWarnings;

			_logger = logger;
		}

		/// <summary>
		/// Default constructor that uses the <see cref="DefaultBuildContextProvider"/>, and uses <see cref="CppCompileEnvironment"/> default settings 
		/// </summary>
		public CppCompileWarnings()
		{
			BuildContextProvider = new BuildSystemContext(new DefaultBuildContextProvider());
			ApplyDefaults();
		}

		/// <summary>
		/// Creates a memberwise shallow-copy of the provided object.
		/// </summary>
		/// <param name="other">The instance to clone.</param>
		/// <returns>A clone of the provided <see cref="CppCompileWarnings"/>.</returns>
		internal static CppCompileWarnings CreateShallowCopy(CppCompileWarnings other)
		{
			return (CppCompileWarnings)other.MemberwiseClone();
		}

		#endregion -- Constructors --

		#region -- Public API --

		/// <summary>
		/// Adds the provided <see cref="CppCompileWarnings"/> as a direct ancestor, promoting previous parent if it exists.
		/// </summary>
		/// <param name="newParentCppCompilerWarnings">The new direct parent.</param>
		public void AddParent(CppCompileWarnings newParentCppCompilerWarnings)
		{
			if (ParentCppCompileWarnings == null)
			{
				ParentCppCompileWarnings = new ReadOnlyCppCompileWarnings(newParentCppCompilerWarnings);
				return;
			}
			
			_logger?.LogTrace("Promoting existing parent CppCompileWarnings, and inserting new immediate parent.");
			newParentCppCompilerWarnings.ParentCppCompileWarnings = ParentCppCompileWarnings;

			ParentCppCompileWarnings = new ReadOnlyCppCompileWarnings(newParentCppCompilerWarnings);
		}

		/// <summary>
		/// Removes the immediate parent <see cref="CppCompileWarnings"/>, using the next ancestor.
		/// </summary>
		public void RemoveParent()
		{
			if (ParentCppCompileWarnings == null)
			{
				return;
			}

			_logger?.LogTrace("Removing parent CppCompileWarnings.");
			ReadOnlyCppCompileWarnings? ancestor = ParentCppCompileWarnings.ParentCppCompileWarnings;
			ParentCppCompileWarnings = ancestor;
		}

		#endregion -- Public API --

		#region -- Private API --

		/// <summary>
		/// General purpose resolver that will resolve a warning based off of the precedence of 1. locally set in the <see cref="CppCompileWarnings"/> object; 2. utilize the parent if it exists; 3. a default as evaluated by the provided build settings delegate.
		/// </summary>
		/// <param name="buildSettingsEvaluator">The build settings evaluator to use to ascibe a build default if there is no instance setting.</param>
		/// <param name="parentWarningLevel">The parent <see cref="CppCompileWarnings"/> <see cref="WarningLevel"/>.</param>
		/// <param name="instanceWarningLevel">The instance <see cref="WarningLevel"/>.</param>
		/// <returns>The resolved warning level.</returns>
		private WarningLevel ResolveWarning(Func<BuildSettingsVersion, WarningLevel>? buildSettingsEvaluator, WarningLevel? parentWarningLevel, WarningLevel instanceWarningLevel)
		{
			WarningLevel resolvedWarning = WarningLevel.Default;

			if (buildSettingsEvaluator != null && instanceWarningLevel == WarningLevel.Default)
			{
				resolvedWarning.ApplyWarning(buildSettingsEvaluator(BuildContextProvider?._buildContext != null ? BuildContextProvider._buildContext.GetBuildSettings() : BuildSettingsVersion.Latest));
			}
			else
			{
				resolvedWarning.ApplyWarning(parentWarningLevel);
				resolvedWarning.ApplyWarning(instanceWarningLevel);
			}

			return resolvedWarning;
		}

		/// <summary>
		/// Default settings for the target context.
		/// </summary>
		private void ApplyTargetDefaults()
		{
			_logger?.LogTrace("Applying default C++ Compiler warnings for the Target({TargetName}) context.", BuildContextProvider?._targetRulesPrivate?.Name);

			// Compiler Warning Settings
			_shadowVariableWarningLevel = WarningLevel.Warning;
			_unsafeTypeCastWarningLevel = WarningLevel.Off;
			_undefinedIdentifierWarningLevel = WarningLevel.Error;
			_switchUnhandledEnumeratorWarningLevel = WarningLevel.Off;

			// Performance Warning Settings
			_pchPerformanceIssueWarningLevel = WarningLevel.Off;

			// Rules Validation Warning Settings
			_moduleUnsupportedWarningLevel = WarningLevel.Warning;
			_pluginModuleUnsupportedWarningLevel = WarningLevel.Off;

			_moduleIncludePathWarningLevel = WarningLevel.Off;
			_moduleIncludePrivateWarningLevel = WarningLevel.Off;
			_moduleIncludeSubdirectoryWarningLevel = WarningLevel.Off;

			_disablePluginsConflictWarningLevel = WarningLevel.Default;
			_nonInlinedGenCppWarningLevel = WarningLevel.Off;
		}

		/// <summary>
		/// Default settings for the no-arg constructor <see cref="CppCompileWarnings()"/>.
		/// </summary>
		/// <remarks>Defaults for the default compile environment state at <see cref="BuildSettingsVersion.V5"/> from <see cref="CppCompileEnvironment"/>.</remarks>
		private void ApplyDefaults()
		{
			_logger?.LogTrace("Applying default C++ Compiler warnings for the default construction context.");

			// Compiler Warning Settings
			_shadowVariableWarningLevel = WarningLevel.Warning;
			_unsafeTypeCastWarningLevel = WarningLevel.Off;
			_undefinedIdentifierWarningLevel = WarningLevel.Off;
			_switchUnhandledEnumeratorWarningLevel = WarningLevel.Off;

			// Performance Warning Settings
			_pchPerformanceIssueWarningLevel = WarningLevel.Off;

			// Rules Validation Warning Settings
			_moduleUnsupportedWarningLevel = WarningLevel.Warning;
			_pluginModuleUnsupportedWarningLevel = WarningLevel.Off;

			_moduleIncludePathWarningLevel = WarningLevel.Off;
			_moduleIncludePrivateWarningLevel = WarningLevel.Off;
			_moduleIncludeSubdirectoryWarningLevel = WarningLevel.Off;

			_disablePluginsConflictWarningLevel = WarningLevel.Default;
			_nonInlinedGenCppWarningLevel = WarningLevel.Off;
		}

		#endregion -- Private API --

		#region -- Internal & Private Instance State --

		private readonly ILogger? _logger;
		private BuildSystemContext BuildContextProvider { get; set; }
		internal ReadOnlyCppCompileWarnings? ParentCppCompileWarnings { get; private set; }

		#endregion -- Internal & Private Instance State --
	}
}