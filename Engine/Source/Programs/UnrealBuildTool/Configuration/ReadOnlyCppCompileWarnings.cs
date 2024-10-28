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
		/// Accessors for fields on the inner CppCompileWarnings instance
		/// </summary>
		#region Read-only accessor properties
#pragma warning disable CS1591
		public WarningLevel ShadowVariableWarningLevel => _inner.ShadowVariableWarningLevel;
		public WarningLevel UndefinedIdentifierWarningLevel => _inner.UndefinedIdentifierWarningLevel;
		public WarningLevel UnsafeTypeCastWarningLevel => _inner.UnsafeTypeCastWarningLevel;
		public WarningLevel SwitchUnhandledEnumeratorWarningLevel => _inner.SwitchUnhandledEnumeratorWarningLevel;
#pragma warning restore C1591
		#endregion
	}
}
