// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace EpicGames.Build.Tests.Exceptions;

[TestClass]
public class BuildLogEventExceptionTests
{
	[TestMethod]
	public void LogException_WithContext_AppendsContextToEvent()
	{
		IOException inner = new("inner");
		ExceptionUtils.AddContext(inner, "inner context");
		BuildLogEventException ex = new(inner, "{File} failed", "a.txt");
		ExceptionUtils.AddContext(ex, "outer context");
		CaptureLogger logger = new();

		ex.LogException(logger);

		LogEvent logEvent = logger.Events[0];
		Assert.AreEqual(LogLevel.Error, logEvent.Level);
		Assert.AreEqual("a.txt failed\ninner context\nouter context", logEvent.Message);
		Assert.AreEqual("{File} failed\n{ExceptionContext}", logEvent.Format);
		Assert.AreEqual("a.txt", logEvent.GetProperty("File"));
		Assert.AreEqual("inner context\nouter context", logEvent.GetProperty("ExceptionContext"));
		Assert.AreEqual("a.txt failed", ex.Event.Message, "The exception's own event shouldn't change");
	}

	[TestMethod]
	public void LogException_WithoutContext_LogsEventUnchanged()
	{
		BuildLogEventException ex = new(new IOException("inner"), "{File} failed", "a.txt");
		CaptureLogger logger = new();

		ex.LogException(logger);

		Assert.AreSame(ex.Event, logger.Events[0]);
	}
}
