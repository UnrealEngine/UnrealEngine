// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using Serilog.Events;
using Serilog.Formatting;
using Serilog.Formatting.Json;
using Serilog.Parsing;

namespace HordeServer.Utilities
{
	/// <summary>
	/// Writes each log event as one flat JSON object per line, keyed by OpenTelemetry log record field names
	/// (<c>SeverityText</c>, <c>SeverityNumber</c>, <c>TraceId</c>, <c>SpanId</c>, <c>Body</c>) and semantic convention attribute
	/// names (<c>message_template.text</c>, <c>exception.*</c>), so a log shipper or OpenTelemetry collector can map lines to
	/// log records without parsing the message. Properties are written at the top level. A property whose name matches one of
	/// these reserved keys (for example a <c>{SpanId}</c> in a message template) is written as <c>property.&lt;name&gt;</c>.
	/// Lines longer than the limit are shortened by cutting the largest values, marked with <c>...[truncated]</c>.
	/// </summary>
	sealed class OpenTelemetryJsonFormatter : ITextFormatter
	{
		/// <summary>
		/// Default maximum line length in UTF-8 bytes, including the newline. Container runtimes split longer lines.
		/// </summary>
		public const int DefaultMaxLineBytes = 16 * 1024;

		/// <summary>
		/// Suffix added to values that were cut to fit the line limit
		/// </summary>
		public const string TruncatedMarker = "...[truncated]";

		/// <summary>
		/// Prefix for properties whose name matches a reserved key
		/// </summary>
		public const string PropertyPrefix = "property.";

		static readonly HashSet<string> s_reservedKeys = new HashSet<string>(StringComparer.Ordinal) { "SeverityText", "SeverityNumber", "TraceId", "SpanId", "Body", "message_template.text", "exception.type", "exception.message", "exception.stacktrace" };
		static readonly JsonValueFormatter s_valueFormatter = new JsonValueFormatter(typeTagName: null);

		readonly int _maxLineBytes;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="maxLineBytes">Maximum length of a line in UTF-8 bytes, including the newline</param>
		public OpenTelemetryJsonFormatter(int maxLineBytes = DefaultMaxLineBytes) => _maxLineBytes = maxLineBytes;

		/// <inheritdoc/>
		public void Format(LogEvent logEvent, TextWriter output)
		{
			HashSet<string> templateNames = logEvent.MessageTemplate.Tokens.OfType<PropertyToken>().Select(x => x.PropertyName).ToHashSet(StringComparer.Ordinal);

			// Verbose..Fatal map to the OpenTelemetry severity numbers TRACE (1), DEBUG (5), INFO (9), WARN (13), ERROR (17) and FATAL (21)
			List<Field> fields = [new Field("SeverityText", logEvent.Level.ToString(), null), new Field("SeverityNumber", null, ((int)logEvent.Level * 4 + 1).ToString(CultureInfo.InvariantCulture))];
			if (logEvent.TraceId != null && logEvent.SpanId != null)
			{
				fields.Add(new Field("TraceId", logEvent.TraceId.Value.ToHexString(), null));
				fields.Add(new Field("SpanId", logEvent.SpanId.Value.ToHexString(), null));
			}
			fields.Add(new Field("Body", RenderBody(logEvent), null));
			if (templateNames.Count > 0)
			{
				fields.Add(new Field("message_template.text", logEvent.MessageTemplate.Text, null));
			}
			if (logEvent.Exception != null)
			{
				fields.Add(new Field("exception.type", logEvent.Exception.GetType().FullName ?? logEvent.Exception.GetType().Name, null));
				fields.Add(new Field("exception.message", logEvent.Exception.Message, null));
				fields.Add(new Field("exception.stacktrace", logEvent.Exception.ToString(), null));
			}
			foreach ((string name, LogEventPropertyValue value) in logEvent.Properties)
			{
				bool inTemplate = templateNames.Contains(name);
				if (name is "Scope" or "ExceptionDetail" || name.StartsWith("dd.", StringComparison.Ordinal) || (!inTemplate && name is "TraceId" or "SpanId" or "ParentId"))
				{
					continue; // Duplicates of other fields, or of the trace context
				}
				if (name == "EventId" && !inTemplate)
				{
					// Event ids from Microsoft.Extensions.Logging are structures with Id and Name; keep a non-zero Id as an integer
					if (value is StructureValue structure && structure.Properties.FirstOrDefault(x => x.Name == "Id")?.Value is ScalarValue { Value: int id } && id != 0)
					{
						fields.Add(new Field(name, null, id.ToString(CultureInfo.InvariantCulture)));
					}
					continue;
				}

				string key = s_reservedKeys.Contains(name) ? PropertyPrefix + name : name;
				if (value is ScalarValue { Value: string text })
				{
					fields.Add(new Field(key, text, null));
				}
				else
				{
					using StringWriter writer = new StringWriter(CultureInfo.InvariantCulture);
					s_valueFormatter.Format(value, writer);
					fields.Add(new Field(key, null, writer.ToString()));
				}
			}

			Truncate(fields);

			output.Write('{');
			output.Write(String.Join(",", fields.Select(x => x.Fragment)));
			output.Write("}\n");
		}

		/// <summary>
		/// Renders the message with string property values written literally (without quotes), using the invariant culture
		/// </summary>
		static string RenderBody(LogEvent logEvent)
		{
			using StringWriter writer = new StringWriter(CultureInfo.InvariantCulture);
			foreach (MessageTemplateToken token in logEvent.MessageTemplate.Tokens)
			{
				if (token is PropertyToken { Format: null, Alignment: null } propertyToken && logEvent.Properties.TryGetValue(propertyToken.PropertyName, out LogEventPropertyValue? value) && value is ScalarValue { Value: string text })
				{
					writer.Write(text);
				}
				else
				{
					token.Render(logEvent.Properties, writer, CultureInfo.InvariantCulture);
				}
			}
			return writer.ToString();
		}

		/// <summary>
		/// Cuts the largest values until the line fits: finds the largest size that every value can keep, and cuts the values
		/// above it to that size. Structured values that have to be cut become strings.
		/// </summary>
		void Truncate(List<Field> fields)
		{
			while (fields.Count > 0 && fields.Sum(x => x.Bytes) + fields.Count + 2 > _maxLineBytes) // Commas, braces and newline
			{
				int budget = _maxLineBytes - fields.Count - 2;
				int size = 0;
				for (int max = fields.Max(x => x.Bytes); size < max;)
				{
					int mid = (size + max + 1) / 2;
					(size, max) = fields.Sum(x => Math.Min(x.Bytes, mid)) <= budget ? (mid, max) : (size, mid - 1);
				}

				bool cut = false;
				foreach (Field field in fields.Where(x => x.Bytes > size))
				{
					// Keep the same share of chars as of bytes; if that is not enough, the next pass cuts again
					string text = field.Text ?? field.Json!;
					int keep = Math.Min((int)((long)text.Length * size / field.Bytes), text.Length - 1) - TruncatedMarker.Length;
					if (keep < 0)
					{
						continue;
					}
					if (keep > 0 && Char.IsHighSurrogate(text[keep - 1]))
					{
						keep--;
					}
					field.Set(text.Substring(0, keep) + TruncatedMarker, null);
					cut = true;
				}
				if (!cut)
				{
					fields.Remove(fields.MaxBy(x => x.Bytes)!);
				}
			}
		}

		/// <summary>
		/// A key with either a string value (<see cref="Text"/>) or a value already formatted as JSON (<see cref="Json"/>)
		/// </summary>
		sealed class Field
		{
			public string Key { get; }
			public string? Text { get; private set; }
			public string? Json { get; private set; }
			public string Fragment { get; private set; } = "";
			public int Bytes { get; private set; }

			public Field(string key, string? text, string? json)
			{
				Key = key;
				Set(text, json);
			}

			public void Set(string? text, string? json)
			{
				(Text, Json) = (text, json);
				using StringWriter writer = new StringWriter(CultureInfo.InvariantCulture);
				JsonValueFormatter.WriteQuotedJsonString(Key, writer);
				writer.Write(':');
				if (text != null)
				{
					JsonValueFormatter.WriteQuotedJsonString(text, writer);
				}
				else
				{
					writer.Write(json);
				}
				Fragment = writer.ToString();
				Bytes = Encoding.UTF8.GetByteCount(Fragment);
			}
		}
	}
}
