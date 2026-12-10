// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using System.Reflection;
using System.Text;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests;

[TestClass]
public class ProgramStatusTests
{
	static string Base64(string text) => Convert.ToBase64String(Encoding.UTF8.GetBytes(text));

	static string Format(ProgramStatusState state, string? app = null, string? id = null, string? title = null, int? progress = null, string? message = null)
	{
		Span<char> buffer = stackalloc char[4096];
		StackStringBuilder builder = new(buffer);
		try
		{
			ProgramStatus.FormatReport(ref builder, state, app, id, title, progress, message);
			return builder.ToString();
		}
		finally
		{
			builder.Dispose();
		}
	}

	[TestMethod]
	public void FormatsWorkingWithProgress()
	{
		Assert.AreEqual("\u001b]7501;state=working:app=UnrealBuildTool:progress=42\u001b\\", Format(ProgramStatusState.Working, app: "UnrealBuildTool", progress: 42));
	}

	[TestMethod]
	public void FormatsId()
	{
		Assert.AreEqual("\u001b]7501;state=done:id=ubt/UnrealEditor:app=UnrealBuildTool\u001b\\", Format(ProgramStatusState.Done, app: "UnrealBuildTool", id: "ubt/UnrealEditor"));
	}

	[TestMethod]
	public void OmitsProgressOutsideWorkingAndBlocked()
	{
		Assert.AreEqual("\u001b]7501;state=done\u001b\\", Format(ProgramStatusState.Done, progress: 100));
	}

	[TestMethod]
	public void ClampsProgress()
	{
		Assert.AreEqual("\u001b]7501;state=blocked:progress=100\u001b\\", Format(ProgramStatusState.Blocked, progress: 150));
		Assert.AreEqual("\u001b]7501;state=working:progress=0\u001b\\", Format(ProgramStatusState.Working, progress: -5));
	}

	[TestMethod]
	public void EncodesTitleAndMessage()
	{
		string report = Format(ProgramStatusState.Error, title: "UnrealEditor Win64", message: "Failed (OtherCompilationError)");

		Assert.AreEqual($"\u001b]7501;state=error:title={Base64("UnrealEditor Win64")}:msg={Base64("Failed (OtherCompilationError)")}\u001b\\", report);
	}

	[TestMethod]
	public void ReplacesControlCharacters()
	{
		string report = Format(ProgramStatusState.Working, message: "\tCompiling\r\nshaders\u0085\u001b");

		Assert.AreEqual($"\u001b]7501;state=working:msg={Base64("Compiling  shaders")}\u001b\\", report);
	}

	[TestMethod]
	public void OmitsBlankMessage()
	{
		Assert.AreEqual("\u001b]7501;state=idle\u001b\\", Format(ProgramStatusState.Idle, message: "\r\n"));
	}

	[TestMethod]
	public void TruncatesMessageOnCharacterBoundary()
	{
		string prefix = new('a', 2047);

		Assert.AreEqual($"\u001b]7501;state=working:msg={Base64(prefix)}\u001b\\", Format(ProgramStatusState.Working, message: prefix + "\u00e9"));
	}

	[TestMethod]
	public void DefaultsAppToEntryAssembly()
	{
		Assert.AreEqual(Assembly.GetEntryAssembly()?.GetName().Name, new ProgramStatus().App);
	}

	[TestMethod]
	public void SanitizesApp()
	{
		Assert.AreEqual("UnrealBuildTool", new ProgramStatus("Unreal Build Tool!").App);
		Assert.AreEqual(new string('a', 32), new ProgramStatus(new string('a', 40)).App);
		Assert.IsNull(new ProgramStatus("!!!").App);
	}

	[TestMethod]
	public void SanitizesId()
	{
		string segment = new('a', 32);

		Assert.AreEqual("ubt/UnrealEditor/x", new ProgramStatus(id: "ubt/Unreal Editor//x").Id);
		Assert.AreEqual(String.Join('/', Enumerable.Repeat("a", 8)), new ProgramStatus(id: String.Join('/', Enumerable.Repeat("a", 10))).Id);
		Assert.AreEqual(String.Join('/', Enumerable.Repeat(segment, 3)), new ProgramStatus(id: String.Join('/', Enumerable.Repeat(segment, 5))).Id);
		Assert.IsNull(new ProgramStatus(id: "/").Id);
	}
}
