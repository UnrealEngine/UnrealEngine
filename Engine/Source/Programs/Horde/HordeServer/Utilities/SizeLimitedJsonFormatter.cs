// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using System.Text.Encodings.Web;
using System.Text.Json;
using Serilog.Events;
using Serilog.Formatting;

namespace HordeServer.Utilities
{
	/// <summary>
	/// Wraps an <see cref="ITextFormatter"/> and enforces a maximum byte size on the formatted output.
	/// If the inner formatter produces output exceeding the limit, a truncated replacement is emitted
	/// containing the timestamp, level, message template, exception type/message, and a _truncated marker.
	/// </summary>
	sealed class SizeLimitedJsonFormatter : ITextFormatter
	{
		static readonly JsonSerializerOptions s_jsonOptions = new JsonSerializerOptions { Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping };

		readonly ITextFormatter _inner;
		readonly int _maxBytes;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="inner">The inner formatter to delegate to</param>
		/// <param name="maxBytes">Maximum byte size before truncation (default 256 KB)</param>
		public SizeLimitedJsonFormatter(ITextFormatter inner, int maxBytes = 256 * 1024)
		{
			_inner = inner;
			_maxBytes = maxBytes;
		}

		/// <inheritdoc/>
		public void Format(LogEvent logEvent, TextWriter output)
		{
			using StringWriter buffer = new StringWriter();
			_inner.Format(logEvent, buffer);

			string formatted = buffer.ToString();

			int byteCount = System.Text.Encoding.UTF8.GetByteCount(formatted);
			if (byteCount <= _maxBytes)
			{
				output.Write(formatted);
				return;
			}

			// Emit a truncated replacement that is still valid JSON for Datadog
			string timestamp = logEvent.Timestamp.UtcDateTime.ToString("O");
			string level = logEvent.Level.ToString();
			string messageTemplate = EscapeJson(logEvent.MessageTemplate.Text);
			string exceptionType = logEvent.Exception?.GetType().FullName ?? "";
			string exceptionMessage = EscapeJson(logEvent.Exception?.Message ?? "");

			output.Write($"{{\"Timestamp\":\"{timestamp}\",\"Level\":\"{level}\",\"MessageTemplate\":\"{messageTemplate}\"");
			if (logEvent.Exception != null)
			{
				output.Write($",\"ExceptionType\":\"{EscapeJson(exceptionType)}\",\"ExceptionMessage\":\"{exceptionMessage}\"");
			}
			output.Write($",\"_truncated\":true,\"_originalBytes\":{byteCount}}}\n");
		}

		static string EscapeJson(string value)
		{
			return JsonSerializer.Serialize(value, s_jsonOptions)[1..^1];
		}
	}
}
