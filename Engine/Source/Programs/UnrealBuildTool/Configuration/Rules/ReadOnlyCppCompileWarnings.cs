// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool
{
	/// <summary>
	/// Read-only wrapper around an existing CppCompileWarnings instance. This exposes CppCompileWarnings settings without letting them be modified.
	/// </summary>
	public partial class ReadOnlyCppCompileWarnings
	{
		/// <summary>
		/// The parent warnings, forwarded from the wrapped instance.
		/// </summary>
		internal ReadOnlyCppCompileWarnings? ParentCppCompileWarnings => Inner.ParentCppCompileWarnings;

		/// <summary>
		/// Clones the <see cref="ReadOnlyCppCompileWarnings"/> as a writeable <see cref="CppCompileWarnings"/>.
		/// </summary>
		/// <returns>A writeable clone of the <see cref="ReadOnlyCppCompileWarnings"/>.</returns>
		internal CppCompileWarnings CloneAsWriteable()
		{
			return CppCompileWarnings.CreateShallowCopy(Inner);
		}
	}
}
