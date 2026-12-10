// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using HordeServer.Utilities;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Serilog.Events;
using Serilog.Parsing;

namespace HordeServer.Tests.Utilities
{
	[TestClass]
	public class OpenTelemetryJsonFormatterTests
	{
		static string Format(LogEvent logEvent)
		{
			using StringWriter writer = new StringWriter();
			new OpenTelemetryJsonFormatter().Format(logEvent, writer);
			return writer.ToString();
		}

		static LogEventProperty Property(string name, object? value) => new LogEventProperty(name, new ScalarValue(value));

		[TestMethod]
		public void WritesFlatOpenTelemetryRecord()
		{
			ActivityTraceId traceId = ActivityTraceId.CreateRandom();
			ActivitySpanId spanId = ActivitySpanId.CreateRandom();
			InvalidOperationException exception;
			try
			{
				throw new InvalidOperationException("Something went wrong");
			}
			catch (InvalidOperationException ex)
			{
				exception = ex;
			}

			LogEventProperty[] properties =
			[
				Property("SpanId", "6aeec7fd9d2c94a72b5741e9"),
				Property("JobId", "6aeec7fd9d2c94a72b5741ea"),
				Property("Count", 3),
				Property("Ratio", 1.5),
				Property("SourceContext", "HordeServer.Jobs.JobService"),
				Property("ParentId", "0000000000000000"),
				Property("dd.trace_id", "123"),
				Property("ExceptionDetail", "copy"),
				new LogEventProperty("Scope", new SequenceValue([new ScalarValue("Agent: foo")])),
				new LogEventProperty("EventId", new StructureValue([Property("Id", 7), Property("Name", "Name")])),
				new LogEventProperty("Pools", new SequenceValue([new ScalarValue("a"), new ScalarValue("b")])),
			];
			MessageTemplate template = new MessageTemplateParser().Parse("Added failure for span {SpanId} in job {JobId} ({Count} items, {Ratio})");
			LogEvent logEvent = new LogEvent(DateTimeOffset.UtcNow, LogEventLevel.Warning, exception, template, properties, traceId, spanId);

			string line = Format(logEvent);
			Assert.IsTrue(line.EndsWith('\n'));
			Assert.AreEqual(line.Length - 1, line.IndexOf('\n', StringComparison.Ordinal));

			using JsonDocument document = JsonDocument.Parse(line);
			JsonElement root = document.RootElement;
			Assert.AreEqual("Warning", root.GetProperty("SeverityText").GetString());
			Assert.AreEqual(13, root.GetProperty("SeverityNumber").GetInt32());
			Assert.AreEqual(traceId.ToHexString(), root.GetProperty("TraceId").GetString());
			Assert.AreEqual(spanId.ToHexString(), root.GetProperty("SpanId").GetString());
			Assert.AreEqual("Added failure for span 6aeec7fd9d2c94a72b5741e9 in job 6aeec7fd9d2c94a72b5741ea (3 items, 1.5)", root.GetProperty("Body").GetString());
			Assert.AreEqual(template.Text, root.GetProperty("message_template.text").GetString());
			Assert.AreEqual("System.InvalidOperationException", root.GetProperty("exception.type").GetString());
			Assert.AreEqual("Something went wrong", root.GetProperty("exception.message").GetString());
			Assert.AreEqual(exception.ToString(), root.GetProperty("exception.stacktrace").GetString());
			Assert.AreEqual("6aeec7fd9d2c94a72b5741e9", root.GetProperty("property.SpanId").GetString());
			Assert.AreEqual("HordeServer.Jobs.JobService", root.GetProperty("SourceContext").GetString());
			Assert.AreEqual(3, root.GetProperty("Count").GetInt32());
			Assert.AreEqual(7, root.GetProperty("EventId").GetInt32());
			Assert.AreEqual("[\"a\",\"b\"]", root.GetProperty("Pools").GetRawText());

			string[] keys = root.EnumerateObject().Select(x => x.Name).ToArray();
			CollectionAssert.AreEquivalent(new[] { "SeverityText", "SeverityNumber", "TraceId", "SpanId", "Body", "message_template.text", "exception.type", "exception.message", "exception.stacktrace", "property.SpanId", "JobId", "Count", "Ratio", "SourceContext", "EventId", "Pools" }, keys);
		}

		[TestMethod]
		public void RendersBodyLikeSerilogWithLiteralStrings()
		{
			CultureInfo culture = CultureInfo.CurrentCulture;
			try
			{
				CultureInfo.CurrentCulture = new CultureInfo("de-DE");
				MessageTemplate template = new MessageTemplateParser().Parse("{Name} took {Elapsed:0.00}s, {Padded,4}|{Quoted:l}");
				LogEvent logEvent = new LogEvent(DateTimeOffset.UtcNow, LogEventLevel.Information, null, template, [Property("Name", "a \"b\""), Property("Elapsed", 1.5), Property("Padded", "x"), Property("Quoted", "q")]);

				using JsonDocument document = JsonDocument.Parse(Format(logEvent));
				Assert.AreEqual("a \"b\" took 1.50s,  \"x\"|q", document.RootElement.GetProperty("Body").GetString());
			}
			finally
			{
				CultureInfo.CurrentCulture = culture;
			}
		}

		[TestMethod]
		public void CutsOversizedEventToLineLimit()
		{
			// Surrogate pairs everywhere, so any cut point would split one if the formatter did not take care
			string emoji = String.Concat(Enumerable.Repeat("\U0001F600", 10000));
			MessageTemplate template = new MessageTemplateParser().Parse("Plain message without properties");
			LogEvent noTrace = new LogEvent(DateTimeOffset.UtcNow, LogEventLevel.Error, new InvalidOperationException(emoji), template, [Property("Big", emoji), Property("SourceContext", "Test")]);

			string line = Format(noTrace);
			int bytes = new UTF8Encoding(false, true).GetByteCount(line);
			Assert.IsTrue(bytes <= OpenTelemetryJsonFormatter.DefaultMaxLineBytes);
			Assert.IsTrue(bytes > OpenTelemetryJsonFormatter.DefaultMaxLineBytes - 1024);
			Assert.AreEqual(line.Length - 1, line.IndexOf('\n', StringComparison.Ordinal));

			using JsonDocument document = JsonDocument.Parse(line);
			JsonElement root = document.RootElement;
			Assert.AreEqual(17, root.GetProperty("SeverityNumber").GetInt32());
			Assert.AreEqual("Plain message without properties", root.GetProperty("Body").GetString());
			Assert.AreEqual("Test", root.GetProperty("SourceContext").GetString());
			Assert.IsFalse(root.TryGetProperty("TraceId", out _));
			Assert.IsFalse(root.TryGetProperty("message_template.text", out _));
			foreach (string key in new[] { "exception.message", "exception.stacktrace", "Big" })
			{
				string value = root.GetProperty(key).GetString()!;
				Assert.IsTrue(value.EndsWith(OpenTelemetryJsonFormatter.TruncatedMarker, StringComparison.Ordinal));
				Assert.IsFalse(Char.IsHighSurrogate(value[^(OpenTelemetryJsonFormatter.TruncatedMarker.Length + 1)]));
			}
		}
	}
}
