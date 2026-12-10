// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace EpicGames.Build.Tests.Exceptions;

[TestClass]
public class CompilationResultExceptionTests
{
	[TestMethod]
	public void LogException_WithContext_AppendsContextToEvent()
	{
		IOException inner = new("inner");
		ExceptionUtils.AddContext(inner, "inner context");
		CompilationResultException ex = new(CompilationResult.OtherCompilationError, inner, "{File} failed", "a.txt");
		CaptureLogger logger = new();

		ex.LogException(logger);

		Assert.AreEqual("a.txt failed\ninner context", logger.Events[0].Message);
	}
}
