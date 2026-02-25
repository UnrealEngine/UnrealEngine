// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using HordeServer.Utilities;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Serilog.Events;
using Serilog.Formatting.Json;
using Serilog.Parsing;

namespace HordeServer.Tests.Utilities
{
	[TestClass]
	public class SizeLimitedJsonFormatterTests
	{
		readonly JsonFormatter _inner = new JsonFormatter(renderMessage: true);
		readonly SizeLimitedJsonFormatter _truncating = new SizeLimitedJsonFormatter(new JsonFormatter(renderMessage: true), maxBytes: 100);

		static LogEvent CreateLogEvent(string messageTemplate, Exception? exception = null, LogEventLevel level = LogEventLevel.Information)
		{
			MessageTemplateParser parser = new MessageTemplateParser();
			return new LogEvent(DateTimeOffset.UtcNow, level, exception, parser.Parse(messageTemplate), Array.Empty<LogEventProperty>());
		}

		static string Format(Serilog.Formatting.ITextFormatter formatter, LogEvent logEvent)
		{
			using StringWriter writer = new StringWriter();
			formatter.Format(logEvent, writer);
			return writer.ToString();
		}

		[TestMethod]
		public void SmallEventPassesThroughUnchanged()
		{
			LogEvent logEvent = CreateLogEvent("Hello world");
			SizeLimitedJsonFormatter formatter = new SizeLimitedJsonFormatter(_inner, maxBytes: 256 * 1024);

			Assert.AreEqual(Format(_inner, logEvent), Format(formatter, logEvent));
		}

		[TestMethod]
		public void OversizedEventIsTruncated()
		{
			LogEvent logEvent = CreateLogEvent("This message template is long enough to exceed the tiny 100-byte limit we set for testing purposes");
			string result = Format(_truncating, logEvent);

			Assert.IsTrue(result.Contains("\"_truncated\":true", StringComparison.Ordinal), "Should contain _truncated marker");
			Assert.IsTrue(result.Contains("\"Level\":\"Information\"", StringComparison.Ordinal), "Should contain level");
			Assert.IsTrue(result.Contains("\"MessageTemplate\":", StringComparison.Ordinal), "Should contain message template");
			Assert.IsFalse(result.Contains("\"RenderedMessage\"", StringComparison.Ordinal), "Should not contain full rendered output");
			Assert.IsFalse(result.Contains("ExceptionType", StringComparison.Ordinal), "Should not contain exception fields when no exception");
			Assert.IsFalse(result.Contains("ExceptionMessage", StringComparison.Ordinal), "Should not contain exception fields when no exception");
		}

		[TestMethod]
		public void TruncatedEventWithExceptionIncludesExceptionInfo()
		{
			InvalidOperationException exception = new InvalidOperationException("Something went wrong");
			LogEvent logEvent = CreateLogEvent("Operation failed", exception, LogEventLevel.Error);
			string result = Format(_truncating, logEvent);

			Assert.IsTrue(result.Contains("\"_truncated\":true", StringComparison.Ordinal), "Should contain _truncated marker");
			Assert.IsTrue(result.Contains("\"ExceptionType\":\"System.InvalidOperationException\"", StringComparison.Ordinal), "Should contain exception type");
			Assert.IsTrue(result.Contains("\"ExceptionMessage\":\"Something went wrong\"", StringComparison.Ordinal), "Should contain exception message");
		}

		[TestMethod]
		public void TruncatedEventIsValidJson()
		{
			Exception exception = new Exception("Bad \"things\"\nhappened");
			LogEvent logEvent = CreateLogEvent("Template with \"quotes\" and\nnewlines", exception, LogEventLevel.Error);
			string result = Format(_truncating, logEvent).TrimEnd();

			// Verify it parses as valid JSON
			System.Text.Json.JsonDocument.Parse(result);

			// Verify special characters were escaped
			Assert.IsFalse(result.Contains("\n\"", StringComparison.Ordinal), "Newlines in values should be escaped");
			Assert.IsTrue(result.Contains("\\n", StringComparison.Ordinal), "Should contain escaped newlines");
			Assert.IsTrue(result.Contains("\\\"quotes\\\"", StringComparison.Ordinal), "Should contain escaped quotes");
		}
	}
}
