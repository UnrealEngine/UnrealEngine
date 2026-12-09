// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Core/CascadeConvMaterialConversion.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"
#include "UI/SCascadeConvWarningsWindow.h"
#include "EditorSupportDelegates.h"

#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "NiagaraRibbonRendererProperties.h"
#include "NiagaraSpriteRendererProperties.h"
#include "ObjectTools.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/FileHelper.h"
#include "UObject/Package.h"
#include "Misc/AutomationTest.h"

namespace
{
	struct FMaterialFixture
	{
		FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);

		UMaterial* MakeBase(bool bAutomaticallySetUsage = false)
		{
			UMaterial* Base = NewObject<UMaterial>(CreatePackage(*(Folder / TEXT("Base"))), TEXT("Base"), RF_Public | RF_Standalone);
			Base->bAutomaticallySetUsageInEditor = bAutomaticallySetUsage;
			return Base;
		}

		UMaterialInstanceConstant* MakeInstance(UMaterialInterface* Parent)
		{
			UMaterialInstanceConstant* Instance = NewObject<UMaterialInstanceConstant>(CreatePackage(*(Folder / TEXT("Leaf"))), TEXT("Leaf"), RF_Public | RF_Standalone);
			Instance->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(Parent);
			return Instance;
		}

		void Cleanup()
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
		}
	};

	CascadeConvMaterials::FRendererInput Input(UNiagaraRendererProperties* Renderer)
	{
		return { Renderer, [](const FString&, ENiagaraMessageSeverity) {} };
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMaterialCopySharedTest, "CascadeConvV2.MaterialPolicy.CopySharedUsages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMaterialCopySharedTest::RunTest(const FString& Parameters)
{
	for (bool bAutomaticallySetUsage : { false, true })
	{
		FMaterialFixture Fixture;
		UMaterial* Source = Fixture.MakeBase(bAutomaticallySetUsage);
		const bool bSourceDirtyBefore = Source->GetOutermost()->IsDirty();
		UNiagaraSpriteRendererProperties* Sprite = NewObject<UNiagaraSpriteRendererProperties>();
		UNiagaraRibbonRendererProperties* Ribbon = NewObject<UNiagaraRibbonRendererProperties>();
		Sprite->Material = Source;
		Ribbon->Material = Source;
		TArray<CascadeConvMaterials::FRendererInput> Inputs = { Input(Sprite), Input(Ribbon) };
		const CascadeConvMaterials::FResult Result = CascadeConvMaterials::Resolve(Inputs, ECascadeConvMaterialUsagePolicy::CreateCopies, Fixture.Folder);
		TestTrue(TEXT("Both usages resolve"), Result.bSuccess);
		TestEqual(TEXT("One variant package"), Result.ModifiedMaterialPackages.Num(), 1);
		TestTrue(TEXT("Renderers share the variant"), Sprite->Material == Ribbon->Material);
		TestEqual(TEXT("Shared variant reported once"), Result.MaterialChanges.Num(), 1);
		if (Result.MaterialChanges.Num() == 1)
		{
			const CascadeConvMaterials::FMaterialChange& Change = Result.MaterialChanges[0];
			TestTrue(TEXT("Variant reported as created"), Change.bCreated);
			TestEqual(TEXT("Summary names assigned variant"), Change.MaterialPath, Sprite->Material->GetPathName());
			TestTrue(TEXT("Summary includes exactly both enabled usages"), Change.AddedUsages == TArray<FString>({ TEXT("Niagara Sprites"), TEXT("Niagara Ribbons") }));
		}
		UMaterialInstanceConstant* Copy = Cast<UMaterialInstanceConstant>(Sprite->Material);
		TestNotNull(TEXT("Base material gets an instance variant"), Copy);
		if (Copy != nullptr)
		{
			TestTrue(TEXT("Variant stays in destination folder"), Copy->GetOutermost()->GetName().StartsWith(Fixture.Folder + TEXT("/")));
			TestTrue(TEXT("Variant retains original parent"), Copy->Parent == Source);
			TestTrue(TEXT("Sprite usage set on variant"), Copy->GetUsageByFlag(MATUSAGE_NiagaraSprites));
			TestTrue(TEXT("Ribbon usage set on variant"), Copy->GetUsageByFlag(MATUSAGE_NiagaraRibbons));
		}
		TestFalse(TEXT("Original sprite usage unchanged"), Source->GetUsageByFlag(MATUSAGE_NiagaraSprites));
		TestFalse(TEXT("Original ribbon usage unchanged"), Source->GetUsageByFlag(MATUSAGE_NiagaraRibbons));
		TestEqual(TEXT("Original dirty state unchanged"), Source->GetOutermost()->IsDirty(), bSourceDirtyBefore);
		Sprite->Material = nullptr;
		Ribbon->Material = nullptr;
		Fixture.Cleanup();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMaterialInstanceCopyTest, "CascadeConvV2.MaterialPolicy.InstanceLeafCopy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMaterialInstanceCopyTest::RunTest(const FString& Parameters)
{
	FMaterialFixture Fixture;
	UMaterial* Base = Fixture.MakeBase();
	UMaterialInstanceConstant* Leaf = Fixture.MakeInstance(Base);
	Leaf->ScalarParameterValues.Add(FScalarParameterValue(FMaterialParameterInfo(TEXT("TestScalar")), 0.375f));
	const bool bBaseDirtyBefore = Base->GetOutermost()->IsDirty();
	const bool bLeafDirtyBefore = Leaf->GetOutermost()->IsDirty();
	UNiagaraSpriteRendererProperties* Sprite = NewObject<UNiagaraSpriteRendererProperties>();
	Sprite->Material = Leaf;
	TArray<CascadeConvMaterials::FRendererInput> Inputs = { Input(Sprite) };
	const CascadeConvMaterials::FResult Result = CascadeConvMaterials::Resolve(Inputs, ECascadeConvMaterialUsagePolicy::CreateCopies, Fixture.Folder);
	UMaterialInstanceConstant* Copy = Cast<UMaterialInstanceConstant>(Sprite->Material);
	TestTrue(TEXT("Instance copy resolves"), Result.bSuccess);
	TestNotNull(TEXT("Leaf duplicated"), Copy);
	if (Copy != nullptr)
	{
		TestTrue(TEXT("Leaf copy stays in destination folder"), Copy->GetOutermost()->GetName().StartsWith(Fixture.Folder + TEXT("/")));
		TestTrue(TEXT("Leaf identity differs from copy"), Copy != Leaf);
		TestTrue(TEXT("Parent link retained"), Copy->Parent == Base);
		TestEqual(TEXT("Scalar override count retained"), Copy->ScalarParameterValues.Num(), Leaf->ScalarParameterValues.Num());
		if (Copy->ScalarParameterValues.Num() == 1)
		{
			TestEqual(TEXT("Scalar value retained"), Copy->ScalarParameterValues[0].ParameterValue, 0.375f);
		}
		TestTrue(TEXT("Usage set on duplicate"), Copy->GetUsageByFlag(MATUSAGE_NiagaraSprites));
		const FString Filename = FPackageName::LongPackageNameToFilename(Copy->GetOutermost()->GetName(), FPackageName::GetAssetPackageExtension());
		TestFalse(TEXT("Instance copy is not saved by resolver"), IFileManager::Get().FileExists(*Filename));
	}
	TestFalse(TEXT("Leaf usage unchanged"), Leaf->GetUsageByFlag(MATUSAGE_NiagaraSprites));
	TestEqual(TEXT("Parent dirty state unchanged"), Base->GetOutermost()->IsDirty(), bBaseDirtyBefore);
	TestEqual(TEXT("Leaf dirty state unchanged"), Leaf->GetOutermost()->IsDirty(), bLeafDirtyBefore);
	Sprite->Material = nullptr;
	Fixture.Cleanup();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMaterialPolicyModesTest, "CascadeConvV2.MaterialPolicy.PreserveAndUpdate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMaterialPolicyModesTest::RunTest(const FString& Parameters)
{
	for (bool bAutomaticallySetUsage : { false, true })
	{
		FMaterialFixture Fixture;
		UMaterial* Source = Fixture.MakeBase(bAutomaticallySetUsage);
		const bool bSourceDirtyBefore = Source->GetOutermost()->IsDirty();
		UNiagaraSpriteRendererProperties* Sprite = NewObject<UNiagaraSpriteRendererProperties>();
		Sprite->Material = Source;
		int32 Errors = 0;
		TArray<CascadeConvMaterials::FRendererInput> Inputs = {
			{ Sprite, [&Errors](const FString&, ENiagaraMessageSeverity Severity) { Errors += Severity == ENiagaraMessageSeverity::Error ? 1 : 0; } }
		};
		const CascadeConvMaterials::FResult Preserved = CascadeConvMaterials::Resolve(Inputs, ECascadeConvMaterialUsagePolicy::Preserve, Fixture.Folder);
		TestFalse(TEXT("Preserve reports missing usage"), Preserved.bSuccess);
		TestEqual(TEXT("Preserve emits diagnostic"), Errors, 1);
		TestTrue(TEXT("Preserve retains reference"), Sprite->Material == Source);
		TestFalse(TEXT("Preserve leaves usage unchanged"), Source->GetUsageByFlag(MATUSAGE_NiagaraSprites));
		TestEqual(TEXT("Preserve leaves dirty state unchanged"), Source->GetOutermost()->IsDirty(), bSourceDirtyBefore);
		TestTrue(TEXT("Preserve has no modified package"), Preserved.ModifiedMaterialPackages.IsEmpty());
		TestTrue(TEXT("Preserve reports no successful material changes"), Preserved.MaterialChanges.IsEmpty());
		const CascadeConvMaterials::FResult Updated = CascadeConvMaterials::Resolve(Inputs, ECascadeConvMaterialUsagePolicy::UpdateExisting, Fixture.Folder);
		TestTrue(TEXT("Update resolves usage"), Updated.bSuccess);
		TestTrue(TEXT("Update retains reference"), Sprite->Material == Source);
		TestTrue(TEXT("Update sets source usage"), Source->GetUsageByFlag(MATUSAGE_NiagaraSprites));
		TestEqual(TEXT("Update reports one package"), Updated.ModifiedMaterialPackages.Num(), 1);
		TestEqual(TEXT("Update reports one changed material"), Updated.MaterialChanges.Num(), 1);
		if (Updated.MaterialChanges.Num() == 1)
		{
			TestFalse(TEXT("Existing material not reported as created"), Updated.MaterialChanges[0].bCreated);
			TestEqual(TEXT("Summary names original"), Updated.MaterialChanges[0].MaterialPath, Source->GetPathName());
			TestTrue(TEXT("Summary includes only added usage"), Updated.MaterialChanges[0].AddedUsages == TArray<FString>({ TEXT("Niagara Sprites") }));
		}
		const CascadeConvMaterials::FResult Compatible = CascadeConvMaterials::Resolve(Inputs, ECascadeConvMaterialUsagePolicy::CreateCopies, Fixture.Folder);
		TestTrue(TEXT("Compatible source resolves unchanged"), Compatible.bSuccess);
		TestTrue(TEXT("Compatible source keeps pointer"), Sprite->Material == Source);
		TestTrue(TEXT("Compatible source produces no copy"), Compatible.ModifiedMaterialPackages.IsEmpty());
		TestTrue(TEXT("Compatible source reports no material changes"), Compatible.MaterialChanges.IsEmpty());
		Sprite->Material = nullptr;
		Fixture.Cleanup();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMaterialBatchedUpdateTest, "CascadeConvV2.MaterialPolicy.BatchedUpdate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMaterialBatchedUpdateTest::RunTest(const FString& Parameters)
{
	for (bool bInstance : { false, true })
	{
		FMaterialFixture Fixture;
		UMaterial* Base = Fixture.MakeBase();
		UMaterialInstanceConstant* Instance = bInstance ? Fixture.MakeInstance(Base) : nullptr;
		UMaterialInterface* Source = bInstance ? static_cast<UMaterialInterface*>(Instance) : Base;
		if (Instance != nullptr)
		{
			Instance->BasePropertyOverrides.bOverride_TwoSided = true;
			Instance->BasePropertyOverrides.TwoSided = true;
		}
		UNiagaraSpriteRendererProperties* Sprite = NewObject<UNiagaraSpriteRendererProperties>();
		UNiagaraRibbonRendererProperties* Ribbon = NewObject<UNiagaraRibbonRendererProperties>();
		Sprite->Material = Source;
		Ribbon->Material = Source;
		int32 UsageNotifications = 0;
		const FDelegateHandle Handle = FEditorSupportDelegates::MaterialUsageFlagsChanged.AddLambda(
			[this, Base, &UsageNotifications](UMaterial* Material, int32 Usage)
			{
				if (Material == Base)
				{
					++UsageNotifications;
					TestTrue(TEXT("All usages set before observers are notified"),
						Base->GetUsageByFlag(MATUSAGE_NiagaraSprites) && Base->GetUsageByFlag(MATUSAGE_NiagaraRibbons));
				}
			});
		TArray<CascadeConvMaterials::FRendererInput> Inputs = { Input(Sprite), Input(Ribbon) };
		const CascadeConvMaterials::FResult Result = CascadeConvMaterials::Resolve(Inputs, ECascadeConvMaterialUsagePolicy::UpdateExisting, Fixture.Folder);
		FEditorSupportDelegates::MaterialUsageFlagsChanged.Remove(Handle);
		TestTrue(TEXT("Multiple usages resolve together"), Result.bSuccess);
		TestTrue(TEXT("Both references remain unchanged"), Sprite->Material == Source && Ribbon->Material == Source);
		TestTrue(TEXT("Sprite usage enabled"), Source->GetUsageByFlag(MATUSAGE_NiagaraSprites));
		TestTrue(TEXT("Ribbon usage enabled"), Source->GetUsageByFlag(MATUSAGE_NiagaraRibbons));
		TestEqual(TEXT("One change record per target"), Result.MaterialChanges.Num(), 1);
		if (Instance != nullptr)
		{
			TestFalse(TEXT("Parent sprite usage unchanged"), Base->GetUsageByFlag(MATUSAGE_NiagaraSprites));
			TestFalse(TEXT("Parent ribbon usage unchanged"), Base->GetUsageByFlag(MATUSAGE_NiagaraRibbons));
			TestTrue(TEXT("Unrelated instance overrides retained"), Instance->BasePropertyOverrides.bOverride_TwoSided && Instance->BasePropertyOverrides.TwoSided);
		}
		else
		{
			TestEqual(TEXT("Both base usage notifications retained"), UsageNotifications, 2);
		}
		Sprite->Material = nullptr;
		Ribbon->Material = nullptr;
		Fixture.Cleanup();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMaterialSummaryTest, "CascadeConvV2.MaterialPolicy.SummaryRows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMaterialSummaryTest::RunTest(const FString& Parameters)
{
	FCascadeConvConversionReport Report;
	Report.SourceAssetPath = TEXT("/Game/Source.Source");
	Report.MaterialChanges = {
		{ TEXT("/Game/Copy.Copy"), { TEXT("Niagara Sprites"), TEXT("Niagara Ribbons") }, true },
		{ TEXT("/Game/Original.Original"), { TEXT("Niagara Mesh Particles") }, false }
	};
	FCascadeConvEmitterReport& Emitter = Report.Emitters.AddDefaulted_GetRef();
	Emitter.EmitterName = TEXT("Emitter");
	Emitter.Messages.Emplace(TEXT("Existing error"), ENiagaraMessageSeverity::Error, false);
	Emitter.Messages.Emplace(TEXT("Ordinary info"), ENiagaraMessageSeverity::Info, false);
	Emitter.Messages.Emplace(TEXT("Verbose warning"), ENiagaraMessageSeverity::Warning, true);
	const TArray<TSharedPtr<FCascadeConvWarningRow>> Rows = SCascadeConvWarningsWindow::BuildRows({ Report });
	TestEqual(TEXT("Two material changes plus existing error"), Rows.Num(), 3);
	if (Rows.Num() == 3)
	{
		TestEqual(TEXT("Created row includes material and exact usages"), Rows[0]->Message, FString(TEXT("Created material /Game/Copy.Copy; enabled usages: Niagara Sprites, Niagara Ribbons.")));
		TestEqual(TEXT("Updated row includes material and exact usages"), Rows[1]->Message, FString(TEXT("Updated material /Game/Original.Original; enabled usages: Niagara Mesh Particles.")));
		TestTrue(TEXT("Successful changes are informational"), Rows[0]->Severity == ENiagaraMessageSeverity::Info && Rows[1]->Severity == ENiagaraMessageSeverity::Info);
		TestEqual(TEXT("Change associated with source system"), Rows[0]->AssetPath, Report.SourceAssetPath);
		TestTrue(TEXT("System-level change has no emitter"), Rows[0]->EmitterName.IsEmpty());
		TestEqual(TEXT("Existing error remains"), Rows[2]->Message, FString(TEXT("Existing error")));
	}
	Report.MaterialChanges.Reset();
	Report.Emitters.Reset();
	TestTrue(TEXT("Unchanged conversion produces no rows"), SCascadeConvWarningsWindow::BuildRows({ Report }).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMaterialCleanupOwnershipTest, "CascadeConvV2.MaterialPolicy.CleanupOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMaterialCleanupOwnershipTest::RunTest(const FString& Parameters)
{
	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString OtherFolder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UMaterial* Outside = NewObject<UMaterial>(CreatePackage(*(OtherFolder / TEXT("Outside"))), TEXT("Outside"), RF_Public | RF_Standalone);
	const FString OutsidePath = Outside->GetPathName();
	UMaterialInstanceConstant* Orphan = NewObject<UMaterialInstanceConstant>(CreatePackage(*(Folder / TEXT("Orphan"))), TEXT("Orphan"), RF_Public | RF_Standalone);
	Orphan->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(Outside);
	const FString OrphanPath = Orphan->GetPathName();
	const FString Directory = FPackageName::LongPackageNameToFilename(Folder);
	IFileManager::Get().MakeDirectory(*Directory, true);
	TestTrue(TEXT("Disk-only fixture created"), FFileHelper::SaveStringToFile(TEXT("fixture"), *(Directory / TEXT("Unloaded.tmp"))));
	TestEqual(TEXT("Cleanup rejects test root"), CascadeConvMaterialTests::CleanupAssets(TEXT("/Game/__CascadeConvMaterialTests/")), 0);
	TestTrue(TEXT("Rejected cleanup preserves fixture directory"), IFileManager::Get().DirectoryExists(*Directory));
	TestEqual(TEXT("Unassigned owned asset deleted"), CascadeConvMaterialTests::CleanupAssets(Folder), 1);
	TestNull(TEXT("Orphan no longer exists"), FindObject<UObject>(nullptr, *OrphanPath));
	TestNotNull(TEXT("Outside material remains"), FindObject<UMaterial>(nullptr, *OutsidePath));
	TestFalse(TEXT("Disk-only fixture folder removed"), IFileManager::Get().DirectoryExists(*Directory));
	CascadeConvMaterialTests::CleanupAssets(OtherFolder);
	return true;
}

#endif
