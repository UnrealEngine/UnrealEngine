// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Gauntlet.Tests.Unreal.Base
{
	/// <summary>
	/// Where the packaged smoke test reads a client's process exit code: only a process this machine started reports a real one
	/// </summary>
	[TestClass]
	public sealed class LocalProcessExitCodeSourceTests
	{
		[TestMethod]
		public void GetProcessExitCode_LocalProcess_ReturnsItsExitCode()
		{
			Assert.AreEqual(3, new LocalProcessExitCodeSource().GetProcessExitCode(new FakeLocalProcess(Canned<ILongProcessResult>(3))));
		}

		[TestMethod]
		public void GetProcessExitCode_OtherAppInstance_ReturnsNull()
		{
			// A remote instance's 0 only means it connected
			Assert.IsNull(new LocalProcessExitCodeSource().GetProcessExitCode(Canned<IAppInstance>(0)));
		}

		/// <summary>Answers every interface call with a canned exit code or the default value</summary>
		public class CannedProxy : DispatchProxy
		{
			public int ExitCode;

			protected override object? Invoke(MethodInfo? TargetMethod, object?[]? Args)
			{
				if (TargetMethod != null && TargetMethod.Name == "get_ExitCode")
				{
					return ExitCode;
				}
				Type ReturnType = TargetMethod?.ReturnType ?? typeof(void);
				return ReturnType.IsValueType && ReturnType != typeof(void) ? Activator.CreateInstance(ReturnType) : null;
			}
		}

		private static T Canned<T>(int ExitCode) where T : class
		{
			T Proxy = DispatchProxy.Create<T, CannedProxy>();
			((CannedProxy)(object)Proxy).ExitCode = ExitCode;
			return Proxy;
		}

		private sealed class FakeLocalProcess : LocalAppProcess
		{
			public FakeLocalProcess(ILongProcessResult InProcess) : base(InProcess, "Game.exe -seconds=90") { }
			public override string ArtifactPath => "";
			public override ITargetDevice Device => null!;
		}
	}
}
