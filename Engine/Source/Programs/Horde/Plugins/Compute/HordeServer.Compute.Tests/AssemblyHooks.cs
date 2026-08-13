// Copyright Epic Games, Inc. All Rights Reserved.

namespace HordeServer.Tests.Compute
{
	[TestClass]
	public static class AssemblyHooks
	{
		[AssemblyCleanup]
		public static void Cleanup()
		{
			DatabaseIntegrationTest.Cleanup();
		}
	}
}
