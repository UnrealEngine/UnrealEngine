// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Mass/EntityHandle.h"
#include "MassSignalTypes.h"
#include "UObject/NameTypes.h"

namespace MassSignalNameLookupTests
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassSignalNameLookupFlagsTest, "System.Engine.Mass.MassSignals.NameLookup.Flags"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassSignalNameLookupFlagsTest::RunTest(const FString& Parameters)
{
	const FName MovedName("MassSignalNameLookupTestMoved");
	const FName RecoloredName("MassSignalNameLookupTestRecolored");
	const FName NeverRaisedName("MassSignalNameLookupTestNeverRaised");
	const FMassEntityHandle MovedEntity(1, 1);
	const FMassEntityHandle MovedAndRecoloredEntity(2, 1);
	const FMassEntityHandle QuietEntity(3, 1);

	FMassSignalNameLookup Lookup;
	UTEST_EQUAL(TEXT("A name is unknown before any entity raised it"), Lookup.FindSignalFlag(MovedName), static_cast<uint64>(0));

	UTEST_EQUAL(TEXT("An empty lookup registers no flag"), Lookup.GetRegisteredSignalFlags(), static_cast<uint64>(0));

	const uint64 MovedFlag = Lookup.GetOrAddSignalName(MovedName);
	UTEST_EQUAL(TEXT("One registered name is the whole registered mask"), Lookup.GetRegisteredSignalFlags(), MovedFlag);
	const uint64 RecoloredFlag = Lookup.GetOrAddSignalName(RecoloredName);
	UTEST_EQUAL(TEXT("The registered mask holds every registered name"), Lookup.GetRegisteredSignalFlags(), MovedFlag | RecoloredFlag);
	Lookup.AddSignalToEntity(MovedEntity, MovedFlag);
	Lookup.AddSignalToEntity(MovedAndRecoloredEntity, MovedFlag);
	Lookup.AddSignalToEntity(MovedAndRecoloredEntity, RecoloredFlag);

	UTEST_EQUAL(TEXT("A registered name finds the flag it was registered with"), Lookup.FindSignalFlag(MovedName), MovedFlag);
	UTEST_EQUAL(TEXT("A name that was never registered reads as no flag"), Lookup.FindSignalFlag(NeverRaisedName), static_cast<uint64>(0));
	UTEST_EQUAL(TEXT("Finding a name does not register it"), Lookup.GetRegisteredSignalFlags(), MovedFlag | RecoloredFlag);

	UTEST_EQUAL(TEXT("An entity with one signal carries that flag alone"), Lookup.GetSignalFlagsForEntity(MovedEntity), MovedFlag);
	UTEST_EQUAL(TEXT("An entity with two signals carries both flags"), Lookup.GetSignalFlagsForEntity(MovedAndRecoloredEntity), MovedFlag | RecoloredFlag);
	UTEST_EQUAL(TEXT("An entity that raised nothing reads as no flag"), Lookup.GetSignalFlagsForEntity(QuietEntity), static_cast<uint64>(0));

	TArray<FName> Names;
	Lookup.GetSignalsForEntity(MovedAndRecoloredEntity, Names);
	UTEST_EQUAL(TEXT("The bitmask and the name list agree on the signal count"), Names.Num(), 2);

	Lookup.Reset();
	UTEST_EQUAL(TEXT("A reset forgets the names"), Lookup.FindSignalFlag(MovedName), static_cast<uint64>(0));
	UTEST_EQUAL(TEXT("A reset empties the registered mask"), Lookup.GetRegisteredSignalFlags(), static_cast<uint64>(0));
	UTEST_EQUAL(TEXT("A reset forgets the entities"), Lookup.GetSignalFlagsForEntity(MovedEntity), static_cast<uint64>(0));

	const FName FillName("MassSignalNameLookupTestFill");
	uint64 LastFlag = 0;
	for (int32 NameIndex = 0; NameIndex < FMassSignalNameLookup::MaxSignalNames; ++NameIndex)
	{
		LastFlag = Lookup.GetOrAddSignalName(FName(FillName, NameIndex + 1));
	}
	UTEST_EQUAL(TEXT("The last name of a full lookup takes the top bit"), LastFlag, 1ULL << (FMassSignalNameLookup::MaxSignalNames - 1));
	UTEST_EQUAL(TEXT("A full lookup registers every bit"), Lookup.GetRegisteredSignalFlags(), ~0ULL);
	UTEST_EQUAL(TEXT("A full lookup refuses one more name"), Lookup.GetOrAddSignalName(NeverRaisedName), static_cast<uint64>(0));
	UTEST_EQUAL(TEXT("A refused name reads as no flag"), Lookup.FindSignalFlag(NeverRaisedName), static_cast<uint64>(0));

	return true;
}

} // namespace MassSignalNameLookupTests

#endif // WITH_DEV_AUTOMATION_TESTS
