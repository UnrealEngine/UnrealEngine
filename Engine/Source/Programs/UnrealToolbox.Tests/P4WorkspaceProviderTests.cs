// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			FakeConnection connection = new FakeConnection();
			P4WorkspaceProvider provider = new P4WorkspaceProvider(NullLogger<P4WorkspaceProvider>.Instance, (_, _) =>
			{
				entered.TrySetResult();
				return connectionReady.Task;
			});
			Exception? testFailure = null;
			try
			{
				Task<P4WorkspaceValidation> checking = provider.ValidateWorkspaceAsync(null, null, "workspace", WorkspaceRoot, null, cancellation.Token);
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.False(checking.IsCompleted);

				cancellation.Cancel();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => checking.WaitAsync(TimeSpan.FromSeconds(5)));
				connectionReady.TrySetResult(connection);
				await connection.Disposed.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Empty(connection.Commands);
			}
			catch (Exception exception)
			{
				testFailure = exception;
				throw;
			}
			finally
			{
				connectionReady.TrySetResult(connection);
				try
				{
					await provider.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5));
				}
				catch (Exception cleanupFailure) when (testFailure != null)
				{
					throw new AggregateException("The test and its provider cleanup both failed.", testFailure, cleanupFailure);
				}
			}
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
			await using P4WorkspaceProvider provider = Provider(connection);
			P4WorkspaceValidation result = await provider.ValidateWorkspaceAsync("ssl:chosen:1666", "user", "workspace", WorkspaceRoot, null, CancellationToken.None);
			Assert.True(result.IsValid);
			Assert.Equal(("ssl:chosen:1666", "user"), connection.RequestedConnection);
			IReadOnlyList<string> arguments = Assert.Single(connection.Commands, entry => entry.Command == "clients" && entry.Arguments.Contains("-u")).Arguments;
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
			await using P4WorkspaceProvider provider = Provider(connection);
			P4WorkspaceValidation result = await provider.ValidateWorkspaceAsync("ssl:chosen:1666", "user", "workspace", WorkspaceRoot, null, CancellationToken.None);
			if (conflicts)
			{
				Assert.Contains("overlaps workspace 'other-workspace'", result.Message);
			}
			else
			{
				Assert.True(result.IsValid);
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
			await using P4WorkspaceProvider provider = Provider(connection);
			P4Workspace workspace = Assert.Single((await provider.GetWorkspacesAsync(null, null, CancellationToken.None)).Workspaces);
			Assert.Equal("ssl:chosen:1666", workspace.Port);
			Assert.Equal("resolved-user", workspace.User);
			Assert.Equal("other-workspace", workspace.Name);
		}

		[Theory]
		[InlineData("sensitive", false)]
		[InlineData("insensitive", true)]
		[InlineData("hybrid", true)]
		public async Task Workspace_listing_reports_the_servers_identity_case_handling(string caseHandling, bool ignoreCase)
		{
			FakeConnection connection = new FakeConnection { Info = Record(("caseHandling", caseHandling)) };
			await using P4WorkspaceProvider provider = Provider(connection);

			P4WorkspaceList result = await provider.GetWorkspacesAsync(null, null, CancellationToken.None);

			Assert.Equal(ignoreCase ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal, result.NameComparison);
		}

		[Fact]
		public async Task An_empty_workspace_result_still_reports_the_resolved_connection()
		{
			await using P4WorkspaceProvider provider = Provider(new FakeConnection());
			P4WorkspaceList result = await provider.GetWorkspacesAsync(null, null, CancellationToken.None);
			Assert.Empty(result.Workspaces);
			Assert.Equal("ssl:chosen:1666", result.Port);
			Assert.Equal("user", result.User);
		}

		[Fact]
		public async Task A_failed_workspace_query_does_not_report_an_empty_success()
		{
			await using P4WorkspaceProvider provider = new P4WorkspaceProvider(NullLogger<P4WorkspaceProvider>.Instance,
				(_, _) => throw new InvalidOperationException("Fixture unavailable."));
			await Assert.ThrowsAsync<InvalidOperationException>(() => provider.GetWorkspacesAsync(null, null, CancellationToken.None));
		}


		[Theory]
		[InlineData("//Fixture/Main", "//Fixture/Main", 3, true, false)]
		[InlineData("//Fixture/Main", "//Fixture/Release", 0, true, true)]
		[InlineData("//Fixture/Main", "//Fixture/Release", 3, false, true)]
		[InlineData(null, "//Fixture/Main", 1, false, true)]
		[InlineData("//Fixture/Main", null, 1, false, true)]
		public async Task Reuse_checks_opened_files_only_for_the_named_workspace_when_the_stream_changes(
			string? currentStream, string? targetStream, int openedCount, bool allowed, bool queriesOpened)
		{
			FakeConnection connection = new FakeConnection
			{
				Clients = ExistingWorkspaceRecord(currentStream),
				Opened = Enumerable.Range(0, openedCount).SelectMany(index => Record(("depotFile", $"//Fixture/Main/File{index}.txt"),
					("user", "user"), ("client", "workspace"), ("action", "edit"))).ToArray()
			};
			await using P4WorkspaceProvider provider = Provider(connection);
			P4WorkspaceValidation result = await provider.ValidateWorkspaceAsync("ssl:chosen:1666", "user",
				"workspace", WorkspaceRoot, targetStream, CancellationToken.None);

			Assert.Equal(allowed, result.IsValid);
			Assert.Null(result.Message);
			Assert.Equal("workspace", result.Workspace?.Name);
			Assert.Equal(WorkspaceRoot, result.Workspace?.Root);
			Assert.Equal(currentStream, result.Workspace?.Stream);
			Assert.Equal(queriesOpened && openedCount > 0, result.HasOpenedFiles);
			if (queriesOpened)
			{
				IReadOnlyList<string> arguments = Assert.Single(connection.Commands, entry => entry.Command == "opened").Arguments;
				Assert.Contains("-Cworkspace", arguments);
				Assert.Contains("-m1", arguments);
				Assert.Contains("-a", arguments);
				Assert.DoesNotContain(arguments, argument => argument.StartsWith("-u", StringComparison.Ordinal));
			}
			else
			{
				Assert.DoesNotContain(connection.Commands, entry => entry.Command == "opened");
			}
		}

		[Theory]
		[InlineData("insensitive", true)]
		[InlineData("hybrid", true)]
		[InlineData("sensitive", false)]
		public async Task Stream_case_handling_matches_the_server(string caseHandling, bool allowed)
		{
			FakeConnection connection = new FakeConnection
			{
				Info = Record(("userName", "user"), ("clientHost", "HOST"), ("caseHandling", caseHandling)),
				Clients = ExistingWorkspaceRecord("//Fixture/Main"),
				Opened = Record(("depotFile", "//Fixture/Main/File.txt"), ("user", "user"), ("client", "workspace"), ("action", "edit"))
			};
			await using P4WorkspaceProvider provider = Provider(connection);
			P4WorkspaceValidation result = await provider.ValidateWorkspaceAsync("ssl:chosen:1666", "user",
				"workspace", WorkspaceRoot, "//fixture/main", CancellationToken.None);
			Assert.Equal(allowed, result.IsValid);
			Assert.Equal(!allowed, connection.Commands.Any(entry => entry.Command == "opened"));
		}

		[Theory]
		[InlineData("insensitive", true)]
		[InlineData("hybrid", true)]
		[InlineData("sensitive", false)]
		public async Task Client_name_matching_and_root_validation_follow_the_server_case_rules(string caseHandling, bool reuses)
		{
			FakeConnection connection = new FakeConnection
			{
				Info = Record(("userName", "user"), ("clientHost", "HOST"), ("caseHandling", caseHandling)),
				Clients = ExistingWorkspaceRecord("//Fixture/Main")
			};
			string root = reuses ? WorkspaceRoot : WorkspaceRoot + "-different";
			await using P4WorkspaceProvider provider = Provider(connection);
			P4WorkspaceValidation result = await provider.ValidateWorkspaceAsync("ssl:chosen:1666", "user",
				"Workspace", root, "//Fixture/Main", CancellationToken.None);
			Assert.True(result.IsValid);
			Assert.Equal(reuses, result.Workspace != null);
			Assert.DoesNotContain(connection.Commands, entry => entry.Command == "opened");
		}

		[Fact]
		public async Task An_unavailable_opened_file_check_does_not_allow_a_stream_change()
		{
			FakeConnection connection = new FakeConnection { Clients = ExistingWorkspaceRecord("//Fixture/Main"), OpenedUnavailable = true };
			await using P4WorkspaceProvider provider = Provider(connection);
			P4WorkspaceValidation result = await provider.ValidateWorkspaceAsync("ssl:chosen:1666", "user",
				"workspace", WorkspaceRoot, "//Fixture/Release", CancellationToken.None);
			Assert.False(result.IsValid);
			Assert.Contains("Could not verify", result.Message);
		}

		[Theory]
		[InlineData("someone-else", "HOST")]
		[InlineData("user", "OTHER-HOST")]
		public async Task A_typed_name_cannot_silently_repurpose_another_user_or_machines_workspace(string owner, string host)
		{
			FakeConnection connection = new FakeConnection { MatchingClients = ExistingWorkspaceRecord("//Fixture/Main", owner, host) };
			await using P4WorkspaceProvider provider = Provider(connection);
			P4WorkspaceValidation result = await provider.ValidateWorkspaceAsync("ssl:chosen:1666", "user",
				"workspace", WorkspaceRoot, "//Fixture/Release", CancellationToken.None);
			Assert.False(result.IsValid);
			Assert.Contains("another user or machine", result.Message);
			Assert.DoesNotContain(connection.Commands, entry => entry.Command == "opened");
		}

		[Theory]
		[InlineData(null, "edge", false, true)]
		[InlineData("", "edge", false, true)]
		[InlineData("edge", "edge", false, true)]
		[InlineData("other-edge", "edge", false, false)]
		[InlineData("other-edge", "edge", true, false)]
		[InlineData("edge", null, false, false)]
		public async Task Reuse_requires_the_workspaces_assigned_server_before_checking_opened_files(
			string? workspaceServer, string? connectedServer, bool exactNameLookup, bool allowed)
		{
			byte[] workspace = ExistingWorkspaceRecord("//Fixture/Main", serverId: workspaceServer);
			FakeConnection connection = new FakeConnection
			{
				Info = connectedServer == null ? Record(("userName", "user"), ("clientHost", "HOST"))
					: Record(("userName", "user"), ("clientHost", "HOST"), ("ServerID", connectedServer)),
				Clients = exactNameLookup ? Array.Empty<byte>() : workspace,
				MatchingClients = exactNameLookup ? workspace : Array.Empty<byte>()
			};
			await using P4WorkspaceProvider provider = Provider(connection);
			P4WorkspaceValidation result = await provider.ValidateWorkspaceAsync("ssl:chosen:1666", "user",
				"workspace", WorkspaceRoot, "//Fixture/Release", CancellationToken.None);
			Assert.Equal(allowed, result.IsValid);
			Assert.Equal(allowed, connection.Commands.Any(entry => entry.Command == "opened"));
			if (!allowed)
			{
				Assert.Contains("different Perforce server", result.Message);
				Assert.Null(result.Workspace);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Shutdown_waits_for_native_connection_creation_and_disposal(bool execution)
		{
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<IPerforceConnection> connectionReady = new TaskCompletionSource<IPerforceConnection>(TaskCreationOptions.RunContinuationsAsynchronously);
			FakeConnection connection = new FakeConnection();
			P4WorkspaceProvider provider = new P4WorkspaceProvider(NullLogger<P4WorkspaceProvider>.Instance, (_, _) =>
			{
				entered.TrySetResult();
				return connectionReady.Task;
			});
			Exception? testFailure = null;
			try
			{
				Task<P4WorkspaceValidation> checking = execution
					? provider.ValidateWorkspaceForExecutionAsync(null, null, "workspace", WorkspaceRoot, null, CancellationToken.None)
					: provider.ValidateWorkspaceAsync(null, null, "workspace", WorkspaceRoot, null, CancellationToken.None);
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Task stopping = provider.StopAsync();
				Assert.False(stopping.IsCompleted);
				Assert.False(checking.IsCompleted);
				await Assert.ThrowsAsync<ObjectDisposedException>(() => provider.GetWorkspacesAsync(null, null, CancellationToken.None));
				connectionReady.TrySetResult(connection);
				await stopping.WaitAsync(TimeSpan.FromSeconds(5));
				await connection.Disposed.Task.WaitAsync(TimeSpan.FromSeconds(5));
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => checking);
				Assert.Empty(connection.Commands);
			}
			catch (Exception exception)
			{
				testFailure = exception;
				throw;
			}
			finally
			{
				connectionReady.TrySetResult(connection);
				try
				{
					await provider.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5));
				}
				catch (Exception cleanupFailure) when (testFailure != null)
				{
					throw new AggregateException("The test and its provider cleanup both failed.", testFailure, cleanupFailure);
				}
			}
		}

		[Fact]
		public async Task Accepted_validation_cancellation_waits_for_the_late_connection()
		{
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<IPerforceConnection> connectionReady = new TaskCompletionSource<IPerforceConnection>(TaskCreationOptions.RunContinuationsAsynchronously);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			FakeConnection connection = new FakeConnection();
			P4WorkspaceProvider provider = new P4WorkspaceProvider(NullLogger<P4WorkspaceProvider>.Instance, (_, _) =>
			{
				entered.TrySetResult();
				return connectionReady.Task;
			});
			Exception? testFailure = null;
			try
			{
				Task<P4WorkspaceValidation> checking = provider.ValidateWorkspaceForExecutionAsync(null, null, "workspace", WorkspaceRoot, null, cancellation.Token);
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				cancellation.Cancel();
				Assert.False(checking.IsCompleted);
				connectionReady.TrySetResult(connection);
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => checking.WaitAsync(TimeSpan.FromSeconds(5)));
				await connection.Disposed.Task.WaitAsync(TimeSpan.FromSeconds(5));
			}
			catch (Exception exception)
			{
				testFailure = exception;
				throw;
			}
			finally
			{
				connectionReady.TrySetResult(connection);
				try
				{
					await provider.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5));
				}
				catch (Exception cleanupFailure) when (testFailure != null)
				{
					throw new AggregateException("The test and its provider cleanup both failed.", testFailure, cleanupFailure);
				}
			}
		}

		static byte[] ExistingWorkspaceRecord(string? stream, string owner = "user", string host = "HOST", string? serverId = null)
		{
			List<(string, string)> fields = new List<(string, string)>
			{
				("client", "workspace"), ("Owner", owner), ("Host", host), ("Root", WorkspaceRoot), ("Update", "0"), ("Access", "0"),
				("Options", "noallwrite noclobber nocompress unlocked nomodtime normdir"), ("SubmitOptions", "submitunchanged"), ("LineEnd", "local")
			};
			if (stream != null)
			{
				fields.Add(("Stream", stream));
			}
			if (serverId != null)
			{
				fields.Add(("ServerID", serverId));
			}
			return Record(fields.ToArray());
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
			public byte[]? MatchingClients { get; set; }
			public byte[] Opened { get; set; } = Array.Empty<byte>();
			public bool OpenedUnavailable { get; set; }
			public List<(string Command, IReadOnlyList<string> Arguments)> Commands { get; } = new List<(string, IReadOnlyList<string>)>();
			public (string? Port, string? User) RequestedConnection { get; set; }
			public TaskCompletionSource Disposed { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public IPerforceOutput Command(string command, IReadOnlyList<string> arguments, IReadOnlyList<string>? fileArguments, byte[]? inputData, string? promptResponse, bool interceptIo)
			{
				Commands.Add((command, arguments.ToArray()));
				byte[] response = command switch
				{
					"info" => Info,
					"clients" => arguments.Contains("-E") ? MatchingClients ?? Clients : Clients,
					"opened" => OpenedUnavailable ? throw new InvalidOperationException("Fixture opened query unavailable.") : Opened,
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

