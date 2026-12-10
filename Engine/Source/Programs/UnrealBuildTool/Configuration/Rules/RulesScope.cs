// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool
{
	/// <summary>
	/// Represents a layer within the rules hierarchy. Any module is created within a certain scope, and may only reference modules in an equal or parent scope (eg. engine modules cannot reference project modules).
	/// </summary>
	class RulesScope
	{
		/// <summary>
		/// Name of this scope
		/// </summary>
		public string Name;

		/// <summary>
		/// The parent scope
		/// </summary>
		public RulesScope? Parent;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="name">Name of this scope</param>
		/// <param name="parent">The parent scope</param>
		public RulesScope(string name, RulesScope? parent)
		{
			Name = name;
			Parent = parent;
		}

		/// <summary>
		/// Checks whether this scope contains another scope
		/// </summary>
		/// <param name="other">The other scope to check</param>
		/// <returns>True if this scope contains the other scope</returns>
		public bool Contains(RulesScope other)
		{
			for (RulesScope? scope = this; scope != null; scope = scope.Parent)
			{
				if (scope == other)
				{
					return true;
				}
			}
			return false;
		}

		/// <summary>
		/// Formats the hierarchy of scopes
		/// </summary>
		/// <returns>String representing the hierarchy of scopes</returns>
		public string FormatHierarchy()
		{
			if (Parent == null)
			{
				return Name;
			}
			else
			{
				return String.Format("{0} -> {1}", Name, Parent.FormatHierarchy());
			}
		}
	}
}
