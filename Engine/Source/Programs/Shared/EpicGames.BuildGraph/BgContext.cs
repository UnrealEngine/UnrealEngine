// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using EpicGames.Core;

namespace EpicGames.BuildGraph
{
	/// <summary>
	/// Context for executing a node method
	/// </summary>
	public abstract class BgContext
	{
		/// <summary>
		/// The stream executing the current build
		/// </summary>
		public abstract string Stream { get; }

		/// <summary>
		/// Changelist being built
		/// </summary>
		public abstract int Change { get; }

		/// <summary>
		/// The code changelist currently being built
		/// </summary>
		public abstract int CodeChange { get; }

		/// <summary>
		/// Version number for the engine
		/// </summary>
		public abstract (int Major, int Minor, int Patch) EngineVersion { get; }

		/// <summary>
		/// Whether this machine is a builder
		/// </summary>
		public abstract bool IsBuildMachine { get; }

		/// <summary>
		/// All outputs for the node
		/// </summary>
		public HashSet<FileReference> BuildProducts { get; } = [];

		readonly Dictionary<string, FileSet> _tagNameToFileSet;

		/// <summary>
		/// Constructor
		/// </summary>
		protected BgContext(Dictionary<string, FileSet> tagNameToFileSet)
		{
			_tagNameToFileSet = tagNameToFileSet;
		}

		/// <summary>
		/// Resolve a node output to its set of files.
		/// </summary>
		/// <param name="output">The node output</param>
		/// <returns>Set of files for the referenced node output</returns>
		public FileSet Get(BgNodeOutput output)
		{
			return _tagNameToFileSet[output.TagName];
		}
	}
}
