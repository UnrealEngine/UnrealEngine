// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModelContextProtocolLaunchState.h"

#include "IModelContextProtocolModule.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolSettings.h"

#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Misc/CoreDelegates.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"

namespace UE::ModelContextProtocol::Tests::Private
{
	FLaunchState LaunchState;

	/** Collects LogModelContextProtocol errors from module startup until the launch state is recorded. */
	class FLaunchErrorCapture : public FOutputDevice
	{
	public:
		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			const ELogVerbosity::Type Level = static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask);
			if (Category == LogModelContextProtocol.GetCategoryName() && Level <= ELogVerbosity::Error)
			{
				FScopeLock Lock(&Mutex);
				Errors.Emplace(Message);
			}
		}

		virtual bool CanBeUsedOnAnyThread() const override { return true; }
		virtual bool CanBeUsedOnMultipleThreads() const override { return true; }

		TArray<FString> TakeErrors()
		{
			FScopeLock Lock(&Mutex);
			return MoveTemp(Errors);
		}

	private:
		FCriticalSection Mutex;
		TArray<FString> Errors;
	};
}

const UE::ModelContextProtocol::Tests::FLaunchState& UE::ModelContextProtocol::Tests::GetLaunchState()
{
	return Private::LaunchState;
}

class FModelContextProtocolEditorTestsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Loaded after engine initialization: auto-start has already run, so there is no launch to observe. Specs report this case.
		if (GIsRunning)
		{
			return;
		}

		GLog->AddOutputDevice(&ErrorCapture);
		bCapturingErrors = true;

		// OnPostEngineInit listeners run in no guaranteed order relative to the MCP module's AutoStartServer, so record on the next tick.
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddLambda([this]()
		{
			RecordTickerHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("ModelContextProtocolEditorTests.RecordLaunchState"), 0.0f, [this](float)
			{
				RecordLaunchState();
				RecordTickerHandle.Reset();
				return false;
			});
		});
	}

	virtual void ShutdownModule() override
	{
		if (PostEngineInitHandle.IsValid())
		{
			FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
			PostEngineInitHandle.Reset();
		}
		if (RecordTickerHandle.IsValid())
		{
			FTSTicker::RemoveTicker(RecordTickerHandle);
			RecordTickerHandle.Reset();
		}
		StopCapturingErrors();
	}

private:
	void RecordLaunchState()
	{
		using namespace UE::ModelContextProtocol;

		Tests::FLaunchState& State = Tests::Private::LaunchState;
		State.bAutoStartRequested = ShouldAutoStartServer();
		State.ConfiguredPort = GetServerPortNumber();
		State.ConfiguredUrlPath = GetServerUrlPath();

		if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
		{
			if (FModelContextProtocolServer* Server = Module->GetServer(); Server && Server->IsRunning())
			{
				State.bServerRunning = true;
				State.Port = Server->GetPort();
				State.UrlPath = Server->GetUrlPath();
			}
		}

		State.Errors = ErrorCapture.TakeErrors();
		State.bRecorded = true;
		StopCapturingErrors();
	}

	void StopCapturingErrors()
	{
		if (bCapturingErrors)
		{
			bCapturingErrors = false;
			if (GLog)
			{
				GLog->RemoveOutputDevice(&ErrorCapture);
			}
		}
	}

	UE::ModelContextProtocol::Tests::Private::FLaunchErrorCapture ErrorCapture;
	bool bCapturingErrors = false;
	FDelegateHandle PostEngineInitHandle;
	FTSTicker::FDelegateHandle RecordTickerHandle;
};

IMPLEMENT_MODULE(FModelContextProtocolEditorTestsModule, ModelContextProtocolEditorTests);
