// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using EpicGames.UBA.Impl;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

[TestClass]
public class UBASchedulerOptionalExportTests
{
	[TestMethod]
	public void MissingExportReportsNothingAndIsNotRetried()
	{
		bool available = true;
		int calls = 0;
		System.Action oldBinaries = () =>
		{
			calls++;
			throw new EntryPointNotFoundException("Scheduler_GetProcessWeightRemainingRemotely");
		};

		Assert.IsFalse(SchedulerImpl.TryCallOptionalExport(ref available, oldBinaries));
		Assert.IsFalse(available);
		Assert.IsFalse(SchedulerImpl.TryCallOptionalExport(ref available, oldBinaries));
		Assert.AreEqual(1, calls, "Not called again once found missing");
	}

	[TestMethod]
	public void PresentExportReports()
	{
		bool available = true;
		int calls = 0;
		Assert.IsTrue(SchedulerImpl.TryCallOptionalExport(ref available, () => calls++));
		Assert.IsTrue(SchedulerImpl.TryCallOptionalExport(ref available, () => calls++));
		Assert.AreEqual(2, calls);
		Assert.IsTrue(available);
	}

	// UBA binaries without the export: "UbaHost" resolves to the C library, which has none of its entry points
	static bool s_oldBinaries;
	static readonly bool s_resolverSet = SetResolver();
	static bool SetResolver()
	{
		string libc = OperatingSystem.IsWindows() ? "kernel32" : OperatingSystem.IsMacOS() ? "/usr/lib/libSystem.B.dylib" : "libc.so.6";
		NativeLibrary.SetDllImportResolver(typeof(SchedulerImpl).Assembly, (name, _, _) => s_oldBinaries && name == "UbaHost" ? NativeLibrary.Load(libc) : IntPtr.Zero);
		return true;
	}

	[TestMethod]
	public void RealBindingWithOldBinariesReportsNothing()
	{
		Assert.IsTrue(s_resolverSet);
		s_oldBinaries = true;
		try
		{
			using SchedulerImpl scheduler = (SchedulerImpl)RuntimeHelpers.GetUninitializedObject(typeof(SchedulerImpl));
			// Uninitialized objects skip field initializers; start as a constructed scheduler does, expecting the export. Its handle stays zero, so disposing destroys nothing natively.
			typeof(SchedulerImpl).GetField("_processes", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!.SetValue(scheduler, new System.Collections.Generic.List<SchedulerProcess>());
			System.Reflection.FieldInfo available = typeof(SchedulerImpl).GetField("_hasRemainingWeight", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!;
			available.SetValue(scheduler, true);

			Assert.IsFalse(scheduler.TryGetProcessWeightRemainingRemotely(out double total, out double crossArchitecture, out double crossPlatform, out double crossArchAndPlatform));
			Assert.AreEqual(0.0, total + crossArchitecture + crossPlatform + crossArchAndPlatform);
			Assert.IsFalse((bool)available.GetValue(scheduler)!, "Found missing, so not called again");
			Assert.IsFalse(scheduler.TryGetProcessWeightRemainingRemotely(out _, out _, out _, out _), "Still reports nothing, without throwing");
		}
		finally
		{
			s_oldBinaries = false;
		}
	}

	[TestMethod]
	public void OtherFailuresAreNotHidden()
	{
		bool available = true;
		Assert.ThrowsExactly<DllNotFoundException>(() => SchedulerImpl.TryCallOptionalExport(ref available, () => throw new DllNotFoundException()));
		Assert.IsTrue(available);
	}
}
