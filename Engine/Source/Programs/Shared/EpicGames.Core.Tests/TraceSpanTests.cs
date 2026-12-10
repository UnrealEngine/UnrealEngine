// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests;

[TestClass]
public class TraceSpanTests
{
	public TestContext TestContext { get; set; }

	[TestCleanup]
	public void RemoveTempDir()
	{
		if (Directory.Exists(_tempDir.FullName))
		{
			Directory.Delete(_tempDir.FullName, true);
		}
	}

	[TestMethod]
	public void JsonTraceSink_SpansCreatedOnManyThreads_WritesEverySpan()
	{
		JsonTraceSink sink = new(_tempDir);

		Parallel.For(0, SpanCount, index => CreateSpan(sink, index));
		sink.Flush();

		string[] names = [.. ReadSpans().Select(span => span.GetProperty("Name").GetString() ?? String.Empty).Order(StringComparer.Ordinal)];
		Assert.IsTrue(names.SequenceEqual(Enumerable.Range(0, SpanCount).Select(GetSpanName).Order(StringComparer.Ordinal)));
	}

	[TestMethod]
	public async Task JsonTraceSink_FlushWhileSpansAreCreated_WritesFinishedSpansAsync()
	{
		JsonTraceSink sink = new(_tempDir);
		using CountdownEvent started = new(WriterCount);
		using CancellationTokenSource stop = new();
		Task[] writers = [.. Enumerable.Range(0, WriterCount).Select(_ => Task.Run(() => CreateSpansUntilStopped(sink, started, stop.Token)))];

		try
		{
			Assert.IsTrue(started.Wait(TimeSpan.FromSeconds(30), TestContext.CancellationToken));
			for (int flush = 0; flush < FlushCount; flush++)
			{
				sink.Flush();
			}
		}
		finally
		{
			await stop.CancelAsync();
			await Task.WhenAll(writers);
		}

		JsonElement[] spans = ReadSpans();
		Assert.IsTrue(spans.Length is > 0 and <= WriterCount * MaxSpansPerWriter);
		Assert.IsTrue(spans.All(span => span.TryGetProperty("FinishTime", out _)));
	}

	// Enough concurrent adds to reliably corrupt an unsynchronized List<T>
	private const int SpanCount = 2_000;
	private const int WriterCount = 4;

	// Enough that the writers are still adding spans while the flushes run
	private const int MaxSpansPerWriter = 2_000;
	private const int FlushCount = 3;

	private readonly DirectoryReference _tempDir = FileUtilsTest.CreateTempDir();

	private static void CreateSpan(JsonTraceSink sink, int index)
	{
		using ITraceSpan span = sink.Create(GetSpanName(index), null, null);
		span.AddMetadata("Index", index.ToString(CultureInfo.InvariantCulture));
	}

	private static void CreateSpansUntilStopped(JsonTraceSink sink, CountdownEvent started, CancellationToken cancellationToken)
	{
		CreateSpan(sink, 0);
		started.Signal();
		for (int index = 1; index < MaxSpansPerWriter && !cancellationToken.IsCancellationRequested; index++)
		{
			CreateSpan(sink, index);
		}
	}

	private static string GetSpanName(int index) => $"Span{index}";

	private JsonElement[] ReadSpans()
	{
		FileReference file = DirectoryReference.EnumerateFiles(_tempDir, "*.json").Single();
		using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(file));
		return [.. document.RootElement.GetProperty("Spans").EnumerateArray().Select(span => span.Clone())];
	}
}
