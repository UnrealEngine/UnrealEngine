// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;

namespace UnrealBuildBase
{
	/// <summary>
	/// Command to execute info.
	/// </summary>
	public class CommandInfo(string commandNameIn)
	{
		public string CommandName { get; } = commandNameIn;

		[SuppressMessage("Usage", "CA2227:Collection properties should be read only", Justification = "Turnkey's ExecuteBuild command replaces the whole list")]
		public List<string> Arguments { get; set; } = [];

		public override string ToString()
		{
			string result = CommandName;
			result += "(";
			for (int index = 0; index < Arguments.Count; ++index)
			{
				if (index > 0)
				{
					result += ", ";
				}
				result += Arguments[index];
			}
			result += ")";
			return result;
		}
	}

	public partial class ParsedCommandLine(Dictionary<string, string> globalParameters, HashSet<string> ignoredGlobalParameters)
	{
		/// <summary>
		/// Argument name and description for known arguments
		/// </summary>
		public Dictionary<string, string> GlobalParameters
		{
			get;
			private set;
		} = new Dictionary<string, string>(globalParameters, StringComparer.InvariantCultureIgnoreCase);

		public HashSet<string> IgnoredGlobalParameters
		{
			get;
			private set;
		} = new HashSet<string>(ignoredGlobalParameters, StringComparer.InvariantCultureIgnoreCase);

		readonly HashSet<string> _globalParameterValues = new(StringComparer.InvariantCultureIgnoreCase);

		public void SetGlobal(string parameter)
		{
			if (IgnoredGlobalParameters.Contains(parameter))
			{
				throw new Exception($"cannot set ignored global parameter {parameter}");
			}

			if (!GlobalParameters.ContainsKey(parameter))
			{
				throw new Exception($"unknown global parameter {parameter}");
			}

			_globalParameterValues.Add(parameter);
		}

		public bool TrySetGlobal(string parameter)
		{
			if (IgnoredGlobalParameters.Contains(parameter))
			{
				return false;
			}

			if (!GlobalParameters.ContainsKey(parameter))
			{
				return false;
			}

			_globalParameterValues.Add(parameter);
			return true;
		}

		public bool IsSetGlobal(string parameter)
		{
			if (IgnoredGlobalParameters.Contains(parameter))
			{
				throw new Exception($"cannot check if ignored global parameter {parameter} is set");
			}

			if (!GlobalParameters.ContainsKey(parameter))
			{
				throw new Exception($"unknown global parameter {parameter}");
			}

			return _globalParameterValues.Contains(parameter);
		}

		readonly Dictionary<string, object?> _uncheckedParameters = new(StringComparer.InvariantCultureIgnoreCase);
		public void SetUnchecked(string name, object? value = null)
		{
			_uncheckedParameters[name] = value;
		}

		public bool IsSetUnchecked(string name)
		{
			return _uncheckedParameters.ContainsKey(name);
		}

		public object? GetValueUnchecked(string name)
		{
			return _uncheckedParameters.TryGetValue(name, out object? value) ? value : null;
		}

		public bool IsParameterIgnored(string parameter)
		{
			return IgnoredGlobalParameters.Contains(parameter);
		}

		public List<CommandInfo> CommandsToExecute { get; } = [];
	}
}
