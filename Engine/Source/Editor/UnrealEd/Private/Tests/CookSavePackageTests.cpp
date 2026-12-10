// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CookSavePackageTestObjects.h"

#include "Cooker/CookDependency.h"
#include "Cooker/CookEvents.h"
#include "Misc/AutomationTest.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/FieldPath.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/ObjectSaveOverride.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

#if WITH_AUTOMATION_TESTS
#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "Cooker/AsyncIODelete.h"
#include "Cooker/CookSandbox.h"
#include "Cooker/LooseCookedPackageWriter.h"
#include "HAL/UnrealMemory.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "LooseFilesCookArtifactView.h"
#include "Misc/Guid.h"
#include "Misc/PackageAccessTracking.h"
#include "Misc/Paths.h"
#include "Serialization/ArchiveCookData.h"
#include "Serialization/FileRegions.h"
#include "Serialization/LargeMemoryWriter.h"
#include "UObject/ArchiveCookContext.h"
#include "UObject/ObjectHandleTracking.h"
#include "UObject/SavePackage.h"
#endif // WITH_AUTOMATION_TESTS

void UCookSaveTestDependencyDeclarer::OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext)
{
	Super::OnCookEvent(CookEvent, CookContext);
	if (CookEvent == UE::Cook::ECookEvent::PlatformCookDependencies && CookContext.IsCooking())
	{
		CookContext.AddLoadBuildDependency(UE::Cook::FCookDependency::Package(GetDependencyPackageName()));
	}
}

FName UCookSaveTestDependencyDeclarer::GetDependencyPackageName()
{
	static const FName DependencyPackageName("/Temp/CookSaveTestDependency");
	return DependencyPackageName;
}

namespace UE::Cook::SavePackageTests
{
	thread_local bool bSerializeMarkerSerializing = false;
}

void UCookSaveTestSerializeMarker::Serialize(FArchive& Ar)
{
	TGuardValue<bool> SerializingGuard(UE::Cook::SavePackageTests::bSerializeMarkerSerializing, true);
	Super::Serialize(Ar);
}

bool UCookSaveTestSerializeMarker::IsSerializing()
{
	return UE::Cook::SavePackageTests::bSerializeMarkerSerializing;
}

void UCookSaveTestPreSaveCreator::PreSave(FObjectPreSaveContext SaveContext)
{
	Super::PreSave(SaveContext);
	CreatedInPreSave = NewObject<UCookSaveTestDependencyDeclarer>(this);
}

void UCookSaveTestTransientOverride::CollectSaveOverrides(FObjectCollectSaveOverridesContext SaveContext)
{
	Super::CollectSaveOverrides(SaveContext);
	if (SaveContext.IsCooking())
	{
		FPropertySaveOverride PropertyOverride;
		PropertyOverride.PropertyPath = FFieldPath(FindFProperty<FProperty>(StaticClass(),
			GET_MEMBER_NAME_CHECKED(UCookSaveTestTransientOverride, OmittedBySaveOverride)));
		PropertyOverride.bMarkTransient = true;
		FObjectSaveOverride ObjectOverride;
		ObjectOverride.PropOverrides.Add(MoveTemp(PropertyOverride));
		SaveContext.AddSaveOverride(this, MoveTemp(ObjectOverride));
	}
}

#if WITH_AUTOMATION_TESTS

namespace UE::Cook::SavePackageTests
{

/** Cooked writer that needs no cooker. The test never commits the package, so nothing is written to disk. */
class FCookSaveTestPackageWriter final : public FLooseCookedPackageWriter
{
public:
	using FLooseCookedPackageWriter::FLooseCookedPackageWriter;

	virtual EPackageWriterResult BeginCacheForCookedPlatformData(FBeginCacheForCookedPlatformDataInfo& Info) override
	{
		return EPackageWriterResult::Success;
	}

	virtual void WritePackageData(const IPackageWriter::FPackageInfo& Info, FLargeMemoryWriter& ExportsArchive,
		const TArray<FFileRegion>& FileRegions) override
	{
		PackageBytes = TArray64<uint8>(ExportsArchive.GetData(), ExportsArchive.TotalSize());
		FLooseCookedPackageWriter::WritePackageData(Info, ExportsArchive, FileRegions);
	}

	/** The header and exports of the last WritePackageData. */
	TArray64<uint8> PackageBytes;
};

/** Cook-saves Root's package for TargetPlatform without a cooker. OutPackageBytes receives the header and exports. */
FSavePackageResultStruct CookSave(UObject* Root, const ITargetPlatform* TargetPlatform, TArray64<uint8>* OutPackageBytes = nullptr)
{
	UPackage* Package = Root->GetPackage();
	const FString OutputPath = FPaths::ProjectSavedDir() / TEXT("Temp/CookSavePackageTests");
	const FString Filename = OutputPath / FPaths::GetBaseFilename(Package->GetName()) + TEXT(".uasset");
	FAsyncIODelete AsyncIODelete;
	TArray<TSharedRef<IPlugin>> PluginsToRemap;
	FCookSandbox Sandbox(OutputPath, PluginsToRemap);
	FArchiveCookContext ArchiveCookContext(Package, ECookType::ByTheBook, ECookingDLC::No, TargetPlatform, nullptr);
	FArchiveCookData CookData(*TargetPlatform, ArchiveCookContext);
	FCookSaveTestPackageWriter* PackageWriter = new FCookSaveTestPackageWriter(
		OutputPath, OutputPath, TargetPlatform, AsyncIODelete, Sandbox, MakeShared<FLooseFilesCookArtifactView>());
	FSavePackageContext SavePackageContext(TargetPlatform, PackageWriter); // Owns and deletes PackageWriter.
	PackageWriter->BeginPackage(ICookedPackageWriter::FBeginPackageInfo{ Package->GetFName(), Filename });

	FSavePackageArgs SaveArgs;
	SaveArgs.ArchiveCookData = &CookData;
	SaveArgs.TopLevelFlags = RF_Public;
	SaveArgs.bWarnOfLongFilename = false;
	SaveArgs.bSlowTask = false;
	SaveArgs.SavePackageContext = &SavePackageContext;
	FSavePackageResultStruct Result = UPackage::Save(Package, Root, *Filename, SaveArgs);
	if (OutPackageBytes)
	{
		*OutPackageBytes = MoveTemp(PackageWriter->PackageBytes);
	}
	return Result;
}

/** True if the package bytes contain Name as a name map entry would store it. */
bool ContainsName(const TArray64<uint8>& PackageBytes, FName Name)
{
	const FString NameString = Name.ToString();
	const FTCHARToUTF8 NameUtf8(*NameString);
	for (int64 Offset = 0; Offset + NameUtf8.Length() <= PackageBytes.Num(); ++Offset)
	{
		if (FMemory::Memcmp(PackageBytes.GetData() + Offset, NameUtf8.Get(), NameUtf8.Length()) == 0)
		{
			return true;
		}
	}
	return false;
}

} // namespace UE::Cook::SavePackageTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObjectCreatedInPreSaveDeclaresCookDependenciesTest,
	"System.Core.Cooker.SavePackage.ObjectCreatedInPreSaveDeclaresCookDependencies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FObjectCreatedInPreSaveDeclaresCookDependenciesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook;

	// An editor platform: the test classes live in an editor-only module, and a platform without editor objects
	// would strip every export, failing the save before it reports dependencies.
	const ITargetPlatform* TargetPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	if (!TestNotNull(TEXT("Running target platform"), TargetPlatform))
	{
		return false;
	}

	UPackage* Package = CreatePackage(*(TEXT("/Temp/CookSavePackageTest_") + FGuid::NewGuid().ToString()));
	Package->MarkAsFullyLoaded();
	UCookSaveTestPreSaveCreator* Creator = NewObject<UCookSaveTestPreSaveCreator>(Package, TEXT("Creator"),
		RF_Public | RF_Standalone);

	FSavePackageResultStruct Result = SavePackageTests::CookSave(Creator, TargetPlatform);

	const TArray<FCookDependency>* LoadDependencies = Result.BuildResultDependencies.Find(BuildResult::NAME_Load);
	TestTrue(TEXT("The cook-save reports the dependency declared by an object created during PreSave"),
		LoadDependencies && LoadDependencies->Contains(
			FCookDependency::Package(UCookSaveTestDependencyDeclarer::GetDependencyPackageName())));

	Creator->ClearFlags(RF_Standalone);
	Creator->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTransientOverrideOmitsPropertyNameTest,
	"System.Core.Cooker.SavePackage.TransientOverrideOmitsPropertyName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTransientOverrideOmitsPropertyNameTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook;

	// An editor platform saves tagged properties, so a property that is written puts its name in the name map.
	const ITargetPlatform* TargetPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	if (!TestNotNull(TEXT("Running target platform"), TargetPlatform))
	{
		return false;
	}

	UPackage* Package = CreatePackage(*(TEXT("/Temp/CookSavePackageTest_") + FGuid::NewGuid().ToString()));
	Package->MarkAsFullyLoaded();
	UCookSaveTestTransientOverride* Export = NewObject<UCookSaveTestTransientOverride>(Package, TEXT("Export"),
		RF_Public | RF_Standalone);
	Export->OmittedBySaveOverride = 1;
	Export->WrittenBySave = 1;

	TArray64<uint8> PackageBytes;
	const FSavePackageResultStruct Result = SavePackageTests::CookSave(Export, TargetPlatform, &PackageBytes);

	if (TestTrue(TEXT("The cook-save succeeds"), Result.IsSuccessful() && !PackageBytes.IsEmpty()))
	{
		TestTrue(TEXT("The name of a written property is in the package"),
			SavePackageTests::ContainsName(PackageBytes, GET_MEMBER_NAME_CHECKED(UCookSaveTestTransientOverride, WrittenBySave)));
		TestFalse(TEXT("The name of a property marked transient by a save override is not in the package"),
			SavePackageTests::ContainsName(PackageBytes, GET_MEMBER_NAME_CHECKED(UCookSaveTestTransientOverride, OmittedBySaveOverride)));
	}

	Export->ClearFlags(RF_Standalone);
	Export->MarkAsGarbage();
	return true;
}

#if UE_WITH_PACKAGE_ACCESS_TRACKING

// Outside the export's own serialization, SavePackage reads an export's archetype for itself, so those reads only need the
// archetype's package and class. With save.CookCacheLookups only the first lookup reads, so a read under any other projection
// would make the recorded dependency depend on which save phase looked first. Outside the cook commandlet the lookups are
// never cached and every call site reads, so checking every read here covers whichever call site reads first in a cook.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchetypeReadsRecordPackageAndClassTest,
	"System.Core.Cooker.SavePackage.ArchetypeReadsRecordPackageAndClass",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchetypeReadsRecordPackageAndClassTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook;
	using namespace PackageAccessTracking_Private;

	const ITargetPlatform* TargetPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	if (!TestNotNull(TEXT("Running target platform"), TargetPlatform))
	{
		return false;
	}
	const UObject* Archetype = UCookSaveTestSerializeMarker::StaticClass()->GetDefaultObject();
	UPackage* Package = CreatePackage(*(TEXT("/Temp/CookSavePackageTest_") + FGuid::NewGuid().ToString()));
	Package->MarkAsFullyLoaded();
	UCookSaveTestSerializeMarker* Export = NewObject<UCookSaveTestSerializeMarker>(Package, TEXT("Export"),
		RF_Public | RF_Standalone);

	int32 NumArchetypeReads = 0;
	TArray<FString> OtherProjections;
	const UE::CoreUObject::FObjectHandleTrackingCallbackId CallbackId = UE::CoreUObject::AddObjectHandleReadCallback(
		[&NumArchetypeReads, &OtherProjections, Archetype, Package](const TArrayView<const UObject* const>& ReadObjects)
		{
			// The export's own serialization reads its archetype for the export, under the caller's projection.
			if (!IsInGameThread() || UCookSaveTestSerializeMarker::IsSerializing())
			{
				return;
			}
			const FTrackedData* Accumulated = FPackageAccessRefScope::GetCurrentThreadAccumulatedData();
			if (Accumulated && Accumulated->PackageName == Package->GetFName() && ReadObjects.Contains(Archetype))
			{
				++NumArchetypeReads;
				if (Accumulated->CookResultProjection != ResultProjection::PackageAndClass
					&& Accumulated->CookResultProjection != ResultProjection::None)
				{
					OtherProjections.Add(Accumulated->CookResultProjection.ToString());
				}
			}
		});
	SavePackageTests::CookSave(Export, TargetPlatform);
	UE::CoreUObject::RemoveObjectHandleReadCallback(CallbackId);

	TestTrue(FString::Printf(TEXT("The save read the export's archetype (%d reads), only under PackageAndClass (others: [%s])"),
		NumArchetypeReads, *FString::Join(OtherProjections, TEXT(", "))),
		NumArchetypeReads > 0 && OtherProjections.IsEmpty());

	Export->ClearFlags(RF_Standalone);
	Export->MarkAsGarbage();
	return true;
}

#endif // UE_WITH_PACKAGE_ACCESS_TRACKING

#endif // WITH_AUTOMATION_TESTS
