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
	public void TestTogglingOneMatcherOnce()
	{
		LoggerCapture capture = new();
		TestMatcher highest = new(LogEventPriority.Highest, LogLevel.Critical);
		TestMatcher lowest = new(LogEventPriority.Lowest, LogLevel.Debug);

		using LogEventParser parser = new(capture);
		parser.AddMatchers([highest, lowest]);

		parser.WriteLine(LineToLog);

		Assert.AreEqual(1, highest.MatchCalls);
		Assert.AreEqual(1, lowest.MatchCalls);

		parser.WriteLine("<-- logeventparser suspend highest -->");
		parser.WriteLine(LineToLog);

		CollectionAssert.AreEquivalent<ILogEventMatcher>(parser.EnabledMatchers, [lowest], ReferenceEqualityComparer.Instance);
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
	public void TestTogglingAllMatchersIndividuallyOnce()
	{
		LoggerCapture capture = new();
		TestMatcher highest = new(LogEventPriority.Highest, LogLevel.Critical);
		TestMatcher lowest = new(LogEventPriority.Lowest, LogLevel.Debug);

		using LogEventParser parser = new(capture);
		parser.AddMatchers([highest, lowest]);

		parser.WriteLine("<-- logeventparser suspend highest -->");
		parser.WriteLine("<-- logeventparser suspend lowest -->");
		parser.WriteLine(LineToLog);

		Assert.AreEqual(0, parser.EnabledMatchers.Count());
		// Neither should have been called.
		Assert.AreEqual(0, highest.MatchCalls);
		Assert.AreEqual(0, lowest.MatchCalls);

		// We should still have one event.
		Assert.AreEqual(1, capture.Events.Count);
		// The event should have a zero ID.
		Assert.AreEqual(new EventId(0), capture.Events[0].Id);
	}

	[TestMethod]
	public void TestTogglingAllWildcardAndReenablingOneMatcher()
	{
		LoggerCapture capture = new();
		TestMatcher highest = new(LogEventPriority.Highest, LogLevel.Critical);
		TestMatcher lowest = new(LogEventPriority.Lowest, LogLevel.Debug);

		using LogEventParser parser = new(capture);
		parser.AddMatchers([highest, lowest]);

		parser.WriteLine("<-- logeventparser suspend * -->");
		parser.WriteLine(LineToLog);

		// Neither should have been called.
		Assert.AreEqual(0, highest.MatchCalls);
		Assert.AreEqual(0, lowest.MatchCalls);

		// We should still have one event.
		Assert.AreEqual(1, capture.Events.Count);
		// The event should have a zero ID.
		Assert.AreEqual(new EventId(0), capture.Events[0].Id);

		parser.WriteLine("<-- logeventparser resume lowest -->");
		parser.WriteLine(LineToLog);

		// Lowest should have been called.
		Assert.AreEqual(0, highest.MatchCalls);
		Assert.AreEqual(1, lowest.MatchCalls);

		Assert.AreEqual(LineToLog, capture.Events[^1].Message);
		// Lowest should have matched the event.
		Assert.AreEqual(lowest.Level, capture.Events[^1].Level);
	}

	[TestMethod]
	public void TestPoppingUndoesToggles()
	{
		LoggerCapture capture = new();
		TestMatcher highest = new(LogEventPriority.Highest, LogLevel.Critical);
		TestMatcher lowest = new(LogEventPriority.Lowest, LogLevel.Debug);

		using LogEventParser parser = new(capture);
		parser.AddMatchers([highest, lowest]);

		parser.WriteLine("<-- logeventparser suspend * -->");
		parser.WriteLine("<-- logeventparser resume lowest -->");
		parser.WriteLine("<-- logeventparser pop -->");
		parser.WriteLine(LineToLog);

		// Neither should have been called after we popped the resume.
		Assert.AreEqual(0, highest.MatchCalls);
		Assert.AreEqual(0, lowest.MatchCalls);

		parser.WriteLine("<-- logeventparser pop -->");
		parser.WriteLine(LineToLog);

		// Both should have been called after the pop.
		Assert.AreEqual(1, highest.MatchCalls);
		Assert.AreEqual(1, lowest.MatchCalls);
	}

	[TestMethod]
	public void TestLayersStackCorrectly()
	{
		LoggerCapture capture = new();
		TestMatcher highest = new(LogEventPriority.Highest, LogLevel.Critical);
		TestMatcher lowest = new(LogEventPriority.Lowest, LogLevel.Debug);

		using LogEventParser parser = new(capture);
		parser.AddMatchers([highest, lowest]);

		parser.WriteLine("<-- logeventparser suspend * -->");
		parser.WriteLine("<-- logeventparser suspend * -->");
		parser.WriteLine("<-- logeventparser resume lowest -->");
		parser.WriteLine(LineToLog);

		// Neither should have been called after we only resumed once but suspended twice.
		Assert.AreEqual(0, highest.MatchCalls);
		Assert.AreEqual(0, lowest.MatchCalls);

		parser.WriteLine("<-- logeventparser pop -->");
		parser.WriteLine("<-- logeventparser pop -->");
		parser.WriteLine(LineToLog);

		// Neither should have been called as we should still have a wildcard disable as the top layer.
		Assert.AreEqual(0, highest.MatchCalls);
		Assert.AreEqual(0, lowest.MatchCalls);

		parser.WriteLine("<-- logeventparser pop -->");
		parser.WriteLine(LineToLog);

		// Now we've popped the disable, the matchers should be enabled again.
		Assert.AreEqual(1, highest.MatchCalls);
		Assert.AreEqual(1, lowest.MatchCalls);
	}

	[TestMethod]
	public void TestAllowsEnablingBeforeDisabling()
	{
		LoggerCapture capture = new();
		TestMatcher highest = new(LogEventPriority.Highest, LogLevel.Critical);
		TestMatcher lowest = new(LogEventPriority.Lowest, LogLevel.Debug);

		using LogEventParser parser = new(capture);
		parser.AddMatchers([highest, lowest]);

		parser.WriteLine("<-- logeventparser resume lowest -->");
		parser.WriteLine("<-- logeventparser suspend * -->");
		parser.WriteLine(LineToLog);

		// Lowest should be enabled because it was explicitly enabled as many times as the wildcard was disabled.
		Assert.AreEqual(0, highest.MatchCalls);
		Assert.AreEqual(1, lowest.MatchCalls);

		parser.WriteLine("<-- logeventparser pop -->");
		parser.WriteLine(LineToLog);

		// Both should now be enabled.
		Assert.AreEqual(1, highest.MatchCalls);
		Assert.AreEqual(2, lowest.MatchCalls);
	}

	[TestMethod]
	public void TestMismatchedLayerNamesWarns()
	{
		LoggerCapture capture = new();
		TestMatcher highest = new(LogEventPriority.Highest, LogLevel.Critical);
		TestMatcher lowest = new(LogEventPriority.Lowest, LogLevel.Debug);

		using LogEventParser parser = new(capture);
		parser.AddMatchers([highest, lowest]);

		parser.WriteLine("<-- logeventparser layer=thing1 suspend * -->");
		parser.WriteLine("<-- logeventparser layer=thing2 suspend * -->");
		parser.WriteLine("<-- logeventparser layer=thing1 pop -->");

		// Neither should have been called.
		Assert.AreEqual(0, highest.MatchCalls);
		Assert.AreEqual(0, lowest.MatchCalls);

		// We should have one event, the warning issued.
		Assert.AreEqual(1, capture.Events.Count);
		Assert.AreEqual("[LogEventParser] Given layer 'thing1' is not the same as last pushed layer 'thing2', please check your logic.", capture.Events[^1].Message);
		Assert.AreEqual(LogLevel.Warning, capture.Events[^1].Level);

		parser.WriteLine("<-- logeventparser pop -->");

		// An anonymous pop of a non-anonymous layer is fine and should not warn again.
		Assert.AreEqual(1, capture.Events.Count);

		parser.WriteLine(LineToLog);

		// The pop that warned should still have gone through, so matchers should be enabled again.
		Assert.AreEqual(1, highest.MatchCalls);
		Assert.AreEqual(1, lowest.MatchCalls);
	}

	[TestMethod]
	public void TestHangingLines()
	{
		LoggerCapture capture = new();
		TestHangingLinesMatcher highest = new(LogEventPriority.Highest, LogLevel.Critical);
		TestMatcher lowest = new(LogEventPriority.Lowest, LogLevel.Debug, 3);

		using LogEventParser parser = new(capture);
		parser.AddMatchers([highest, lowest]);

		parser.WriteLine(LineToLog);
		Assert.AreEqual(1, highest.MatchCalls);
		Assert.AreEqual(1, lowest.MatchCalls);
		// 0 because of lowest 3 line count requirement
		Assert.AreEqual(0, capture.Events.Count);
		
		parser.WriteLine("\t" + LineToLog);
		Assert.AreEqual(2, highest.MatchCalls);
		Assert.AreEqual(2, lowest.MatchCalls);
		// 0 because of lowest 3 line count requirement
		Assert.AreEqual(0, capture.Events.Count);

		parser.WriteLine("\t" + LineToLog);
		Assert.AreEqual(3, highest.MatchCalls);
		Assert.AreEqual(3, lowest.MatchCalls);
		// 3 because lowest 3 line count requirement is met
		Assert.AreEqual(3, capture.Events.Count);
		
		parser.WriteLine("\t" + LineToLog);
		Assert.AreEqual(4, highest.MatchCalls);
		// 3 because highest it incomplete hanging
		Assert.AreEqual(3, lowest.MatchCalls);
		// 4 because of highest was incomplete hanging
		Assert.AreEqual(4, capture.Events.Count);
		
		parser.WriteLine(LineToLog);
		// 6 because highest gets called again once complete
		Assert.AreEqual(6, highest.MatchCalls);
		Assert.AreEqual(4, lowest.MatchCalls);
		// 4 because of lowest 3 line count requirement
		Assert.AreEqual(4, capture.Events.Count);
		
		parser.WriteLine(LineToLog);
		Assert.AreEqual(7, highest.MatchCalls);
		Assert.AreEqual(5, lowest.MatchCalls);
		// 4 because of lowest 3 line count requirement
		Assert.AreEqual(4, capture.Events.Count);
		
		parser.WriteLine(LineToLog);
		Assert.AreEqual(9, highest.MatchCalls);
		Assert.AreEqual(7, lowest.MatchCalls);
		// 5 because lowest 3 line count requirement is met and is not hanging
		Assert.AreEqual(5, capture.Events.Count);

		parser.Flush();
		Assert.AreEqual(11, highest.MatchCalls);
		Assert.AreEqual(9, lowest.MatchCalls);
		// 5 because flushed
		Assert.AreEqual(7, capture.Events.Count);
	}

	private const string LogLineProperty = "LogLine";
	private const string LineToLog = "hello";

	private class LoggerCapture : ILogger
	{
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null!;

		public bool IsEnabled(LogLevel logLevel) => true;

		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			LogEvent logEvent = LogEvent.Read(JsonLogEvent.FromLoggerState(logLevel, eventId, state, exception, formatter).Data.Span);
			if (logEvent.Message.StartsWith("[LogEventParser]", StringComparison.Ordinal) && logLevel == LogLevel.Trace)
			{
				return;
			}

			KeyValuePair<string, object?>[] items = [new KeyValuePair<string, object?>(LogLineProperty, _logLineIndex)];
			logEvent.Properties = (logEvent.Properties == null) ? items : Enumerable.Concat(logEvent.Properties, items);
			Events.Add(logEvent);

			_logLineIndex++;
		}

		public List<LogEvent> Events { get; } = [];

		private int _logLineIndex;
	}

	private class TestMatcher(LogEventPriority priority, LogLevel level, int requiredLineCount = 1) : ILogEventMatcher
	{
		public LogEventMatch? Match(ILogCursor cursor)
		{
			++MatchCalls;

			string? line = cursor.CurrentLine;
			Assert.IsNotNull(line);
			for (int index = 1; index < requiredLineCount; ++index)
			{
				line = cursor[index];
			}

			LogEventBuilder builder = new(cursor);
			return builder.ToMatch(Priority, Level, new EventId(999));
		}

		public LogEventPriority Priority { get; } = priority;
		public LogLevel Level { get; } = level;
		public int MatchCalls { get; private set; } = 0;

		public string GetMatcherName() => Priority.ToString();
	}
	
	private class TestHangingLinesMatcher(LogEventPriority priority, LogLevel level, int requiredLineCount = 1) : ILogEventMatcher
	{
		public LogEventMatch? Match(ILogCursor cursor)
		{
			++MatchCalls;

			string? line = cursor.CurrentLine;
			Assert.IsNotNull(line);
			for (int index = 1; index < requiredLineCount; ++index)
			{
				line = cursor[index];
			}

			LogEventBuilder builder = new(cursor);
			return builder.ToMatchWithHangingLines(Priority, Level, new EventId(999));
		}

		public LogEventPriority Priority { get; } = priority;
		public LogLevel Level { get; } = level;
		public int MatchCalls { get; private set; } = 0;

		public string GetMatcherName() => Priority.ToString();
	}
}
