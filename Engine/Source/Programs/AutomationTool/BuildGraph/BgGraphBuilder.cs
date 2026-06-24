// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using EpicGames.BuildGraph;
using EpicGames.BuildGraph.Expressions;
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

		/// <summary>
		/// Legacy entry point: returns a <see cref="BgGraph"/> expression tree which is compiled to
		/// bytecode and interpreted. Override this, or implement <see cref="IBgGraphDefBuilder"/> to use the
		/// direct (non-VM) builder API instead. Being phased out in favor of the direct API.
		/// </summary>
		public virtual BgGraph CreateGraph()
		{
			throw new NotImplementedException($"{GetType().Name} must override CreateGraph() or implement IBgGraphDefBuilder.");
		}
	}

	/// <summary>
	/// Implemented by C# BuildGraph scripts that produce a <see cref="BgGraphDef"/> directly via the
	/// direct (non-VM) builder API, bypassing the bytecode compiler and interpreter. A graph script is a
	/// <see cref="BgGraphBuilder"/> subclass (for discovery and logging); implementing this interface opts
	/// it into the direct path instead of overriding <see cref="BgGraphBuilder.CreateGraph"/>.
	/// </summary>
	/// <remarks>
	/// TRANSITIONAL: goes away with the removal of the VM layer. It exists only so a graph can opt into
	/// the direct path while the legacy CreateGraph still exists; once CreateGraph is gone, CreateGraphDef
	/// becomes the sole graph entry point (folded onto <see cref="BgGraphBuilder"/>) and this interface is
	/// removed.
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
