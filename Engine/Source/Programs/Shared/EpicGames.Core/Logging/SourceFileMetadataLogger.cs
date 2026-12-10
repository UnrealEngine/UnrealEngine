// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text;
using System.Text.Json;
using Microsoft.Extensions.Logging;

namespace EpicGames.Core
{
	/// <summary>
	/// Base class for loggers which add source control metadata to the source file and asset annotations of a log event
	/// </summary>
	public abstract class SourceFileMetadataLogger : ILogger
	{
		readonly ILogger _inner;

		/// <summary>
		/// Accessor for the inner logger
		/// </summary>
		public ILogger Inner => _inner;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="inner">Logger to write the annotated events to</param>
		protected SourceFileMetadataLogger(ILogger inner)
		{
			_inner = inner;
		}

		/// <summary>
		/// Appends the metadata for a file to the JSON object of its annotation
		/// </summary>
		/// <param name="file">Path to the file, with the directory separators of the current platform</param>
		/// <param name="annotations">Receives the JSON properties to add. Each property is preceded by a comma.</param>
		protected abstract void AppendAnnotations(string file, StringBuilder annotations);

		/// <summary>
		/// Appends the "relativePath" property for a file, if it is under the given base directory
		/// </summary>
		/// <param name="baseDir">Base directory of the workspace</param>
		/// <param name="file">Path to the file, absolute or relative to the base directory</param>
		/// <param name="annotations">Receives the JSON property</param>
		/// <param name="relativePath">On success, the path of the file relative to the base directory, with forward slashes</param>
		/// <returns>True if the file is under the base directory</returns>
		protected static bool TryAppendRelativePath(DirectoryReference baseDir, string file, StringBuilder annotations, out string relativePath)
		{
			FileReference location = FileReference.Combine(baseDir, file);
			if (!location.IsUnderDirectory(baseDir))
			{
				relativePath = String.Empty;
				return false;
			}

			relativePath = location.MakeRelativeTo(baseDir).Replace('\\', '/');
			annotations.Append($",\"relativePath\":\"{JsonEncodedText.Encode(relativePath)}\"");
			return true;
		}

		/// <inheritdoc/>
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			JsonLogEvent logEvent = JsonLogEvent.FromLoggerState(logLevel, eventId, state, exception, formatter);
			try
			{
				logEvent = new JsonLogEvent(logLevel, eventId, logEvent.LineIndex, logEvent.LineCount, Annotate(logEvent.Data));
			}
			catch (Exception ex)
			{
				_inner.LogWarning(KnownLogEvents.Systemic_LogEventMatcher, ex, "Unable to annotate source files with source control metadata: {Message}", ex.Message);
			}
			_inner.Log(logLevel, eventId, logEvent, null, JsonLogEvent.Format);
		}

		/// <inheritdoc/>
		public bool IsEnabled(LogLevel logLevel) => _inner.IsEnabled(logLevel);

		/// <inheritdoc/>
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => _inner.BeginScope(state);

		static bool ReadFirstLogProperty(ref Utf8JsonReader reader)
		{
			// Enter the main object
			if (!reader.Read() || reader.TokenType != JsonTokenType.StartObject)
			{
				return false;
			}

			// Find the 'properties' property
			for (; ; )
			{
				if (!reader.Read() || reader.TokenType != JsonTokenType.PropertyName)
				{
					return false;
				}
				if (reader.ValueTextEquals(LogEventPropertyName.Properties))
				{
					break;
				}
				reader.Skip();
			}

			// Enter the properties object
			if (!reader.Read() || reader.TokenType != JsonTokenType.StartObject)
			{
				return false;
			}

			// Find the first structured property object
			return ReadNextLogProperty(ref reader);
		}

		static bool ReadNextLogProperty(ref Utf8JsonReader reader)
		{
			for (; ; )
			{
				// Move to the next property name
				if (!reader.Read() || reader.TokenType != JsonTokenType.PropertyName)
				{
					return false;
				}

				// Move to the next property value
				if (!reader.Read())
				{
					return false;
				}

				// If it's an object, enter it
				if (reader.TokenType == JsonTokenType.StartObject)
				{
					return true;
				}

				// Otherwise skip this value
				reader.Skip();
			}
		}

		static readonly Utf8String s_sourceFileType = LogValueType.SourceFile;
		static readonly Utf8String s_assetType = LogValueType.Asset;

		static readonly Utf8String s_file = new("file");

		ReadOnlyMemory<byte> Annotate(ReadOnlyMemory<byte> data)
		{
			ReadOnlyMemory<byte> output = data;
			int shift = 0;

			Utf8JsonReader reader = new(data.Span);
			for (bool valid = ReadFirstLogProperty(ref reader); valid; valid = ReadNextLogProperty(ref reader))
			{
				ReadOnlySpan<byte> type = [];
				ReadOnlySpan<byte> text = [];
				string? file = null;

				// Get the $type and $text properties
				while (reader.Read() && reader.TokenType == JsonTokenType.PropertyName)
				{
					if (type.Length == 0 && reader.ValueTextEquals(LogEventPropertyName.Type))
					{
						if (reader.Read() && reader.TokenType == JsonTokenType.String)
						{
							type = reader.GetUtf8String();
							continue;
						}
					}
					if (text.Length == 0 && reader.ValueTextEquals(LogEventPropertyName.Text))
					{
						if (reader.Read() && reader.TokenType == JsonTokenType.String)
						{
							text = reader.GetUtf8String();
							continue;
						}
					}
					if (file == null && reader.ValueTextEquals(s_file))
					{
						if (reader.Read() && reader.TokenType == JsonTokenType.String)
						{
							file = reader.GetString();
							continue;
						}
					}
					reader.Skip();
				}

				// If we're at the end of the object, append any additional data
				byte[]? annotationBytes = GetAnnotations(type, text, file);
				if (annotationBytes != null)
				{
					int position = (int)reader.TokenStartIndex + shift;

					byte[] newOutput = new byte[output.Length + annotationBytes.Length];
					output.Span.Slice(0, position).CopyTo(newOutput);
					annotationBytes.CopyTo(newOutput.AsSpan(position));
					output.Span.Slice(position).CopyTo(newOutput.AsSpan(position + annotationBytes.Length));

					output = newOutput;
					shift += annotationBytes.Length;
				}
			}

			return output;
		}

		byte[]? GetAnnotations(ReadOnlySpan<byte> type, ReadOnlySpan<byte> text, string? file)
		{
			if (type.SequenceEqual(s_sourceFileType) || type.SequenceEqual(s_assetType))
			{
				StringBuilder annotations = new();

				file ??= Encoding.UTF8.GetString(text);

				file = file.Replace(@"\\", Path.DirectorySeparatorChar.ToString(), StringComparison.Ordinal);
				file = file.Replace('\\', Path.DirectorySeparatorChar);

				AppendAnnotations(file, annotations);

				return Encoding.UTF8.GetBytes(annotations.ToString());
			}
			return null;
		}
	}
}
