// Copyright Epic Games, Inc. All Rights Reserved.

using Gauntlet;

namespace UE
{
	public class InterruptedCookByTheBook : CookByTheBookEditors
	{
		public InterruptedCookByTheBook(UnrealTestContext InContext) : base(InContext)
		{
			CookRuns = [
				new CookRunConfig { IsZenStoreUsed = false, IsIncrementalCook = false },
				new CookRunConfig { IsZenStoreUsed = false, IsIncrementalCook = false }
			];
		}

		public override void TickTest()
		{
			base.TickTest();

			if (CookRunIndex == 0 && Checker.HasValidated(CookingInProgressKey))
			{
				RestartEditorRole();
			}
		}
	}
}
