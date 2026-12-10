// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests;

[TestClass]
public class ExceptionUtilsTests
{
	[TestMethod]
	public void FormatException_WrappedException_IncludesInnerContext()
	{
		Exception ex = CreateWrappedException();

		string message = ExceptionUtils.FormatException(ex);

		StringAssert.EndsWith(message, "\ninner context\nouter context", StringComparison.Ordinal);
	}

	[TestMethod]
	public void FormatException_FaultedTaskWait_IncludesInnerExceptionsContext()
	{
		Action throwWrappedException = () => throw CreateWrappedException();
		AggregateException ex = Assert.ThrowsExactly<AggregateException>(() => Task.Run(throwWrappedException).Wait());
		ExceptionUtils.AddContext(ex, "aggregate context");

		string message = ExceptionUtils.FormatException(ex);

		StringAssert.EndsWith(message, "\n  inner context\n  outer context\naggregate context", StringComparison.Ordinal);
	}

	[TestMethod]
	public void FormatExceptionDetails_WrappedException_PutsEachEntryOnItsOwnLine()
	{
		Exception ex = CreateWrappedException();

		string[] lines = ExceptionUtils.FormatExceptionDetails(ex).Split('\n');

		Assert.AreEqual("IOException: inner", lines[0]);
		int innerContextIdx = Array.IndexOf(lines, "inner context");
		Assert.IsGreaterThan(0, innerContextIdx);
		Assert.AreEqual("   data: Key = Value", lines[innerContextIdx + 1]);
		Assert.AreEqual("Wrapped by InvalidOperationException: outer", lines[innerContextIdx + 2]);
		Assert.AreEqual("outer context", lines[^1]);
		Assert.DoesNotContain(ExceptionUtilsContextKey, String.Join('\n', lines), StringComparison.Ordinal);
	}

	[TestMethod]
	public void FormatExceptionDetails_UnthrownException_NoBlankLines()
	{
		Exception ex = new InvalidOperationException("outer", new IOException("inner"));

		Assert.AreEqual("IOException: inner\nWrapped by InvalidOperationException: outer", ExceptionUtils.FormatExceptionDetails(ex));
	}

	private const string ExceptionUtilsContextKey = "EpicGames.Context";

	private static Exception CreateWrappedException()
	{
		try
		{
			try
			{
				IOException inner = new("inner");
				inner.Data["Key"] = "Value";
				ExceptionUtils.AddContext(inner, "inner context");
				throw inner;
			}
			catch (IOException inner)
			{
				InvalidOperationException outer = new("outer", inner);
				ExceptionUtils.AddContext(outer, "outer context");
				throw outer;
			}
		}
		catch (InvalidOperationException ex)
		{
			return ex;
		}
	}
}
