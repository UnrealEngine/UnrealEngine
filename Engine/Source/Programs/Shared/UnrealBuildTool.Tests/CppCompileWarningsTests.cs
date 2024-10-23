// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests
{
	[TestClass]
	public class CppCompileWarningsTests
	{
		internal class TestBuildSettingsProvider : IBuildContextProvider
		{
			internal BuildSettingsVersion _testBuildSettings = BuildSettingsVersion.V1;

			public BuildSettingsVersion GetBuildSettings()
			{
				return _testBuildSettings;
			}
		}

		[TestMethod]
		public void TestContextBuildSettingsOverride()
		{
			TestBuildSettingsProvider buildContextProvider = new TestBuildSettingsProvider();
			buildContextProvider._testBuildSettings = BuildSettingsVersion.V1;

			CppCompileWarnings newWarnings = new CppCompileWarnings(buildContextProvider, null);

			// Shadow Variable build setting defaults
			{
				Assert.AreEqual(WarningLevel.Default, newWarnings.ShadowVariableWarningLevel);

				// Boundary analysis
				buildContextProvider._testBuildSettings = BuildSettingsVersion.V2;
				Assert.AreEqual(WarningLevel.Error, newWarnings.ShadowVariableWarningLevel);

				buildContextProvider._testBuildSettings = BuildSettingsVersion.V3;
				Assert.AreEqual(WarningLevel.Error, newWarnings.ShadowVariableWarningLevel);
			}
		}

		[TestMethod]
		public void TestParentSettings()
		{
			TestBuildSettingsProvider buildContextProvider = new TestBuildSettingsProvider();
			buildContextProvider._testBuildSettings = BuildSettingsVersion.V1;
			CppCompileWarnings parentWarnings = new CppCompileWarnings(buildContextProvider, null);
			CppCompileWarnings newWarnings = new CppCompileWarnings(buildContextProvider, null, new ReadOnlyCppCompileWarnings(parentWarnings));

			// Assert invariants
			{
				Assert.AreEqual(WarningLevel.Default, newWarnings.ShadowVariableWarningLevel);
				Assert.AreEqual(WarningLevel.Default, newWarnings.UnsafeTypeCastWarningLevel);
				Assert.AreEqual(WarningLevel.Default, newWarnings.UndefinedIdentifierWarningLevel);
			}

			// Assert new parent values
			{
				parentWarnings.ShadowVariableWarningLevel = WarningLevel.Error;
				parentWarnings.UndefinedIdentifierWarningLevel = WarningLevel.Error;
				parentWarnings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

				Assert.AreEqual(WarningLevel.Error, newWarnings.ShadowVariableWarningLevel);
				Assert.AreEqual(WarningLevel.Error, newWarnings.UnsafeTypeCastWarningLevel);
				Assert.AreEqual(WarningLevel.Error, newWarnings.UndefinedIdentifierWarningLevel);
			}
		}

		[TestMethod]
		public void TestReparentOperations()
		{
			TestBuildSettingsProvider buildContextProvider = new TestBuildSettingsProvider();
			buildContextProvider._testBuildSettings = BuildSettingsVersion.V1;
			CppCompileWarnings parentWarnings = new CppCompileWarnings(buildContextProvider, null);
			CppCompileWarnings newWarnings = new CppCompileWarnings(buildContextProvider, null, new ReadOnlyCppCompileWarnings(parentWarnings));

			// Assert invariant parent values
			{
				parentWarnings.ShadowVariableWarningLevel = WarningLevel.Error;
				parentWarnings.UndefinedIdentifierWarningLevel = WarningLevel.Error;
				parentWarnings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

				Assert.AreEqual(WarningLevel.Error, newWarnings.ShadowVariableWarningLevel);
				Assert.AreEqual(WarningLevel.Error, newWarnings.UnsafeTypeCastWarningLevel);
				Assert.AreEqual(WarningLevel.Error, newWarnings.UndefinedIdentifierWarningLevel);
			}

			// Assert reparenting
			CppCompileWarnings parentWarnings2 = new CppCompileWarnings(buildContextProvider, null);
			{
				newWarnings.AddParent(parentWarnings2);
				parentWarnings2.ShadowVariableWarningLevel = WarningLevel.Warning;
				parentWarnings2.UndefinedIdentifierWarningLevel = WarningLevel.Warning;
				parentWarnings2.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

				Assert.AreEqual(WarningLevel.Warning, newWarnings.ShadowVariableWarningLevel);
				Assert.AreEqual(WarningLevel.Warning, newWarnings.UnsafeTypeCastWarningLevel);
				Assert.AreEqual(WarningLevel.Warning, newWarnings.UndefinedIdentifierWarningLevel);
			}

			// Assert transitive to eldest ancestor
			{
				parentWarnings2.ShadowVariableWarningLevel = WarningLevel.Default;
				Assert.AreEqual(parentWarnings.ShadowVariableWarningLevel, newWarnings.ShadowVariableWarningLevel);
			}

			// Assert removal of parentWarnings2 - UnsafeTypeCastWarningLevel & UndefinedIdentifierWarningLevel will now be the reoslved items
			{
				newWarnings.RemoveParent();
				Assert.AreEqual(parentWarnings.UnsafeTypeCastWarningLevel, newWarnings.UnsafeTypeCastWarningLevel);
				Assert.AreEqual(parentWarnings.UndefinedIdentifierWarningLevel, newWarnings.UndefinedIdentifierWarningLevel);

			}

			// Removal of only parent; should only be default values
			{
				newWarnings.RemoveParent();
				Assert.AreEqual(WarningLevel.Default, newWarnings.ShadowVariableWarningLevel);
				Assert.AreEqual(WarningLevel.Default, newWarnings.UnsafeTypeCastWarningLevel);
				Assert.AreEqual(WarningLevel.Default, newWarnings.UndefinedIdentifierWarningLevel);
			}
		}

		[TestMethod]
		public void TestChildOverrides()
		{
			TestBuildSettingsProvider buildContextProvider = new TestBuildSettingsProvider();
			buildContextProvider._testBuildSettings = BuildSettingsVersion.V1;
			CppCompileWarnings parentWarnings = new CppCompileWarnings(buildContextProvider, null);
			CppCompileWarnings newWarnings = new CppCompileWarnings(buildContextProvider, null, new ReadOnlyCppCompileWarnings(parentWarnings));

			parentWarnings.ShadowVariableWarningLevel = WarningLevel.Error;
			parentWarnings.UndefinedIdentifierWarningLevel = WarningLevel.Error;
			parentWarnings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

			// Assert invariants
			{
				Assert.AreEqual(WarningLevel.Error, newWarnings.ShadowVariableWarningLevel);
				Assert.AreEqual(WarningLevel.Error, newWarnings.UnsafeTypeCastWarningLevel);
				Assert.AreEqual(WarningLevel.Error, newWarnings.UndefinedIdentifierWarningLevel);
			}

			// Child overrides;
			newWarnings.ShadowVariableWarningLevel = WarningLevel.Warning;
			newWarnings.UndefinedIdentifierWarningLevel = WarningLevel.Warning;
			newWarnings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

			// Assert new parent values
			{
				Assert.AreEqual(WarningLevel.Warning, newWarnings.ShadowVariableWarningLevel);
				Assert.AreEqual(WarningLevel.Warning, newWarnings.UnsafeTypeCastWarningLevel);
				Assert.AreEqual(WarningLevel.Warning, newWarnings.UndefinedIdentifierWarningLevel);
			}
		}
	}
}