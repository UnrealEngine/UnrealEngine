// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool
{
	/// <summary>
	/// Read-only wrapper around an existing CppCompileWarnings instance. This exposes CppCompileWarnings settings without letting them be modified.
	/// </summary>
	public class ReadOnlyCppCompileWarnings
	{
		/// <summary>
		/// The writeable CppCompileWarnings instance
		/// </summary>
		readonly CppCompileWarnings _inner;
		internal ReadOnlyCppCompileWarnings? ParentCppCompileWarnings { get; init; }

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="inner">The CppCompileWarnings instance to wrap around</param>
		public ReadOnlyCppCompileWarnings(CppCompileWarnings inner)
		{
			_inner = inner;
			ParentCppCompileWarnings = inner.ParentCppCompileWarnings;
		}

		/// <summary>
		/// Clones the <see cref="ReadOnlyCppCompileWarnings"/> as a writeable <see cref="CppCompileWarnings"/>.
		/// </summary>
		/// <returns>A writeable clone of the <see cref="ReadOnlyCppCompileWarnings"/>.</returns>
		internal CppCompileWarnings CloneAsWriteable()
		{
			return CppCompileWarnings.CreateShallowCopy(_inner);
		}

		/// <summary>
		/// Accessors for fields on the inner CppCompileWarnings instance
		/// </summary>
		#region Read-only accessor properties
#pragma warning disable CS1591
		#region -- Compiler Warning Settings --

		public WarningLevel ShadowVariableWarningLevel => _inner.ShadowVariableWarningLevel;
		public WarningLevel UndefinedIdentifierWarningLevel => _inner.UndefinedIdentifierWarningLevel;
		public WarningLevel UnsafeTypeCastWarningLevel => _inner.UnsafeTypeCastWarningLevel;
		public WarningLevel SwitchUnhandledEnumeratorWarningLevel => _inner.SwitchUnhandledEnumeratorWarningLevel;

		#endregion -- Compiler Warning Settings --

		#region -- Performance Warning Settings --

		public WarningLevel PCHPerformanceIssueWarningLevel => _inner.PCHPerformanceIssueWarningLevel;

		#endregion -- Performance Warning Settings --

		#region -- Rules Validation Warning Settings --
		
		public WarningLevel ModuleUnsupportedWarningLevel => _inner.ModuleUnsupportedWarningLevel;
		public WarningLevel PluginModuleUnsupportedWarningLevel => _inner.PluginModuleUnsupportedWarningLevel;
		public WarningLevel ModuleIncludePathWarningLevel => _inner.ModuleIncludePathWarningLevel;
		public WarningLevel ModuleIncludePrivateWarningLevel => _inner.ModuleIncludePrivateWarningLevel;
		public WarningLevel ModuleIncludeSubdirectoryWarningLevel => _inner.ModuleIncludeSubdirectoryWarningLevel;
		public WarningLevel DisablePluginsConflictWarningLevel => _inner.DisablePluginsConflictWarningLevel;
		public WarningLevel NonInlinedGenCppWarningLevel => _inner.NonInlinedGenCppWarningLevel;

		#endregion -- Rules Validation Warning Settings --
#pragma warning restore C1591
		#endregion
	}
}
