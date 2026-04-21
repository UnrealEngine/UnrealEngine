// Copyright Epic Games, Inc. All Rights Reserved.
#ifndef ENABLE_LINUX_UE_KERNEL_TOOLS
#define ENABLE_LINUX_UE_KERNEL_TOOLS 0
#endif
#if ENABLE_LINUX_UE_KERNEL_TOOLS

#include "Logging/LogMacros.h"
DEFINE_LOG_CATEGORY_STATIC(LogLinuxUEKernelTools, Log, Log);

#include "LinuxUEKernelToolsShared.h"

#include "HAL/PlatformProcess.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Misc/SingleThreadRunnable.h"

namespace LinuxUEKernelToolsClient
{
	TAutoConsoleVariable<bool> CVarEnableLinuxKernelToolsIPC(
		TEXT("Linux.EnableLinuxKernelToolsIPC"),
		true,
		TEXT("If true, UELinuxKernelToolsConnection_Init() will create an FLinuxUEKernelToolsClient and read events from LinuxUEKernelTools"),
		ECVF_Default);

	TAutoConsoleVariable<FString> CVarLinuxKernelToolsIPCBasePath(
		TEXT("Linux.LinuxKernelToolsIPCBasePath"),
		"/tmp/LinuxUEKernelTools",
		TEXT("Directory path where Linux kernel tools unix domain sockets will be created"),
		ECVF_Default);
}


struct LinuxUEKernelToolsIPCReceiver : public LinuxUEKernelToolsIPC
{
	sockaddr_un Address;

	LinuxUEKernelToolsIPCReceiver(const char* InBasePath)
		: LinuxUEKernelToolsIPC()
		, Address()
	{
		if (Fd != INVALID_FD)
		{
			fcntl(Fd, F_SETFL, O_NONBLOCK);

			FillSockAddrUn(&Address, InBasePath, getpid());

			// ensure the base dir exists
			if (mkdir(InBasePath, S_IRWXU) && errno != EEXIST)
			{
				UE_LOG(LogLinuxUEKernelTools, Error, TEXT("mkdir call failed, errno = %i (%hs)"), errno,
					   strerror(errno));
			}

			UE_LOG(LogLinuxUEKernelTools, Verbose, TEXT("Binding to %hs"), Address.sun_path);
			if (bind(Fd, (const struct sockaddr *) &Address, sizeof(Address)) != 0)
			{
				UE_LOG(LogLinuxUEKernelTools, Error, TEXT("Failed to bind socket AF_UNIX, errno = %i (%hs)"), errno,
					   strerror(errno));
			}
		}
	}

	~LinuxUEKernelToolsIPCReceiver()
	{
		unlink(Address.sun_path);
	}

	int Receive(BPFEvent* EventBuffer, size_t MaxEventCount)
	{
		if (Fd != INVALID_FD && EventBuffer != nullptr && MaxEventCount)
		{
			const int BytesReceived = recvfrom(Fd, EventBuffer, MaxEventCount * sizeof(BPFEvent), 0, nullptr, nullptr);
			return BytesReceived / sizeof(BPFEvent);
		}
		return 0;
	}
};

class FLinuxUEKernelToolsClient : public FRunnable, public FSingleThreadRunnable
{
public:
	FLinuxUEKernelToolsClient()
		: StopTaskCounter(0)
		, IPC(StringCast<ANSICHAR>(*LinuxUEKernelToolsClient::CVarLinuxKernelToolsIPCBasePath.GetValueOnGameThread()).Get())
		, PageSize(getpagesize())
	{
		UE_LOG(LogLinuxUEKernelTools, Log, TEXT("Creating FLinuxUEKernelToolsClient"));
	}

	virtual bool Init() override
	{
		return IPC.Fd != INVALID_FD;
	}

	virtual uint32 Run() override
	{
		while (StopTaskCounter.GetValue() == 0)
		{
			const int EventCount = IPC.Receive(EventBuffer, LinuxUEKernelToolsIPC::MAX_EVENTS_PER_PACKET);
			for (int I = 0; I < EventCount; ++I)
			{
				HandleEvent(EventBuffer[I]);
			}
			if (EventCount < LinuxUEKernelToolsIPC::MAX_EVENTS_PER_PACKET)
			{
				FPlatformProcess::Sleep(0.01f);
			}
		}

		return 0;
	}

	virtual void Tick() override
	{
		while (true)
		{
			const int EventCount = IPC.Receive(EventBuffer, LinuxUEKernelToolsIPC::MAX_EVENTS_PER_PACKET);
			for (int I = 0; I < EventCount; ++I)
			{
				HandleEvent(EventBuffer[I]);
			}
			if (EventCount < LinuxUEKernelToolsIPC::MAX_EVENTS_PER_PACKET)
			{
				break;
			}
		}
	}

	virtual void Stop() override
	{
		StopTaskCounter.Increment();
	}

	virtual class FSingleThreadRunnable* GetSingleThreadInterface() override { return this; }

private:
	FThreadSafeCounter StopTaskCounter;
	LinuxUEKernelToolsIPCReceiver IPC;
	size_t PageSize;
	BPFEvent EventBuffer[LinuxUEKernelToolsIPC::MAX_EVENTS_PER_PACKET];

	void HandleEvent(const BPFEvent& Event)
	{
		switch (Event.Type)
		{
			case BPFEventCOW:
				FPlatformMemory::IncSharedMemoryCOWBytes(PageSize);
				break;
			default:
				break;
		}
	}
};

static FRunnableThread* ClientThread;

void UELinuxKernelToolsConnection_Init()
{
	if (!LinuxUEKernelToolsClient::CVarEnableLinuxKernelToolsIPC.GetValueOnGameThread())
	{
		return;
	}

	ensure(ClientThread == nullptr);

	ClientThread = FRunnableThread::Create(new FLinuxUEKernelToolsClient(), TEXT("FLinuxUEKernelToolsClient"), 0, TPri_Normal);
}
#else
void UELinuxKernelToolsConnection_Init()
{
	// no-op
}
#endif