// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/AddressSelection.h"
#include "TestAddr.h"
#include <catch2/catch_test_macros.hpp>

using namespace UE::Net::AddressSelection;

TEST_CASE("Net::AddressSelection::Unraced::TheFirstAddressIsChosenWhenNoneIsMeasured", "[Net][AddressSelection]")
{
	FAddressRttTable Table;
	const TArray<TSharedRef<FInternetAddr>> Addresses = { Addr(TEXT("203.0.113.5")), Addr(TEXT("2001:db8::1")) };
	CHECK(ChooseUnracedAddress(Addresses, Table, 10.0) == 0);
}

TEST_CASE("Net::AddressSelection::Unraced::TheAddressWithTheLowestRttIsChosen", "[Net][AddressSelection]")
{
	FAddressRttTable Table;
	const TArray<TSharedRef<FInternetAddr>> Addresses = { Addr(TEXT("203.0.113.5")), Addr(TEXT("2001:db8::1")), Addr(TEXT("203.0.113.6")) };
	// A measured address beats an unmeasured one listed before it.
	Table.PushMinRtt(*Addresses[1], 0.050, 10.0, 10.0);
	CHECK(ChooseUnracedAddress(Addresses, Table, 11.0) == 1);
	Table.PushMinRtt(*Addresses[2], 0.030, 10.0, 10.0);
	CHECK(ChooseUnracedAddress(Addresses, Table, 11.0) == 2);
	// An address with a lower round-trip time beats it from earlier in the list.
	Table.PushMinRtt(*Addresses[0], 0.020, 10.0, 10.0);
	CHECK(ChooseUnracedAddress(Addresses, Table, 11.0) == 0);
}

TEST_CASE("Net::AddressSelection::Unraced::ADemotedAddressIsSkipped", "[Net][AddressSelection]")
{
	FAddressRttTable Table;
	const TArray<TSharedRef<FInternetAddr>> Addresses = { Addr(TEXT("203.0.113.5")), Addr(TEXT("2001:db8::1")), Addr(TEXT("203.0.113.6")) };
	Table.Demote(*Addresses[0], 10.0, 10.0);
	CHECK(ChooseUnracedAddress(Addresses, Table, 11.0) == 1);
	// A measured address that was demoted afterwards loses to an unmeasured one.
	Table.PushMinRtt(*Addresses[1], 0.030, 10.0, 10.0);
	Table.Demote(*Addresses[1], 11.0, 11.0);
	CHECK(ChooseUnracedAddress(Addresses, Table, 12.0) == 2);
}

TEST_CASE("Net::AddressSelection::Unraced::TheFirstAddressIsChosenWhenAllAreDemoted", "[Net][AddressSelection]")
{
	FAddressRttTable Table;
	const TArray<TSharedRef<FInternetAddr>> Addresses = { Addr(TEXT("203.0.113.5")), Addr(TEXT("2001:db8::1")) };
	Table.Demote(*Addresses[0], 10.0, 10.0);
	Table.Demote(*Addresses[1], 10.0, 10.0);
	CHECK(ChooseUnracedAddress(Addresses, Table, 11.0) == 0);
}
