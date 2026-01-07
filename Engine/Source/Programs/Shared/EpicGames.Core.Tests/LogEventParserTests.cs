// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests;

[TestClass]
public class LogEventParserTests
{
	[TestMethod]
	public void TestAllMatchersAreTried()
	{
		LoggerCapture capture = new();
		TestMatcher highest = new(LogEventPriority.Highest, LogLevel.Critical);
		TestMatcher lowest = new(LogEventPriority.Lowest, LogLevel.Debug);

		const string LineToLog = "hello";

		using (LogEventParser parser = new(capture))
		{
			parser.AddMatchers([highest, lowest]);
			parser.WriteLine(LineToLog);
		}

		Assert.AreEqual(1, highest.MatchCalls);
		Assert.AreEqual(1, lowest.MatchCalls);
	}

	[TestMethod]
	public void TestHighestPriorityMatcherWins()
	{
		LoggerCapture capture = new();
		TestMatcher highest = new(LogEventPriority.Highest, LogLevel.Critical);
		TestMatcher lowest = new(LogEventPriority.Lowest, LogLevel.Debug);

		const string LineToLog = "hello";

		using (LogEventParser parser = new(capture))
		{
			parser.AddMatchers([highest, lowest]);
			parser.WriteLine(LineToLog);
		}

		Assert.AreEqual(1, capture.Events.Count);
		Assert.AreEqual(LineToLog, capture.Events[0].Message);
		Assert.AreEqual(highest.Level, capture.Events[0].Level);
	}

	[TestMethod]
	public void TestTogglingMatchers()
	{
		LoggerCapture capture = new();
		TestMatcher highest = new(LogEventPriority.Highest, LogLevel.Critical);
		TestMatcher lowest = new(LogEventPriority.Lowest, LogLevel.Debug);

		const string LineToLog = "hello";

		using LogEventParser parser = new(capture);
		parser.AddMatchers([highest, lowest]);

		parser.WriteLine(LineToLog);

		Assert.AreEqual(1, highest.MatchCalls);
		Assert.AreEqual(1, lowest.MatchCalls);

		parser.WriteLine("<-- logeventparser suspend highest -->");
		parser.WriteLine(LineToLog);

		// Highest should not have gotten another call.
		Assert.AreEqual(1, highest.MatchCalls);
		Assert.AreEqual(2, lowest.MatchCalls);

		Assert.AreEqual(2, capture.Events.Count);

		Assert.AreEqual(LineToLog, capture.Events[^1].Message);
		// Lowest should have matched the event.
		Assert.AreEqual(lowest.Level, capture.Events[^1].Level);

		parser.WriteLine("<-- logeventparser resume highest -->");
		parser.WriteLine(LineToLog);

		// Highest should have gotten another call after being restored.
		Assert.AreEqual(2, highest.MatchCalls);
		Assert.AreEqual(3, lowest.MatchCalls);

		Assert.AreEqual(3, capture.Events.Count);

		Assert.AreEqual(LineToLog, capture.Events[^1].Message);
		// Highest should have matched the event.
		Assert.AreEqual(highest.Level, capture.Events[^1].Level);
	}

	[TestMethod]
	public void TestTogglingAllMatchers()
	{
		LoggerCapture capture = new();
		TestMatcher highest = new(LogEventPriority.Highest, LogLevel.Critical);
		TestMatcher lowest = new(LogEventPriority.Lowest, LogLevel.Debug);

		const string LineToLog = "hello";

		using LogEventParser parser = new(capture);
		parser.AddMatchers([highest, lowest]);

		parser.WriteLine("<-- logeventparser suspend highest -->");
		parser.WriteLine("<-- logeventparser suspend lowest -->");
		parser.WriteLine(LineToLog);

		// Neither should have been called.
		Assert.AreEqual(0, highest.MatchCalls);
		Assert.AreEqual(0, lowest.MatchCalls);

		// We should still have one event.
		Assert.AreEqual(1, capture.Events.Count);
		// The event should have a zero ID.
		Assert.AreEqual(new EventId(0), capture.Events[0].Id);
	}

	private const string LogLineProperty = "LogLine";

	private class LoggerCapture : ILogger
	{
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null!;

		public bool IsEnabled(LogLevel logLevel) => true;

		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			LogEvent logEvent = LogEvent.Read(JsonLogEvent.FromLoggerState(logLevel, eventId, state, exception, formatter).Data.Span);
			KeyValuePair<string, object?>[] items = [new KeyValuePair<string, object?>(LogLineProperty, _logLineIndex)];
			logEvent.Properties = (logEvent.Properties == null) ? items : Enumerable.Concat(logEvent.Properties, items);
			Events.Add(logEvent);

			_logLineIndex++;
		}

		public List<LogEvent> Events { get; } = [];

		private int _logLineIndex;
	}

	private class TestMatcher(LogEventPriority priority, LogLevel level) : ILogEventMatcher
	{
		public LogEventMatch? Match(ILogCursor cursor)
		{
			++MatchCalls;

			string? line = cursor.CurrentLine;
			Assert.IsNotNull(line);

			LogEventBuilder builder = new(cursor);
			return builder.ToMatch(LogEventPriority.Highest, Level, new EventId(999));
		}

		public LogEventPriority Priority { get; } = priority;
		public LogLevel Level { get; } = level;
		public int MatchCalls { get; private set; } = 0;

		public string GetMatcherName() => Priority.ToString();
	}
}
