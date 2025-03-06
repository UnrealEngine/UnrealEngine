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
		 * 
		 * Note: https://github.com/llvm-mirror/clang/tree/master/test/SemaCXX contains practical examples for various clang warnings.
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
		[WarningsMSCV(["/wd4456", "/wd4458", "/wd4459"], null, ["/we4456", "/we4458", "/we4459"])]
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

		#region -- Clang Compiler Disables --

		/// <summary>
		/// Indicates what warning/error level to treat conversions between enum types.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wenum-enum-conversion
		/// </summary>
		[WarningsClangToolChain(["-Wno-enum-enum-conversion"])]
		public WarningLevel EnumEnumConversionWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.EnumEnumConversionWarningLevel, _enumEnumConversionWarningLevel);
			set => _enumEnumConversionWarningLevel = value;
		}
		private WarningLevel _enumEnumConversionWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat conversions between an enumeration and a floating-point type.
		/// Clang - 
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wenum-float-conversion
		/// </summary>
		[WarningsClangToolChain(["-Wno-enum-float-conversion"])]
		public WarningLevel EnumFloatConversionWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.EnumFloatConversionWarningLevel, _enumFloatConversionWarningLevel);
			set => _enumFloatConversionWarningLevel = value;
		}
		private WarningLevel _enumFloatConversionWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat ambiguous use of reversed operator overloads.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wambiguous-reversed-operator
		/// </summary>
		[WarningsClangToolChain(["-Wno-ambiguous-reversed-operator"], null, null, [nameof(FilterID.Cpp20Min)])]
		public WarningLevel AmbiguousReversedOperatorWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.AmbiguousReversedOperatorWarningLevel, _ambiguousReversedOperatorWarningLevel);
			set => _ambiguousReversedOperatorWarningLevel = value;
		}
		private WarningLevel _ambiguousReversedOperatorWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat implicit conversions between two different anonymous enumerations
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wdeprecated-anon-enum-enum-conversion
		/// </summary>
		[WarningsClangToolChain(["-Wno-deprecated-anon-enum-enum-conversion"], null, null, [nameof(FilterID.Cpp20Min)])]
		public WarningLevel DeprecatedAnonEnumEnumConversionWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.DeprecatedAnonEnumEnumConversionWarningLevel, _deprecatedAnonEnumEnumConversionWarningLevel);
			set => _deprecatedAnonEnumEnumConversionWarningLevel = value;
		}
		private WarningLevel _deprecatedAnonEnumEnumConversionWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat deprecated usages of volatile (due to better alternatives like atomic operations).
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wdeprecated-volatile
		/// </summary>
		[WarningsClangToolChain(["-Wno-deprecated-volatile"], null, null, [nameof(FilterID.Cpp20Min)])]
		public WarningLevel DeprecatedVolatileWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.DeprecatedVolatileWarningLevel, _deprecatedVolatileWarningLevel);
			set => _deprecatedVolatileWarningLevel = value;
		}
		private WarningLevel _deprecatedVolatileWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat compairing function pointers with relational operators (&lt;,&gt;, etc), which is undefined behaviour.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wordered-compare-function-pointers
		/// </summary>
		[WarningsClangToolChain(["-Wno-ordered-compare-function-pointers"])]
		public WarningLevel OrderedCompareFunctionPointers
		{
			get => ResolveWarning(ParentCppCompileWarnings?.OrderedCompareFunctionPointers, _orderedCompareFunctionPointers);
			set => _orderedCompareFunctionPointers = value;
		}
		private WarningLevel _orderedCompareFunctionPointers;

		/// <summary>
		/// Indicates what warning/error level to treat bitwise operations are used where logical operators are likely intended.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wbitwise-instead-of-logical
		/// </summary>
		[WarningsClangToolChain(["-Wno-bitwise-instead-of-logical"], null, null, [nameof(FilterID.Version14Min)])]
		public WarningLevel BitwiseInsteadOfLogicalWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.BitwiseInsteadOfLogicalWarningLevel, _bitwiseInsteadOfLogicalWarningLevel);
			set => _bitwiseInsteadOfLogicalWarningLevel = value;
		}
		private WarningLevel _bitwiseInsteadOfLogicalWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat usages of a class where a deprecated copy constructor or copy assignment operator exists.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wdeprecated-copy
		/// </summary>
		[WarningsClangToolChain(["-Wno-deprecated-copy"], null, null, [nameof(FilterID.Version16Min)])]
		public WarningLevel DeprecatedCopyWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.DeprecatedCopyWarningLevel, _deprecatedCopyWarningLevel);
			set => _deprecatedCopyWarningLevel = value;
		}
		private WarningLevel _deprecatedCopyWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat usages of a class where a deprecated implicitly declared copy constructor or copy assignment operator exists.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wdeprecated-copy-with-user-provided-copy
		/// </summary>
		[WarningsClangToolChain(["-Wno-deprecated-copy-with-user-provided-copy"], null, null, [nameof(FilterID.Version16Min)])]
		public WarningLevel DeprecatedCopyWithUserProvidedCopyWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.DeprecatedCopyWithUserProvidedCopyWarningLevel, _deprecatedCopyWithUserProvidedCopyWarningLevel);
			set => _deprecatedCopyWithUserProvidedCopyWarningLevel = value;
		}
		private WarningLevel _deprecatedCopyWithUserProvidedCopyWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat invalid, unevaluated strings.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#winvalid-unevaluated-string
		/// </summary>
		[WarningsClangToolChain(["-Wno-invalid-unevaluated-string"], null, null, [nameof(SpecializedFilters.AndroidNDKR26ToolChainVersionExclusion)])]
		public WarningLevel InvalidUnevaluatedStringWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.InvalidUnevaluatedStringWarningLevel, _invalidUnevaluatedStringWarningLevel);
			set => _invalidUnevaluatedStringWarningLevel = value;
		}
		private WarningLevel _invalidUnevaluatedStringWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat infinity macros, and subsequent undefined behaviour.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wnan-infinity-disabled
		/// </summary>
		/// <remarks>
		/// We use the NAN macro in a few places to initialize floats while we also set -ffast-math, which disables NaN support. 
		/// It could be easily fixed in the engine, but would create the risk of Win64 building fine and the code failing just on Clang-based platforms. 
		/// We tend to use NAN just as a bit pattern, and not rely on it in calculations, so it should be reasonably safe to disable.
		/// </remarks>
		[WarningsClangToolChain(["-Wno-nan-infinity-disabled"], null, null, [nameof(FilterID.Version18Min)])]
		public WarningLevel NaNInfinityDisabledWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.NaNInfinityDisabledWarningLevel, _nanInfinityDisabledWarningLevel);
			set => _nanInfinityDisabledWarningLevel = value;
		}
		private WarningLevel _nanInfinityDisabledWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat extra qualifications.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wextra-qualification
		/// </summary>
		[WarningsClangToolChain(["-Wno-extra-qualification"], null, null, [nameof(FilterID.Version19Min)])]
		public WarningLevel LevelExtraQualificationWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.LevelExtraQualificationWarningLevel, _levelExtraQualificationWarningLevel);
			set => _levelExtraQualificationWarningLevel = value;
		}
		private WarningLevel _levelExtraQualificationWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat function pointer casts to an incompatible function type, potentially leading to undefined behaviour.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wcast-function-type-mismatch
		/// </summary>
		[WarningsClangToolChain(["-Wno-cast-function-type-mismatch"], null, null, [nameof(SpecializedFilters.AndroidNDKR28ToolChainVersionExclusion)])]
		public WarningLevel CastFunctionTypeMistmatchWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.CastFunctionTypeMistmatchWarningLevel, _castFunctionTypeMistmatchWarningLevel);
			set => _castFunctionTypeMistmatchWarningLevel = value;
		}
		private WarningLevel _castFunctionTypeMistmatchWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat templates used without specifying the required template arguments, such as missing parameter packs (&lt;...&gt;) after the template keyword.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wmissing-template-arg-list-after-template-kw
		/// </summary>
		[WarningsClangToolChain(["-Wno-missing-template-arg-list-after-template-kw"], null, null, [nameof(SpecializedFilters.AndroidNDKR28ToolChainVersionExclusion)])]
		public WarningLevel MissingTemplateArgListAfterTemplateWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.MissingTemplateArgListAfterTemplateWarningLevel, _missingTemplateArgListAfterTemplateWarningLevel);
			set => _missingTemplateArgListAfterTemplateWarningLevel = value;
		}
		private WarningLevel _missingTemplateArgListAfterTemplateWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat gnu string literal operator templates.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wgnu-string-literal-operator-template
		/// </summary>
		/// <remarks>We use this feature to allow static FNames.</remarks>
		[WarningsClangToolChain(["-Wno-gnu-string-literal-operator-template"])]
		public WarningLevel GNUStringLiteralOperatorTemplateWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.GNUStringLiteralOperatorTemplateWarningLevel, _gnuStringLiteralOperatorTemplateWarningLevel);
			set => _gnuStringLiteralOperatorTemplateWarningLevel = value;
		}
		private WarningLevel _gnuStringLiteralOperatorTemplateWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat inconsistent missing overrides.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#winconsistent-missing-override
		/// </summary>
		[WarningsClangToolChain(["-Wno-inconsistent-missing-override"])]
		public WarningLevel InconsistentMissingOverrideWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.InconsistentMissingOverrideWarningLevel, _inconsistentMissingOverrideWarningLevel);
			set => _inconsistentMissingOverrideWarningLevel = value;
		}
		private WarningLevel _inconsistentMissingOverrideWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat incorrect usages of std::offsetof, such as with non-POD types, where behaviour is undefined.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#winvalid-offsetof
		/// </summary>
		/// <remarks>Needed to suppress warnings about using offsetof on non-POD types.</remarks>
		[WarningsClangToolChain(["-Wno-invalid-offsetof"])]
		public WarningLevel InvalidOffsetWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.InvalidOffsetWarningLevel, _invalidOffsetOfWarningLevel);
			set => _invalidOffsetOfWarningLevel = value;
		}
		private WarningLevel _invalidOffsetOfWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat switch related warnings.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wswitch
		/// </summary>
		/// <remarks>Fhis hides the "enumeration value 'XXXXX' not handled in switch [-Wswitch]" warnings - we should maybe remove this at some point and add UE_LOG(, Fatal, ) to default cases.</remarks>
		[WarningsClangToolChain(["-Wno-switch"])]
		public WarningLevel SwitchWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.SwitchWarningLevel, _switchWarningLevel);
			set => _switchWarningLevel = value;
		}
		private WarningLevel _switchWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat tautological comparisons (i.e. obvious comparisons that are always guaranteed).
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wtautological-compare
		/// </summary>
		/// <remarks>This hides the "warning : comparison of unsigned expression &lt; 0 is always false" type warnings due to constant comparisons, which are possible with template arguments/</remarks>
		[WarningsClangToolChain(["-Wno-tautological-compare"])]
		public WarningLevel TautologicalCompareWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.TautologicalCompareWarningLevel, _tautologicalCompareWarningLevel);
			set => _tautologicalCompareWarningLevel = value;
		}
		private WarningLevel _tautologicalCompareWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat unknown pragmas with.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wunknown-pragmas
		/// </summary>
		/// <remarks>Slate triggers this (with its optimize on/off pragmas).</remarks>
		[WarningsClangToolChain(["-Wno-unknown-pragmas"])]
		public WarningLevel UnknownPragmasWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.UnknownPragmasWarningLevel, _unknownPragmasWarningLevel);
			set => _unknownPragmasWarningLevel = value;
		}
		private WarningLevel _unknownPragmasWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat unused symbols.
		/// Clang - 
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wunused-but-set-variable
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wunused-but-set-parameter
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wunused-function
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wunused-lambda-capture
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wunused-local-typedef
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wunused-private-field
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wunused-variable
		/// </summary>
		/// <remarks>
		/// unused-function: This will hide the warnings about static functions in headers that aren't used in every single .cpp file.
		/// unused-lambda-capture: Suppressed because capturing of compile-time constants is seemingly inconsistent. And MSVC doesn't do that.
		/// unused-local-typedef: Clang is being overly strict here? PhysX headers trigger this.
		/// unused-private-field: This will prevent the issue of warnings for unused private variables. MultichannelTcpSocket.h triggers this, possibly more.
		/// </remarks>
		[WarningsClangToolChain(["-Wno-unused-but-set-variable", "-Wno-unused-but-set-parameter", "-Wno-unused-function", "-Wno-unused-lambda-capture", "-Wno-unused-local-typedef", "-Wno-unused-private-field", "-Wno-unused-variable"], null, null)]
		public WarningLevel UnusedWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.UnusedWarningLevel, _unusedWarningLevel);
			set => _unusedWarningLevel = value;
		}
		private WarningLevel _unusedWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat undefined templates for variables.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wundefined-var-template
		/// </summary>
		/// <remarks>Not a good warning to be disabling.</remarks>
		[WarningsClangToolChain(["-Wno-undefined-var-template"])]
		public WarningLevel UndefinedVarTemplateWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.UndefinedVarTemplateWarningLevel, _undefinedVarTemplateWarningLevel);
			set => _undefinedVarTemplateWarningLevel = value;
		}
		private WarningLevel _undefinedVarTemplateWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat profile instructions.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wprofile-instr-out-of-date
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wprofile-instr-unprofiled
		/// </summary>
		/// <remarks> Clang emits warnings for each compiled object file that doesn't have a matching entry in the profile data. This can happen when the profile data is older than the binaries we're compiling. Disable these warnings.</remarks>
		[WarningsClangToolChain(["-Wno-profile-instr-out-of-date", "-Wno-profile-instr-unprofiled"], null, null, [nameof(StandardFilters.PGOOptimizedFilter)])]
		public WarningLevel ProfileInstructWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.ProfileInstructWarningLevel, _profileInstructWarningLevel);
			set => _profileInstructWarningLevel = value;
		}
		private WarningLevel _profileInstructWarningLevel;

		/// <summary>
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wbackend-plugin
		/// </summary>
		/// <remarks>Apparently there can be hashing conflicts with PGO which can result in: 'Function control flow change detected (hash mismatch)' warnings. </remarks>
		[WarningsClangToolChain(["-Wno-backend-plugin"], null, null, [nameof(StandardFilters.PGOOptimizedFilter)])]
		public WarningLevel BackendPluginWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.BackendPluginWarningLevel, _backendPluginWarningLevel);
			set => _backendPluginWarningLevel = value;
		}
		private WarningLevel _backendPluginWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat values that are computed, but not used (i.e.unnecessary evaluation of an rvalue or expression).
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wunused-value
		/// </summary>
		/// <remarks>
		/// Shipping builds will cause -Wno-unused-value to warn with "ensure", so disable only in those case.
		/// -Wunused-result - we will always re-enable this as it's controlled by the same set. This will be moved out to a separate property. It is on by default, so it only must be re-enabled in the disable context.
		/// </remarks>
		[UnusedValueClangToolChain(["-Wno-unused-value", "-Wunused-result"])]
		public WarningLevel UnusedValueWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.UnusedValueWarningLevel, _unusedValueWarningLevel);
			set => _unusedValueWarningLevel = value;
		}
		private WarningLevel _unusedValueWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat implicit conversaion losses for integer precision.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wshorten-64-to-32
		/// </summary>
		/// <remarks>-Wimplicit-int-conversion also controls -Wshorten-64-to-32 as of clang 19.</remarks>
		[WarningsClangToolChain(["-Wno-shorten-64-to-32"], null, null, [nameof(FilterID.Version19Min)])]
		public WarningLevel Shorten64To32WarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.Shorten64To32WarningLevel, _shorten64To32WarningLevel);
			set => _shorten64To32WarningLevel = value;
		}
		private WarningLevel _shorten64To32WarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat incorrect extern template declarations.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wdllexport-explicit-instantiation-decl
		/// </summary>
		/// <remarks>The code base contains lots of places where we do "extern template X_API class ..." and we want to keep doing that to reduce compile times.</remarks>
		[WarningsClangToolChain(["-Wno-dllexport-explicit-instantiation-decl"])]
		public WarningLevel DllExportExplicitInstantiationDeclWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.DllExportExplicitInstantiationDeclWarningLevel, _dllExportExplicitInstantiationDeclWarningLevel);
			set => _dllExportExplicitInstantiationDeclWarningLevel = value;
		}
		private WarningLevel _dllExportExplicitInstantiationDeclWarningLevel;

		#endregion

		#region -- Clang VC Compiler Disables --

		/// <summary>
		/// Indicates what warning/error level to treat warnings associated with Microsoft-specific language extensions and compatibility issues.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wmicrosoft
		/// </summary>
		/// <remarks>Allow Microsoft-specific syntax to slide, even though it may be non-standard.  Needed for Windows headers.</remarks>
		[WarningsVCClang(["-Wno-microsoft"])]
		public WarningLevel MicrosoftGroupWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.MicrosoftGroupWarningLevel, _microsoftGroupWarningLevel);
			set => _microsoftGroupWarningLevel = value;
		}
		private WarningLevel _microsoftGroupWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat compatibility mods for clang, and how it searches for system headers.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wmsvc-include
		/// </summary>
		/// <remarks> Hack due to how we have our 'DummyPCH' wrappers setup when using unity builds.  This warning should not be disabled!</remarks>
		[WarningsVCClang(["-Wno-msvc-include"])]
		public WarningLevel MSVCIncludeWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.MSVCIncludeWarningLevel, _msvcIncludeWarningLevel);
			set => _msvcIncludeWarningLevel = value;
		}
		private WarningLevel _msvcIncludeWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat improper or inconsistent usage of #pragma pack, which can lead to ABI/unexpected struct layouts.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wpragma-pack
		/// </summary>
		/// <remarks>
		/// This is disabled because clang explicitly warns about changing pack alignment in a header and not restoring it afterwards, which is something we do with the Pre/PostWindowsApi.h headers.
		/// @TODO clang: push/pop this in  Pre/PostWindowsApi.h headers instead?
		/// </remarks>
		[WarningsVCClang(["-Wno-pragma-pack"])]
		public WarningLevel PragmaPackWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.PragmaPackWarningLevel, _pragmaPackWarningLevel);
			set => _pragmaPackWarningLevel = value;
		}
		private WarningLevel _pragmaPackWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat cases where operator new or operator delete is declared inline, leading to issues with memory allocdealloc across different translation units.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#winline-new-delete
		/// </summary>
		/// <remarks>@todo clang: We declare operator new as inline.  Clang doesn't seem to like that.</remarks>
		[WarningsVCClang(["-Wno-inline-new-delete"])]
		public WarningLevel InlineNewDeleteWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.InlineNewDeleteWarningLevel, _inlineNewDeleteWarningLevel);
			set => _inlineNewDeleteWarningLevel = value;
		}
		private WarningLevel _inlineNewDeleteWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat cases where function declarations and definitions have mismatched implicit exception qualifiers.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wimplicit-exception-spec-mismatch
		/// </summary>

		[WarningsVCClang(["-Wno-implicit-exception-spec-mismatch"])]
		public WarningLevel ImplicitExceptionSpecMismatchWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.ImplicitExceptionSpecMismatchWarningLevel, _implicitExceptionSpecMismatchWarningLevel);
			set => _implicitExceptionSpecMismatchWarningLevel = value;
		}
		private WarningLevel _implicitExceptionSpecMismatchWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat cases when an expression that isn't explicitly a boolean is used in a boolean context.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wundefined-bool-conversion
		/// </summary>
		/// <remarks>Sometimes we compare 'this' pointers against nullptr, which Clang warns about by default.</remarks>
		[WarningsVCClang(["-Wno-undefined-bool-conversion"])]
		public WarningLevel UndefinedBoolConversionWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.UndefinedBoolConversionWarningLevel, _undefinedBoolConversionWarningLevel);
			set => _undefinedBoolConversionWarningLevel = value;
		}
		private WarningLevel _undefinedBoolConversionWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat usages of string literals as writable char* (allowed in older c++), but has since been deprecated.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wdeprecated-writable-strings
		/// </summary>

		[WarningsVCClang(["-Wno-deprecated-writable-strings"])]
		public WarningLevel DeprecatedWriteableStringsWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.DeprecatedWriteableStringsWarningLevel, _deprecatedWriteableStringsWarningLevel);
			set => _deprecatedWriteableStringsWarningLevel = value;
		}
		private WarningLevel _deprecatedWriteableStringsWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat deprecated usages of the register storage class specifier.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wdeprecated-register
		/// </summary>
		[WarningsVCClang(["-Wno-deprecated-register"])]
		public WarningLevel DeprecatedRegisterWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.DeprecatedRegisterWarningLevel, _deprecatedRegisterWarningLevel);
			set => _deprecatedRegisterWarningLevel = value;
		}
		private WarningLevel _deprecatedRegisterWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat usages of logical operations and related parenthesis use. 
		///		e.g.   return false &amp;&amp; false || array[f.get()]; // expected-warning {{'&amp;&amp;' within '||'}} expected-note {{parentheses}}
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wlogical-op-parentheses
		/// </summary>
		/// <remarks>Disable needed for external headers we shan't change.</remarks>
		[WarningsVCClang(["-Wno-logical-op-parentheses"])]
		public WarningLevel LogicalOpParenthesesWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.LogicalOpParenthesesWarningLevel, _logicalOpParenthesesWarningLevel);
			set => _logicalOpParenthesesWarningLevel = value;
		}
		private WarningLevel _logicalOpParenthesesWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat occurrences where arithmetic oeprations are performed on nullptr.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wnull-arithmetic
		/// </summary>
		/// <remarks>Disable needed for external headers we shan't change.</remarks>
		[WarningsVCClang(["-Wno-null-arithmetic"])]
		public WarningLevel NullArithmeticWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.NullArithmeticWarningLevel, _nullArithmeticWarningLevel);
			set => _nullArithmeticWarningLevel = value;
		}
		private WarningLevel _nullArithmeticWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat cases where a function with C linkage has a return type that isn't compatible with C.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wreturn-type-c-linkage
		/// </summary>
		/// <remarks>Disable needed for PhysX.</remarks>
		[WarningsVCClang(["-Wno-return-type-c-linkage"])]
		public WarningLevel ReturnTypeCLinkageWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.ReturnTypeCLinkageWarningLevel, _returnTypeCLinkageWarningLevel);
			set => _returnTypeCLinkageWarningLevel = value;
		}
		private WarningLevel _returnTypeCLinkageWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat usages of attributes applied to a function or variable that are ignored.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wignored-attributes
		/// </summary>
		/// <remarks>Disable needed for nvtesslib.</remarks>
		[WarningsVCClang(["-Wno-ignored-attributes"])]
		public WarningLevel IgnoredAttributesWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.IgnoredAttributesWarningLevel, _ignoredAttributesWarningLevel);
			set => _ignoredAttributesWarningLevel = value;
		}
		private WarningLevel _ignoredAttributesWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat varaibles that are used before initialization.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wuninitialized
		/// </summary>
		[WarningsVCClang(["-Wno-uninitialized"])]
		public WarningLevel UninitializedWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.UninitializedWarningLevel, _uninitializedWarningLevel);
			set => _uninitializedWarningLevel = value;
		}
		private WarningLevel _uninitializedWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat functions with a non-void return type, but doesn't return a value in all code paths.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wreturn-type
		/// </summary>
		/// <remarks>Disable needed for external headers we shan't change.</remarks>
		[WarningsVCClang(["-Wno-return-type"])]
		public WarningLevel ReturnTypeWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.ReturnTypeWarningLevel, _returnTypeWarningLevel);
			set => _returnTypeWarningLevel = value;
		}
		private WarningLevel _returnTypeWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat function parameters that are declared, but not used within the function body.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wunused-parameter
		/// </summary>
		/// <remarks>Unused function parameter. A lot are named 'bUnused'...</remarks>
		[WarningsVCClang(["-Wno-unused-parameter"])]
		public WarningLevel UnusedParameterWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.UnusedParameterWarningLevel, _unusedParameterWarningLevel);
			set => _unusedParameterWarningLevel = value;
		}
		private WarningLevel _unusedParameterWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat type qualifiers (const/volatile) that are applied to a pointer or ref, but are ignored due to not having an effect.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wignored-qualifiers
		/// </summary>
		/// <remarks>const ignored when returning by value e.g. 'const int foo() { return 4; }'.</remarks>
		[WarningsVCClang(["-Wno-ignored-qualifiers"])]
		public WarningLevel IgnoredQualifiersWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.IgnoredQualifiersWarningLevel, _ignoredQualifiersWarningLevel);
			set => _ignoredQualifiersWarningLevel = value;
		}
		private WarningLevel _ignoredQualifiersWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat occurrences of macro expansion resulting in a defined expression being used in an undefined manner.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wexpansion-to-defined
		/// </summary>
		/// <remarks>Usage of 'defined(X)' in a macro definition. Gives different results under MSVC.</remarks>
		[WarningsVCClang(["-Wno-expansion-to-defined"])]
		public WarningLevel ExpansionToDefined
		{
			get => ResolveWarning(ParentCppCompileWarnings?.ExpansionToDefined, _expansionToDefined);
			set => _expansionToDefined = value;
		}
		private WarningLevel _expansionToDefined;

		/// <summary>
		/// Indicates what warning/error level to treat comparisons of signed and unsigned integer types.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wsign-compare
		/// </summary>
		/// <remarks>Signed/unsigned comparison - millions of these.</remarks>
		[WarningsVCClang(["-Wno-sign-compare"])]
		public WarningLevel SignCompareWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.SignCompareWarningLevel, _signCompareWarningLevel);
			set => _signCompareWarningLevel = value;
		}
		private WarningLevel _signCompareWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat initializer lists used for structor or array missing one or more fields.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wmissing-field-initializers
		/// </summary>
		/// <remarks>Excessive warning, generated when you initialize with MyStruct A = {0};</remarks>
		[WarningsVCClang(["-Wno-missing-field-initializers"])]
		public WarningLevel MissingFieldInitializersWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.MissingFieldInitializersWarningLevel, _missingFieldInitializersWarningLevel);
			set => _missingFieldInitializersWarningLevel = value;
		}
		private WarningLevel _missingFieldInitializersWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat usages of non-portable include paths.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wnonportable-include-path
		/// </summary>
		[WarningsVCClang(["-Wno-nonportable-include-path"])]
		public WarningLevel NonPortableIncludePathWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.NonPortableIncludePathWarningLevel, _nonPortableIncludePathWarningLevel);
			set => _nonPortableIncludePathWarningLevel = value;
		}
		private WarningLevel _nonPortableIncludePathWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat preprocessor's token-pasting operator (##) is used incorrectly, resulting in ill-formed tokens after concatenation. 
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#winvalid-token-paste
		///	MASVC -
		///		https://learn.microsoft.com/en-us/cpp/preprocessor/token-pasting-operator-hash-hash?view=msvc-170
		/// </summary>
		[WarningsVCClang(["-Wno-invalid-token-paste"])]
		public WarningLevel InvalidTokenPasteWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.InvalidTokenPasteWarningLevel, _invalidTokenPasteWarningLevel);
			set => _invalidTokenPasteWarningLevel = value;
		}
		private WarningLevel _invalidTokenPasteWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat arithmetic operations that are performed with a null pointer.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wnull-pointer-arithmetic
		/// </summary>
		[WarningsVCClang(["-Wno-null-pointer-arithmetic"])]
		public WarningLevel NullPointerArithmeticWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.NullPointerArithmeticWarningLevel, _nullPointerArithmeticWarningLevel);
			set => _nullPointerArithmeticWarningLevel = value;
		}
		private WarningLevel _nullPointerArithmeticWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat usages of constant values being used within a logical operation, which may lead to redundant logic evaluation.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wconstant-logical-operand
		/// </summary>
		/// <remarks>Triggered by || of two template-derived values inside a static_assert.</remarks>
		[WarningsVCClang(["-Wno-constant-logical-operand"])]
		public WarningLevel ConstantLogicalOperandWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.ConstantLogicalOperandWarningLevel, _constantLogicalOperandWarningLevel);
			set => _constantLogicalOperandWarningLevel = value;
		}
		private WarningLevel _constantLogicalOperandWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat assignments of enum types to a bit=field, which can lead to implicit conversations (causing unexpected results).
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wbitfield-enum-conversion
		/// </summary>
		[WarningsVCClang(["-Wno-bitfield-enum-conversion"])]
		public WarningLevel BitfieldEnumConversion
		{
			get => ResolveWarning(ParentCppCompileWarnings?.BitfieldEnumConversion, _bitfieldEnumConversion);
			set => _bitfieldEnumConversion = value;
		}
		private WarningLevel _bitfieldEnumConversion;

		/// <summary>
		/// Indicates what warning/error level to treat instances of pointer subtraction, where a pointer may be null.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wnull-pointer-subtraction
		/// </summary>
		[WarningsVCClang(["-Wno-null-pointer-subtraction"])]
		public WarningLevel NullPointerSubtractionWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.NullPointerSubtractionWarningLevel, _nullPointerSubtractionWarningLevel);
			set => _nullPointerSubtractionWarningLevel = value;
		}
		private WarningLevel _nullPointerSubtractionWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat dangling pointer usage.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wdangling
		/// </summary>	
		[WarningsVCClang(["-Wno-dangling"])]
		public WarningLevel DanglingWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.DanglingWarningLevel, _danglingWarningLevel);
			set => _danglingWarningLevel = value;
		}
		private WarningLevel _danglingWarningLevel;

		#region -- Duplicated Clang VC Compiler Disables --

		/// <summary>
		/// Indicates what warning/error level to treat unhandled enumerators in switches on enumeration-typed values.
		/// MSVC - 
		///		4061 - https://learn.microsoft.com/en-us/cpp/error-messages/compiler-warnings/compiler-warning-level-4-c4061 
		///		44061 - Note: The extra 4 is not a typo, /wLXXXX sets warning XXXX to level L
		///	Clang - 
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wswitch-enum
		///	</summary>
		/// <remarks>
		/// This is a special case where we have a duplicate field for clang <see cref="CppCompileWarnings.SwitchUnhandledEnumeratorWarningLevel"/>.
		/// The reason for duplication is that the clang field will only participate in the shipping configuration, whereas the MSVC variant has been disabled in all.
		/// In order to ensure no change of behaviour for MSVC toolchain within the clang compilation context, we will keep this in, and deprecate with assignments to the clang setting.
		/// </remarks>
		[WarningsVCClang(["-Wno-switch-enum"])]
		public WarningLevel MSVCSwitchEnumWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.MSVCSwitchEnumWarningLevel, _msvcSwitchEnumWarningLevel);
			set => _msvcSwitchEnumWarningLevel = value;
		}
		private WarningLevel _msvcSwitchEnumWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat values that are computed, but not used (i.e.unnecessary evaluation of an rvalue or expression).
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wunused-value
		/// </summary>
		/// <remarks>
		/// This is a special case where we have a duplicate field for clang <see cref="CppCompileWarnings.UnusedValueWarningLevel"/>.
		/// The reason for duplication is that the clang field will only participate in the shipping configuration, whereas the MSVC variant has been disabled in all.
		/// In order to ensure no change of behaviour for MSVC toolchain within the clang compilation context, we will keep this in, and deprecate with assignments to the clang setting.
		/// -Wunused-result - we will always re-enable this as it's controlled by the same set. This will be moved out to a separate property. It is on by default, so it only must be re-enabled in the disable context.
		/// </remarks>
		[WarningsVCClang(["-Wno-unused-value", "-Wunused-result"])]
		public WarningLevel MSVCUnusedValueWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.MSVCUnusedValueWarningLevel, _msvcUnusedValueWarningLevel);
			set => _msvcUnusedValueWarningLevel = value;
		}
		private WarningLevel _msvcUnusedValueWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat usages of functions, methods, or variables, that are marked as deprecated.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wdeprecated-declarations
		/// </summary>
		/// <remarks>
		/// This is a special case where we have a duplicate field for clang <see cref="CppCompileWarnings.DeprecationWarningLevel"/>.
		/// The reason for duplication is that the clang field will be defaulted to WARNING in clang, but not for msvc which is disabled.
		/// In order to ensure no change of behaviour for MSVC toolchain within the clang compilation context, we will keep this in, and deprecate with assignments to the clang setting.
		/// </remarks>
		[WarningsVCClang(["-Wno-deprecated-declarations"])]
		public WarningLevel MSVCDeprecationWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.MSVCDeprecationWarningLevel, _msvcDeprecationWarningLevel);
			set => _msvcDeprecationWarningLevel = value;
		}
		private WarningLevel _msvcDeprecationWarningLevel;

		#endregion -- Duplicated Clang VC Compiler Disables --

		#endregion -- Clang VC Compiler Disables --

		#region -- CppCompileEnvironment Settings

		/// <summary>
		/// Indicates what warning/error level to treat usages of functions, methods, or variables, that are marked as deprecated.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wdeprecated-declarations
		/// </summary>
		/// <remarks>Disable needed for wxWidgets.</remarks>
		[WarningsClangToolChain(["-Wno-deprecated-declarations"], null, ["-Werror=deprecated-declarations"])]
		public WarningLevel DeprecationWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.DeprecationWarningLevel, _deprecationWarningLevel);
			set => _deprecationWarningLevel = value;
		}
		private WarningLevel _deprecationWarningLevel;

		/// <summary>
		/// Indicates what warning/error level to treat usages of __DATE__ or __TIME__ as they prevent reproducible builds.
		/// Clang -
		///		https://clang.llvm.org/docs/DiagnosticsReference.html#wdate-time
		/// </summary>
		[WarningsClangToolChain(null, ["-Wdate-time", "-Wno-error=date-time"], ["-Wdate-time"], [nameof(StandardFilters.DeterministcFlagSetFilter)])]
		public WarningLevel DeterministicWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.DeterministicWarningLevel, _deterministicWarningLevel);
			set => _deterministicWarningLevel = value;
		}
		private WarningLevel _deterministicWarningLevel;

		#endregion -- CppCompileEnvironment Settings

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
		/// <param name="analyzer">The analyzer to use when considering arguments, if applicable.</param>
		/// <returns>A list of the compiler command line arguments for compile warnings.</returns>
		/// <remarks>The type of the tool chain must be the specific class within the hierarchy due to how <see cref="ClangToolChain.GetCompileArguments_WarningsAndErrors"/> applies arguments.</remarks>
		internal IEnumerable<string> GenerateWarningCommandLineArgs(CppCompileEnvironment compileEnvironment, System.Type toolChainType, VersionNumber? toolChainVersion = null, StaticAnalyzer analyzer = StaticAnalyzer.None)
		{
			if (!typeof(UEToolChain).IsAssignableFrom(toolChainType))
			{
				_logger?.LogWarning("Requested command line arugments of a toolchain type ({TypeName}) that is not a part of the UEToolChain hierarchy.", toolChainType.Name);

				return new List<string>(0);
			}

			CompilerWarningsToolChainContext toolChainContext = new CompilerWarningsToolChainContext(compileEnvironment, BuildContextProvider, toolChainType, toolChainVersion, analyzer); //pull out into request?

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
			cppCompileWarnings._switchUnhandledEnumeratorWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue); // Also disabled in Clang VC Toolchain

			// Always clang disabled
			cppCompileWarnings._enumEnumConversionWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._enumFloatConversionWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._ambiguousReversedOperatorWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._deprecatedAnonEnumEnumConversionWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._deprecatedVolatileWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._orderedCompareFunctionPointers.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._unusedWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._unusedValueWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue); // Also disabled in Clang VC Toolchain, but mirrored with _msvcUnusedValueWarningLevel
			cppCompileWarnings._unknownPragmasWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._tautologicalCompareWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._switchWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._invalidOffsetOfWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._inconsistentMissingOverrideWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._gnuStringLiteralOperatorTemplateWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._undefinedVarTemplateWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._bitwiseInsteadOfLogicalWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._deprecatedCopyWithUserProvidedCopyWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue); // Also disabled in Clang VC Toolchain
			cppCompileWarnings._deprecatedCopyWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._invalidUnevaluatedStringWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._nanInfinityDisabledWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._castFunctionTypeMistmatchWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._missingTemplateArgListAfterTemplateWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._levelExtraQualificationWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._profileInstructWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._backendPluginWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._shorten64To32WarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._dllExportExplicitInstantiationDeclWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);

			// Always clang vc disabled
			cppCompileWarnings._microsoftGroupWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._msvcIncludeWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._pragmaPackWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._inlineNewDeleteWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._implicitExceptionSpecMismatchWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._undefinedBoolConversionWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._deprecatedWriteableStringsWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._deprecatedRegisterWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._logicalOpParenthesesWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._nullArithmeticWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._returnTypeCLinkageWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._ignoredAttributesWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._uninitializedWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._returnTypeWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._unusedParameterWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._ignoredQualifiersWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._expansionToDefined.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._signCompareWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._missingFieldInitializersWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._nonPortableIncludePathWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._invalidTokenPasteWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._nullPointerArithmeticWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._constantLogicalOperandWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._bitfieldEnumConversion.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._nullPointerSubtractionWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._danglingWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);

			// Special case duplicates, for MSVC guaranteed disable.
			cppCompileWarnings._msvcUnusedValueWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._msvcDeprecationWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);
			cppCompileWarnings._msvcSwitchEnumWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);

			// CppCompileEnvironment refactors
			cppCompileWarnings._deprecationWarningLevel.ApplyWarning(WarningLevel.Warning, overwriteSourceValue); // Also disabled in Clang VC Toolchain
			cppCompileWarnings._deterministicWarningLevel.ApplyWarning(WarningLevel.Off, overwriteSourceValue);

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
			_switchUnhandledEnumeratorWarningLevel = WarningLevel.Off; // Also disabled in Clang VC Toolchain

			// Always clang disabled
			_enumEnumConversionWarningLevel = WarningLevel.Off;
			_enumFloatConversionWarningLevel = WarningLevel.Off;
			_ambiguousReversedOperatorWarningLevel = WarningLevel.Off;
			_deprecatedAnonEnumEnumConversionWarningLevel = WarningLevel.Off;
			_deprecatedVolatileWarningLevel = WarningLevel.Off;
			_orderedCompareFunctionPointers = WarningLevel.Off;
			_unusedWarningLevel = WarningLevel.Off;
			_unusedValueWarningLevel = WarningLevel.Off; // Also disabled in Clang VC Toolchain
			_unknownPragmasWarningLevel = WarningLevel.Off;
			_tautologicalCompareWarningLevel = WarningLevel.Off;
			_switchWarningLevel = WarningLevel.Off;
			_invalidOffsetOfWarningLevel = WarningLevel.Off;
			_inconsistentMissingOverrideWarningLevel = WarningLevel.Off;
			_gnuStringLiteralOperatorTemplateWarningLevel = WarningLevel.Off;
			_undefinedVarTemplateWarningLevel = WarningLevel.Off;
			_bitwiseInsteadOfLogicalWarningLevel = WarningLevel.Off;
			_deprecatedCopyWithUserProvidedCopyWarningLevel = WarningLevel.Off; // Also disabled in Clang VC Toolchain
			_deprecatedCopyWarningLevel = WarningLevel.Off;
			_invalidUnevaluatedStringWarningLevel = WarningLevel.Off;
			_nanInfinityDisabledWarningLevel = WarningLevel.Off;
			_castFunctionTypeMistmatchWarningLevel = WarningLevel.Off;
			_missingTemplateArgListAfterTemplateWarningLevel = WarningLevel.Off;
			_levelExtraQualificationWarningLevel = WarningLevel.Off;
			_profileInstructWarningLevel = WarningLevel.Off;
			_backendPluginWarningLevel = WarningLevel.Off;
			_shorten64To32WarningLevel = WarningLevel.Off;
			_dllExportExplicitInstantiationDeclWarningLevel = WarningLevel.Off;

			// Always clang vc disables
			_microsoftGroupWarningLevel = WarningLevel.Off;
			_msvcIncludeWarningLevel = WarningLevel.Off;
			_pragmaPackWarningLevel = WarningLevel.Off;
			_inlineNewDeleteWarningLevel = WarningLevel.Off;
			_implicitExceptionSpecMismatchWarningLevel = WarningLevel.Off;
			_undefinedBoolConversionWarningLevel = WarningLevel.Off;
			_deprecatedWriteableStringsWarningLevel = WarningLevel.Off;
			_deprecatedRegisterWarningLevel = WarningLevel.Off;
			_logicalOpParenthesesWarningLevel = WarningLevel.Off;
			_nullArithmeticWarningLevel = WarningLevel.Off;
			_returnTypeCLinkageWarningLevel = WarningLevel.Off;
			_ignoredAttributesWarningLevel = WarningLevel.Off;
			_uninitializedWarningLevel = WarningLevel.Off;
			_returnTypeWarningLevel = WarningLevel.Off;
			_unusedParameterWarningLevel = WarningLevel.Off;
			_ignoredQualifiersWarningLevel = WarningLevel.Off;
			_expansionToDefined = WarningLevel.Off;
			_signCompareWarningLevel = WarningLevel.Off;
			_missingFieldInitializersWarningLevel = WarningLevel.Off;
			_nonPortableIncludePathWarningLevel = WarningLevel.Off;
			_invalidTokenPasteWarningLevel = WarningLevel.Off;
			_nullPointerArithmeticWarningLevel = WarningLevel.Off;
			_constantLogicalOperandWarningLevel = WarningLevel.Off;
			_bitfieldEnumConversion = WarningLevel.Off;
			_nullPointerSubtractionWarningLevel = WarningLevel.Off;
			_danglingWarningLevel = WarningLevel.Off;

			// Special case duplicates, for MSVC guaranteed disable.
			_msvcUnusedValueWarningLevel = WarningLevel.Off;
			_msvcDeprecationWarningLevel = WarningLevel.Off;
			_msvcSwitchEnumWarningLevel = WarningLevel.Off;

			// CppCompileEnvironment refactors
			_deprecationWarningLevel = WarningLevel.Warning;
			_deterministicWarningLevel = WarningLevel.Off;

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