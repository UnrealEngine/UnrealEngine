// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Names of restricted folders. Note: The name of each entry is used to search for/create folders
	/// </summary>
	public partial struct RestrictedFolder : IEquatable<RestrictedFolder>
	{
		/// <summary>
		/// Unique Id for this folder
		/// </summary>
		private readonly int _id;

		/// <summary>
		/// Mapping for unique ids
		/// </summary>
		private static readonly UniqueStringRegistry s_stringRegistry = new();

		/// <summary>
		/// Array of all restricted folder names
		/// </summary>
		private static string[]? s_names;

		/// <summary>
		/// Array of all restricted folders
		/// </summary>
		private static RestrictedFolder[]? s_values;

		/// <summary>
		/// Set of permitted references for each restricted folder. Determined via data-driven platform info.
		/// </summary>
		private static Dictionary<RestrictedFolder, RestrictedFolder[]>? s_permittedReferences;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="id">Id of the string</param>
		private RestrictedFolder(int id)
		{
			_id = id;
		}

		/// <summary>
		/// Creates a restricted folder instance from a string
		/// </summary>
		/// <param name="name">Name of the folder</param>
		/// <returns>New restricted folder instance</returns>
		private static RestrictedFolder FindOrAddByName(string name)
		{
			return new RestrictedFolder(s_stringRegistry.FindOrAddByName(name));
		}

		/// <summary>
		/// Tests for equality between two restricted folder instances
		/// </summary>
		/// <param name="a">First instance</param>
		/// <param name="b">Second instance</param>
		/// <returns>True if the two instances are equal</returns>
		public static bool operator ==(RestrictedFolder a, RestrictedFolder b)
		{
			return a._id == b._id;
		}

		/// <summary>
		/// Tests for inequality between two restricted folder instances
		/// </summary>
		/// <param name="a">First instance</param>
		/// <param name="b">Second instance</param>
		/// <returns>True if the two instances are not equal</returns>
		public static bool operator !=(RestrictedFolder a, RestrictedFolder b)
		{
			return a._id != b._id;
		}

		/// <summary>
		/// Tests whether two restricted folder instances are equal
		/// </summary>
		/// <param name="obj">The restricted folder to compare against</param>
		/// <returns>True if the restricted folder is equal to the other instance</returns>
		public override bool Equals(object? obj)
		{
			return obj is RestrictedFolder folder && _id == folder._id;
		}

		/// <inheritdoc/>
		public readonly bool Equals(RestrictedFolder other) => this == other;

		/// <summary>
		/// Gets a hash code for this object
		/// </summary>
		/// <returns>Hash code for the object</returns>
		public override int GetHashCode()
		{
			return _id;
		}

		/// <summary>
		/// Returns an array of folders which are allowed to be referenced from this restricted folder
		/// </summary>
		/// <returns>Collection of restricted folders</returns>
		public IEnumerable<RestrictedFolder> GetPermittedReferences()
		{
			RestrictedFolder[]? references;
			if (s_permittedReferences != null && s_permittedReferences.TryGetValue(this, out references))
			{
				foreach (RestrictedFolder reference in references)
				{
					yield return reference;
				}
			}
		}

		/// <summary>
		/// Creates entries for all the confidential platforms. Should be called before returning any list of all folder values.
		/// </summary>
		private static void AddConfidentialPlatforms()
		{
			if (s_permittedReferences == null)
			{
				Dictionary<RestrictedFolder, RestrictedFolder[]> newPermittedReferences = [];
				foreach (KeyValuePair<string, DataDrivenPlatformInfo.ConfigDataDrivenPlatformInfo> pair in DataDrivenPlatformInfo.GetAllPlatformInfos())
				{
					if (pair.Value.IsConfidential)
					{
						RestrictedFolder folder = FindOrAddByName(pair.Key);
						if (pair.Value.AdditionalRestrictedFolders != null && pair.Value.AdditionalRestrictedFolders.Length > 0)
						{
							RestrictedFolder[] references = Array.ConvertAll(pair.Value.AdditionalRestrictedFolders, x => FindOrAddByName(x));
							newPermittedReferences[folder] = references;
						}
					}
				}
				s_permittedReferences = newPermittedReferences;
			}
		}

		/// <summary>
		/// Gets an array of all the restricted folder names
		/// </summary>
		/// <returns></returns>
		public static string[] GetNames()
		{
			if (s_names == null)
			{
				AddConfidentialPlatforms();
				s_names = s_stringRegistry.GetStringNames();
			}
			return s_names;
		}

		/// <summary>
		/// Ensures that we've added all the restricted folders, and return an array of them
		/// </summary>
		/// <returns>Array of restricted folder values</returns>
		public static RestrictedFolder[] GetValues()
		{
			if (s_values == null)
			{
				AddConfidentialPlatforms();
				s_values = Array.ConvertAll(s_stringRegistry.GetStringIds(), x => new RestrictedFolder(x));
			}
			return s_values;
		}

		/// <summary>
		/// Return the string representation
		/// </summary>
		/// <returns></returns>
		public override string ToString()
		{
			return s_stringRegistry.GetStringForId(_id);
		}
	}

	/// <summary>
	/// Values for RestrictedFolder
	/// </summary>
	public partial struct RestrictedFolder
	{
		/// <summary>
		/// Legacy. Should not be used any more.
		/// </summary>
		public static RestrictedFolder EpicInternal { get; } = FindOrAddByName("EpicInternal");

		/// <summary>
		/// Can be used by UE but not required
		/// </summary>
		public static RestrictedFolder CarefullyRedist { get; } = FindOrAddByName("CarefullyRedist");

		/// <summary>
		/// Epic Employees and Contractors as well as some explicitly permitted external groups
		/// </summary>
		public static RestrictedFolder LimitedAccess { get; } = FindOrAddByName("LimitedAccess");

		/// <summary>
		/// Epic Employees and Contractors
		/// </summary>
		public static RestrictedFolder NotForLicensees { get; } = FindOrAddByName("NotForLicensees");

		/// <summary>
		/// Epic Employees only
		/// </summary>
		public static RestrictedFolder NoRedist { get; } = FindOrAddByName("NoRedist");
	}

	/// <summary>
	/// Utility functions for getting restricted folder
	/// </summary>
	public static class RestrictedFolders
	{
		/// <summary>
		/// Finds all the restricted folder names relative to a base directory
		/// </summary>
		/// <param name="baseDir">The base directory to check against</param>
		/// <param name="otherDir">The file or directory to check</param>
		/// <returns>Array of restricted folder names</returns>
		/// <remarks>
		/// Folder names are matched ignoring case on every file system, so that restricted code in a folder named in
		/// another case is still found.
		/// </remarks>
		public static List<RestrictedFolder> FindRestrictedFolders(DirectoryReference baseDir, DirectoryReference otherDir)
		{
			List<RestrictedFolder> folders = [];
			if (otherDir.IsUnderDirectory(baseDir))
			{
				foreach (RestrictedFolder value in RestrictedFolder.GetValues())
				{
					string name = value.ToString();
					if (otherDir.ContainsNameIgnoringCase(name, baseDir.FullName.Length))
					{
						folders.Add(value);
					}
				}
			}
			return folders;
		}

		/// <summary>
		/// Finds all the permitted restricted folder references for a given path
		/// </summary>
		/// <param name="baseDir">The base directory to check against</param>
		/// <param name="otherDir">The file or directory to check</param>
		/// <returns>Array of restricted folder names</returns>
		public static List<RestrictedFolder> FindPermittedRestrictedFolderReferences(DirectoryReference baseDir, DirectoryReference otherDir)
		{
			List<RestrictedFolder> folders = FindRestrictedFolders(baseDir, otherDir);
			for (int idx = 0; idx < folders.Count; idx++)
			{
				foreach (RestrictedFolder folder in folders[idx].GetPermittedReferences())
				{
					if (!folders.Contains(folder))
					{
						folders.Add(folder);
					}
				}
			}
			return folders;
		}
	}
}
