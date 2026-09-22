// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using OpenTelemetry.Trace;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class P4WorkspaceProviderTests
	{
		static string WorkspaceRoot => Path.Combine(Path.GetTempPath(), "toolbox-provider-workspace");

		[Fact]
		public async Task Cancellation_during_connection_creation_returns_promptly_and_disposes_the_late_connection()
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			TaskCompletionSource<IPerforceConnection> connectionReady = new TaskCompletionSource<IPerforceConnection>(TaskCreationOptions.RunContinuationsAsynchronously);
			FakeConnection connection = new FakeConnection();
			P4WorkspaceProvider provider = new P4WorkspaceProvider(NullLogger<P4WorkspaceProvider>.Instance, (_, _) => connectionReady.Task);
			Task<string?> checking = provider.ValidateWorkspaceAsync(null, null, "workspace", WorkspaceRoot, cancellation.Token);
			Assert.False(checking.IsCompleted);

			cancellation.Cancel();
			try
			{
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => checking.WaitAsync(TimeSpan.FromSeconds(5)));
			}
			finally
			{
				connectionReady.SetResult(connection);
			}
			await connection.Disposed.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Empty(connection.Commands);
		}

		[Theory]
		[InlineData("resolved-user", "resolved-user")]
		[InlineData(null, "user")]
		public async Task Root_queries_use_the_entered_connection_and_effective_user_across_edges(string? infoUser, string expectedUser)
		{
			FakeConnection connection = new FakeConnection
			{
				Info = infoUser == null ? Record(("clientHost", "HOST")) : Record(("userName", infoUser), ("clientHost", "HOST"))
			};
			string? message = await Provider(connection).ValidateWorkspaceAsync("ssl:chosen:1666", "user", "workspace", WorkspaceRoot, CancellationToken.None);
			Assert.Null(message);
			Assert.Equal(("ssl:chosen:1666", "user"), connection.RequestedConnection);
			IReadOnlyList<string> arguments = Assert.Single(connection.Commands, entry => entry.Command == "clients").Arguments;
			Assert.Contains("-a", arguments);
			Assert.Equal(expectedUser, arguments.SkipWhile(argument => argument != "-u").Skip(1).FirstOrDefault());
			Assert.DoesNotContain("-E", arguments);
		}

		[Theory]
		[InlineData("host", true)]
		[InlineData("", true)]
		[InlineData("OTHER-HOST", false)]
		public async Task Only_local_root_conflicts_block_a_new_workspace(string host, bool conflicts)
		{
			FakeConnection connection = new FakeConnection
			{
				Clients = WorkspaceRecord(host)
			};
			string? message = await Provider(connection).ValidateWorkspaceAsync("ssl:chosen:1666", "user", "workspace", WorkspaceRoot, CancellationToken.None);
			if (conflicts)
			{
				Assert.Contains("overlaps workspace 'other-workspace'", message);
			}
			else
			{
				Assert.Null(message);
			}
		}

		[Fact]
		public async Task Listed_workspaces_retain_the_successful_connection_and_effective_user()
		{
			FakeConnection connection = new FakeConnection
			{
				Info = Record(("userName", "resolved-user"), ("clientHost", "HOST")),
				Clients = WorkspaceRecord("HOST")
			};
			P4Workspace workspace = Assert.Single((await Provider(connection).GetWorkspacesAsync(null, null, CancellationToken.None)).Workspaces);
			Assert.Equal("ssl:chosen:1666", workspace.Port);
			Assert.Equal("resolved-user", workspace.User);
			Assert.Equal("other-workspace", workspace.Name);
		}

		[Fact]
		public async Task An_empty_workspace_result_still_reports_the_resolved_connection()
		{
			P4WorkspaceList result = await Provider(new FakeConnection()).GetWorkspacesAsync(null, null, CancellationToken.None);
			Assert.Empty(result.Workspaces);
			Assert.Equal("ssl:chosen:1666", result.Port);
			Assert.Equal("user", result.User);
		}

		[Fact]
		public async Task A_failed_workspace_query_does_not_report_an_empty_success()
		{
			P4WorkspaceProvider provider = new P4WorkspaceProvider(NullLogger<P4WorkspaceProvider>.Instance,
				(_, _) => throw new InvalidOperationException("Fixture unavailable."));
			await Assert.ThrowsAsync<InvalidOperationException>(() => provider.GetWorkspacesAsync(null, null, CancellationToken.None));
		}

		static P4WorkspaceProvider Provider(FakeConnection connection)
			=> new P4WorkspaceProvider(NullLogger<P4WorkspaceProvider>.Instance, (port, user) =>
			{
				connection.RequestedConnection = (port, user);
				return Task.FromResult<IPerforceConnection>(connection);
			});

		static byte[] WorkspaceRecord(string host)
			=> Record(("client", "other-workspace"), ("Owner", "user"), ("Host", host), ("Root", Path.Combine(WorkspaceRoot, "child")), ("ServerID", "other-edge"),
				("Update", "0"), ("Access", "0"), ("Options", "noallwrite noclobber nocompress unlocked nomodtime normdir"),
				("SubmitOptions", "submitunchanged"), ("LineEnd", "local"));

		static byte[] Record(params (string Name, string Value)[] fields)
			=> PerforceRecord.FromFields(new[] { new KeyValuePair<string, object>("code", "stat") }
				.Concat(fields.Select(field => new KeyValuePair<string, object>(field.Name, field.Value))), false).Serialize();

		sealed class FakeConnection : IPerforceConnection
		{
			public IPerforceSettings Settings { get; } = new PerforceSettings("ssl:chosen:1666", "user");
			public ILogger Logger => NullLogger.Instance;
			public Tracer Tracer => PerforceConnection.DefaultTracer;
			public byte[] Info { get; set; } = Record(("userName", "user"), ("clientHost", "HOST"), ("ServerID", "edge"));
			public byte[] Clients { get; set; } = Array.Empty<byte>();
			public List<(string Command, IReadOnlyList<string> Arguments)> Commands { get; } = new List<(string, IReadOnlyList<string>)>();
			public (string? Port, string? User) RequestedConnection { get; set; }
			public TaskCompletionSource Disposed { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public IPerforceOutput Command(string command, IReadOnlyList<string> arguments, IReadOnlyList<string>? fileArguments, byte[]? inputData, string? promptResponse, bool interceptIo)
			{
				Commands.Add((command, arguments.ToArray()));
				byte[] response = command switch
				{
					"info" => Info,
					"clients" => Clients,
					_ => throw new InvalidOperationException("Unexpected Perforce command: " + command)
				};
				return new FakeOutput(response);
			}

			public PerforceRecord CreateRecord(List<KeyValuePair<string, object>> fields) => PerforceRecord.FromFields(fields, false);
			public void Dispose() => Disposed.TrySetResult();
		}

		sealed class FakeOutput : IPerforceOutput
		{
			readonly byte[] _response;
			bool _read;
			public ReadOnlyMemory<byte> Data { get; private set; }

			public FakeOutput(byte[] response) => _response = response;

			public Task<bool> ReadAsync(CancellationToken ct)
			{
				ct.ThrowIfCancellationRequested();
				if (_read)
				{
					return Task.FromResult(false);
				}
				Data = _response;
				_read = true;
				return Task.FromResult(!Data.IsEmpty);
			}

			public void Discard(int numBytes) => Data = Data.Slice(numBytes);
			public ValueTask DisposeAsync() => ValueTask.CompletedTask;
		}
	}
}

