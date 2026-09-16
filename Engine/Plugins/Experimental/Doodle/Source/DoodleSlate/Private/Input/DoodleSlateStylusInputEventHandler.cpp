// Copyright Epic Games, Inc. All Rights Reserved.

#include "Input/DoodleSlateStylusInputEventHandler.h"
#include "StylusInputPacket.h"
#include "Features/IModularFeatures.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

bool IsTouchingSurface(const StylusInput::FStylusInputPacket& InPacket)
{
	return InPacket.Type == StylusInput::EPacketType::OnDigitizer || InPacket.Type == StylusInput::EPacketType::StylusDown;
}

FStylusPacket MakePacket(const StylusInput::FStylusInputPacket& InPacket)
{
	return
		{
			.Position = { InPacket.X, InPacket.Y },
			.bTouchingSurface = IsTouchingSurface(InPacket),
		};
}

} // Anonymous namespace
} // Private

FStylusInputEventHandler::~FStylusInputEventHandler()
{
	ReleaseInstance();
}

bool FStylusInputEventHandler::Register(TSharedRef<SWindow> InWindow)
{
	constexpr int32 MaxRegistrationAttempts = 3;

	if (WindowWeak != InWindow)
	{
		// Only one window is tracked at a time, so moving to another releases the current one
		ReleaseInstance();
		WindowWeak = InWindow;
		FailedAttemptCount = 0;
	}
	else if (IsRegistered() || FailedAttemptCount >= MaxRegistrationAttempts)
	{
		return IsRegistered();
	}

	UE::StylusInput::IStylusInputInstance* const NewInstance = StylusInput::CreateInstance(*InWindow);
	if (!NewInstance)
	{
		++FailedAttemptCount;
		return false;
	}

	Instance = NewInstance;

	// TODO: Currently only OnGameThread support.
	// This would also require adding a StylusInput API to check whether Async is supported on an instance to avoid logging an error (e.g. in Wintab)
	if (!NewInstance->AddEventHandler(this, UE::StylusInput::EEventHandlerThread::OnGameThread))
	{
		ReleaseInstance();
		++FailedAttemptCount;
		return false;
	}

	FailedAttemptCount = 0;
	return true;
}

void FStylusInputEventHandler::Unregister(TSharedRef<SWindow> InWindow)
{
	if (WindowWeak == InWindow)
	{
		ReleaseInstance();
		WindowWeak.Reset();
	}
}

void FStylusInputEventHandler::ReleaseInstance()
{
	PendingPackets.Reset();

	UE::StylusInput::IStylusInputInstance* const ReleasedInstance = Instance;
	if (!ReleasedInstance)
	{
		return;
	}

	Instance = nullptr;

	ReleasedInstance->RemoveEventHandler(this);
	StylusInput::ReleaseInstance(ReleasedInstance);
}

void FStylusInputEventHandler::ProcessPackets(TFunctionRef<void(const FStylusPacket&)> InProcessPacketFunc)
{
	const TArray<FStylusPacket> Packets = MoveTemp(PendingPackets);
	PendingPackets.Reset();

	for (const FStylusPacket& Packet : Packets)
	{
		InProcessPacketFunc(Packet);
	}
}

TSharedPtr<SWindow> FStylusInputEventHandler::GetWindow() const
{
	return WindowWeak.Pin();
}

bool FStylusInputEventHandler::IsRegistered() const
{
	return Instance != nullptr;
}

FString FStylusInputEventHandler::GetName()
{
	return TEXT("UE::Doodle::FStylusInputEventHandler");
}

void FStylusInputEventHandler::OnPacket(const UE::StylusInput::FStylusInputPacket& InPacket, UE::StylusInput::IStylusInputInstance* InInstance)
{
	if (Instance == InInstance)
	{
		PendingPackets.Add(Private::MakePacket(InPacket));
	}
}

} // UE::Doodle
