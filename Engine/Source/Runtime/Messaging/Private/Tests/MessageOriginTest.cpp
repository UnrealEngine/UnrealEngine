// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "IMessageContext.h"
#include "MessageOrigin.h"
#include "Misc/DateTime.h"
#include "Templates/SharedPointer.h"

namespace UE::Messaging::MessageOriginTest::Private
{
	/** A context whose sender-controlled fields all look local, so only the origin data decides the result. */
	class FFakeContext : public IMessageContext
	{
	public:

		FFakeContext(const TSharedPtr<IMessageContext, ESPMode::ThreadSafe>& InOriginalContext)
			: OriginalContext(InOriginalContext)
		{
		}

		//~ Begin IMessageContext interface
		virtual const TMap<FName, FString>& GetAnnotations() const override { return Annotations; }
		virtual TSharedPtr<IMessageAttachment, ESPMode::ThreadSafe> GetAttachment() const override { return nullptr; }
		virtual const FDateTime& GetExpiration() const override { return Time; }
		virtual const void* GetMessage() const override { return nullptr; }
		virtual const TWeakObjectPtr<UScriptStruct>& GetMessageTypeInfo() const override { return TypeInfo; }
		virtual TSharedPtr<IMessageContext, ESPMode::ThreadSafe> GetOriginalContext() const override { return OriginalContext; }
		virtual const TArray<FMessageAddress>& GetRecipients() const override { return Recipients; }
		virtual EMessageScope GetScope() const override { return EMessageScope::Process; }
		virtual EMessageFlags GetFlags() const override { return EMessageFlags::None; }
		virtual const FMessageAddress& GetSender() const override { return Address; }
		virtual const FMessageAddress& GetForwarder() const override { return Address; }
		virtual ENamedThreads::Type GetSenderThread() const override { return ENamedThreads::AnyThread; }
		virtual const FDateTime& GetTimeForwarded() const override { return Time; }
		virtual const FDateTime& GetTimeSent() const override { return Time; }
		//~ End IMessageContext interface

	private:

		TSharedPtr<IMessageContext, ESPMode::ThreadSafe> OriginalContext;
		TMap<FName, FString> Annotations;
		TWeakObjectPtr<UScriptStruct> TypeInfo;
		TArray<FMessageAddress> Recipients;
		FMessageAddress Address;
		FDateTime Time;
	};

	/** A context as a transport hands it to the bus, reporting the peer address it was received from. */
	class FTransportContext : public FFakeContext
	{
	public:

		FTransportContext(bool bInReceivedOverLoopback, const TSharedPtr<IMessageContext, ESPMode::ThreadSafe>& InOriginalContext = nullptr)
			: FFakeContext(InOriginalContext)
			, bReceivedOverLoopback(bInReceivedOverLoopback)
		{
		}

		virtual bool IsReceivedOverLoopback() const override { return bReceivedOverLoopback; }

	private:

		bool bReceivedOverLoopback;
	};

	using FContextPtr = TSharedPtr<IMessageContext, ESPMode::ThreadSafe>;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMessageOriginTest, "System.Messaging.MessageOrigin", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMessageOriginTest::RunTest(const FString& Parameters)
{
	using namespace UE::Messaging::MessageOriginTest::Private;

	// The bus wraps a transport's context in a forwarded context whose original is the transport's own.
	const FContextPtr LoopbackTransport = MakeShared<FTransportContext, ESPMode::ThreadSafe>(true);
	const FContextPtr NetworkTransport = MakeShared<FTransportContext, ESPMode::ThreadSafe>(false);
	const FContextPtr LoopbackButForwarded = MakeShared<FTransportContext, ESPMode::ThreadSafe>(true, MakeShared<FFakeContext, ESPMode::ThreadSafe>(nullptr));

	TestTrue(TEXT("NotForwardedAccepted"), UE::Messaging::IsSentFromLocalHost(FFakeContext(nullptr)));
	TestTrue(TEXT("ForwardedLoopbackAccepted"), UE::Messaging::IsSentFromLocalHost(FFakeContext(LoopbackTransport)));
	TestFalse(TEXT("ForwardedNonLoopbackRefused"), UE::Messaging::IsSentFromLocalHost(FFakeContext(NetworkTransport)));
	TestFalse(TEXT("DoubleForwardedRefused"), UE::Messaging::IsSentFromLocalHost(FFakeContext(LoopbackButForwarded)));
	TestFalse(TEXT("DefaultIsNotLoopback"), FFakeContext(nullptr).IsReceivedOverLoopback());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
