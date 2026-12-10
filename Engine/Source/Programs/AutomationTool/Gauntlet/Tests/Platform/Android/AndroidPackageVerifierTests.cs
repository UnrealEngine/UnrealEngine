// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Gauntlet.Tests.Platform.Android
{
	/// <summary>
	/// The Android package check, one scenario per packaging mode, on in-memory folder listings; and the removal check on canned adb
	/// output (no build, no device)
	/// </summary>
	[TestClass]
	public sealed class AndroidPackageVerifierTests
	{
		private const string Package = "com.epicgames.Game";
		private const string Obb = "main.1." + Package + ".obb";

		/// <summary>The folder of an arm64 apk packaged on a Win64 host, with its scripts and obb</summary>
		private static AndroidPackageOutput NewOutput(string ApkFileName = "Game-arm64.apk")
		{
			AndroidPackageOutput Output = new AndroidPackageOutput
			{
				BuildDir = "C:/Builds/Android_ASTC",
				BuildDirExists = true,
				ApkFileName = ApkFileName,
				PackageName = Package,
				PackageHost = "Win64",
				ScriptExtension = ".bat",
			};
			string Apk = AndroidPackageVerifier.StripAFSPrefix(ApkFileName);
			string Name = Path.GetFileNameWithoutExtension(Apk);
			Output.Files[Apk] = 5000;
			Output.Files["Install_" + Name + ".bat"] = 10;
			Output.Files["Uninstall_" + Name + ".bat"] = 10;
			Output.Files[Obb] = 9000;
			return Output;
		}

		/// <summary>The same folder whose obb is empty; another package's obb does not count</summary>
		private static AndroidPackageOutput NewOutputWithoutObb()
		{
			AndroidPackageOutput Output = NewOutput();
			Output.Files[Obb] = 0;
			Output.Files["main.1.com.epicgames.Other.obb"] = 9000;
			return Output;
		}

		private static EmbeddedObbProbe NoEmbeddedObb() => new EmbeddedObbProbe(false);

		private static string Failures(PackageCheckResult Result) => string.Join(" | ", Result.Failures.Select(Message => Message.ToString()));

		private static void AssertPassed(PackageCheckResult Result) => Assert.IsTrue(Result.Passed, "Expected a pass, got: " + Failures(Result));

		[TestMethod]
		public void Evaluate_UnreadableApkAfterAPackageFailure_KeepsTheFailure()
		{
			// A package failure outranks the host problem, so it is returned instead of thrown away with an interrupt
			AndroidPackageOutput Output = NewOutputWithoutObb();
			Output.Files.Remove("Uninstall_Game-arm64.bat");
			PackageCheckResult Result = AndroidPackageVerifier.Evaluate(Output, () => new EmbeddedObbProbe(false, "access denied", true));
			StringAssert.Contains(Failures(Result), "Uninstall_Game-arm64.bat");
		}

		[TestMethod]
		public void Evaluate_ObbNameCase_FollowsTheHostFileSystem()
		{
			// The obb counts as present exactly when the host's file system would find it under UAT's name
			AndroidPackageOutput Output = NewOutput();
			Output.Files.Remove(Obb);
			Output.Files[Obb.ToUpperInvariant()] = 9000;
			bool bHostIgnoresCase = PackageVerifiers.HostFileNameComparer.Equals(Obb, Obb.ToUpperInvariant());
			Assert.AreEqual(bHostIgnoresCase, AndroidPackageVerifier.Evaluate(Output, NoEmbeddedObb).Passed);
		}

		[TestMethod]
		public void Evaluate_UnreadableApkWithNoOtherFailure_IsAHarnessProblem()
		{
			Assert.ThrowsExactly<PackageVerifierException>(() => AndroidPackageVerifier.Evaluate(NewOutputWithoutObb(), () => new EmbeddedObbProbe(false, "access denied", true)));
		}

		[TestMethod]
		public void Evaluate_ApkWithObb_PassesWithoutOpeningTheApk()
		{
			bool bProbed = false;
			AssertPassed(AndroidPackageVerifier.Evaluate(NewOutput(), () => { bProbed = true; return NoEmbeddedObb(); }));
			Assert.IsFalse(bProbed, "The apk is opened only when there is no separate obb");
		}

		[TestMethod]
		public void Evaluate_AfsApkWithPatchObb_Passes()
		{
			// An obb with an app type, and the AFS server apk checked under its game name
			AndroidPackageOutput Output = NewOutput("AFS_Game-arm64.apk");
			Output.Files.Remove(Obb);
			Output.Files["main.1." + Package + ".patch.obb"] = 9000;
			AssertPassed(AndroidPackageVerifier.Evaluate(Output, NoEmbeddedObb));
		}

		[TestMethod]
		public void Evaluate_NoObbAndNoObbInTheApk_Fails()
		{
			Assert.AreEqual("Package output check: no non-empty main.<version>.com.epicgames.Game.obb in C:/Builds/Android_ASTC (1 empty), and Game-arm64.apk has no assets/main.obb.png",
				Failures(AndroidPackageVerifier.Evaluate(NewOutputWithoutObb(), NoEmbeddedObb)));
		}

		[TestMethod]
		public void Evaluate_NoObbAndCorruptApk_Fails()
		{
			AndroidPackageOutput Output = NewOutputWithoutObb();
			StringAssert.Contains(Failures(AndroidPackageVerifier.Evaluate(Output, () => new EmbeddedObbProbe(false, "End of Central Directory record could not be found."))),
				"Game-arm64.apk could not be read to look for assets/main.obb.png: End of Central Directory record could not be found.");
		}

		[TestMethod]
		public void Evaluate_NoObbAndUnreadableApk_Throws()
		{
			AndroidPackageOutput Output = NewOutputWithoutObb();
			// An apk the host can't open (IO or access error) says nothing about the package: an interrupt, not a failure
			StringAssert.Contains(Assert.ThrowsExactly<PackageVerifierException>(() => AndroidPackageVerifier.Evaluate(Output, () => new EmbeddedObbProbe(false, "in use", true))).Message,
				"could not read Game-arm64.apk to look for assets/main.obb.png: in use");
		}

		[TestMethod]
		public void Evaluate_ObbInsideTheApk_Passes()
		{
			// bPackageDataInsideApk: the obb is in the apk
			AssertPassed(AndroidPackageVerifier.Evaluate(NewOutputWithoutObb(), () => new EmbeddedObbProbe(true)));
		}

		[TestMethod]
		public void Evaluate_UniversalApk_AcceptsTheArchitectureApksUninstallScript()
		{
			// A universal apk from a bundle: the uninstall script may carry the architecture apk's name
			AndroidPackageOutput Universal = NewOutput("Game_universal.apk");
			Universal.Files.Remove("Uninstall_Game_universal.bat");
			string Arm64 = AndroidPackageVerifier.SeparateApkArchitectures[0];
			StringAssert.Contains(Failures(AndroidPackageVerifier.Evaluate(Universal, NoEmbeddedObb)), $"Uninstall_Game.bat or Uninstall_Game-{Arm64}.bat or ");
			Universal.Files[$"Uninstall_Game-{Arm64}.bat"] = 10;
			AssertPassed(AndroidPackageVerifier.Evaluate(Universal, NoEmbeddedObb));
		}

		[TestMethod]
		public void Evaluate_ScriptsOfAnotherHost_Fail()
		{
			// Scripts of another host are not the ones this host needs
			AndroidPackageOutput Mac = NewOutput();
			Mac.ScriptExtension = AndroidPackageVerifier.GetScriptExtension("Mac")!;
			StringAssert.Contains(Failures(AndroidPackageVerifier.Evaluate(Mac, NoEmbeddedObb)), "Install_Game-arm64.command is missing");
		}

		[TestMethod]
		public void ApplyArguments_UnknownPackageHost_Throws()
		{
			// An unknown or missing -PackageHost can't be checked: a setup problem
			AndroidPackageVerifier Verifier = new AndroidPackageVerifier();
			StringAssert.Contains(Assert.ThrowsExactly<PackageVerifierException>(() => Verifier.ApplyArguments(new[] { "PackageHost=Win32" })).Message,
				"requires -PackageHost=Win64, Linux, LinuxArm64, Mac (got 'Win32')");
		}

		[TestMethod]
		public void VerifyPackageOutput_NoAndroidBuild_Throws()
		{
			AndroidPackageVerifier Verifier = new AndroidPackageVerifier();
			Verifier.ApplyArguments(new[] { "PackageHost=LinuxArm64" });
			StringAssert.Contains(Assert.ThrowsExactly<PackageVerifierException>(() => Verifier.VerifyPackageOutput(null!)).Message, "the client has no Android build");
		}

		[TestMethod]
		public void RemovalCheck_UninstalledAndNoLongerListed_Passes()
		{
			PackageCheckResult Removed = new PackageCheckResult();
			Assert.IsTrue(AndroidPackageRemovalCheck.EvaluateUninstall(Removed, Package, 0, "Success\r\n"));
			// A look-alike package name is another app
			AndroidPackageRemovalCheck.EvaluatePackageList(Removed, Package, 0, "package:com.android.settings\r\npackage:com.epicgames.Game2\r\n");
			AssertPassed(Removed);
		}

		[TestMethod]
		public void EvaluateUninstall_Refused_Fails()
		{
			PackageCheckResult Refused = new PackageCheckResult();
			Assert.IsFalse(AndroidPackageRemovalCheck.EvaluateUninstall(Refused, Package, 0, "Failure [DELETE_FAILED_INTERNAL_ERROR]"));
			StringAssert.Contains(Failures(Refused), "Uninstall of com.epicgames.Game failed (adb exit code 0)");
		}

		[TestMethod]
		public void EvaluateUninstall_RefusedWithNonZeroExit_Fails()
		{
			// Recent adb exits 1 when pm refuses; pm's answer still makes it a package failure
			PackageCheckResult Refused = new PackageCheckResult();
			Assert.IsFalse(AndroidPackageRemovalCheck.EvaluateUninstall(Refused, Package, 1, "Failure [DELETE_FAILED_INTERNAL_ERROR]"));
			StringAssert.Contains(Failures(Refused), "Uninstall of com.epicgames.Game failed (adb exit code 1)");
		}

		[TestMethod]
		public void EvaluateUninstall_NoAnswerFromPm_IsAHarnessProblem()
		{
			// A timeout or a device that dropped off adb shows nothing about the package
			Assert.ThrowsExactly<PackageVerifierException>(() => AndroidPackageRemovalCheck.EvaluateUninstall(new PackageCheckResult(), Package, 1, "adb: device offline"));
		}

		[TestMethod]
		public void EvaluatePackageList_PackageStillListed_Fails()
		{
			PackageCheckResult StillThere = new PackageCheckResult();
			AndroidPackageRemovalCheck.EvaluatePackageList(StillThere, Package, 0, "package:com.epicgames.Game\r\n");
			Assert.AreEqual("com.epicgames.Game is still installed after uninstall", Failures(StillThere));
		}

		[TestMethod]
		public void EvaluatePackageList_ListFailed_Throws()
		{
			// pm could not list the packages: the device or adb failed, which shows nothing about the package
			StringAssert.Contains(Assert.ThrowsExactly<PackageVerifierException>(() => AndroidPackageRemovalCheck.EvaluatePackageList(new PackageCheckResult(), Package, 1, "")).Message,
				"could not list packages to confirm com.epicgames.Game was removed (adb exit code 1)");
		}

		[TestMethod]
		public void RemoveAndVerify_NoInstall_Throws()
		{
			// No Android install to remove: a harness problem
			StringAssert.Contains(Assert.ThrowsExactly<PackageVerifierException>(() => new AndroidPackageVerifier().RemovalCheck.RemoveAndVerify(null!)).Message,
				"the session has no install for the client role");
		}
	}
}
