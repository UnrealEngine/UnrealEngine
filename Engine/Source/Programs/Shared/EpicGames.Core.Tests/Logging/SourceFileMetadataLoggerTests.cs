// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Text.Json;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests.Logging
{
	[TestClass]
	public class SourceFileMetadataLoggerTests
	{
		sealed class RelativePathLogger(ILogger inner, DirectoryReference baseDir) : SourceFileMetadataLogger(inner)
		{
			protected override void AppendAnnotations(string file, StringBuilder annotations)
				=> TryAppendRelativePath(baseDir, file, annotations, out _);
		}

		sealed class CaptureLogger : ILogger
		{
			public List<JsonLogEvent> Events { get; } = [];

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
				=> Events.Add(JsonLogEvent.FromLoggerState(logLevel, eventId, state, exception, formatter));

			public bool IsEnabled(LogLevel logLevel) => true;

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		}

		static JsonElement LogSourceFile(string file)
		{
			DirectoryReference baseDir = new(Path.Join(Path.GetTempPath(), "SourceFileMetadataLoggerTests"));

			CaptureLogger capture = new();
			RelativePathLogger logger = new(capture, baseDir);
			logger.LogWarning("{File}: warning", new LogValue(LogValueType.SourceFile, file));

			Assert.AreEqual(1, capture.Events.Count);
			using JsonDocument document = JsonDocument.Parse(capture.Events[0].Data);
			return document.RootElement.GetProperty("properties").GetProperty("File").Clone();
		}

		[TestMethod]
		public void AddsRelativePathToSourceFileUnderBaseDir()
		{
			string file = Path.Join(Path.GetTempPath(), "SourceFileMetadataLoggerTests", "Engine", "Source", "Foo.cpp");

			JsonElement property = LogSourceFile(file);

			Assert.AreEqual("Engine/Source/Foo.cpp", property.GetProperty("relativePath").GetString());
			Assert.AreEqual(file, property.GetProperty("$text").GetString());
		}

		[TestMethod]
		public void LeavesSourceFileOutsideBaseDirUnchanged()
		{
			string file = Path.Join(Path.GetTempPath(), "SomewhereElse", "Foo.cpp");

			JsonElement property = LogSourceFile(file);

			Assert.IsFalse(property.TryGetProperty("relativePath", out _));
		}
	}
}
