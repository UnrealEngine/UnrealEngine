// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.BuildGraph;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

#nullable enable

namespace AutomationTool
{
	/// <summary>
	/// Base class for any user defined graphs
	/// </summary>
	public abstract class BgGraphBuilder
	{
		/// <summary>
		/// Accessor for default logger instance
		/// </summary>
		protected static ILogger Logger => Log.Logger;
	}

	/// <summary>
	/// Implemented by C# BuildGraph scripts that produce a <see cref="BgGraphDef"/> directly via the
	/// direct builder API. A graph script is a <see cref="BgGraphBuilder"/> subclass (for discovery and
	/// logging) and implements this interface to define its graph.
	/// </summary>
	/// <remarks>
	/// TRANSITIONAL: with the VM layer gone this interface is the sole graph entry point; it will be
	/// folded onto <see cref="BgGraphBuilder"/> as part of the final cleanup phase.
	/// </remarks>
	public interface IBgGraphDefBuilder
	{
		/// <summary>
		/// Builds and returns the concrete graph definition directly.
		/// </summary>
		/// <returns>The constructed graph definition.</returns>
		BgGraphDef CreateGraphDef();
	}
}
