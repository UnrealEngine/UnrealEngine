// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#include "VersePredictsTesting.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"

UWorld* GWorld{nullptr};
static Verse::Predicts::Testing::ETestMode GTestMode{};

struct FFrankenTestEnv final
{
	FFrankenTestEnv() = default;
	~FFrankenTestEnv() = default;
	FFrankenTestEnv(const FFrankenTestEnv&) = delete;
	FFrankenTestEnv& operator=(const FFrankenTestEnv&) = delete;

	TUniquePtr<IFileHandle> ClientPredictsDataInbox;
	TUniquePtr<IFileHandle> ClientNameToObjectIDMappingInbox;
	FString ClientInboxPath;

	TMap<FUtf8String, int64> NameToObjectID;

	bool IsValid() const
	{
		switch (GTestMode)
		{
			using enum Verse::Predicts::Testing::ETestMode;
		case ServerAndClient:
			return true;
		case ServerOnly:
		case ClientOnly:
			return !ClientInboxPath.IsEmpty()
				&& ClientPredictsDataInbox != nullptr
				&& ClientNameToObjectIDMappingInbox != nullptr;
		default:
			return false;
		}
	}

	bool ClientRead(IFileHandle& File, void* Data, int64 Size, bool bChecked = true)
	{
		const bool Ok = File.Read(static_cast<uint8*>(Data), Size);
		check(!bChecked || Ok);
		return Ok;
	}

	void ClientWrite(IFileHandle& File, const void* Data, int64 Size)
	{
		const bool Ok = File.Write(static_cast<const uint8*>(Data), Size);
		check(Ok);
	}
};

class FVersePredictsTestingModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		check(!GWorld);
		GWorld = NewObject<UWorld>();
		GWorld->AddToRoot();
	}

	virtual void ShutdownModule() override
	{
	}

	void FrankenSetup(bool bFrankenClient, const FString& ClientInboxPath)
	{
		using ETestMode = Verse::Predicts::Testing::ETestMode;

		TestEnv.ClientInboxPath = ClientInboxPath;
		GTestMode = bFrankenClient ? ETestMode::ClientOnly : ETestMode::ServerOnly;
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

		TestEnv.ClientPredictsDataInbox = TUniquePtr<IFileHandle>{
			bFrankenClient ? PlatformFile.OpenRead(*ClientInboxPath) : PlatformFile.OpenWrite(*ClientInboxPath)};

		const FString ClientNameToIDMappingInboxPath = ClientInboxPath + "_name_to_id_mapping";
		TestEnv.ClientNameToObjectIDMappingInbox = TUniquePtr<IFileHandle>{
			bFrankenClient
			? PlatformFile.OpenRead(*ClientNameToIDMappingInboxPath)
			: PlatformFile.OpenWrite(*ClientNameToIDMappingInboxPath)
		};

		check(TestEnv.IsValid());
	}

	static FVersePredictsTestingModule& Get()
	{
		FVersePredictsTestingModule* VerseModule;
		UE_AUTORTFM_OPEN{
			VerseModule = &FModuleManager::LoadModuleChecked<FVersePredictsTestingModule>(TEXT("VersePredictsTesting"));
		};
		return *VerseModule;
	}

	FFrankenTestEnv TestEnv;
};

IMPLEMENT_MODULE(FVersePredictsTestingModule, VersePredictsTesting)

namespace Verse::Predicts::Testing
{
int32 NodeID{0};
bool bUseReachabilityBasedReplication{false};
bool bClientAborted{false};
double ClientExecutionTimeOverrideSeconds{-1.0};
bool bCircuitBreakerWarnOnly{false};

FVersePredictsTestingModule& TestingModule()
{
	return FVersePredictsTestingModule::Get();
}

FFrankenTestEnv& TestEnv()
{
	return TestingModule().TestEnv;
}

ETestMode GetTestMode()
{
	return GTestMode;
}

FString TestModeString()
{
	switch (GTestMode)
	{
	case ETestMode::ServerAndClient:
		return TEXT("");
	case ETestMode::ServerOnly:
		return TEXT("FRANKEN-SERVER ");
	case ETestMode::ClientOnly:
		return TEXT("FRANKEN-CLIENT ");
	default:
		return TEXT("");
	}
}

void FrankenSetup(bool bFrankenClient, const FString& ClientInboxPath)
{
	TestingModule().FrankenSetup(bFrankenClient, ClientInboxPath);
}

bool IsFrankenTest()
{
	return GTestMode != ETestMode::ServerAndClient;
}

bool IsFrankenClient()
{
	return GTestMode == ETestMode::ClientOnly;
}

bool IsFrankenServer()
{
	return GTestMode == ETestMode::ServerOnly;
}

void SetNameOfObjectWithID(const FUtf8StringView& NameView, int64 SelfID)
{
	check(!NameView.IsEmpty());
	if (!IsFrankenClient())
	{
		FUtf8String Name{NameView};
		checkf(!IsFrankenTest() || !TestEnv().NameToObjectID.Contains(Name),
			   TEXT("test env obj<->name mappings must be unique; `%hs` already exists."),
			   *Name);
		TestEnv().NameToObjectID.Add(Name, SelfID);
	}
	if (IsFrankenServer())
	{
		AutoRTFM::OnCommit([Name = FUtf8String{NameView}, SelfID = SelfID]
		{
			int64 NameLen = Name.Len();
			TestEnv().ClientWrite(*TestEnv().ClientNameToObjectIDMappingInbox, &NameLen, sizeof(NameLen));
			TestEnv().ClientWrite(*TestEnv().ClientNameToObjectIDMappingInbox, &Name[0], NameLen);
			TestEnv().ClientWrite(*TestEnv().ClientNameToObjectIDMappingInbox, &SelfID, sizeof(SelfID));
		});
	}
}

int64 FindIDOfObjectNamed(const FUtf8StringView& NameView)
{
	check(!(IsFrankenClient() && !NodeID));

	if (IsFrankenClient())
	{
		for (;;)
		{
			int64 NameLen;
			if (!TestEnv().ClientRead(*TestEnv().ClientNameToObjectIDMappingInbox, &NameLen, sizeof(NameLen), /* bChecked = */ false))
			{
				break;
			}

			TArray<UTF8CHAR> NameChars;
			check(NameLen > 0);
			NameChars.SetNumUninitialized(NameLen);
			TestEnv().ClientRead(*TestEnv().ClientNameToObjectIDMappingInbox, &NameChars[0], NameLen);

			int64 SelfID{0};
			TestEnv().ClientRead(*TestEnv().ClientNameToObjectIDMappingInbox, &SelfID, sizeof(SelfID));
			check(SelfID != 0);

			TestEnv().NameToObjectID.Add(FUtf8String{FUtf8StringView{&NameChars[0], NameChars.Num()}}, SelfID);
		}
	}

	if (const int64* SelfID = TestEnv().NameToObjectID.Find(FUtf8String{NameView}))
	{
		return *SelfID;
	}

	return 0;
}

void ClientRead(TArray<uint8>& Data)
{
	int64 Size{0};
	TestEnv().ClientRead(*TestEnv().ClientPredictsDataInbox, &Size, sizeof(Size));
	Data.SetNumUninitialized(Size);
	TestEnv().ClientRead(*TestEnv().ClientPredictsDataInbox, &Data[0], Size);
}

void ClientWrite(const TArray<uint8>& Data)
{
	check(!Data.IsEmpty());
	AutoRTFM::OnCommit([Data = Data]
	{
		int64 Size = Data.Num();
		TestEnv().ClientWrite(*TestEnv().ClientPredictsDataInbox, &Size, sizeof(Size));
		TestEnv().ClientWrite(*TestEnv().ClientPredictsDataInbox, &Data[0], Size);
	});
}

bool ClientReadReplicationSignal()
{
	TArray<uint8> Signal;
	ClientRead(Signal);
	check(Signal.Num() == 1);
	return Signal[0] == 1;
}

void ClientWriteReplicationSignal(bool Value)
{
	TArray<uint8> Signal;
	Signal.Add(Value);
	ClientWrite(Signal);
}

}
