// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool;

namespace Gauntlet.Tests.Unreal.Base
{
	/// <summary>
	/// How the test gets its package verifier: by the client platform from the engine verifiers, or by name; and what counts as not checked
	/// </summary>
	[TestClass]
	public sealed class PackageVerifierSelectionTests
	{
		/// <summary>Stand-in for a verifier a project adds in its own scripts</summary>
		private sealed class ProjectVerifier : IPackageVerifier
		{
			private readonly UnrealTargetPlatform SupportedPlatform;

			public ProjectVerifier(string InName, UnrealTargetPlatform InPlatform)
			{
				Name = InName;
				SupportedPlatform = InPlatform;
			}

			public string Name { get; }
			public bool CanSupportPlatform(UnrealTargetPlatform Platform) => Platform == SupportedPlatform;
			public void ApplyArguments(string[] Arguments) { }
			public PackageCheckResult VerifyPackageOutput(UnrealAppConfig ClientConfig) => new PackageCheckResult();
		}

		/// <summary>A project verifier whose constructor throws</summary>
		private sealed class BrokenVerifier : IPackageVerifier
		{
			public BrokenVerifier() { throw new InvalidOperationException("bad config"); }
			public string Name => "Broken";
			public bool CanSupportPlatform(UnrealTargetPlatform Platform) => false;
			public void ApplyArguments(string[] Arguments) { }
			public PackageCheckResult VerifyPackageOutput(UnrealAppConfig ClientConfig) => new PackageCheckResult();
		}

		[TestMethod]
		public void Instantiate_ConstructorThrows_RaisesAHarnessErrorNamingTheType()
		{
			PackageVerifierException Ex = Assert.ThrowsExactly<PackageVerifierException>(() => PackageVerifiers.Instantiate(new[] { typeof(BrokenVerifier) }));
			StringAssert.Contains(Ex.Message, nameof(BrokenVerifier));
			StringAssert.Contains(Ex.Message, "bad config");
		}

		/// <summary>The engine verifiers as the test finds them: the Gauntlet assembly's own types (FindAll adds the project script assemblies, which a unit test doesn't load)</summary>
		private static List<IPackageVerifier> FindEngineVerifiers() => PackageVerifiers.Instantiate(Utils.InterfaceHelpers.FindTypes<IPackageVerifier>(false)).ToList();

		/// <summary>The engine verifiers plus a project's Win64 verifier loaded in the same run</summary>
		private static List<IPackageVerifier> WithProjectWin64(out IPackageVerifier Project)
		{
			Project = new ProjectVerifier("ProjectWin64", UnrealTargetPlatform.Win64);
			List<IPackageVerifier> Candidates = FindEngineVerifiers();
			Candidates.Add(Project);
			return Candidates;
		}

		[TestMethod]
		public void Select_NoName_PicksThePlatformsEngineVerifier()
		{
			// A project's Win64 verifier loaded in the same run must not change runs that don't name it
			List<IPackageVerifier> Candidates = WithProjectWin64(out _);

			Assert.IsInstanceOfType(PackageVerifiers.Select(Candidates, UnrealTargetPlatform.Android, ""), typeof(AndroidPackageVerifier));
			IPackageVerifier Win64 = PackageVerifiers.Select(Candidates, UnrealTargetPlatform.Win64, null!);
			Assert.IsInstanceOfType(Win64, typeof(WindowsPackageVerifier));
		}

		[TestMethod]
		public void RemovalCheck_Win64_PassesAndSaysNothingToRemove()
		{
			// Win64 runs the package where it was staged: its removal check removes nothing, and says so
			IPackageVerifier Win64 = PackageVerifiers.Select(WithProjectWin64(out _), UnrealTargetPlatform.Win64, null!);
			PackageCheckResult Removal = PackageVerifiers.RequireFindings(Win64.RemovalCheck.RemoveAndVerify(null!), "Package removal check", Win64.Name);
			Assert.IsTrue(Removal.Passed);
			StringAssert.Contains(Removal.Messages.Single().ToString(), "nothing to remove");
		}

		[TestMethod]
		public void Select_Name_PicksThatVerifierIgnoringCaseAndSpaces()
		{
			List<IPackageVerifier> Candidates = WithProjectWin64(out IPackageVerifier Project);

			Assert.AreSame(Project, PackageVerifiers.Select(Candidates, UnrealTargetPlatform.Win64, " projectwin64 "));
		}

		[TestMethod]
		public void Select_NameOfAnotherPlatformsVerifier_Throws()
		{
			List<IPackageVerifier> Candidates = WithProjectWin64(out _);

			StringAssert.Contains(Assert.ThrowsExactly<PackageVerifierException>(() => PackageVerifiers.Select(Candidates, UnrealTargetPlatform.Win64, "Android")).Message,
				"Package verifier 'Android' does not support Win64 packages");
		}

		[TestMethod]
		public void Select_UnknownName_ThrowsAndListsTheNames()
		{
			List<IPackageVerifier> Candidates = WithProjectWin64(out _);

			StringAssert.Contains(Assert.ThrowsExactly<PackageVerifierException>(() => PackageVerifiers.Select(Candidates, UnrealTargetPlatform.Win64, "Win32")).Message,
				"No package verifier is named 'Win32'. Available: Android, ProjectWin64, Win64");
		}

		[TestMethod]
		public void Select_NameTwoVerifiersShare_ThrowsAndNamesBothTypes()
		{
			List<IPackageVerifier> Candidates = WithProjectWin64(out _);
			Candidates.Add(new ProjectVerifier("Win64", UnrealTargetPlatform.Win64));

			StringAssert.Contains(Assert.ThrowsExactly<PackageVerifierException>(() => PackageVerifiers.Select(Candidates, UnrealTargetPlatform.Win64, "Win64")).Message,
				"More than one package verifier is named 'Win64' (Win64: " + typeof(ProjectVerifier).FullName + ", Win64: " + typeof(WindowsPackageVerifier).FullName + ")");
		}

		[TestMethod]
		public void Select_PlatformWithoutAnEngineVerifier_ThrowsAndNamesTheProjectVerifiers()
		{
			List<IPackageVerifier> Candidates = FindEngineVerifiers();
			Candidates.Add(new ProjectVerifier("ProjectLinux", UnrealTargetPlatform.Linux));

			// No engine verifier for the platform: the test can't start (only a named project verifier could check it)
			StringAssert.Contains(Assert.ThrowsExactly<PackageVerifierException>(() => PackageVerifiers.Select(Candidates, UnrealTargetPlatform.Linux, "")).Message,
				"No engine package verifier supports Linux packages; project verifiers that do: ProjectLinux (choose one with -PackageVerifier=<Name>)");
		}

		[TestMethod]
		public void RequireFindings_NoFindings_Throws()
		{
			// A verifier that returns no findings checked nothing, which must not pass
			IPackageVerifier Project = new ProjectVerifier("ProjectLinux", UnrealTargetPlatform.Linux);
			StringAssert.Contains(Assert.ThrowsExactly<PackageVerifierException>(() => PackageVerifiers.RequireFindings(Project.VerifyPackageOutput(null!), "Package output check", Project.Name)).Message,
				"Package output check: package verifier 'ProjectLinux' returned no findings, so nothing was checked");
		}
	}
}
