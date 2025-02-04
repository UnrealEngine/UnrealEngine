// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/ToolMenusTestUtilities.h"

#include "Misc/UObjectTestUtils.h"

namespace UE::ToolMenus
{
	FName FMenuEntry::TypeName = "MenuEntry";
	FName FMenuWildcardEntry::TypeName = "WildcardMenuEntry";
	FName FMenu::TypeName = "Menu";

	bool FToolMenuAutomationTestAdapter::Matches(const FMenuEntryBase* InExpectedEntry, const FToolMenuEntry& InActualEntry)
	{
		// Empty name matches anything
		if (InExpectedEntry->Name.IsNone())
		{
			return true;
		}

		if (!TestInstance.TestEqual("Entry Name", InActualEntry.Name.ToString(), InExpectedEntry->Name.ToString()))
		{
			return false;
		}

		return true;
	}

	bool FToolMenuAutomationTestAdapter::Matches(const FMenuEntry& InExpectedEntry, const FToolMenuEntry& InActualEntry)
	{
		if (!Matches(static_cast<const FMenuEntryBase*>(&InExpectedEntry), InActualEntry))
		{
			return false;
		}

		if (InExpectedEntry.Type.IsSet() && !UE::CoreUObject::TestEqual(FString::Printf(TEXT("Entry (\"%s\") MultiBlockType"), *InActualEntry.Name.ToString()), InActualEntry.Type, InExpectedEntry.Type.GetValue(), TestInstance))
		{
			return false;
		}

		return true;
	}

	bool FToolMenuAutomationTestAdapter::Matches(const FMenuSection& InExpectedSection, const FToolMenuSection& InActualSection, const bool bInTestChildren)
	{
		bool bAllSucceeded = true;

		if (!InExpectedSection.Name.IsNone()
			&& !TestInstance.TestEqual("Section Name", InActualSection.Name, InExpectedSection.Name))
		{
			bAllSucceeded = false;
		}

		if (!bInTestChildren)
		{
			return true;
		}

		// If we don't require all entries, we default to failure, and only succeed if we find all entries in the (expected) section
		if (!Parameters.EntryMatchParameters.bHasAllItems)
		{
			bAllSucceeded = false;
		}

		// If we require an exact match, we require an exact count
		if ((Parameters.EntryMatchParameters.bHasAllItems && !TestInstance.TestEqual(
				FString::Printf(TEXT("Entry Count (for section \"%s\""), *InActualSection.Name.ToString()),
				InActualSection.Blocks.Num(),
				InExpectedSection.Entries.Num()))
			// ...otherwise we should have AT LEAST the expected item count
			|| (!Parameters.EntryMatchParameters.bHasAllItems && !TestInstance.TestGreaterEqual(
				FString::Printf(TEXT("Entry Count (for section \"%s\""), *InActualSection.Name.ToString()),
				InActualSection.Blocks.Num(),
				InExpectedSection.Entries.Num())))
		{
			// ...we default to failure but continue checking for matches before returning
			bAllSucceeded = false;
		}

		// If we don't require all entries to be specified in the expected section, keep track of the amount we expect to find and only succeed if we find them all
		const int32 ExpectedEntryCount = InExpectedSection.Entries.Num();
		int32 FoundEntryCount = 0;

		// Track the last found index, to validate order if required
		int32 LastFoundEntryIdx = INDEX_NONE;
		bool bFoundEntriesInOrder = true;

		int32 ActualEntryIdx = 0;

		for (int32 ExpectedEntryIdx = 0; ExpectedEntryIdx < InExpectedSection.Entries.Num(); ++ExpectedEntryIdx)
		{
			const TSharedRef<FMenuEntryBase>& ExpectedEntry = InExpectedSection.Entries[ExpectedEntryIdx];

			for (; ActualEntryIdx < InActualSection.Blocks.Num(); ++ActualEntryIdx)
			{
				if (!TestValidIndex(FString::Printf(TEXT("Entry (for section \"%s\")"), *InActualSection.Name.ToString()), ActualEntryIdx, InActualSection.Blocks))
				{
					bAllSucceeded = false;
					continue;
				}

				const FToolMenuEntry& ActualEntry = InActualSection.Blocks[ActualEntryIdx];

				if (ExpectedEntry->Name == ActualEntry.Name)
				{
					if (ExpectedEntry->GetTypeName() == FMenuEntry::TypeName)
					{
						if (!Matches(StaticCastSharedRef<FMenuEntry>(ExpectedEntry).Get(), ActualEntry))
						{
							bAllSucceeded = false;
						}
					}

					if (!Matches(&ExpectedEntry.Get(), ActualEntry))
					{
						bAllSucceeded = false;
					}
					else
					{
						// We matched, increment found
						++FoundEntryCount;

						if (Parameters.EntryMatchParameters.bHasSameOrder)
						{
							if (ActualEntryIdx < LastFoundEntryIdx)
							{
								bFoundEntriesInOrder = false;
							}

							LastFoundEntryIdx = ActualEntryIdx;
						}

						break;
					}
				}
			}

			// If the order doesn't matter, we want to search the entire actual menu, not just subsequent items, so reset the index
			if (!Parameters.EntryMatchParameters.bHasSameOrder)
			{
				ActualEntryIdx = 0;
			}
		}

		if (!Parameters.EntryMatchParameters.bHasAllItems)
		{
			// All expected entries were found - success!
			bAllSucceeded = (Parameters.EntryMatchParameters.bHasSameOrder && bFoundEntriesInOrder)
						&& (FoundEntryCount == ExpectedEntryCount);
		}

 		return bAllSucceeded;
	}

	bool FToolMenuAutomationTestAdapter::Matches(const FMenu& InExpectedMenu, const UToolMenu& InActualMenu)
	{
		bool bAllSucceeded = true;

		if (!InExpectedMenu.Name.IsNone()
			&& !TestInstance.TestEqual("ToolMenu Name", InActualMenu.MenuName, InExpectedMenu.Name))
		{
			bAllSucceeded = false;
		}

		// If we don't require all sections, we default to failure, and only succeed if we find all sections in the (expected) menu
		if (!Parameters.SectionMatchParameters.bHasAllItems)
		{
			bAllSucceeded = false;
		}

		// If we require an exact match, we require an exact count
		if ((Parameters.SectionMatchParameters.bHasAllItems && !TestInstance.TestEqual(
				FString::Printf(TEXT("Section Count (for menu \"%s\""), *InActualMenu.MenuName.ToString()),
				InActualMenu.Sections.Num(),
				InExpectedMenu.Sections.Num()))
			// ...otherwise we should have AT LEAST the expected item count
			|| (!Parameters.SectionMatchParameters.bHasAllItems && !TestInstance.TestGreaterEqual(
				FString::Printf(TEXT("Section Count (for menu \"%s\""), *InActualMenu.MenuName.ToString()),
				InActualMenu.Sections.Num(),
				InExpectedMenu.Sections.Num())))
		{
			// ...we default to failure but continue checking for matches before returning
			bAllSucceeded = false;
		}

		// If we don't require all sections to be specified in the expected menu, keep track of the amount we expect to find and only succeed if we find them all
		const int32 ExpectedSectionCount = InExpectedMenu.Sections.Num();
		int32 FoundSectionCount = 0;

		// Track the last found index, to validate order if required
		int32 LastFoundSectionIdx = INDEX_NONE;
		bool bFoundEntriesInOrder = true;

		int32 ActualSectionIdx = 0;

		for (int32 ExpectedSectionIdx = 0; ExpectedSectionIdx < InExpectedMenu.Sections.Num(); ++ExpectedSectionIdx)
		{
			const TSharedRef<FMenuSection>& ExpectedSection = InExpectedMenu.Sections[ExpectedSectionIdx];

			for (; ActualSectionIdx < InActualMenu.Sections.Num(); ++ActualSectionIdx)
			{
				if (!TestValidIndex(FString::Printf(TEXT("Section (for menu \"%s\")"), *InActualMenu.MenuName.ToString()), ActualSectionIdx, InActualMenu.Sections))
				{
					bAllSucceeded = false;
					continue;
				}

				const FToolMenuSection& ActualSection = InActualMenu.Sections[ActualSectionIdx];

				if (ExpectedSection->Name == ActualSection.Name)
				{
					if (!Matches(*ExpectedSection, ActualSection, Parameters.SectionMatchParameters.bMatchChildrenIfAnyExpected && ExpectedSection->Entries.Num() > 0))
					{
						bAllSucceeded = false;
					}
					else
					{
						// We matched, increment found
						++FoundSectionCount;

						if (Parameters.SectionMatchParameters.bHasSameOrder)
						{
							if (ActualSectionIdx < LastFoundSectionIdx)
							{
								bFoundEntriesInOrder = false;
							}

							LastFoundSectionIdx = ActualSectionIdx;
						}

						break;
					}
				}
			}

			// If the order doesn't matter, we want to search the entire actual menu, not just subsequent items, so reset the index
			if (!Parameters.SectionMatchParameters.bHasSameOrder)
			{
				ActualSectionIdx = 0;
			}
		}

		if (!Parameters.SectionMatchParameters.bHasAllItems)
		{
			// All expected sections were found - success!
			bAllSucceeded = (Parameters.SectionMatchParameters.bHasSameOrder && bFoundEntriesInOrder)
						&& (FoundSectionCount == ExpectedSectionCount);
		}

		return bAllSucceeded;
	}
}
