// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq.Expressions;
using System.Reflection;

namespace EpicGames.BuildGraph
{
	/// <summary>
	/// Information about the method bound to execute a node
	/// </summary>
	public class BgThunkDef
	{
		/// <summary>
		/// Method to call
		/// </summary>
		public MethodInfo Method { get; }

		/// <summary>
		/// Arguments to the method
		/// </summary>
		public IReadOnlyList<object?> Arguments { get; }

		/// <summary>
		/// Constructor
		/// </summary>
		public BgThunkDef(MethodInfo method, IReadOnlyList<object?> arguments)
		{
			Method = method;
			Arguments = arguments;
		}

		/// <summary>
		/// Creates a thunk definition from a method-call expression (the body of a node lambda).
		/// Shared by the expression-tree authoring path and the direct builder path so both bind
		/// node methods identically.
		/// </summary>
		/// <param name="call">Method call expression to bind</param>
		/// <returns>Thunk definition referencing the method and its captured arguments</returns>
		public static BgThunkDef FromMethodCall(MethodCallExpression call)
		{
			return new BgThunkDef(call.Method, GetArguments(call));
		}

		/// <summary>
		/// Extracts the captured argument values from a method-call expression. The single
		/// <see cref="BgContext"/> parameter is left null (it is supplied at execution time); every
		/// other argument is evaluated to its captured value.
		/// </summary>
		/// <param name="call">Method call expression to inspect</param>
		/// <returns>Array of captured argument values</returns>
		public static object?[] GetArguments(MethodCallExpression call)
		{
			object?[] args = new object?[call.Arguments.Count];
			for (int idx = 0; idx < call.Arguments.Count; idx++)
			{
				Expression argumentExpr = call.Arguments[idx];
				if (argumentExpr is ParameterExpression parameterExpr)
				{
					if (parameterExpr.Type != typeof(BgContext))
					{
						throw new InvalidOperationException($"Unable to determine type of parameter '{parameterExpr.Name}'");
					}
				}
				else
				{
					Delegate compiled = Expression.Lambda(argumentExpr).Compile();
					args[idx] = compiled.DynamicInvoke();
				}
			}
			return args;
		}
	}

	/// <summary>
	/// Outputs from a thunk
	/// </summary>
	public class BgThunkOutputDef
	{
		/// <summary>
		/// The thunk definition
		/// </summary>
		public BgThunkDef Thunk { get; }

		/// <summary>
		/// Output index from the thunk
		/// </summary>
		public int Index { get; }

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="thunk"></param>
		/// <param name="index"></param>
		public BgThunkOutputDef(BgThunkDef thunk, int index)
		{
			Thunk = thunk;
			Index = index;
		}
	}
}
