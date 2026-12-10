// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.Metrics;
using System.Text;
using EpicGames.Horde.Streams;
using EpicGames.Perforce;
using HordeServer.VersionControl.Perforce;
using Moq;
using OpenTelemetry.Trace;

namespace HordeServer.Tests.Perforce;

[TestClass]
public sealed class PerforceMetricsTests : IDisposable
{
	readonly Meter _meter = new Meter("PerforceMetricsTests");
	readonly MetricRecorder _recorder;
	readonly List<KeyValuePair<string, int>> _idleConnections = new List<KeyValuePair<string, int>>();
	readonly PerforceMetrics _metrics;

	public PerforceMetricsTests()
	{
		_recorder = new MetricRecorder(_meter);
		_metrics = new PerforceMetrics(_meter, () => _idleConnections);
	}

	public void Dispose()
	{
		_metrics.Dispose();
		_recorder.Dispose();
		_meter.Dispose();
	}

	sealed class ThrowingOutput(Exception exception) : IPerforceOutput
	{
		public ReadOnlyMemory<byte> Data => ReadOnlyMemory<byte>.Empty;
		public Task<bool> ReadAsync(CancellationToken token) => throw exception;
		public void Discard(int numBytes) { }
		public ValueTask DisposeAsync() => default;
	}

	static byte[] CreateErrorRecord(PerforceSeverityCode severity)
		=> MarshalledRecords.Create(("code", "error"), ("data", "Something went wrong"), ("severity", ((int)severity).ToString()), ("generic", "17"));

	async Task RunAndReadAllAsync(string command, byte[] output)
	{
		IPerforceOutput instrumented = _metrics.RunCommand(command, PerforceMetrics.GetServerTag("perforce:1666"), () => PerforceOutput.FromData(output));
		await using (instrumented)
		{
			while (await instrumented.ReadAsync(CancellationToken.None))
			{
				instrumented.Discard(instrumented.Data.Length);
			}
		}
	}

	[TestMethod]
	public async Task DisposingTheOutputAgainDoesNotDisposeTheCommandOutputAgainAsync()
	{
		// Disposing the output of the native client releases its buffers, which must happen once
		Mock<IPerforceOutput> inner = new Mock<IPerforceOutput>();
		inner.Setup(x => x.DisposeAsync()).Returns(ValueTask.CompletedTask);

		IPerforceOutput output = _metrics.RunCommand("describe", PerforceMetrics.GetServerTag("ssl:perforce:1666"), () => inner.Object);
		await output.DisposeAsync();
		await output.DisposeAsync();

		inner.Verify(x => x.DisposeAsync(), Times.Once());
		Assert.AreEqual(1, _recorder.Get("horde.perforce.command.duration").Count);
	}

	[TestMethod]
	public async Task RecordsErrorForFailedErrorRecordAsync()
	{
		byte[] output = [.. MarshalledRecords.Create(("code", "stat"), ("change", "123")), .. CreateErrorRecord(PerforceSeverityCode.Failed)];
		await RunAndReadAllAsync("describe", output);

		Assert.AreEqual("error", _recorder.Get("horde.perforce.command.duration").Single().GetTag("outcome"));

		RecordedMeasurement error = _recorder.Get("horde.perforce.command.errors").Single();
		Assert.AreEqual("describe", error.GetTag("command"));
		Assert.AreEqual("server_error", error.GetTag("error_type"));
	}

	[TestMethod]
	public async Task IgnoresWarningErrorRecordsAsync()
	{
		await RunAndReadAllAsync("fstat", CreateErrorRecord(PerforceSeverityCode.Warning));

		Assert.AreEqual("success", _recorder.Get("horde.perforce.command.duration").Single().GetTag("outcome"));
		Assert.AreEqual(0, _recorder.Get("horde.perforce.command.errors").Count);
	}

	[TestMethod]
	public void DetectsFatalErrorRecords()
	{
		Assert.IsTrue(PerforceMetrics.ContainsFailedErrorRecord(CreateErrorRecord(PerforceSeverityCode.Fatal)));
	}

	[TestMethod]
	public void ErrorRecordInsideAValueIsNotAnError()
	{
		// eg. 'p4 print' of a file whose content happens to contain a marshalled error record
		string embedded = Encoding.Latin1.GetString(CreateErrorRecord(PerforceSeverityCode.Fatal));
		byte[] output = [.. MarshalledRecords.Create(("code", "stat"), ("depotFile", "//Test/Main/file.bin")), .. MarshalledRecords.Create(("code", "binary"), ("data", embedded))];

		Assert.IsFalse(PerforceMetrics.ContainsFailedErrorRecord(output));
	}

	[TestMethod]
	public async Task MalformedOutputNeverFailsTheCommandAsync()
	{
		// A record with a negative string length, which the Perforce record parser would throw on
		byte[] malformed = [(byte)'{', (byte)'s', 0xFB, 0xFF, 0xFF, 0xFF, (byte)'c', (byte)'o', (byte)'d', (byte)'e'];
		await RunAndReadAllAsync("print", malformed);
		Assert.AreEqual("success", _recorder.Get("horde.perforce.command.duration").Single().GetTag("outcome"));
	}

	[TestMethod]
	public void DetectsIntegerSeverity()
	{
		List<byte> record = new List<byte> { (byte)'{' };
		MarshalledRecords.AddString(record, "code");
		MarshalledRecords.AddString(record, "error");
		MarshalledRecords.AddString(record, "severity");
		MarshalledRecords.AddInteger(record, (int)PerforceSeverityCode.Failed);
		record.Add((byte)'0');

		Assert.IsTrue(PerforceMetrics.ContainsFailedErrorRecord(record.ToArray()));
	}

	/// <summary>
	/// Output which delivers its data in chunks, keeping data the caller has not discarded (as the real output does)
	/// </summary>
	sealed class ChunkedOutput(params byte[][] chunks) : IPerforceOutput
	{
		readonly Queue<byte[]> _chunks = new Queue<byte[]>(chunks);
		byte[] _data = [];

		public ReadOnlyMemory<byte> Data => _data;

		/// <summary>
		/// Exception thrown by the read after the last chunk, instead of reporting the end of the output
		/// </summary>
		public Exception? EndException { get; init; }

		public Task<bool> ReadAsync(CancellationToken token)
		{
			if (_chunks.Count == 0)
			{
				return (EndException != null) ? Task.FromException<bool>(EndException) : Task.FromResult(false);
			}
			_data = [.. _data, .. _chunks.Dequeue()];
			return Task.FromResult(true);
		}

		public void Discard(int numBytes) => _data = _data[numBytes..];
		public ValueTask DisposeAsync() => default;
	}

	[TestMethod]
	public async Task DetectsErrorRecordSplitAcrossReadsAsync()
	{
		byte[] stat = MarshalledRecords.Create(("code", "stat"), ("change", "123"));
		byte[] error = CreateErrorRecord(PerforceSeverityCode.Failed);
		int split = error.Length / 2;

		IPerforceOutput output = _metrics.RunCommand("describe", PerforceMetrics.GetServerTag("perforce:1666"), () => new ChunkedOutput([.. stat, .. error[..split]], error[split..]));
		await using (output)
		{
			// Like the real record readers: discard only complete records, keep a partial record for the next read
			Assert.IsTrue(await output.ReadAsync(CancellationToken.None));
			output.Discard(stat.Length);
			Assert.IsTrue(await output.ReadAsync(CancellationToken.None));
			output.Discard(output.Data.Length);
			Assert.IsFalse(await output.ReadAsync(CancellationToken.None));
		}

		Assert.AreEqual("error", _recorder.Get("horde.perforce.command.duration").Single().GetTag("outcome"));
	}

	[TestMethod]
	public async Task ErrorRecordIsNotHiddenByALaterReadExceptionAsync()
	{
		Exception exception = new OperationCanceledException();
		IPerforceOutput output = _metrics.RunCommand("describe", PerforceMetrics.GetServerTag("perforce:1666"), () => new ChunkedOutput(CreateErrorRecord(PerforceSeverityCode.Failed)) { EndException = exception });
		await using (output)
		{
			Assert.IsTrue(await output.ReadAsync(CancellationToken.None));
			output.Discard(output.Data.Length);
			await Assert.ThrowsAsync<Exception>(() => output.ReadAsync(CancellationToken.None));
		}

		Assert.AreEqual("error", _recorder.Get("horde.perforce.command.duration").Single().GetTag("outcome"));
		Assert.AreEqual("server_error", _recorder.Get("horde.perforce.command.errors").Single().GetTag("error_type"));
	}

	[TestMethod]
	[DataRow(false, "failure", 1, DisplayName = "Exception is a failure and counts as an error")]
	[DataRow(true, "cancelled", 0, DisplayName = "Cancellation is not an error")]
	public async Task RecordsOutcomeWhenReadingOutputThrowsAsync(bool cancelled, string expectedOutcome, int expectedErrors)
	{
		Exception exception = cancelled ? new OperationCanceledException() : new PerforceException("Connection lost");
		IPerforceOutput output = _metrics.RunCommand("changes", PerforceMetrics.GetServerTag("perforce:1666"), () => new ThrowingOutput(exception));

		Exception thrown = await Assert.ThrowsAsync<Exception>(() => output.ReadAsync(CancellationToken.None));
		Assert.AreSame(exception, thrown);
		await output.DisposeAsync();

		Assert.AreEqual(expectedOutcome, _recorder.Get("horde.perforce.command.duration").Single().GetTag("outcome"));

		IReadOnlyList<RecordedMeasurement> errors = _recorder.Get("horde.perforce.command.errors");
		Assert.AreEqual(expectedErrors, errors.Count);
		Assert.IsTrue(errors.All(x => x.GetTag("error_type") == "exception"));
	}

	[TestMethod]
	public void RecordsFailureWhenCommandThrows()
	{
		Assert.ThrowsExactly<PerforceException>(() => _metrics.RunCommand("login", PerforceMetrics.GetServerTag("perforce:1666"), () => throw new PerforceException("Unable to connect")));

		RecordedMeasurement measurement = _recorder.Get("horde.perforce.command.duration").Single();
		Assert.AreEqual("login", measurement.GetTag("command"));
		Assert.AreEqual("failure", measurement.GetTag("outcome"));
	}

	/// <summary>
	/// Creates an instrumented connection whose commands all return the given output
	/// </summary>
	IPerforceConnection CreateInstrumentedConnection(Func<IPerforceOutput> createOutput)
	{
		Mock<IPerforceSettings> settings = new Mock<IPerforceSettings>();
		settings.SetupGet(x => x.ServerAndPort).Returns("perforce:1666");

		Mock<IPerforceConnection> inner = new Mock<IPerforceConnection>();
		inner.SetupGet(x => x.Settings).Returns(settings.Object);
		inner.SetupGet(x => x.Tracer).Returns(TracerProvider.Default.GetTracer("test"));
		inner.Setup(x => x.Command(It.IsAny<string>(), It.IsAny<IReadOnlyList<string>>(), It.IsAny<IReadOnlyList<string>?>(), It.IsAny<byte[]?>(), It.IsAny<string?>(), It.IsAny<bool>()))
			.Returns(createOutput);

		return _metrics.Instrument(inner.Object, PerforceMetrics.GetServerTag("perforce:1666"));
	}

	[TestMethod]
	public async Task RecordsErrorForFailedLoginAfterPasswordPromptAsync()
	{
		// The process-based client writes the password prompt as text before the records, and the login reads all of
		// the output before discarding the prompt
		byte[] prompt = Encoding.UTF8.GetBytes("Enter password: \n");
		using IPerforceConnection connection = CreateInstrumentedConnection(() => new ChunkedOutput(prompt, CreateErrorRecord(PerforceSeverityCode.Failed)));

		PerforceResponse<LoginRecord> response = await connection.TryLoginAsync("wrong-password", CancellationToken.None);
		Assert.IsFalse(response.Succeeded);

		RecordedMeasurement measurement = _recorder.Get("horde.perforce.command.duration").Single();
		Assert.AreEqual("login", measurement.GetTag("command"));
		Assert.AreEqual("error", measurement.GetTag("outcome"));
		Assert.AreEqual("server_error", _recorder.Get("horde.perforce.command.errors").Single().GetTag("error_type"));
	}

	[TestMethod]
	[DataRow(false, DisplayName = "Connection error text in one read")]
	[DataRow(true, DisplayName = "Connection error text split across reads")]
	public async Task RecordsFailureWhenProcessClientCannotConnectAsync(bool split)
	{
		// The process-based client writes this text in place of any records, and the record readers throw for it once the read has
		// returned. They throw as soon as the output does not start with a record, so they never read the rest of a split text.
		byte[] text = Encoding.UTF8.GetBytes("Perforce client error:\n\tConnect to server failed; check $P4PORT.\n");
		byte[][] chunks = split ? [text[..10], text[10..]] : [text];
		using IPerforceConnection connection = CreateInstrumentedConnection(() => new ChunkedOutput(chunks));

		await Assert.ThrowsAsync<PerforceException>(() => connection.GetInfoAsync(InfoOptions.None, CancellationToken.None));

		Assert.AreEqual("failure", _recorder.Get("horde.perforce.command.duration").Single().GetTag("outcome"));
		Assert.AreEqual("exception", _recorder.Get("horde.perforce.command.errors").Single().GetTag("error_type"));
	}

	[TestMethod]
	public async Task RecordsFailureWhenOutputEndsWithAnIncompleteRecordAsync()
	{
		// eg. the output was cut short. The record readers throw for the incomplete record once the whole output has been read.
		byte[] record = MarshalledRecords.Create(("code", "stat"), ("userName", "svc.user"));
		using IPerforceConnection connection = CreateInstrumentedConnection(() => new ChunkedOutput(record[..^1]));

		await Assert.ThrowsAsync<PerforceException>(() => connection.GetInfoAsync(InfoOptions.None, CancellationToken.None));

		Assert.AreEqual("failure", _recorder.Get("horde.perforce.command.duration").Single().GetTag("outcome"));
		Assert.AreEqual("exception", _recorder.Get("horde.perforce.command.errors").Single().GetTag("error_type"));
	}

	[TestMethod]
	public async Task OutputNotReadToTheEndIsNotAFailureAsync()
	{
		// eg. a caller streaming the records stops once it has found the one it needs
		byte[] record = MarshalledRecords.Create(("code", "stat"), ("change", "123"));
		IPerforceOutput output = _metrics.RunCommand("changes", PerforceMetrics.GetServerTag("perforce:1666"), () => new ChunkedOutput(record, record));
		await using (output)
		{
			Assert.IsTrue(await output.ReadAsync(CancellationToken.None));
		}

		Assert.AreEqual("success", _recorder.Get("horde.perforce.command.duration").Single().GetTag("outcome"));
	}

	[TestMethod]
	public void TracksConnectionsInUseAndIdle()
	{
		KeyValuePair<string, object?> serverTag = PerforceMetrics.GetServerTag("perforce:1666");
		_metrics.ConnectionCheckedOut(serverTag);
		_metrics.ConnectionCheckedOut(serverTag);
		_metrics.ConnectionReturned(serverTag);

		_idleConnections.Add(KeyValuePair.Create("perforce:1666", 3));
		_recorder.RecordObservableInstruments();

		RecordedMeasurement inUse = _recorder.Get("horde.perforce.connections.in_use").Single();
		Assert.AreEqual(1.0, inUse.Value);
		Assert.AreEqual("perforce:1666", inUse.GetTag("server"));

		RecordedMeasurement idle = _recorder.Get("horde.perforce.connections.idle").Single();
		Assert.AreEqual(3.0, idle.Value);
		Assert.AreEqual("perforce:1666", idle.GetTag("server"));
	}

	[TestMethod]
	public void ReportsZeroIdleConnectionsForKnownServers()
	{
		// All connections to the server are checked out, so the pool has no idle entry for it
		_metrics.ConnectionCheckedOut(PerforceMetrics.GetServerTag("perforce:1666"));
		_recorder.RecordObservableInstruments();

		RecordedMeasurement idle = _recorder.Get("horde.perforce.connections.idle").Single();
		Assert.AreEqual(0.0, idle.Value);
		Assert.AreEqual("perforce:1666", idle.GetTag("server"));
	}

	[TestMethod]
	public void SharesInstrumentsBetweenInstances()
	{
		using PerforceMetrics other = new PerforceMetrics(_meter, () => [KeyValuePair.Create("perforce:1666", 2)]);
		_metrics.ConnectionCheckedOut(PerforceMetrics.GetServerTag("perforce:1666"));
		other.ConnectionCheckedOut(PerforceMetrics.GetServerTag("perforce:1666"));
		_idleConnections.Add(KeyValuePair.Create("perforce:1666", 1));

		DateTime pollTime = new DateTime(2026, 10, 16, 12, 0, 0, DateTimeKind.Utc);
		_metrics.ClusterPolled("Default", pollTime);
		other.ClusterPolled("Default", pollTime.AddMinutes(1.0));

		_recorder.RecordObservableInstruments();

		// One series per server or cluster over both instances, rather than duplicate series from duplicate instruments
		Assert.AreEqual(2.0, _recorder.Get("horde.perforce.connections.in_use").Single().Value);
		Assert.AreEqual(3.0, _recorder.Get("horde.perforce.connections.idle").Single().Value);
		Assert.AreEqual((double)new DateTimeOffset(pollTime.AddMinutes(1.0)).ToUnixTimeSeconds(), _recorder.Get("horde.commits.last_poll_timestamp").Single().Value);
	}

	[TestMethod]
	public void RecordsCommitIngestion()
	{
		StreamId streamId = new StreamId("ue5-main");
		_metrics.CommitIngested("Default", streamId, TimeSpan.FromSeconds(12.0));

		// A change submitted on a server whose clock is ahead of this one's is not recorded with a negative delay
		_metrics.CommitIngested("Default", streamId, TimeSpan.FromSeconds(-3.0));

		IReadOnlyList<RecordedMeasurement> ingested = _recorder.Get("horde.commits.ingested");
		Assert.AreEqual(2, ingested.Count);
		Assert.IsTrue(ingested.All(x => x.GetTag("cluster") == "Default" && x.GetTag("stream") == "ue5-main"));

		IReadOnlyList<RecordedMeasurement> delays = _recorder.Get("horde.commits.ingest.delay");
		Assert.AreEqual(2, delays.Count);
		Assert.AreEqual(12.0, delays[0].Value, 0.0001);
		Assert.AreEqual(0.0, delays[1].Value);
	}

	[TestMethod]
	public void StopsReportingPollTimeOfClustersNoLongerPolled()
	{
		_metrics.ClusterPolled("Default", DateTime.UtcNow);
		_metrics.ClusterPolled("Other", DateTime.UtcNow);
		_metrics.RetainClusters(["other"]);

		_recorder.RecordObservableInstruments();

		// Cluster names are matched case-insensitively, as in the build config
		Assert.AreEqual("Other", _recorder.Get("horde.commits.last_poll_timestamp").Single().GetTag("cluster"));
	}
}
