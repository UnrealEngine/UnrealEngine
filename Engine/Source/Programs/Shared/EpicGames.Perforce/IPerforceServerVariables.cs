// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;

namespace EpicGames.Perforce;

/// <summary>
/// Optionally implemented by a connection that can pass server variables (the <c>-z</c> options of the command line client)
/// along with the commands it runs. Not part of <see cref="IPerforceConnection"/>, so existing implementations are unaffected.
/// </summary>
public interface IPerforceServerVariables
{
	/// <summary>
	/// Sends the given variables with every command that is sent to the server through <see cref="IPerforceConnection.Command"/>
	/// until the returned scope is disposed. Anything that does not go through that method does not get them; the command line
	/// connection's 'p4 set', which only changes local settings, is one example. Meant for a short run of commands on a connection
	/// that is not shared with other work.
	/// <para>
	/// While more than one scope is open, the variables of the most recently opened scope that has not been disposed apply; they
	/// are not merged. Scopes may be disposed in any order, and disposing one twice has no further effect.
	/// </para>
	/// <para>
	/// The variables are sent with each command, not set up when the connection starts. Both backends do that: the command line
	/// connection adds <c>-z</c> options to the command, and the native connection sets the variables on the client just before running it.
	/// Settings that have to be in place before a connection starts (protocol settings) cannot be changed this way on the native
	/// client, which is why the names listed below are not accepted.
	/// </para>
	/// <para>
	/// Names must be letters and digits only and must not repeat (ignoring case). The names <c>prog</c> and <c>version</c> are reserved
	/// because the connection sets them itself, and <c>tag</c>, <c>track</c>, <c>unicode</c>, <c>api</c>, <c>specstring</c>, <c>enableStreams</c> and
	/// <c>enableGraph</c> because they change the protocol or the format of the results the library reads. Other variables are passed
	/// on as they are, so the caller is responsible for ones that change how the server answers. The connection also sets <c>client</c>, <c>user</c>,
	/// <c>host</c>, <c>cwd</c>, <c>os</c> and <c>charset</c> itself, so those are reserved too. Values must be printable ASCII without a
	/// double quote, and must not end with a backslash: the command line connection passes them to p4 on its command line, where anything
	/// else could be changed by the operating system or end the argument early. Violations throw <see cref="ArgumentException"/>.
	/// </para>
	/// </summary>
	/// <param name="variables">Names and values of the variables, without the leading <c>-z</c></param>
	/// <returns>A scope that removes the variables when disposed</returns>
	IDisposable SetServerVariables(IReadOnlyList<KeyValuePair<string, string>> variables);
}

/// <summary>
/// Tracks the open scopes for <see cref="IPerforceServerVariables"/>. Shared by the connection implementations.
/// </summary>
sealed class PerforceServerVariableScopes
{
	sealed class Scope(PerforceServerVariableScopes owner, IReadOnlyList<KeyValuePair<string, string>> variables) : IDisposable
	{
		public IReadOnlyList<KeyValuePair<string, string>> Variables { get; } = variables;

		public void Dispose() => owner.Remove(this);
	}

	readonly Lock _lock = new();
	readonly List<Scope> _scopes = [];

	/// <summary>
	/// The variables to send with the next command
	/// </summary>
	public IReadOnlyList<KeyValuePair<string, string>> Current
	{
		get
		{
			lock (_lock)
			{
				return (_scopes.Count == 0) ? [] : _scopes[^1].Variables;
			}
		}
	}

	public IDisposable Push(IReadOnlyList<KeyValuePair<string, string>> variables)
	{
		ArgumentNullException.ThrowIfNull(variables);
		List<KeyValuePair<string, string>> copy = [.. variables];
		HashSet<string> names = new(StringComparer.OrdinalIgnoreCase);
		foreach (KeyValuePair<string, string> variable in copy)
		{
			Validate(variable, nameof(variables));
			if (!names.Add(variable.Key))
			{
				throw new ArgumentException($"The server variable '{variable.Key}' is given more than once.", nameof(variables));
			}
		}

		Scope scope = new(this, copy);
		lock (_lock)
		{
			_scopes.Add(scope);
		}
		return scope;
	}

	void Remove(Scope scope)
	{
		lock (_lock)
		{
			_scopes.Remove(scope);
		}
	}

	// Set by the connection itself, or changing how results are formatted
	static readonly HashSet<string> s_reservedNames = new(["prog", "version", "client", "user", "host", "cwd", "os", "charset", "tag", "track", "unicode", "api", "specstring", "enableStreams", "enableGraph"], StringComparer.OrdinalIgnoreCase);

	static void Validate(KeyValuePair<string, string> variable, string parameterName)
	{
		string name = variable.Key;
		if (String.IsNullOrEmpty(name) || !name.All(Char.IsAsciiLetterOrDigit))
		{
			throw new ArgumentException($"Invalid server variable name '{name}': use letters and digits only.", parameterName);
		}
		if (s_reservedNames.Contains(name))
		{
			throw new ArgumentException($"The server variable name '{name}' is reserved.", parameterName);
		}
		// Printable ASCII only: the value goes on the p4 command line, which is not escaped for quotes and is read in the system code page.
		// A double quote, or a backslash before the closing quote the command line adds, would end the argument and let the rest of the
		// value be read as more options.
		if (variable.Value == null || variable.Value.Any(c => c < 0x20 || c > 0x7e || c == '"') || variable.Value.EndsWith('\\'))
		{
			throw new ArgumentException($"Invalid value for server variable '{name}': use printable ASCII without double quotes, not ending with a backslash.", parameterName);
		}
	}
}
