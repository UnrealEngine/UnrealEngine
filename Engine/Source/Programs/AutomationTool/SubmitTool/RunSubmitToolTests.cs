// Copyright Epic Games, Inc. All Rights Reserved.

using AutomationTool;
using Gauntlet;
using System.Collections.Generic;
using UnrealBuildBase;

namespace SubmitToolTests
{
	public class RunSubmitToolTests : RunApplicationTests
	{
		private P4Connection CurrentStream;
		private int TestCL = 0;

		public override ExitCode Execute()
		{
			return base.Execute();
		}

		public override ApplicationTestExecutorOptions ConstructApplicationTestExecutorOptions()
		{
			return new SubmitToolTestExecutorOptions();
		}

		public override ApplicationTestsBuildSource ConstructApplicationTestsBuildSource(ApplicationTestExecutorOptions InTestExecutorOptions)
		{
			return new SubmitToolBuildSource((SubmitToolTestExecutorOptions)InTestExecutorOptions);
		}

		public override ApplicationTestContext ConstructApplicationTestContext(ApplicationTestsBuildSource BuildSource, ApplicationTestRoleContext RoleContext, ApplicationTestExecutorOptions InOptions)
		{
			return new SubmitToolTestContext(BuildSource, RoleContext, (SubmitToolTestExecutorOptions)InOptions);
		}

		public override IEnumerable<string> GetTestNamespaces()
		{
			return ["SubmitApplicationTests"];
		}

		public override string GetTestName()
		{
			return "SubmitToolRPCTests";
		}

		public override void ValidateTestNode(ITestNode NewTest)
		{
			if (!(NewTest is SubmitToolRPCTests))
			{
				throw new AutomationException("Expected ITestNode type of SubmitToolRPCTests");
			}
		}

		protected override void SetupGlobal(ApplicationTestExecutorOptions Context)
		{
			P4ClientInfo Client = P4.GetClientInfo(P4Env.Client);
			CurrentStream = new P4Connection(P4Env.User, Client.Name);
			TestCL = CurrentStream.CreateChange();
			((SubmitToolTestExecutorOptions)Context).TestCL = TestCL;

			Log.Info($"New test changelist: {TestCL}");
		}

		protected override void TeardownGlobal(ApplicationTestExecutorOptions Context)
		{
			if (CurrentStream != null && TestCL != 0)
			{
				Log.Info($"Reverting test changelist: {TestCL}");
				CurrentStream.RevertAll(TestCL);
				CurrentStream.DeleteChange(TestCL);
			}
		}
	}
}
