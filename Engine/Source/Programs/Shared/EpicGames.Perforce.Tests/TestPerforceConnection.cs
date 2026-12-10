// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using OpenTelemetry.Trace;

namespace EpicGames.Perforce.Tests;

/// <summary>
/// Connection that records the last command it was asked to run and replays a fixed response
/// </summary>
internal sealed class TestPerforceConnection : IPerforceConnection
{
	private readonly byte[] _response;

	public TestPerforceConnection(byte[] response)
	{
		_response = response;
	}

	public IPerforceSettings Settings { get; } = new PerforceSettings("localhost:1666", "someone");
	public ILogger Logger => NullLogger.Instance;
	public Tracer Tracer => PerforceConnection.DefaultTracer;

	public string LastCommand { get; private set; } = String.Empty;
	public List<string> Arguments { get; private set; } = [];
	public IReadOnlyList<string>? FileArguments { get; private set; }
	public byte[]? InputData { get; private set; }

	IPerforceOutput IPerforceConnection.Command(string command, IReadOnlyList<string> arguments, IReadOnlyList<string>? fileArguments, byte[]? inputData, string? promptResponse, bool interceptIo)
	{
		LastCommand = command;
		Arguments = [.. arguments];
		FileArguments = fileArguments;
		InputData = inputData;
		return new TestPerforceOutput(_response);
	}

	public PerforceRecord CreateRecord(List<KeyValuePair<string, object>> fields) => PerforceRecord.FromFields(fields, true);

	public void Dispose()
	{
	}
}
