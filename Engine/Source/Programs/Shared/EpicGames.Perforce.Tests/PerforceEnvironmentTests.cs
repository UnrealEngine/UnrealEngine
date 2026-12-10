// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Perforce.Tests;

[TestClass]
public class PerforceEnvironmentTests
{
	const string VariableName = "P4_PERFORCE_ENVIRONMENT_TESTS_VARIABLE";
	const string UnrelatedVariableName = "PERFORCE_ENVIRONMENT_TESTS_UNRELATED";

	[TestCleanup]
	public void ClearVariables()
	{
		Environment.SetEnvironmentVariable(VariableName, null);
		Environment.SetEnvironmentVariable(UnrelatedVariableName, null);
	}

	[TestMethod]
	public void GlobalGetAllVariablesIncludesP4EnvironmentVariables()
	{
		Environment.SetEnvironmentVariable(VariableName, "some value");

		IReadOnlyDictionary<string, string> variables = new GlobalPerforceEnvironment().GetAllVariables();

		Assert.AreEqual("some value", variables[VariableName]);
	}

	[TestMethod]
	public void GlobalGetAllVariablesIgnoresOtherEnvironmentVariables()
	{
		Environment.SetEnvironmentVariable(UnrelatedVariableName, "some value");

		Assert.IsFalse(new GlobalPerforceEnvironment().GetAllVariables().ContainsKey(UnrelatedVariableName));
	}

	[TestMethod]
	public void GlobalGetAllVariablesReturnsACopy()
	{
		Environment.SetEnvironmentVariable(VariableName, "some value");
		GlobalPerforceEnvironment environment = new();

		Assert.AreNotSame(environment.GetAllVariables(), environment.GetAllVariables());
	}
}
