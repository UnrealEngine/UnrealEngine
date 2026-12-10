// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ASDPSDBManifest.h"
#include "ASDUtils.h"
#include "Containers/Array.h"
#include "HAL/FileManager.h"
#include "IO/IoHash.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Setup/CompileInputs.h"
#include "Setup/CompileJobBuilder.h"
#include "ASDFiles/SODBFile.h"

namespace ASDTool
{

class FScopedSODBIdentityFixture
{
public:
	FString Path = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("ASDIdentity"), TEXT(".sodb"));

	~FScopedSODBIdentityFixture()
	{
		IFileManager::Get().Delete(*Path, false, true);
	}

	bool Write(const ASDCore::FApplicationDesc* Identity = nullptr)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		if (!Factory.Initialize())
		{
			return false;
		}
		TRefCountPtr<ID3D12StateObjectDatabase> Database(Factory.CreateDatabase(Path), false);
		if (!Database)
		{
			return false;
		}
		if (!Identity)
		{
			return true;
		}
		D3D12_APPLICATION_DESC Description = {};
		Description.pExeFilename = *Identity->ExeFilename;
		Description.pName = *Identity->AppName;
		Description.pEngineName = *Identity->EngineName;
		Description.Version.Version = Identity->AppVersion;
		Description.EngineVersion.Version = Identity->EngineVersion;
		return SUCCEEDED(Database->SetApplicationDesc(&Description));
	}

private:
	FSODBFactory Factory;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSODBOriginalIdentityTest, "System.ASD.SODB.OriginalIdentity",
	EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FSODBOriginalIdentityTest::RunTest(const FString& Parameters)
{
	FScopedSODBIdentityFixture Fixture;
	ASDCore::FApplicationDesc OriginalIdentity;
	OriginalIdentity.ExeFilename = TEXT("OriginalClient.exe");
	OriginalIdentity.AppName = TEXT("OriginalApp");
	OriginalIdentity.EngineName = TEXT("OriginalEngine5.7");
	OriginalIdentity.AppVersion = 281474976710779;
	OriginalIdentity.EngineVersion = 1407404948324352;
	if (!TestTrue(TEXT("Create an older build's identity"), Fixture.Write(&OriginalIdentity)))
	{
		return false;
	}
	TArray<uint8> OriginalBytes;
	if (!TestTrue(TEXT("Read original fixture bytes"), FFileHelper::LoadFileToArray(OriginalBytes, *Fixture.Path)))
	{
		return false;
	}
	const FIoHash SODBId = FIoHash::HashBuffer(OriginalBytes.GetData(), OriginalBytes.Num());
	const FString LocalExePath = TEXT("C:/CurrentInstall/OriginalClient.exe");
	ASDCore::FApplicationDesc Identity;
	FString Error;
	if (!TestTrue(TEXT("Resolve first publication from the SODB"), ResolveCompileApplicationDesc(Fixture.Path, SODBId, nullptr, LocalExePath, Identity, Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("Original executable name"), Identity.ExeFilename, FString(TEXT("OriginalClient.exe")));
	TestEqual(TEXT("Original application name"), Identity.AppName, FString(TEXT("OriginalApp")));
	TestEqual(TEXT("Original engine name"), Identity.EngineName, FString(TEXT("OriginalEngine5.7")));
	TestEqual(TEXT("Original application version"), Identity.AppVersion, uint64(281474976710779));
	TestEqual(TEXT("Original engine version"), Identity.EngineVersion, uint64(1407404948324352));
	TestEqual(TEXT("Machine-local executable path"), Identity.ExePath, LocalExePath);

	FCompileInputsDesc OriginalInputs;
	OriginalInputs.Identity = Identity;
	FCompileInputsDesc NewToolInputs = OriginalInputs;
	NewToolInputs.Identity.AppVersion = ASDCore::GetDefaultAppVersion();
	NewToolInputs.Identity.EngineVersion = ASDCore::GetDefaultEngineVersion();
	TestNotEqual(TEXT("The test tool has a different identity"), NewToolInputs.Identity.AppVersion, Identity.AppVersion);
	TestNotEqual(TEXT("Tool identity would change compile input hashes"), ComputeCompileInputsId(NewToolInputs), ComputeCompileInputsId(OriginalInputs));

	ASDCore::FASDPSDBManifest Baseline;
	Baseline.SODBId = SODBId;
	Baseline.Identity = Identity;
	Baseline.Identity.AppName = TEXT("PublishedApp");
	Baseline.Identity.AppVersion = 456;
	TestTrue(TEXT("Same-SODB update uses the published identity without reopening the SODB"),
		ResolveCompileApplicationDesc(TEXT("DoesNotExist.sodb"), SODBId, &Baseline, LocalExePath, Identity, Error));
	TestEqual(TEXT("Published name retained"), Identity.AppName, Baseline.Identity.AppName);
	TestEqual(TEXT("Published version retained"), Identity.AppVersion, Baseline.Identity.AppVersion);

	Baseline.SODBId = FIoHash();
	TestTrue(TEXT("Replacement uses the new SODB's identity"), ResolveCompileApplicationDesc(Fixture.Path, SODBId, &Baseline, LocalExePath, Identity, Error));
	TestEqual(TEXT("Replacement restores original source version"), Identity.AppVersion, uint64(281474976710779));
	TestEqual(TEXT("Repeated resolution gives the original compile hash"), ComputeCompileInputsId(OriginalInputs),
		ComputeCompileInputsId(FCompileInputsDesc{ .Identity = Identity }));

	TArray<uint8> AfterBytes;
	TestTrue(TEXT("Read SODB after identity queries"), FFileHelper::LoadFileToArray(AfterBytes, *Fixture.Path));
	TestTrue(TEXT("Identity lookup leaves the SODB unchanged"), OriginalBytes == AfterBytes);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSODBIdentityValidationTest, "System.ASD.SODB.IdentityValidation",
	EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FSODBIdentityValidationTest::RunTest(const FString& Parameters)
{
	ASDCore::FApplicationDesc ValidIdentity;
	ValidIdentity.ExeFilename = TEXT("Client.exe");
	ValidIdentity.AppName = TEXT("App");
	ValidIdentity.EngineName = TEXT("Engine");
	ValidIdentity.AppVersion = MAX_uint64;
	ValidIdentity.EngineVersion = uint64(1) << 63;
	for (int32 InvalidField = -1; InvalidField < 3; ++InvalidField)
	{
		FScopedSODBIdentityFixture Fixture;
		ASDCore::FApplicationDesc InvalidIdentity = ValidIdentity;
		FString* Fields[] = { &InvalidIdentity.ExeFilename, &InvalidIdentity.AppName, &InvalidIdentity.EngineName };
		if (InvalidField >= 0)
		{
			*Fields[InvalidField] = TEXT(" \t\r\n ");
		}
		if (!TestTrue(TEXT("Create missing or blank identity fixture"), Fixture.Write(InvalidField < 0 ? nullptr : &InvalidIdentity)))
		{
			return false;
		}
		ASDCore::FApplicationDesc Identity;
		Identity.AppName = TEXT("MustNotSurviveFailure");
		Identity.AppVersion = 999;
		FString Error;
		TestFalse(TEXT("Invalid SODB identity cannot fall back to tool defaults"),
			ResolveCompileApplicationDesc(Fixture.Path, FIoHash(), nullptr, TEXT(""), Identity, Error));
		TestFalse(TEXT("Failure explains the missing or invalid identity"), Error.IsEmpty());
		TestTrue(TEXT("No partial application name returned"), Identity.AppName.IsEmpty());
		TestEqual(TEXT("No partial application version returned"), Identity.AppVersion, uint64(0));
	}

	FScopedSODBIdentityFixture Fixture;
	if (!TestTrue(TEXT("Create full-width version fixture"), Fixture.Write(&ValidIdentity)))
	{
		return false;
	}
	FString Error;
	ASDCore::FApplicationDesc Identity;
	TestTrue(TEXT("Read full-width D3D12 version bits"), ResolveCompileApplicationDesc(Fixture.Path, FIoHash(), nullptr, TEXT(""), Identity, Error));
	TestEqual(TEXT("Application version preserves all 64 bits"), Identity.AppVersion, MAX_uint64);
	TestEqual(TEXT("Engine version preserves its high bit"), Identity.EngineVersion, uint64(1) << 63);
	FScopedSODBIdentityFixture EncodedFixture;
	EncodedFixture.Path = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("ASDIdentity%20"), TEXT(".sodb"));
	FScopedSODBIdentityFixture DecodedFixture;
	DecodedFixture.Path = EncodedFixture.Path.Replace(TEXT("%20"), TEXT(" "));
	ASDCore::FApplicationDesc OtherIdentity = ValidIdentity;
	OtherIdentity.AppName = TEXT("WrongFile");
	if (!TestTrue(TEXT("Create literal percent-encoded path"), EncodedFixture.Write(&ValidIdentity))
		|| !TestTrue(TEXT("Create colliding decoded path"), DecodedFixture.Write(&OtherIdentity)))
	{
		return false;
	}
	TestTrue(TEXT("Resolve the literal SODB path"), ResolveCompileApplicationDesc(EncodedFixture.Path, FIoHash(), nullptr, TEXT(""), Identity, Error));
	TestEqual(TEXT("Percent escapes do not redirect identity reads"), Identity.AppName, ValidIdentity.AppName);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FToolCompileIdentityTest, "System.ASD.CompileInputs.ToolIdentity",
	EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FToolCompileIdentityTest::RunTest(const FString& Parameters)
{
	const FIoHash DllA = FIoHash::HashBuffer(TEXT("A"), sizeof(TCHAR));
	const FIoHash DllB = FIoHash::HashBuffer(TEXT("B"), sizeof(TCHAR));

	const FToolCompileIdentity IdentityA = MakeToolCompileIdentity(DllA);
	TestEqual(TEXT("Identity carries the compiler DLL hash"), IdentityA.CompilerDllHash, DllA);
	TestEqual(TEXT("Same identity gives the same id"), ComputeToolCompileId(IdentityA), ComputeToolCompileId(MakeToolCompileIdentity(DllA)));
	TestNotEqual(TEXT("Compiler DLL changes the tool id"), ComputeToolCompileId(IdentityA), ComputeToolCompileId(MakeToolCompileIdentity(DllB)));

	FToolCompileIdentity NewerFormat = IdentityA;
	++NewerFormat.FormatVersion;
	TestNotEqual(TEXT("Format version changes the tool id"), ComputeToolCompileId(IdentityA), ComputeToolCompileId(NewerFormat));

	// The DLL hash reaches CompileInputsId only through the tool id.
	FCompileInputsDesc InputsA;
	InputsA.CompilerDllHash = DllA;
	FCompileInputsDesc InputsB = InputsA;
	InputsB.CompilerDllHash = DllB;
	TestNotEqual(TEXT("Compiler DLL changes CompileInputsId"), ComputeCompileInputsId(InputsA), ComputeCompileInputsId(InputsB));
	TestEqual(TEXT("CompileInputsId is deterministic"), ComputeCompileInputsId(InputsA), ComputeCompileInputsId(InputsA));
	return true;
}

} // namespace ASDTool

#endif
