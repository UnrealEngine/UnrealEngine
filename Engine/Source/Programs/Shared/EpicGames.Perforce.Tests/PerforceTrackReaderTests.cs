// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using static EpicGames.Perforce.Tests.PerforceTestRecords;

namespace EpicGames.Perforce.Tests;

/// <summary>
/// Tests for how track records travel through the response readers, and for the opt-in plumbing. These build the same
/// marshalled byte stream that 'p4 -G' produces, so they need no server.
/// </summary>
[TestClass]
public class PerforceTrackReaderTests
{
	const string TrackBlock = "--- lapse .045s\n--- usage 27+2us 0+32io 0+0net 15032k 0pf \n--- rpc msgs/size in+out 2+4/0mb+0mb himarks 64835/64836 snd/rcv .000s/.002s\n";

	static byte[] Join(params byte[][] records)
	{
		List<byte> all = [];
		foreach (byte[] record in records)
		{
			all.AddRange(record);
		}
		return [.. all];
	}

	static byte[] TextRecord(string text) => Record("code", "text", "data", text);

	static byte[] InfoRecord(string text) => Record("code", "info", "data", text);

	/// <summary>
	/// Adds the sink interface to <see cref="TestPerforceOutput"/>, like the real connections do.
	/// </summary>
	class TrackingTestOutput : TestPerforceOutput, IPerforceTrackSink
	{
		readonly IPerforceTrackSink? _sink;

		public TrackingTestOutput(byte[] data, IPerforceTrackSink? sink)
			: base(data)
		{
			_sink = sink;
		}

		public bool IsTracking => _sink != null;
		public void AddTrackText(string text) => _sink?.AddTrackText(text);
		public void CompleteTrack() => _sink?.CompleteTrack();
	}

	static byte[] SampleStream() => Join(TextRecord("Trigger example-trigger .014s"), InfoRecord("a result"), TextRecord(TrackBlock));

	[TestMethod]
	public async Task TrackRecordsGoToTheHandlerNotTheResponsesAsync()
	{
		List<PerforceTrack> received = [];
		await using TrackingTestOutput output = new(SampleStream(), new PerforceTrackCollector(received.Add, "changes"));

		List<PerforceResponse> responses = await output.ReadResponsesAsync(null, CancellationToken.None);

		Assert.AreEqual(1, responses.Count, "only the real result is returned to callers");
		Assert.AreEqual("a result", responses[0].Info?.Data);

		Assert.AreEqual(1, received.Count, "handler is called once, when the response ends");
		Assert.AreEqual("changes", received[0].Command, "the connection says which command the data belongs to");
		Assert.AreEqual(1, received[0].Triggers.Count);
		Assert.AreEqual("example-trigger", received[0].Triggers[0].Name);
		Assert.AreEqual(TimeSpan.FromSeconds(0.045), received[0].Lapse);
		Assert.AreEqual(4, received[0].Rpc?.MessagesOut);
	}

	[TestMethod]
	public async Task StreamingReaderBehavesTheSameAsync()
	{
		List<PerforceTrack> received = [];
		await using TrackingTestOutput output = new(SampleStream(), new PerforceTrackCollector(received.Add));

		List<PerforceResponse> responses = [];
		await foreach (PerforceResponse response in output.ReadStreamingResponsesAsync(null, CancellationToken.None))
		{
			responses.Add(response);
		}

		Assert.AreEqual(1, responses.Count);
		Assert.AreEqual(1, received.Count);
		Assert.AreEqual(TimeSpan.FromSeconds(0.045), received[0].Lapse);
	}

	[TestMethod]
	public async Task UntypedRecordReaderBehavesTheSameAsync()
	{
		List<PerforceTrack> received = [];
		await using TrackingTestOutput output = new(SampleStream(), new PerforceTrackCollector(received.Add));

		int records = 0;
		await output.ReadRecordsAsync(_ => records++, CancellationToken.None);

		Assert.AreEqual(1, records, "the track records are not passed to the record callback");
		Assert.AreEqual(1, received.Count);
		Assert.AreEqual(1, received[0].Triggers.Count);
	}

	[TestMethod]
	public async Task TextRecordIsStillAnErrorWhenTrackingWasNotRequestedAsync()
	{
		// An output that knows nothing about tracking: behaviour is exactly what it was before this feature
		await using TestPerforceOutput plain = new(SampleStream());
		await Assert.ThrowsExactlyAsync<PerforceException>(async () => await plain.ReadResponsesAsync(null, CancellationToken.None));

		// An output that supports tracking but was not asked to track
		await using TrackingTestOutput inactive = new(SampleStream(), null);
		await Assert.ThrowsExactlyAsync<PerforceException>(async () => await inactive.ReadResponsesAsync(null, CancellationToken.None));
	}

	[TestMethod]
	public async Task StreamingReaderStillRejectsTextRecordsWhenTrackingWasNotRequestedAsync()
	{
		await using TrackingTestOutput inactive = new(SampleStream(), null);
		await Assert.ThrowsExactlyAsync<PerforceException>(async () =>
		{
			await foreach (PerforceResponse response in inactive.ReadStreamingResponsesAsync(null, CancellationToken.None))
			{
				Assert.IsNotNull(response);
			}
		});
	}

	[TestMethod]
	public async Task UntypedRecordReaderStillPassesTextRecordsOnWhenTrackingWasNotRequestedAsync()
	{
		await using TrackingTestOutput inactive = new(SampleStream(), null);

		int records = 0;
		await inactive.ReadRecordsAsync(_ => records++, CancellationToken.None);

		Assert.AreEqual(3, records, "the two text records and the result all reach the callback, as before tracking existed");
	}

	[TestMethod]
	public async Task ATextRecordWithoutDataIsConsumedByEveryReaderAsync()
	{
		byte[] data = Join(InfoRecord("a result"), Record("code", "text"));

		// The typed readers must not fail on it, and none of the readers may pass it on to the caller
		List<PerforceTrack> received = [];
		await using TrackingTestOutput typed = new(data, new PerforceTrackCollector(received.Add));
		List<PerforceResponse> responses = await typed.ReadResponsesAsync(null, CancellationToken.None);
		Assert.AreEqual(1, responses.Count);

		await using TrackingTestOutput untyped = new(data, new PerforceTrackCollector(received.Add));
		int records = 0;
		await untyped.ReadRecordsAsync(_ => records++, CancellationToken.None);
		Assert.AreEqual(1, records);

		Assert.AreEqual(0, received.Count, "an empty text record is nothing to measure");
	}

	[TestMethod]
	public async Task NoMeasurementIsReportedWhenTheResponseCannotBeParsedAsync()
	{
		List<PerforceTrack> received = [];
		byte[] data = [.. SampleStream(), (byte)'{']; // The start of a record that never completes
		await using TrackingTestOutput output = new(data, new PerforceTrackCollector(received.Add));

		await Assert.ThrowsExactlyAsync<PerforceException>(async () => await output.ReadResponsesAsync(null, CancellationToken.None));

		Assert.AreEqual(0, received.Count, "a command that failed to parse must not report a measurement");
	}

	[TestMethod]
	public async Task ResponseWithoutTrackTextDoesNotCallTheHandlerAsync()
	{
		List<PerforceTrack> received = [];
		await using TrackingTestOutput output = new(InfoRecord("only a result"), new PerforceTrackCollector(received.Add));

		List<PerforceResponse> responses = await output.ReadResponsesAsync(null, CancellationToken.None);

		Assert.AreEqual(1, responses.Count);
		Assert.AreEqual(0, received.Count, "an older server that sends no track output produces no call, not an empty measurement");
	}

	[TestMethod]
	public async Task AThrowingHandlerDoesNotFailTheCommandAsync()
	{
		int calls = 0;
		void CountAndThrow(PerforceTrack track)
		{
			calls++;
			throw new InvalidOperationException("boom");
		}

		await using TrackingTestOutput output = new(SampleStream(), new PerforceTrackCollector(CountAndThrow));

		List<PerforceResponse> responses = await output.ReadResponsesAsync(null, CancellationToken.None);

		Assert.AreEqual(1, responses.Count);
		Assert.AreEqual(1, calls, "the handler did run, and its exception was swallowed");
	}

	[TestMethod]
	public void TrackingIsOffByDefault()
	{
		PerforceSettings settings = new("localhost:1666", "someone");
		Assert.IsNull(settings.TrackHandler);

		// Copies and merges keep whatever was set, including nothing
		Assert.IsNull(((IPerforceTrackSettings)new PerforceSettings(settings)).TrackHandler);
		Assert.IsNull(((IPerforceTrackSettings)settings.MergeWith(newClientName: "client")).TrackHandler);

		Action<PerforceTrack> handler = _ => { };
		settings.TrackHandler = handler;
		Assert.AreSame(handler, ((IPerforceTrackSettings)new PerforceSettings(settings)).TrackHandler);
		Assert.AreSame(handler, ((IPerforceTrackSettings)settings.MergeWith(newClientName: "client")).TrackHandler);

		// A connection made from settings without a handler has none
		using PerforceConnection connection = new(new PerforceSettings("localhost:1666", "someone"), Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance);
		Assert.IsNull(connection.TrackHandler);
	}

	[TestMethod]
	public void GetGlobalArgumentsAddsMinusZtrackOnlyWhenRequested()
	{
		using PerforceConnection connection = new("localhost:1666", "someone", Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance);
		MethodInfo? getGlobalArguments = typeof(PerforceConnection).GetMethod("GetGlobalArguments", BindingFlags.NonPublic | BindingFlags.Instance);
		Assert.IsNotNull(getGlobalArguments, "GetGlobalArguments was renamed or its signature changed; update this test");

		List<string> normal = (List<string>)getGlobalArguments.Invoke(connection, [false])!;
		CollectionAssert.DoesNotContain(normal, "-Ztrack");

		List<string> tracked = (List<string>)getGlobalArguments.Invoke(connection, [true])!;
		CollectionAssert.Contains(tracked, "-Ztrack");
	}
}
