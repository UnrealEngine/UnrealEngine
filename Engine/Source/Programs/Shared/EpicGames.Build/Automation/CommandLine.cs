// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;

namespace UnrealBuildBase
{
	/// <summary>
	/// Command to execute info.
	/// </summary>
	public class CommandInfo(string CommandNameIn)
	{
		public string CommandName { get; } = CommandNameIn;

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

	public partial class ParsedCommandLine(Dictionary<string, string> GlobalParameters, HashSet<string> IgnoredGlobalParameters)
	{
		/// <summary>
		/// Argument name and description for known arguments
		/// </summary>
		public Dictionary<string, string> GlobalParameters
		{
			get;
			private set;
		} = new Dictionary<string, string>(GlobalParameters, StringComparer.InvariantCultureIgnoreCase);

		public HashSet<string> IgnoredGlobalParameters
		{
			get;
			private set;
		} = new HashSet<string>(IgnoredGlobalParameters, StringComparer.InvariantCultureIgnoreCase);

		readonly HashSet<string> _globalParameterValues = new(StringComparer.InvariantCultureIgnoreCase);

		public void SetGlobal(string Parameter)
		{
			if (IgnoredGlobalParameters.Contains(Parameter))
			{
				throw new Exception($"cannot set ignored global parameter {Parameter}");
			}

			if (!GlobalParameters.ContainsKey(Parameter))
			{
				throw new Exception($"unknown global parameter {Parameter}");
			}

			_globalParameterValues.Add(Parameter);
		}

		public bool TrySetGlobal(string Parameter)
		{
			if (IgnoredGlobalParameters.Contains(Parameter))
			{
				return false;
			}

			if (!GlobalParameters.ContainsKey(Parameter))
			{
				return false;
			}

			_globalParameterValues.Add(Parameter);
			return true;
		}

		public bool IsSetGlobal(string Parameter)
		{
			if (IgnoredGlobalParameters.Contains(Parameter))
			{
				throw new Exception($"cannot check if ignored global parameter {Parameter} is set");
			}

			if (!GlobalParameters.ContainsKey(Parameter))
			{
				throw new Exception($"unknown global parameter {Parameter}");
			}

			return _globalParameterValues.Contains(Parameter);
		}

		readonly Dictionary<string, object?> _uncheckedParameters = new(StringComparer.InvariantCultureIgnoreCase);
		public void SetUnchecked(string Name, object? Value = null)
		{
			_uncheckedParameters[Name] = Value;
		}

		public bool IsSetUnchecked(string Name)
		{
			return _uncheckedParameters.ContainsKey(Name);
		}

		public object? GetValueUnchecked(string Name)
		{
			return _uncheckedParameters.TryGetValue(Name, out object? value) ? value : null;
		}

		public bool IsParameterIgnored(string Parameter)
		{
			return IgnoredGlobalParameters.Contains(Parameter);
		}

		public List<CommandInfo> CommandsToExecute { get; } = [];
	}
}
