// Copyright Epic Games, Inc. All Rights Reserved.

#include "Network/NetworkMisc.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Internationalization/Text.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

namespace UE::CaptureManager
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FValidateIPv4AddressValidTest, "CaptureManager.CaptureUtils.IPv4.Valid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FValidateIPv4AddressValidTest::RunTest(const FString& InParameters)
{
	const TArray<FString> Addresses = {
		TEXT("0.0.0.0"), TEXT("255.255.255.255"), TEXT("1.2.3.4"),
		TEXT("0.9.10.99"), TEXT("100.199.249.254"), TEXT("192.168.1.255"),
		TEXT("127.0.0.1"), TEXT("127.255.255.255"), TEXT("224.0.0.1"), TEXT("239.255.255.255"),
		TEXT("001.002.003.004"), TEXT("000.000.000.000"), TEXT("01.2.003.004"), TEXT("008.009.010.099")
	};
	for (const FString& Address : Addresses)
	{
		TestFalse(FString::Printf(TEXT("Accept '%s'"), *Address), ValidateIPv4Address(Address).IsSet());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FValidateIPv4AddressInvalidTest, "CaptureManager.CaptureUtils.IPv4.Invalid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FValidateIPv4AddressInvalidTest::RunTest(const FString& InParameters)
{
	auto TestInvalid = [this](const FString& InAddress)
	{
		const TOptional<FText> Error = ValidateIPv4Address(InAddress);
		if (TestTrue(FString::Printf(TEXT("Reject '%s'"), *InAddress), Error.IsSet()))
		{
			TestFalse(TEXT("Invalid syntax supplies a reason"), Error.GetValue().IsEmpty());
		}
	};

	const TArray<FString> Addresses = {
		TEXT(""), TEXT("1"), TEXT("1.2"), TEXT("1.2.3"), TEXT("1.2.3.4.5"),
		TEXT("."), TEXT("..."), TEXT("...."), TEXT(".1.2.3.4"), TEXT("1.2.3.4."),
		TEXT("1..2.3.4"), TEXT("1.2.3.4.."), TEXT("localhost"), TEXT("example.com"),
		TEXT("1.2.3.4:80"), TEXT("1.2.3.4/24"), TEXT("1.2.3.4suffix"),
		TEXT("::1"), TEXT("2001:db8::1"), TEXT("::ffff:1.2.3.4"), TEXT("[1.2.3.4]"),
		TEXT("1\uFF0E2.3.4"), TEXT("1.2.3.4\n"), TEXT("1.2.3.4\r\n")
	};
	for (const FString& Address : Addresses)
	{
		TestInvalid(Address);
	}

	// Exercise each octet position, including forms that permissive integer conversion accepts.
	const TArray<FString> InvalidOctets = {
		TEXT(""), TEXT("256"), TEXT("999"), TEXT("0000"), TEXT("0255"), TEXT("1234"),
		TEXT("2147483648"), TEXT("4294967296"), TEXT("999999999999999999999999999999"),
		TEXT("+1"), TEXT("-0"), TEXT("-1"), TEXT("+0"), TEXT("1+"), TEXT("1-"),
		TEXT(" 1"), TEXT("1 "), TEXT("1 2"), TEXT("\t1"), TEXT("1\t"), TEXT("\n1"), TEXT("1\r"),
		TEXT("\u00A01"), TEXT("\u0661"), TEXT("\uFF11"), TEXT("1\u0662"),
		TEXT("a"), TEXT("1x"), TEXT("x1"), TEXT("0x1"), TEXT("1e0")
	};
	for (const FString& Octet : InvalidOctets)
	{
		for (int32 OctetIndex = 0; OctetIndex < 4; ++OctetIndex)
		{
			TArray<FString> Components = { TEXT("1"), TEXT("2"), TEXT("3"), TEXT("4") };
			Components[OctetIndex] = Octet;
			TestInvalid(FString::Join(Components, TEXT(".")));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FValidateIPv4AddressEmbeddedNullTest, "CaptureManager.CaptureUtils.IPv4.EmbeddedNull",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FValidateIPv4AddressEmbeddedNullTest::RunTest(const FString& InParameters)
{
	// Replace rather than construct from a null-terminated literal, preserving the full FString length.
	const FString AddressTemplate = TEXT("1.2.3.4");
	for (int32 CharacterIndex = 0; CharacterIndex < AddressTemplate.Len(); ++CharacterIndex)
	{
		FString Address = AddressTemplate;
		Address[CharacterIndex] = TEXT('\0');
		const TOptional<FText> Error = ValidateIPv4Address(Address);
		if (TestTrue(FString::Printf(TEXT("Reject embedded NUL at index %d"), CharacterIndex), Error.IsSet()))
		{
			TestFalse(TEXT("Embedded NUL supplies a reason"), Error.GetValue().IsEmpty());
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FResolveHostnameIPv4Test, "CaptureManager.CaptureUtils.ResolveHostname.IPv4",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FResolveHostnameIPv4Test::RunTest(const FString& InParameters)
{
	// The resolved address feeds FIPv4Endpoint, so it must be IPv4 even where IPv6 resolves first, as localhost can
	const TOptional<FString> Localhost = ResolveHostname(TEXT("localhost"));
	if (TestTrue(TEXT("Resolve 'localhost'"), Localhost.IsSet()))
	{
		TestFalse(FString::Printf(TEXT("'localhost' resolves to IPv4, got '%s'"), *Localhost.GetValue()), ValidateIPv4Address(Localhost.GetValue()).IsSet());
	}

	const TOptional<FString> IPv4Literal = ResolveHostname(TEXT("127.0.0.1"));
	TestTrue(TEXT("Keep an IPv4 literal"), IPv4Literal.IsSet() && IPv4Literal.GetValue() == TEXT("127.0.0.1"));

	// The literal only parses, and so warns, when the socket subsystem accepts IPv6
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (SocketSubsystem && SocketSubsystem->GetAddressFromString(TEXT("::1")).IsValid())
	{
		AddExpectedMessage(TEXT("is not supported, use an IPv4 address or a hostname"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	}
	TestFalse(TEXT("Reject an IPv6 literal"), ResolveHostname(TEXT("::1")).IsSet());

	const TOptional<FString> LocalIpAddress = GetLocalIpAddress();
	if (LocalIpAddress.IsSet())
	{
		TestFalse(FString::Printf(TEXT("Local address is IPv4, got '%s'"), *LocalIpAddress.GetValue()), ValidateIPv4Address(LocalIpAddress.GetValue()).IsSet());
	}
	return true;
}

} // namespace UE::CaptureManager

#endif // WITH_DEV_AUTOMATION_TESTS
