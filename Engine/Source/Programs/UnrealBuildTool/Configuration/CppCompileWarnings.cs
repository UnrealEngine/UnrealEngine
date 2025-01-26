// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;

namespace UnrealBuildTool
{
	internal static class WarningLevelExtensions
	{
		/// <summary>
		/// Applies a warning on top of another, given the new <paramref name="appliedWarningLevel"/> has a value, and it is not the <see cref="WarningLevel.Default"/>.
		/// </summary>
		/// <param name="inSourceWarningLevel">The source warning level to override.</param>
		/// <param name="appliedWarningLevel">The warning level to apply to the source.</param>
		/// <param name ="overwriteSourceValue">Flag to overwrite the source warning with new value. If false, will only apply setting if value is unset.</param>
		/// <remarks>If <paramref name="appliedWarningLevel"/> with value of null or <see cref="WarningLevel.Default"/> will be ignored as an override.</remarks>
		internal static void ApplyWarning(this ref WarningLevel inSourceWarningLevel, WarningLevel? appliedWarningLevel, bool overwriteSourceValue = true)
		{
			if ((appliedWarningLevel.HasValue && appliedWarningLevel.Value != WarningLevel.Default) && (overwriteSourceValue || (!overwriteSourceValue && inSourceWarningLevel == WarningLevel.Default)))
			{
				inSourceWarningLevel = appliedWarningLevel.Value;
			}
		}
	}

	/// <summary>
	/// Container class used for C++ compiler warning settings.
	/// </summary>
	public partial class CppCompileWarnings
	{
		/*
		 * To add a new compiler warning, you need to do the following:
		 * 1. Copy the following stub code:
		 *		public WarningLevel NEW_WARNING_LEVEL_NAME
		 *		{
		 *			get => ResolveWarning(ParentCppCompileWarnings?.NEW_WARNING_LEVEL_NAME, _NEW_WARNING_LEVEL_NAME);
		 *			set => _NEW_WARNING_LEVEL_NAME = value;
		 *		}
		 *		private WarningLevel _NEW_WARNING_LEVEL_NAME;
		 * 2. Update the ReadOnlyCppCompileWarnings class to include a forwarding property:
		 *		public WarningLevel NEW_WARNING_LEVEL_NAME => _inner.NEW_WARNING_LEVEL_NAME;
		 * 3. Set your default WarningLevel within appropraite ApplyDefaults(...) setting
		 *		For Target defaults				- internal void ApplyTargetDefaults()
		 *			Note: This is the most appropriatel place for BuildSettings version specific defaults
		 * 4. Access the new property through the (TargetRules|ModuleRules|CppCompileEnvironment).CppCompileWarnings as needed
		 * 5. (Optional) For compiler line support, utilize the ApplyWarningsAttribute system to participate in invocations to GenerateWarningCommandLineAgs.
		 */
		#region -- Compiler Warning Settings --

		/// <summary>
		/// Forces shadow variable warnings to be treated as errors on platforms that support it.
		/// MSVC - 
		///		https://learn.microsoft.com/en-us/cpp/error-messages/compiler-warnings/compiler-warning-level-4-c4456
		///		4456 - declaration of 'LocalVariable' hides previous local declaration
		///		https://learn.microsoft.com/en-us/cpp/error-messages/compiler-warnings/compiler-warning-level-4-c4458
		///		4458 - declaration of 'parameter' hides class member
		///		https://learn.microsoft.com/en-us/cpp/error-messages/compiler-warnings/compiler-warning-level-4-c4459
		///		4459 - declaration of 'LocalVariable' hides global declaration
		///	Clang - 
		///		 https://clang.llvm.org/docs/DiagnosticsReference.html#wshadow
		/// </summary>
		[CommandLine("-ShadowVariableErrors", Value = nameof(WarningLevel.Error))]
		[RequiresUniqueBuildEnvironment]
		[WarningsMSCV(["/wd4456", "/wd4458", "/wd4459"], [], ["/we4456", "/we4458", "/we4459"])]
		[ShadowVariableWarningsClangToolChain(["-Wno-shadow"], ["-Wshadow", "-Wno-error=shadow"], ["-Wshadow"])]
		public WarningLevel ShadowVariableWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.ShadowVariableWarningLevel, _shadowVariableWarningLevel);
			set => _shadowVariableWarningLevel = value;
		}
		private WarningLevel _shadowVariableWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat unsafe type casts as on platforms that support it (e.g., double->float or int64->int32)
		/// MSVC - 
		///		https://learn.microsoft.com/en-us/cpp/error-messages/compiler-warnings/compiler-warning-levels-3-and-4-c4244
		///		4244 - conversion from 'type1' to 'type2', possible loss of data
		///		44244 - Note: The extra 4 is not a typo, /wLXXXX sets warning XXXX to level L
		///		https://learn.microsoft.com/en-us/cpp/error-messages/compiler-warnings/compiler-warning-level-1-c4838
		///		4838 - conversion from 'type1' to 'type2' requires a narrowing conversion
		///		44838 - Note: The extra 4 is not a typo, /wLXXXX sets warning XXXX to level L
		///	Clang - 
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wfloat-conversion
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wimplicit-float-conversion
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wimplicit-int-conversion
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wc-11-narrowing
		///		
		///		To enable (too many hits right now)
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wshorten-64-to-32
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wsign-conversion
		/// </summary>
		/// <remarks>This should be kept in sync with PRAGMA_DISABLE_UNSAFE_TYPECAST_WARNINGS in ClangPlatformCompilerPreSetup.h</remarks>
		/// <remarks>Clang: "shorten-64-to-32"; too many hits right now, probably want it *soon*; "sign-conversion"; too many hits right now, probably want it eventually</remarks>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[RequiresUniqueBuildEnvironment]
		[UnsafeTypeCastWarningsVCToolChain(["/wd4244", "/wd4838"], ["/w44244", "/w44838"], ["/we4244", "/we4838"])]
		[WarningsClangToolChain(
			["-Wno-float-conversion", "-Wno-implicit-float-conversion", "-Wno-implicit-int-conversion", "-Wno-c++11-narrowing"],
			["-Wfloat-conversion", "-Wno-error=float-conversion", "-Wimplicit-float-conversion", "-Wno-error=implicit-float-conversion", "-Wimplicit-int-conversion", "-Wno-error=implicit-int-conversion", "-Wc++11-narrowing", "-Wno-error=c++11-narrowing"],
			["-Wfloat-conversion", "-Wimplicit-float-conversion", "-Wimplicit-int-conversion", "-Wc++11-narrowing"])]
		public WarningLevel UnsafeTypeCastWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.UnsafeTypeCastWarningLevel, _unsafeTypeCastWarningLevel);
			set => _unsafeTypeCastWarningLevel = value;
		}
		private WarningLevel _unsafeTypeCastWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat undefined identifiers in conditional expressions.
		/// MSVC - 
		///		https://learn.microsoft.com/en-us/cpp/error-messages/compiler-warnings/compiler-warning-level-4-c4668 
		///		4668 - 'symbol' is not defined as a preprocessor macro, replacing with '0' for 'directives'
		///		44668 - Note: The extra 4 is not a typo, /wLXXXX sets warning XXXX to level L
		/// Clang - 
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wundef
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine("-UndefinedIdentifierWarningLevel=")]
		[RequiresUniqueBuildEnvironment]
		[UndefinedIdentifierWarningsVCToolChain(null, ["/w44668"], ["/we4668"])]
		[WarningsClangToolChain(null, ["-Wundef", "-Wno-error=undef"], ["-Wundef"])]
		public WarningLevel UndefinedIdentifierWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.UndefinedIdentifierWarningLevel, _undefinedIdentifierWarningLevel);
			set => _undefinedIdentifierWarningLevel = value;
		}
		private WarningLevel _undefinedIdentifierWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat unhandled enumerators in switches on enumeration-typed values.
		/// MSVC - 
		///		4061 - https://learn.microsoft.com/en-us/cpp/error-messages/compiler-warnings/compiler-warning-level-4-c4061 
		///		44061 - Note: The extra 4 is not a typo, /wLXXXX sets warning XXXX to level L
		///	Clang - 
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wswitch-enum
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine("-SwitchUnhandledEnumeratorWarningLevel=")]
		[RequiresUniqueBuildEnvironment]
		[WarningsVCToolChain(null, ["/w44061"], ["/we4061"])]
		[WarningsClangToolChain(null, ["-Wswitch-enum", "-Wno-error=switch-enum"], ["-Wswitch-enum"])]
		public WarningLevel SwitchUnhandledEnumeratorWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.SwitchUnhandledEnumeratorWarningLevel, _switchUnhandledEnumeratorWarningLevel);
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
			get => ResolveWarning(ParentCppCompileWarnings?.PCHPerformanceIssueWarningLevel, _pchPerformanceIssueWarningLevel);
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
			get => ResolveWarning(ParentCppCompileWarnings?.ModuleUnsupportedWarningLevel, _moduleUnsupportedWarningLevel);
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
			get => ResolveWarning(ParentCppCompileWarnings?.PluginModuleUnsupportedWarningLevel, _pluginModuleUnsupportedWarningLevel);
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
			get => ResolveWarning(ParentCppCompileWarnings?.ModuleIncludePathWarningLevel, _moduleIncludePathWarningLevel);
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
			get => ResolveWarning(ParentCppCompileWarnings?.ModuleIncludePrivateWarningLevel, _moduleIncludePrivateWarningLevel);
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
			get => ResolveWarning(ParentCppCompileWarnings?.ModuleIncludeSubdirectoryWarningLevel, _moduleIncludeSubdirectoryWarningLevel);
			set => _moduleIncludePrivateWarningLevel = value;
		}
		private WarningLevel _moduleIncludeSubdirectoryWarningLevel;

		/// <summary>
		/// How to treat conflicts when a disabled plugin is being enabled by another plugin referencing it
		/// </summary>
		public WarningLevel DisablePluginsConflictWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.DisablePluginsConflictWarningLevel, _disablePluginsConflictWarningLevel);
			set => _disablePluginsConflictWarningLevel = value;
		}
		private WarningLevel _disablePluginsConflictWarningLevel;

		/// <summary>
		/// Enable warnings for when there are .gen.cpp files that could be inlined in a matching handwritten cpp file
		/// </summary>
		public WarningLevel NonInlinedGenCppWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.NonInlinedGenCppWarningLevel, _nonInlinedGenCppWarningLevel);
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

		private static IEnumerable<PropertyInfo>? s_propertiesWithAttribute = null;
		private static IEnumerable<FieldInfo>? s_fieldsWithAttribute = null;

		/// <summary>
		/// Generates the compiler warnings command line arguments for the requested <see cref="UEToolChain"/> type, and version.
		/// </summary>
		/// <param name="compileEnvironment">The compile environment of the invoking tool chain.</param>
		/// <param name="toolChainType">The type of the invoking toolchain.</param>
		/// <param name="toolChainVersion">The version of the tool chain, if applicable.</param>
		/// <returns>A list of the compiler command line arguments for compile warnings.</returns>
		/// <remarks>The type of the tool chain must be the specific class within the hierarchy due to how <see cref="ClangToolChain.GetCompileArguments_WarningsAndErrors"/> applies arguments.</remarks>
		internal IEnumerable<string> GenerateWarningCommandLineArgs(CppCompileEnvironment compileEnvironment, System.Type toolChainType, VersionNumber? toolChainVersion = null)
		{
			if (!typeof(UEToolChain).IsAssignableFrom(toolChainType))
			{
				_logger?.LogWarning("Requested command line arugments of a toolchain type ({TypeName}) that is not a part of the UEToolChain hierarchy.", toolChainType.Name);

				return new List<string>(0);
			}

			CompilerWarningsToolChainContext toolChainContext = new CompilerWarningsToolChainContext(compileEnvironment, BuildContextProvider, toolChainType, toolChainVersion); //pull out into request?

			List<string> warningArguments = new List<string>();

			// Process properties
			{
				s_propertiesWithAttribute ??= typeof(CppCompileWarnings)
					.GetProperties(BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.Static)
					.Where(p => p.IsDefined(typeof(ApplyWarningsAttribute), false));

				foreach (PropertyInfo property in s_propertiesWithAttribute)
				{
					if (property.PropertyType != typeof(WarningLevel))
					{
						_logger?.LogWarning("Attempting to resolve warnings, and encountered invalid property ({PropertyName}). Skipping this property.", property.Name);
						continue;
					}

					ApplyWarningsAttribute? applyWarningsAttribute = null;
					IEnumerable<ApplyWarningsAttribute?> applyWarningsAttributes = property.GetCustomAttributes<ApplyWarningsAttribute>().Where(x => x.CanApplyToContext(toolChainContext));

					if (applyWarningsAttributes.Count() > 1)
					{
						_logger?.LogWarning("Ambiguous ApplyWarningsAttributes on the property ({PropertyName}), for the provided tool-chain ({ToolChainName}). Skipping this property.", property.Name, toolChainContext._toolChainType.Name);
						continue;
					}

					applyWarningsAttribute = applyWarningsAttributes.FirstOrDefault();

					if (applyWarningsAttribute != null)
					{
						object? instanceBoxedValue = property.GetValue(this);

						if (instanceBoxedValue == null)
						{
							_logger?.LogWarning("Invalid boxed value returned from attribute. Skipping this property.");
							continue;
						}

						WarningLevel instanceWarningLevel = (WarningLevel)instanceBoxedValue;
						applyWarningsAttribute.ApplyWarningsToArguments(instanceWarningLevel, toolChainContext, warningArguments);
					}
				}
			}

			// Process fields
			{
				s_fieldsWithAttribute ??= typeof(CppCompileWarnings)
					.GetFields(BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.Static)
					.Where(p => p.IsDefined(typeof(ApplyWarningsAttribute), false));

				foreach (FieldInfo field in s_fieldsWithAttribute)
				{
					if (field.FieldType != typeof(WarningLevel))
					{
						_logger?.LogWarning("Attempting to resolve warnings, and encountered invalid field ({FieldName}). Skipping this field.", field.Name);
						continue;
					}

					ApplyWarningsAttribute? applyWarningsAttribute = null;
					IEnumerable<ApplyWarningsAttribute?> applyWarningsAttributes = field.GetCustomAttributes<ApplyWarningsAttribute>().Where(x => x.CanApplyToContext(toolChainContext));

					if (applyWarningsAttributes.Count() > 1)
					{
						_logger?.LogWarning("Ambiguous ApplyWarningsAttributes on the field ({FieldName}), for the provided tool-chain ({ToolChainName}). Skipping this field.", field.Name, toolChainContext._toolChainType.Name);
						continue;
					}

					applyWarningsAttribute = applyWarningsAttributes.FirstOrDefault();

					if (applyWarningsAttribute != null)
					{
						object? instanceBoxedValue = field.GetValue(this);

						if (instanceBoxedValue == null)
						{
							_logger?.LogWarning("Invalid boxed value returned from attribute. Skipping this field.");
							continue;
						}

						WarningLevel instanceWarningLevel = (WarningLevel)instanceBoxedValue;
						applyWarningsAttribute.ApplyWarningsToArguments(instanceWarningLevel, toolChainContext, warningArguments);
					}
				}
			}

			return warningArguments;
		}


		#region -- Internal API --

		/// <summary>
		/// Applies the Target context defaults to the provided <see cref="CppCompileWarnings"/>.
		/// </summary>
		/// <param name="cppCompileWarnings">The CppCompileWarnings object to apply target defaults to.</param>
		/// <param name="overwriteSourceValue">Whether to overwrite warning setting values, or set if default.</param>
		internal static void ApplyTargetDefaults(CppCompileWarnings cppCompileWarnings, bool overwriteSourceValue = false)
		{
			cppCompileWarnings._logger?.LogTrace("Applying default C++ Compiler warnings for the Target({TargetName}) context.", cppCompileWarnings.BuildContextProvider?._targetRulesPrivate?.Name);

			// Compiler Warning Settings
			cppCompileWarnings._shadowVariableWarningLevel.ApplyWarning((cppCompileWarnings.BuildContextProvider?._buildContext.GetBuildSettings() >= BuildSettingsVersion.V2) ? WarningLevel.Error : WarningLevel.Warning, overwriteSourceValue);
			cppCompileWarnings._unsafeTypeCastWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._undefinedIdentifierWarningLevel.ApplyWarning(WarningLevel.Error, overwriteSourceValue);
			cppCompileWarnings._switchUnhandledEnumeratorWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);

			// Performance Warning Settings
			cppCompileWarnings._pchPerformanceIssueWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);

			// Rules Validation Warning Settings
			cppCompileWarnings._moduleUnsupportedWarningLevel.ApplyWarning(WarningLevel.Warning, overwriteSourceValue);
			cppCompileWarnings._pluginModuleUnsupportedWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);

			cppCompileWarnings._moduleIncludePathWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._moduleIncludePrivateWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._moduleIncludeSubdirectoryWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);

			cppCompileWarnings._disablePluginsConflictWarningLevel.ApplyWarning(WarningLevel.Default, overwriteSourceValue);
			cppCompileWarnings._nonInlinedGenCppWarningLevel.ApplyWarning(WarningLevel.Off, false);
		}

		#endregion

		#region -- Private API --

		/// <summary>
		/// General purpose resolver that will resolve a warning based off of the precedence of 1. locally set in the <see cref="CppCompileWarnings"/> object; 2. utilize the parent if it exists;
		/// </summary>
		/// <param name="parentWarningLevel">The parent <see cref="CppCompileWarnings"/> <see cref="WarningLevel"/>.</param>
		/// <param name="instanceWarningLevel">The instance <see cref="WarningLevel"/>.</param>
		/// <returns>The resolved warning level.</returns>
		private static WarningLevel ResolveWarning(WarningLevel? parentWarningLevel, WarningLevel instanceWarningLevel)
		{
			WarningLevel resolvedWarning = WarningLevel.Default;

			resolvedWarning.ApplyWarning(parentWarningLevel);
			resolvedWarning.ApplyWarning(instanceWarningLevel);

			return resolvedWarning;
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
		private BuildSystemContext BuildContextProvider { get; init; }
		internal ReadOnlyCppCompileWarnings? ParentCppCompileWarnings { get; private set; }

		#endregion -- Internal & Private Instance State --
	}
}