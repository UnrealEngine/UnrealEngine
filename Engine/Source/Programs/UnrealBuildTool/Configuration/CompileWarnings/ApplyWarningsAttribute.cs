// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Attribute used to mark fields which describes a set of <see cref="WarningLevel"/> arguments.
	/// </summary>
	[AttributeUsage(AttributeTargets.Field | AttributeTargets.Property, AllowMultiple = true)]
	internal abstract class ApplyWarningsAttribute : Attribute
	{
		private readonly string[]? _offArgs;
		private readonly string[]? _warningArgs;
		private readonly string[]? _errorArgs;

		/// <summary>
		/// Defines the argument metadata around a <see cref="CppCompileWarnings"/> <see cref="WarningLevel"/> property.
		/// </summary>
		/// <param name="offArgs">The arguments to use when the property is defined as <see cref="WarningLevel.Off"/>.</param>
		/// <param name="warningArgs">The arguments to use when the property is defined as <see cref="WarningLevel.Warning"/>.</param>
		/// <param name="errorArgs">The arguments to use when the property is defined as <see cref="WarningLevel.Error"/>.</param>
		internal ApplyWarningsAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs)
		{
			_offArgs = offArgs;
			_warningArgs = warningArgs;
			_errorArgs = errorArgs;
		}

		/// <summary>
		/// Applies the warnings to the provided arguments list.
		/// </summary>
		/// <param name="level">The warning level to use when applying.</param>
		/// <param name="toolChainContext">The toolchain context to use in application.</param>
		/// <param name="arguments">The arugments list to add values to.</param>
		internal void ApplyWarningsToArguments(WarningLevel level, CompilerWarningsToolChainContext toolChainContext, List<string> arguments)
		{
			ApplyWarningsToArgumentsInternal(level, toolChainContext, arguments);
		}

		/// <summary>
		/// Applies the warnings to the provided arguments list.
		/// </summary>
		/// <param name="level">The warning level to use when applying.</param>
		/// <param name="toolChainContext">The toolchain context to use in application.</param>
		/// <param name="arguments">The arugments list to add values to.</param>
		/// <remarks>Used to provide custom overriding logic.</remarks>
		protected virtual void ApplyWarningsToArgumentsInternal(WarningLevel level, CompilerWarningsToolChainContext toolChainContext, List<string> arguments)
		{
			switch (level)
			{
				case WarningLevel.Off:
					if (_offArgs != null)
					{
						arguments.AddRange(_offArgs);
					}
					break;
				case WarningLevel.Warning:
					if (_warningArgs != null)
					{
						arguments.AddRange(_warningArgs);
					}
					break;
				case WarningLevel.Error:
					if (_errorArgs != null)
					{
						arguments.AddRange(_errorArgs);
					}
					break;
			}
		}

		/// <summary>
		/// Whether the given <see cref="ApplyWarningsAttribute"/> can be applied to the provided context.
		/// </summary>
		/// <param name="toolChainContext">The toolchain context to be applied to.</param>
		/// <returns>True if applicable, false otherwise.</returns>
		internal abstract bool CanApplyToContext(CompilerWarningsToolChainContext toolChainContext);

		/// <summary>
		/// The list of off arugments corresponding to <see cref="WarningLevel.Off"/>
		/// </summary>
		internal string[]? OffArgs => _offArgs;

		/// <summary>
		/// The list of off arugments corresponding to <see cref="WarningLevel.Warning"/>
		/// </summary>
		internal string[]? WarningArgs => _warningArgs;

		/// <summary>
		/// The list of off arugments corresponding to <see cref="WarningLevel.Error"/>
		/// </summary>
		internal string[]? ErrorArgs => _errorArgs;
	}

	#region -- ToolChains --

#pragma warning disable CA1813
	internal class WarningsVCToolChainAttribute : ApplyWarningsAttribute
#pragma warning restore CA1813
	{
		/// <inheritdoc/>
		internal WarningsVCToolChainAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs) : base(offArgs, warningArgs, errorArgs) { }

		/// <inheritdoc/>
		internal override bool CanApplyToContext(CompilerWarningsToolChainContext toolChainContext)
		{
			return typeof(VCToolChain) == toolChainContext._toolChainType;
		}
	}

#pragma warning disable CA1813
	internal class WarningsClangToolChainAttribute : ApplyWarningsAttribute
	{
#pragma warning restore CA1813
		/// <inheritdoc/>
		internal WarningsClangToolChainAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs) : base(offArgs, warningArgs, errorArgs) { }

		/// <inheritdoc/>
		internal override bool CanApplyToContext(CompilerWarningsToolChainContext toolChainContext)
		{
			return typeof(ClangToolChain) == toolChainContext._toolChainType;
		}
	}

	#endregion -- ToolChains --

	#region -- Compiler Specializations -- 

	/// <summary>
	/// Specialized <see cref="WarningsVCToolChainAttribute"/> for MSVC compiler within the <see cref="VCToolChain"/>.
	/// </summary>
	internal sealed class WarningsMSCVAttribute : WarningsVCToolChainAttribute
	{
		/// <inheritdoc/>
		internal WarningsMSCVAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs) : base(offArgs, warningArgs, errorArgs) { }

		/// <inheritdoc/>
		internal override bool CanApplyToContext(CompilerWarningsToolChainContext toolChainContext)
		{
			ReadOnlyTargetRules? readOnlyTargetRules = toolChainContext._buildSystemContext.GetReadOnlyTargetRules();

			return base.CanApplyToContext(toolChainContext) && readOnlyTargetRules != null && readOnlyTargetRules.WindowsPlatform != null && readOnlyTargetRules.WindowsPlatform.Compiler.IsMSVC();
		}
	}

	/// <summary>
	/// Specialized <see cref="WarningsVCToolChainAttribute"/> for Clang compiler within the <see cref="VCToolChain"/>.
	/// </summary>
	internal sealed class WarningsVCClangAttribute : WarningsVCToolChainAttribute
	{
		/// <inheritdoc/>
		internal WarningsVCClangAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs) : base(offArgs, warningArgs, errorArgs) { }

		/// <inheritdoc/>
		internal override bool CanApplyToContext(CompilerWarningsToolChainContext toolChainContext)
		{
			ReadOnlyTargetRules? readOnlyTargetRules = toolChainContext._buildSystemContext.GetReadOnlyTargetRules();

			return base.CanApplyToContext(toolChainContext) && readOnlyTargetRules != null && readOnlyTargetRules.WindowsPlatform != null && readOnlyTargetRules.WindowsPlatform.Compiler.IsClang();
		}
	}

	#endregion -- Compiler Specializations --

	#region -- ToolChain Specializations --

	/// <summary>
	/// Specialized <see cref="WarningsClangToolChainAttribute"/> to enforce toolchain version constraints.
	/// </summary>
#pragma warning disable CA1813
	internal class ToolChainVersionConstrainedWarningsClangToolChainAttribute : WarningsClangToolChainAttribute
#pragma warning restore CA1813
	{
		private readonly VersionNumber? _lowerBound;
		private readonly VersionNumber? _upperBound;

		/// <summary>
		/// Constructor for ToolChainVersionConstrainedWarningsClangToolChainAttribute that enforces a clang toolchain version constraint.
		/// </summary>
		/// <param name="offArgs">The arguments to use when the property is defined as <see cref="WarningLevel.Off"/>.</param>
		/// <param name="warningArgs">The arguments to use when the property is defined as <see cref="WarningLevel.Warning"/>.</param>
		/// <param name="errorArgs">The arguments to use when the property is defined as <see cref="WarningLevel.Error"/>.</param>
		/// <param name="lowerBoundVersionComponents">The lower bound of the <see cref="VersionNumber"/> to constrain this warning attribute to.</param>
		/// <param name="upperBoundVersionComponents">The upper bound of the <see cref="VersionNumber"/> to constrain this warning attribute to.</param>
		/// <remarks><see cref="VersionNumber"/> is not a viable parameter to this attribute, as it's a generic (via Comparable interface), and as such is not viable for attributes.</remarks>
		internal ToolChainVersionConstrainedWarningsClangToolChainAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs, int[]? lowerBoundVersionComponents, int[]? upperBoundVersionComponents) : base(offArgs, warningArgs, errorArgs)
		{
			_lowerBound = lowerBoundVersionComponents == null ? null : new VersionNumber(lowerBoundVersionComponents);
			_upperBound = upperBoundVersionComponents == null ? null : new VersionNumber(upperBoundVersionComponents);
		}

		/// <inheritdoc/>
		internal override bool CanApplyToContext(CompilerWarningsToolChainContext toolChainContext)
		{
			bool baseCanApplyToContext = base.CanApplyToContext(toolChainContext);

			return baseCanApplyToContext && IsWithinBounds(toolChainContext._toolChainVersion);
		}

		protected bool IsWithinBounds(VersionNumber? version)
		{
			// If our evaluation version is null, we can't possibly make a statement about whether it fits within a range
			if (version == null)
			{
				return false;
			}

			bool isAboveLowerBound = _lowerBound == null || version >= _lowerBound;
			bool isBelowUpperBound = _upperBound == null || version <= _upperBound;

			return isAboveLowerBound && isBelowUpperBound;
		}
	}

	/// <summary>
	/// Specialized <see cref="WarningsClangToolChainAttribute"/> to enforce configuration constraints.
	/// </summary>
#pragma warning disable CA1813
	internal class ConfigurationConstrainedClangToolChainAttribute : WarningsClangToolChainAttribute
#pragma warning restore CA1813
	{
		private readonly CppConfiguration _cppConfiguration;

		/// <summary>
		/// Constructor for ConfigurationConstrainedClangToolChainAttribute that enforces specific configuration constraint.
		/// </summary>
		/// <param name="offArgs">The arguments to use when the property is defined as <see cref="WarningLevel.Off"/>.</param>
		/// <param name="warningArgs">The arguments to use when the property is defined as <see cref="WarningLevel.Warning"/>.</param>
		/// <param name="errorArgs">The arguments to use when the property is defined as <see cref="WarningLevel.Error"/>.</param>
		/// <param name="enabledConfiguration">The configuration in which to apply this WarningsAttribute to.</param>
		internal ConfigurationConstrainedClangToolChainAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs, CppConfiguration enabledConfiguration) : base(offArgs, warningArgs, errorArgs)
		{
			_cppConfiguration = enabledConfiguration;
		}

		/// <inheritdoc/>
		internal override bool CanApplyToContext(CompilerWarningsToolChainContext toolChainContext)
		{
			return base.CanApplyToContext(toolChainContext) && (_cppConfiguration == toolChainContext._compileEnvironment.Configuration);
		}
	}

	/// <summary>
	/// Specialized <see cref="WarningsClangToolChainAttribute"/> to enforce cpp standard constraints.
	/// </summary>
	internal sealed class CppStandardConstrainedClangToolChainAttribute : WarningsClangToolChainAttribute
	{
		private readonly CppStandardVersion _lowerBound;
		private readonly CppStandardVersion _upperBound;

		/// <summary>
		/// Constructor for CppStandardConstrainedClangToolChainAttribute that enforces a cpp standard constraint.
		/// </summary>
		/// <param name="offArgs">The arguments to use when the property is defined as <see cref="WarningLevel.Off"/>.</param>
		/// <param name="warningArgs">The arguments to use when the property is defined as <see cref="WarningLevel.Warning"/>.</param>
		/// <param name="errorArgs">The arguments to use when the property is defined as <see cref="WarningLevel.Error"/>.</param>
		/// <param name="lowerBound">The lower bound of the <see cref="CppStandardVersion"/> to constrain this warning attribute to.</param>
		/// <param name="upperBound">The upper bound of the <see cref="CppStandardVersion"/> to constrain this warning attribute to.</param>
		internal CppStandardConstrainedClangToolChainAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs, CppStandardVersion lowerBound = CppStandardVersion.Cpp14, CppStandardVersion upperBound = CppStandardVersion.Latest) : base(offArgs, warningArgs, errorArgs)
		{
			_lowerBound = lowerBound;
			_upperBound = upperBound;
		}

		/// <inheritdoc/>
		internal override bool CanApplyToContext(CompilerWarningsToolChainContext toolChainContext)
		{
			bool baseCanApplyToContext = base.CanApplyToContext(toolChainContext);

			return baseCanApplyToContext && IsWithinBounds(toolChainContext._compileEnvironment.CppStandard);
		}

		private bool IsWithinBounds(CppStandardVersion version)
		{
			bool isAboveLowerBound = version >= _lowerBound;
			bool isBelowUpperBound = version <= _upperBound;

			return isAboveLowerBound && isBelowUpperBound;
		}
	}

	/// <summary>
	///  Specialized <see cref="WarningsClangToolChainAttribute"/> to enforce deterministic compilation constraints.
	/// </summary>
	internal sealed class DeterministicClangToolChainAttribute : WarningsClangToolChainAttribute
	{
		/// <inheritdoc/>
		internal DeterministicClangToolChainAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs) : base(offArgs, warningArgs, errorArgs) { }

		/// <inheritdoc/>
		internal override bool CanApplyToContext(CompilerWarningsToolChainContext toolChainContext)
		{
			bool baseCanApplyToContext = base.CanApplyToContext(toolChainContext);

			return baseCanApplyToContext && toolChainContext._compileEnvironment.bDeterministic;
		}
	}

	/// <summary>
	/// Specialized <see cref="WarningsClangToolChainAttribute"/> profile guided optimization constraints.
	/// </summary>
	internal sealed class PGOOptimizedClangToolChainAttribute : WarningsClangToolChainAttribute
	{
		/// <inheritdoc/>
		internal PGOOptimizedClangToolChainAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs) : base(offArgs, warningArgs, errorArgs) { }

		/// <inheritdoc/>
		internal override bool CanApplyToContext(CompilerWarningsToolChainContext toolChainContext)
		{
			return base.CanApplyToContext(toolChainContext) && toolChainContext._compileEnvironment.bPGOOptimize;
		}
	}

	/// <summary>
	/// Specialized <see cref="WarningsClangToolChainAttribute"/> to enforce Android as an excluded platform, at a specific toolchain version.
	/// </summary>
	internal sealed class AndroidNDKR28ToolChainVersionExclusionAttribute : WarningsClangToolChainAttribute
	{
		/// <inheritdoc/>
		internal AndroidNDKR28ToolChainVersionExclusionAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs) : base(offArgs, warningArgs, errorArgs) { }

		/// <inheritdoc/>
		internal override bool CanApplyToContext(CompilerWarningsToolChainContext toolChainContext)
		{
			if (toolChainContext._toolChainVersion == null)
			{
				return false;
			}

			bool versionMin = toolChainContext._toolChainVersion >= new VersionNumber(19);
			bool isExcludedVersion = toolChainContext._toolChainVersion == new VersionNumber(19, 0, 0);
			bool bIsAndroidClang19 = isExcludedVersion && toolChainContext._compileEnvironment.Platform == UnrealTargetPlatform.Android;

			return base.CanApplyToContext(toolChainContext) && versionMin && !bIsAndroidClang19;
		}
	}

	/// <summary>
	/// Specialized <see cref="WarningsClangToolChainAttribute"/> to enforce Android as an excluded platform, at a specific toolchain version, at a specific C++ standard.
	/// </summary>
	internal sealed class AndroidNDKR26ToolChainVersionExclusionAttribute : WarningsClangToolChainAttribute
	{
		/// <inheritdoc/>
		internal AndroidNDKR26ToolChainVersionExclusionAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs) : base(offArgs, warningArgs, errorArgs) { }

		/// <inheritdoc/>
		internal override bool CanApplyToContext(CompilerWarningsToolChainContext toolChainContext)
		{
			if (toolChainContext._toolChainVersion == null)
			{
				return false;
			}

			bool versionMin = toolChainContext._toolChainVersion >= new VersionNumber(17);
			bool bIsAndroidClang17 = toolChainContext._toolChainVersion == new VersionNumber(17, 0, 2) && toolChainContext._compileEnvironment.Platform == UnrealTargetPlatform.Android;

			return base.CanApplyToContext(toolChainContext) && versionMin && !bIsAndroidClang17 && toolChainContext._compileEnvironment.CppStandard < CppStandardVersion.Latest;
		}
	}

	/// <summary>
	/// / Specialized <see cref="WarningsClangToolChainAttribute"/> for Unused Value.
	/// </summary>
	internal sealed class UnusedValueClangToolChainAttribute : ConfigurationConstrainedClangToolChainAttribute
	{
		/// <inheritdoc/>
		internal UnusedValueClangToolChainAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs, CppConfiguration enabledConfiguration) : base(offArgs, warningArgs, errorArgs, enabledConfiguration) { }

		/// <inheritdoc/>
		internal override bool CanApplyToContext(CompilerWarningsToolChainContext toolChainContext)
		{
			return base.CanApplyToContext(toolChainContext) || (toolChainContext._analyzer != StaticAnalyzer.None);
		}
	}

	/// <summary>
	/// Specialized <see cref="WarningsClangToolChainAttribute"/> for Shadow Variable Warnings.
	/// </summary>
	internal sealed class ShadowVariableWarningsClangToolChainAttribute : WarningsClangToolChainAttribute
	{
		/// <inheritdoc/>
		internal ShadowVariableWarningsClangToolChainAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs) : base(offArgs, warningArgs, errorArgs) { }

		/// <inheritdoc/>
		/// <remarks>No matter what our <see cref="CppCompileWarnings.ShadowVariableWarningLevel"/> is, in the clang 17-18.1.3 range we always disable.</remarks>
		protected override void ApplyWarningsToArgumentsInternal(WarningLevel level, CompilerWarningsToolChainContext toolChainContext, List<string> arguments)
		{
			if (toolChainContext._toolChainVersion == null || (toolChainContext._toolChainVersion >= new EpicGames.Core.VersionNumber(17) && toolChainContext._toolChainVersion < new VersionNumber(18, 1, 3)))
			{
				if (OffArgs != null)
				{
					arguments.AddRange(OffArgs);
				}
			}
			else
			{
				// Explicitly remove the OffArgs for consideration
				switch (level)
				{
					case WarningLevel.Warning:
						if (WarningArgs != null)
							arguments.AddRange(WarningArgs);
						break;
					case WarningLevel.Error:
						if (ErrorArgs != null)
							arguments.AddRange(ErrorArgs);
						break;
				}
			}
		}
	}

	/// <summary>
	/// Specialized <see cref="WarningsVCToolChainAttribute"/> for Undefined identifier.
	/// </summary>
	internal sealed class UndefinedIdentifierWarningsVCToolChainAttribute : WarningsVCToolChainAttribute
	{
		/// <inheritdoc/>
		internal UndefinedIdentifierWarningsVCToolChainAttribute(string[]? offArgs, string[]? warningArgs, string[]? errorArgs) : base(offArgs, warningArgs, errorArgs) { }

		/// <inheritdoc/>
		protected override void ApplyWarningsToArgumentsInternal(WarningLevel level, CompilerWarningsToolChainContext toolChainContext, List<string> arguments)
		{
			if (!toolChainContext._compileEnvironment.bPreprocessOnly)
			{
				base.ApplyWarningsToArgumentsInternal(level, toolChainContext, arguments);
			}
		}
	}

	/// <summary>
	/// Specialized <see cref="WarningsVCToolChainAttribute"/> for Unsafe Type Casts.
	/// </summary>
	internal sealed class UnsafeTypeCastWarningsVCToolChainAttribute : WarningsVCToolChainAttribute
	{
		/// <inheritdoc/>
		internal UnsafeTypeCastWarningsVCToolChainAttribute(string[] offArgs, string[] warningArgs, string[] errorArgs) : base(offArgs, warningArgs, errorArgs) { }

		/// <inheritdoc/>
		protected override void ApplyWarningsToArgumentsInternal(WarningLevel level, CompilerWarningsToolChainContext toolChainContext, List<string> arguments)
		{
			WarningLevel effectiveCastWarningLevel = (toolChainContext._buildSystemContext.GetReadOnlyTargetRules()?.Platform == UnrealTargetPlatform.Win64) ? level : WarningLevel.Off;
			base.ApplyWarningsToArgumentsInternal(effectiveCastWarningLevel, toolChainContext, arguments);
		}
	}

	#endregion -- ToolChain Specializations --
}