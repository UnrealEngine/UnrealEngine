// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputDebugInstanceDiscovery.h"

#include "Async/Async.h"
#include "Features/IModularFeatures.h"
#include "INetworkMessagingExtension.h"
#include "MessageEndpointBuilder.h"
#include "Misc/App.h"

bool FInputDebugInstanceDiscovery::FInstanceEntry::IsThisProcess() const
{
	return Info.InstanceId == FApp::GetInstanceId();
}

FInputDebugInstanceDiscovery::~FInputDebugInstanceDiscovery()
{
	Shutdown();
}

void FInputDebugInstanceDiscovery::Initialize()
{
	check(IsInGameThread());

	if (Endpoint.IsValid())
	{
		return;
	}

	Endpoint = FMessageEndpoint::Builder(TEXT("FInputDebugInstanceDiscovery"))
		.Handling<FPlayerInputDebuggerServicePong>(this, &FInputDebugInstanceDiscovery::HandlePong)
		.ReceivingOnThread(ENamedThreads::GameThread);

	if (Endpoint.IsValid())
	{
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateSP(this, &FInputDebugInstanceDiscovery::Tick), static_cast<float>(PingIntervalSeconds));
		RefreshNow();
	}
}

void FInputDebugInstanceDiscovery::Shutdown()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	if (Endpoint.IsValid())
	{
		FMessageEndpoint::SafeRelease(Endpoint);
	}

	Instances.Reset();
}

void FInputDebugInstanceDiscovery::RefreshNow()
{
	if (Endpoint.IsValid())
	{
		FPlayerInputDebuggerServicePing* Ping = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerServicePing>();
		Ping->ProtocolVersion = UE::PlayerInputDebugger::ProtocolVersion;
		Endpoint->Publish(Ping);
	}
}

bool FInputDebugInstanceDiscovery::AddStaticEndpoint(const FString& EndpointString)
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	bool bAdded = false;

	const int32 NumExtensions = ModularFeatures.GetModularFeatureImplementationCount(INetworkMessagingExtension::ModularFeatureName);
	for (int32 Index = 0; Index < NumExtensions; ++Index)
	{
		INetworkMessagingExtension* Extension = static_cast<INetworkMessagingExtension*>(
			ModularFeatures.GetModularFeatureImplementation(INetworkMessagingExtension::ModularFeatureName, Index));
		if (Extension && Extension->IsSupportEnabled())
		{
			Extension->AddEndpoint(EndpointString);
			bAdded = true;
		}
	}

	return bAdded;
}

void FInputDebugInstanceDiscovery::AddStaticEndpointAsync(const FString& EndpointString)
{
	check(IsInGameThread());

	TWeakPtr<FInputDebugInstanceDiscovery> WeakThis = AsShared();

	Async(EAsyncExecution::ThreadPool, [EndpointString, WeakThis]()
	{
		// The blocking host lookup happens here, off the game thread; the
		// modular-features registry and AddEndpoint are both internally locked.
		AddStaticEndpoint(EndpointString);

		// Re-ping on the game thread so the freshly added endpoint is queried
		// without waiting for the next periodic tick.
		AsyncTask(ENamedThreads::GameThread, [WeakThis]()
		{
			if (TSharedPtr<FInputDebugInstanceDiscovery> StrongThis = WeakThis.Pin())
			{
				StrongThis->RefreshNow();
			}
		});
	});
}

void FInputDebugInstanceDiscovery::HandlePong(const FPlayerInputDebuggerServicePong& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	const double Now = FPlatformTime::Seconds();

	FInstanceEntry* Entry = Instances.FindByPredicate([&Message](const FInstanceEntry& Existing)
	{
		return Existing.Info.InstanceId == Message.InstanceId;
	});

	bool bChanged = false;
	if (!Entry)
	{
		Entry = &Instances.AddDefaulted_GetRef();
		bChanged = true;
	}
	else
	{
		bChanged = Entry->Info.NumPlayerControllers != Message.NumPlayerControllers
			|| Entry->Info.InstanceName != Message.InstanceName
			|| Entry->ServiceAddress != Context->GetSender();
	}

	Entry->Info = Message;
	Entry->ServiceAddress = Context->GetSender();
	Entry->LastPongTime = Now;

	if (bChanged)
	{
		Instances.Sort([](const FInstanceEntry& A, const FInstanceEntry& B)
		{
			// This process first, then by name for a stable list.
			const bool bALocal = A.IsThisProcess();
			const bool bBLocal = B.IsThisProcess();
			if (bALocal != bBLocal)
			{
				return bALocal;
			}
			return A.Info.InstanceName < B.Info.InstanceName;
		});

		InstancesChangedEvent.Broadcast();
	}
}

bool FInputDebugInstanceDiscovery::Tick(float DeltaTime)
{
	const double Now = FPlatformTime::Seconds();

	const int32 NumRemoved = Instances.RemoveAll([Now](const FInstanceEntry& Entry)
	{
		return (Now - Entry.LastPongTime) > InstanceExpirySeconds;
	});

	if (NumRemoved > 0)
	{
		InstancesChangedEvent.Broadcast();
	}

	RefreshNow();
	return true;
}
