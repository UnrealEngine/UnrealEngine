// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;

namespace UnrealGameSync.Lore
{
	/// <summary>
	/// A Perforce connection that only connects when the first command runs. Workspaces in Lore mode sync without Perforce, so UGS
	/// creates its connection this way for them: nothing contacts the server unless a feature that still needs Perforce is used.
	/// </summary>
	public sealed class LazyPerforceConnection : IPerforceConnection
	{
		readonly object _lockObject = new object();
		IPerforceConnection? _inner;

		/// <inheritdoc/>
		public IPerforceSettings Settings { get; }

		/// <inheritdoc/>
		public ILogger Logger { get; }

		/// <inheritdoc/>
		public Tracer Tracer { get; }

		/// <summary>
		/// Whether the connection has been made
		/// </summary>
		public bool IsConnected
		{
			get
			{
				lock (_lockObject)
				{
					return _inner != null;
				}
			}
		}

		/// <summary>
		/// Constructor
		/// </summary>
		public LazyPerforceConnection(IPerforceSettings settings, ILogger logger, Tracer? tracer = null)
		{
			Settings = settings;
			Logger = logger;
			Tracer = tracer ?? PerforceConnection.DefaultTracer;
		}

		IPerforceConnection GetInner()
		{
			lock (_lockObject)
			{
				// Callers run commands from background tasks, so blocking on the connection here doesn't deadlock
				_inner ??= PerforceConnection.CreateAsync(Settings, Logger, Tracer).GetAwaiter().GetResult();
				return _inner;
			}
		}

		/// <inheritdoc/>
		public IPerforceOutput Command(string command, IReadOnlyList<string> arguments, IReadOnlyList<string>? fileArguments, byte[]? inputData, string? promptResponse, bool interceptIo)
			=> GetInner().Command(command, arguments, fileArguments, inputData, promptResponse, interceptIo);

		/// <inheritdoc/>
		public PerforceRecord CreateRecord(List<KeyValuePair<string, object>> fields) => GetInner().CreateRecord(fields);

		/// <inheritdoc/>
		public void Dispose()
		{
			lock (_lockObject)
			{
				_inner?.Dispose();
				_inner = null;
			}
		}
	}
}
