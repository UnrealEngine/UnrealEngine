// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LiveLinkFaceSourceSettings.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "LiveLinkFaceSource.h"
#include "Interfaces/IPv4/IPv4Address.h"
#include "Misc/AutomationTest.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiveLinkFaceLocalAddressSyntaxTest, "MetaHuman.LiveLinkFace.LocalAddress.Syntax",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiveLinkFaceLocalAddressSyntaxTest::RunTest(const FString& InParameters)
{
	TOptional<FIPv4Address> ParsedAddress;
	FText Error = FText::FromString(TEXT("Previous error"));
	TestTrue(TEXT("Unset input validates successfully"), ULiveLinkFaceSourceSettings::ValidateLocalAddress(NullOpt, ParsedAddress, Error));
	TestFalse(TEXT("Unset input leaves the parsed address unset"), ParsedAddress.IsSet());
	TestTrue(TEXT("Successful validation clears the error"), Error.IsEmpty());

	// Representative integration cases
	const TArray<FString> InvalidAddresses = {
		TEXT(""), TEXT(" "), TEXT("localhost"), TEXT("::1"), TEXT("10.1.2.3:14785"),
		TEXT("10.1.2"), TEXT("10.1.2.3.4"), TEXT("10..2.3"), TEXT(".1.2.3"), TEXT("10.1.2."),
		TEXT("10.a.2.3"), TEXT("10.1x.2.3"), TEXT("10.-1.2.3"), TEXT("10.+1.2.3"), TEXT("10.-0.2.3"), TEXT("10.0001.2.3"),
		TEXT(" 10.1.2.3"), TEXT("10.1.2.3 "), TEXT("10.1.2.3\n"), TEXT("10.1. 2.3"),
		TEXT("256.1.2.3"), TEXT("10.256.2.3"), TEXT("10.1.256.3"), TEXT("10.1.2.256"),
		TEXT("4294967296.1.2.3"), TEXT("0.0.0.0"), TEXT("127.0.0.1"), TEXT("127.42.1.2")
	};
	for (const FString& Address : InvalidAddresses)
	{
		TestFalse(FString::Printf(TEXT("Reject '%s'"), *Address), ULiveLinkFaceSourceSettings::ParseLocalAddress(Address, ParsedAddress, Error));
		TestFalse(TEXT("Invalid input produces no parsed address"), ParsedAddress.IsSet());
		TestFalse(TEXT("Invalid input supplies a reason"), Error.IsEmpty());
	}

	const TArray<FString> ValidAddresses = { TEXT("10.0.0.1"), TEXT("192.168.1.255"), TEXT("1.2.3.4") };
	for (const FString& Address : ValidAddresses)
	{
		if (TestTrue(TEXT("Valid syntax parses without querying adapters"), ULiveLinkFaceSourceSettings::ParseLocalAddress(Address, ParsedAddress, Error))
			&& TestTrue(TEXT("Explicit address is set"), ParsedAddress.IsSet()))
		{
			TestEqual(TEXT("Parsed address matches selection"), ParsedAddress.GetValue().ToString(), Address);
		}
	}

	if (TestTrue(TEXT("Leading zeros parse as decimal"), ULiveLinkFaceSourceSettings::ParseLocalAddress(FString(TEXT("010.008.009.001")), ParsedAddress, Error))
		&& TestTrue(TEXT("Leading-zero address is set"), ParsedAddress.IsSet()))
	{
		TestEqual(TEXT("Parsed address uses decimal octets"), ParsedAddress.GetValue().ToString(), FString(TEXT("10.8.9.1")));
	}

	TestTrue(TEXT("Unset input validates after parsing an explicit address"), ULiveLinkFaceSourceSettings::ValidateLocalAddress(NullOpt, ParsedAddress, Error));
	TestFalse(TEXT("Unset input clears the previously parsed address"), ParsedAddress.IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiveLinkFaceLocalAddressPersistenceTest, "MetaHuman.LiveLinkFace.LocalAddress.Persistence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiveLinkFaceLocalAddressPersistenceTest::RunTest(const FString& InParameters)
{
	const TArray<TOptional<FString>> Selections = { NullOpt, FString(), FString(TEXT("192.0.2.42")) };
	for (const TOptional<FString>& Selection : Selections)
	{
		ULiveLinkFaceSourceSettings* Settings = NewObject<ULiveLinkFaceSourceSettings>();
		Settings->ConnectionString = TEXT("192.0.2.1:14785");
		Settings->SetLocalAddress(Selection);

		// Live Link duplicates the settings object when capturing and restoring source presets.
		FLiveLinkSourcePreset Preset;
		Preset.Settings = DuplicateObject<ULiveLinkSourceSettings>(Settings, GetTransientPackage());
		ULiveLinkFaceSourceSettings* RestoredSettings = CastChecked<ULiveLinkFaceSourceSettings>(
			DuplicateObject<ULiveLinkSourceSettings>(Preset.Settings, GetTransientPackage()));
		TestTrue(TEXT("Preset settings duplication preserves optional state and value"), RestoredSettings->GetLocalAddress() == Selection);

		TArray<uint8> Bytes;
		FObjectWriter Writer(RestoredSettings, Bytes);
		ULiveLinkFaceSourceSettings* LoadedSettings = NewObject<ULiveLinkFaceSourceSettings>();
		FObjectReader Reader(LoadedSettings, Bytes);
		TestFalse(TEXT("Settings serialization succeeds"), Writer.IsError() || Reader.IsError());
		TestTrue(TEXT("Settings serialization preserves optional state and value"), LoadedSettings->GetLocalAddress() == Selection);

		LoadedSettings->Init(nullptr, LoadedSettings->ConnectionString);
		TestTrue(TEXT("Initialization preserves the restored local selection"), LoadedSettings->GetLocalAddress() == Selection);
		TestEqual(TEXT("Remote address still comes from the connection string"), LoadedSettings->GetAddress(), FString(TEXT("192.0.2.1")));
		TestEqual(TEXT("Connection string contains only remote address and port"), LoadedSettings->ConnectionString, FString(TEXT("192.0.2.1:14785")));
	}

	ULiveLinkFaceSourceSettings* LegacySettings = NewObject<ULiveLinkFaceSourceSettings>();
	LegacySettings->Init(nullptr, TEXT("192.0.2.1:14785"));
	TestFalse(TEXT("GetLocalAddress is unset by default and remains unset after initialization"), LegacySettings->GetLocalAddress().IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiveLinkFaceLocalAddressConnectionRejectionTest, "MetaHuman.LiveLinkFace.LocalAddress.ConnectionRejection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiveLinkFaceLocalAddressConnectionRejectionTest::RunTest(const FString& InParameters)
{
	ULiveLinkFaceSourceSettings* Settings = NewObject<ULiveLinkFaceSourceSettings>();
	Settings->SetLocalAddress(FString());
	Settings->ConnectionString = TEXT("192.0.2.1:14785");
	TSharedRef<FLiveLinkFaceSource> Source = MakeShared<FLiveLinkFaceSource>(Settings->ConnectionString);
	AddExpectedErrorPlain(TEXT("Local Address is invalid"), EAutomationExpectedErrorFlags::Contains, 2);

	// Preset initialization bypasses RequestConnect. It must reject before touching a Live Link client.
	Source->InitializeSettings(Settings);
	TestFalse(TEXT("Manual request reports setup rejection"), Settings->RequestConnect());
	TestTrue(TEXT("Rejection does not reset a set-empty selection"), Settings->GetLocalAddress().IsSet());
	TestTrue(TEXT("Rejected selection is still empty"), Settings->GetLocalAddress().GetValue().IsEmpty());
	TestEqual(TEXT("Rejection does not rewrite the connection string"), Settings->ConnectionString, FString(TEXT("192.0.2.1:14785")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
