// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Materials/MaterialInstanceConstantBuildData.h"
#include "Tools/CascadeConvBatchConvertCommandlet.h"
#include "Tools/CascadeConvConversionReport.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"
#include "ObjectTools.h"
#include "PackageTools.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMaterialBatchPersistenceTest, "CascadeConvV2.MaterialPolicy.BatchSaveReload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMaterialBatchPersistenceTest::RunTest(const FString& Parameters)
{
	const FString TestId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + TestId;
	const FString ReportDir = FPaths::ProjectSavedDir() / TEXT("Automation/CascadeConvMaterials") / TestId;
	auto SaveFixture = [this](UObject* Asset)
	{
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		const FString Filename = FPackageName::LongPackageNameToFilename(Asset->GetOutermost()->GetName(), FPackageName::GetAssetPackageExtension());
		return TestTrue(TEXT("Fixture saved"), UPackage::SavePackage(Asset->GetOutermost(), Asset, *Filename, Args));
	};

	UMaterial* Base = NewObject<UMaterial>(CreatePackage(*(Folder / TEXT("Base"))), TEXT("Base"), RF_Public | RF_Standalone);
	Base->bAutomaticallySetUsageInEditor = false;
	if (!SaveFixture(Base))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	UMaterialInstanceConstant* Parent = NewObject<UMaterialInstanceConstant>(CreatePackage(*(Folder / TEXT("Parent"))), TEXT("Parent"), RF_Public | RF_Standalone);
	Parent->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(Base);
	if (!SaveFixture(Parent))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	UMaterialInstanceConstant* Leaf = NewObject<UMaterialInstanceConstant>(CreatePackage(*(Folder / TEXT("Leaf"))), TEXT("Leaf"), RF_Public | RF_Standalone);
	Leaf->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(Parent);
	if (!SaveFixture(Leaf))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
	UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
	Emitter->SetEmitterName(TEXT("SpriteEmitter"));
	Emitter->CreateLODLevel(0);
	Emitter->GetLODLevel(0)->RequiredModule->Material = Leaf;
	Source->Emitters.Add(Emitter);
	if (!SaveFixture(Source))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	UMaterial* Unrelated = NewObject<UMaterial>(CreatePackage(*(Folder / TEXT("Unrelated"))), TEXT("Unrelated"), RF_Public | RF_Standalone);
	Unrelated->MarkPackageDirty();

	TStrongObjectPtr<UCascadeConvBatchConvertCommandlet> Commandlet(NewObject<UCascadeConvBatchConvertCommandlet>());
	const int32 Result = Commandlet->Main(FString::Printf(TEXT("-Assets=%s -Save -MaterialUsagePolicy=CreateCopies -OutDir=\"%s\""), *Source->GetPathName(), *ReportDir));
	TestEqual(TEXT("Batch conversion and save succeeds"), Result, 0);
	FString ReportText;
	TestTrue(TEXT("JSON summary written"), FFileHelper::LoadFileToString(ReportText, *(ReportDir / TEXT("report.json"))));
	TArray<TSharedPtr<FJsonValue>> Rows;
	TestTrue(TEXT("JSON summary parsed"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ReportText), Rows));
	TestEqual(TEXT("One system summary"), Rows.Num(), 1);
	if (Rows.Num() == 1 && TestTrue(TEXT("Summary row is an object"),
		Rows[0].IsValid() && Rows[0]->Type == EJson::Object && Rows[0]->AsObject().IsValid()))
	{
		const TArray<TSharedPtr<FJsonValue>>* Changes = nullptr;
		if (TestTrue(TEXT("Summary contains material changes"), Rows[0]->AsObject()->TryGetArrayField(TEXT("materialChanges"), Changes)))
		{
			TestEqual(TEXT("One created material reported"), Changes->Num(), 1);
			if (Changes->Num() == 1 && TestTrue(TEXT("Material change is an object"),
				(*Changes)[0].IsValid() && (*Changes)[0]->Type == EJson::Object && (*Changes)[0]->AsObject().IsValid()))
			{
				const TSharedPtr<FJsonObject> Change = (*Changes)[0]->AsObject();
				bool bCreated = false;
				TestTrue(TEXT("Material reported as created"), Change->TryGetBoolField(TEXT("created"), bCreated) && bCreated);
				FString MaterialPath;
				TestTrue(TEXT("Summary names created material"), Change->TryGetStringField(TEXT("material"), MaterialPath) && MaterialPath.StartsWith(Folder + TEXT("/")));
				TArray<FString> Usages;
				TestTrue(TEXT("Summary lists exact added usage"), Change->TryGetStringArrayField(TEXT("addedUsages"), Usages) && Usages == TArray<FString>({ TEXT("Niagara Sprites") }));
				FString Markdown;
				TestTrue(TEXT("Markdown summary written"), FFileHelper::LoadFileToString(Markdown, *(ReportDir / TEXT("report.md"))));
				TestTrue(TEXT("Markdown names material and usage"), Markdown.Contains(FString::Printf(TEXT("Created material: `%s`; enabled usages: Niagara Sprites"), *MaterialPath)));
			}
		}
	}
	TestFalse(TEXT("Base stays clean"), Base->GetOutermost()->IsDirty());
	TestFalse(TEXT("Parent stays clean"), Parent->GetOutermost()->IsDirty());
	TestFalse(TEXT("Leaf stays clean"), Leaf->GetOutermost()->IsDirty());
	TestFalse(TEXT("Unrelated package was not saved"), FPackageName::DoesPackageExist(Unrelated->GetOutermost()->GetName()));

	const FString SystemPath = Folder / TEXT("Source_ConvertedV2.Source_ConvertedV2");
	UNiagaraSystem* System = LoadObject<UNiagaraSystem>(nullptr, *SystemPath);
	TestNotNull(TEXT("Converted system exists"), System);
	if (System != nullptr)
	{
		TArray<UPackage*> PackagesToReload;
		PackagesToReload.Add(System->GetOutermost());
		for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
		{
			if (const FVersionedNiagaraEmitterData* Data = Handle.GetEmitterData())
			{
				for (UNiagaraRendererProperties* Renderer : Data->GetRenderers())
				{
					if (const UNiagaraSpriteRendererProperties* Sprite = Cast<UNiagaraSpriteRendererProperties>(Renderer))
					{
						if (UMaterialInstanceConstant* Copy = Cast<UMaterialInstanceConstant>(Sprite->Material); Copy != nullptr && Copy != Leaf)
						{
							TestTrue(TEXT("Material dependency saved"), FPackageName::DoesPackageExist(Copy->GetOutermost()->GetName()));
							PackagesToReload.Insert(Copy->GetOutermost(), 0);
						}
					}
				}
			}
		}
		TestEqual(TEXT("System has one saved material dependency"), PackagesToReload.Num(), 2);
		FText ReloadError;
		TestTrue(TEXT("Saved output packages reload"), UPackageTools::ReloadPackages(PackagesToReload, ReloadError, EReloadPackagesInteractionMode::AssumeNegative));
		System = LoadObject<UNiagaraSystem>(nullptr, *SystemPath);
		bool bFoundCompatibleCopy = false;
		TestNotNull(TEXT("Reloaded system exists"), System);
		if (System != nullptr)
		{
			for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
			{
				if (const FVersionedNiagaraEmitterData* Data = Handle.GetEmitterData())
				{
					for (UNiagaraRendererProperties* Renderer : Data->GetRenderers())
					{
						if (const UNiagaraSpriteRendererProperties* Sprite = Cast<UNiagaraSpriteRendererProperties>(Renderer))
						{
							const UMaterialInstanceConstant* Copy = Cast<UMaterialInstanceConstant>(Sprite->Material);
							bFoundCompatibleCopy |= Copy != nullptr && Copy != Leaf && Copy->Parent == Parent && Copy->GetUsageByFlag(MATUSAGE_NiagaraSprites);
						}
					}
				}
			}
		}
		TestTrue(TEXT("Reloaded system retains compatible instance and parent"), bFoundCompatibleCopy);
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	IFileManager::Get().Delete(*(ReportDir / TEXT("report.json")));
	IFileManager::Get().Delete(*(ReportDir / TEXT("report.md")));
	IFileManager::Get().DeleteDirectory(*ReportDir);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMaterialBatchPreserveContinuationTest, "CascadeConvV2.MaterialPolicy.BatchPreserveReportsAll",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMaterialBatchPreserveContinuationTest::RunTest(const FString& Parameters)
{
	const FString TestId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + TestId;
	const FString ReportDir = FPaths::ProjectSavedDir() / TEXT("Automation/CascadeConvMaterials") / TestId;
	UMaterial* Missing = NewObject<UMaterial>(CreatePackage(*(Folder / TEXT("Missing"))), TEXT("Missing"), RF_Public | RF_Standalone);
	Missing->bAutomaticallySetUsageInEditor = false;
	UMaterial* Compatible = NewObject<UMaterial>(CreatePackage(*(Folder / TEXT("Compatible"))), TEXT("Compatible"), RF_Public | RF_Standalone);
	Compatible->SetUsageByFlag(MATUSAGE_NiagaraSprites, true);
	auto MakeSystem = [&Folder](const TCHAR* Name, UMaterial* Material)
	{
		UParticleSystem* System = NewObject<UParticleSystem>(CreatePackage(*(Folder / Name)), FName(Name), RF_Public | RF_Standalone);
		UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(System);
		Emitter->SetEmitterName(TEXT("SpriteEmitter"));
		Emitter->CreateLODLevel(0);
		Emitter->GetLODLevel(0)->RequiredModule->Material = Material;
		System->Emitters.Add(Emitter);
		return System;
	};
	UParticleSystem* First = MakeSystem(TEXT("MissingSystem"), Missing);
	UParticleSystem* Second = MakeSystem(TEXT("CompatibleSystem"), Compatible);
	AddExpectedErrorPlain(TEXT("preserve policy"), EAutomationExpectedErrorFlags::Contains, 1);
	TStrongObjectPtr<UCascadeConvBatchConvertCommandlet> Commandlet(NewObject<UCascadeConvBatchConvertCommandlet>());
	const FString Args = FString::Printf(TEXT("-Assets=%s,%s -Save -MaterialUsagePolicy=Preserve -OutDir=\"%s\""), *First->GetPathName(), *Second->GetPathName(), *ReportDir);
	TestEqual(TEXT("Batch reports a policy failure"), Commandlet->Main(Args), 1);

	FString ReportText;
	TestTrue(TEXT("JSON report written"), FFileHelper::LoadFileToString(ReportText, *(ReportDir / TEXT("report.json"))));
	TArray<TSharedPtr<FJsonValue>> Rows;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ReportText);
	TestTrue(TEXT("JSON report parsed"), FJsonSerializer::Deserialize(Reader, Rows));
	TestEqual(TEXT("Both requested systems are reported"), Rows.Num(), 2);
	if (Rows.Num() == 2 && TestTrue(TEXT("Report rows are objects"),
		Rows[0].IsValid() && Rows[0]->Type == EJson::Object && Rows[0]->AsObject().IsValid() &&
		Rows[1].IsValid() && Rows[1]->Type == EJson::Object && Rows[1]->AsObject().IsValid()))
	{
		TestEqual(TEXT("First reported source"), Rows[0]->AsObject()->GetStringField(TEXT("source")), First->GetPathName());
		TestFalse(TEXT("Missing usage reported as failure"), Rows[0]->AsObject()->GetBoolField(TEXT("success")));
		TestEqual(TEXT("Second reported source"), Rows[1]->AsObject()->GetStringField(TEXT("source")), Second->GetPathName());
		TestTrue(TEXT("Later compatible system converted"), Rows[1]->AsObject()->GetBoolField(TEXT("success")));
		TestTrue(TEXT("Later compatible system was not skipped"), Rows[1]->AsObject()->GetStringField(TEXT("skipReason")).IsEmpty());
	}
	FString MarkdownReport;
	TestTrue(TEXT("Markdown report written"), FFileHelper::LoadFileToString(MarkdownReport, *(ReportDir / TEXT("report.md"))));
	TestTrue(TEXT("Markdown includes first requested system"), MarkdownReport.Contains(First->GetPathName()));
	TestTrue(TEXT("Markdown includes later requested system"), MarkdownReport.Contains(Second->GetPathName()));
	const FString SecondPackageName = Folder / TEXT("CompatibleSystem_ConvertedV2");
	const FString SecondPackageFile = FPackageName::LongPackageNameToFilename(SecondPackageName, FPackageName::GetAssetPackageExtension());
	TestTrue(TEXT("Later compatible system package was saved to disk"), IFileManager::Get().FileExists(*SecondPackageFile));
	const FString SecondOutputPath = Folder / TEXT("CompatibleSystem_ConvertedV2.CompatibleSystem_ConvertedV2");
	UNiagaraSystem* SecondOutput = LoadObject<UNiagaraSystem>(nullptr, *SecondOutputPath);
	TestNotNull(TEXT("Later compatible system exists in memory"), SecondOutput);
	TestFalse(TEXT("Missing material remains unchanged"), Missing->GetUsageByFlag(MATUSAGE_NiagaraSprites));
	const FString FailedPackage = Folder / TEXT("MissingSystem_ConvertedV2");
	TestFalse(TEXT("Failed conversion output was not saved"), IFileManager::Get().FileExists(*FPackageName::LongPackageNameToFilename(FailedPackage, FPackageName::GetAssetPackageExtension())));
	CascadeConvMaterialTests::CleanupAssets(Folder);
	if (UNiagaraSystem* Remaining = FindObject<UNiagaraSystem>(nullptr, *(FailedPackage + TEXT(".MissingSystem_ConvertedV2"))))
	{
		TestFalse(TEXT("Failed output is no longer an asset"), Remaining->HasAnyFlags(RF_Public | RF_Standalone));
		TestFalse(TEXT("Failed output is no longer dirty"), Remaining->GetOutermost()->IsDirty());
	}
	IFileManager::Get().Delete(*(ReportDir / TEXT("report.json")));
	IFileManager::Get().Delete(*(ReportDir / TEXT("report.md")));
	IFileManager::Get().DeleteDirectory(*ReportDir);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMaterialBatchSaveRollbackTest, "CascadeConvV2.MaterialPolicy.BatchSaveRollback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMaterialBatchSaveRollbackTest::RunTest(const FString& Parameters)
{
	const FString TestId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + TestId;
	UMaterial* Material = NewObject<UMaterial>(CreatePackage(*(Folder / TEXT("Material"))), TEXT("Material"), RF_Public | RF_Standalone);
	const FString MaterialFile = FPackageName::LongPackageNameToFilename(Material->GetOutermost()->GetName(), FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	if (!TestTrue(TEXT("Original material saved"), UPackage::SavePackage(Material->GetOutermost(), Material, *MaterialFile, SaveArgs)))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	TArray<uint8> OriginalBytes;
	TestTrue(TEXT("Original material bytes read"), FFileHelper::LoadFileToArray(OriginalBytes, *MaterialFile));
	UMaterialInstanceConstant* Copy = NewObject<UMaterialInstanceConstant>(CreatePackage(*(Folder / TEXT("Copy"))), TEXT("Copy"), RF_Public | RF_Standalone);
	const FString CopyFile = FPackageName::LongPackageNameToFilename(Copy->GetOutermost()->GetName(), FPackageName::GetAssetPackageExtension());
	UNiagaraSystem* System = NewObject<UNiagaraSystem>(CreatePackage(*(Folder / TEXT("System"))), TEXT("System"), RF_Public | RF_Standalone);
	UNiagaraSystemFactoryNew::InitializeSystem(System, false);
	const FString SystemFile = FPackageName::LongPackageNameToFilename(System->GetOutermost()->GetName(), FPackageName::GetAssetPackageExtension());
	FCascadeConvConversionReport Report;
	Report.ModifiedMaterialPackages = { Material->GetOutermost()->GetName(), Copy->GetOutermost()->GetName() };
	int32 WriteCount = 0;
	AddExpectedErrorPlain(TEXT("Failed to save converted asset package"), EAutomationExpectedErrorFlags::Contains, 4);
	const bool bSaved = UCascadeConvBatchConvertCommandlet::SaveConvertedAssetsForTest(System, Report,
		[&WriteCount](UPackage*, UObject*, const FString& FileName)
		{
			++WriteCount;
			if (WriteCount == 3)
			{
				return false;
			}
			return FFileHelper::SaveStringToFile(TEXT("changed"), *FileName);
		});
	TestFalse(TEXT("Simulated system save fails"), bSaved);
	TestEqual(TEXT("Both material writes preceded system failure"), WriteCount, 3);
	TArray<uint8> RestoredBytes;
	TestTrue(TEXT("Material bytes still readable"), FFileHelper::LoadFileToArray(RestoredBytes, *MaterialFile));
	TestTrue(TEXT("Shared material restored on disk"), RestoredBytes == OriginalBytes);
	TestFalse(TEXT("New material copy removed from disk"), IFileManager::Get().FileExists(*CopyFile));
	TestFalse(TEXT("Failed system absent from disk"), IFileManager::Get().FileExists(*SystemFile));
	TestTrue(TEXT("Shared material remains dirty in memory"), Material->GetOutermost()->IsDirty());

	Copy->GetOutermost()->SetDirtyFlag(false);
	System->GetOutermost()->SetDirtyFlag(false);
	Report.SaveErrors.Reset();
	WriteCount = 0;
	const bool bEarlySave = UCascadeConvBatchConvertCommandlet::SaveConvertedAssetsForTest(System, Report,
		[this, &WriteCount](UPackage*, UObject*, const FString& FileName)
		{
			++WriteCount;
			TestTrue(TEXT("Failing write changes file before reporting failure"), FFileHelper::SaveStringToFile(TEXT("partial"), *FileName));
			return false;
		});
	TestFalse(TEXT("Early dependency save fails"), bEarlySave);
	TestEqual(TEXT("Later packages are not written"), WriteCount, 1);
	TestTrue(TEXT("Partially written material is readable after rollback"), FFileHelper::LoadFileToArray(RestoredBytes, *MaterialFile));
	TestTrue(TEXT("Partially written material restored"), RestoredBytes == OriginalBytes);
	TestFalse(TEXT("Unattempted material keeps clean state"), Copy->GetOutermost()->IsDirty());
	TestFalse(TEXT("Unattempted system keeps clean state"), System->GetOutermost()->IsDirty());

	// A real package: rollback reads the existing file, and plain text there logs load errors that fail the test
	TArray<uint8> OriginalSystemBytes;
	if (!TestTrue(TEXT("Existing system file created"), UPackage::SavePackage(System->GetOutermost(), System, *SystemFile, SaveArgs))
		|| !TestTrue(TEXT("Existing system bytes read"), FFileHelper::LoadFileToArray(OriginalSystemBytes, *SystemFile)))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	System->GetOutermost()->SetDirtyFlag(false);
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	for (bool bReadOnlySystem : { false, true })
	{
		TestTrue(TEXT("Material access mode set"), PlatformFile.SetReadOnly(*MaterialFile, !bReadOnlySystem));
		TestTrue(TEXT("System access mode set"), PlatformFile.SetReadOnly(*SystemFile, bReadOnlySystem));
		Report.SaveErrors.Reset();
		WriteCount = 0;
		const bool bReadOnlySave = UCascadeConvBatchConvertCommandlet::SaveConvertedAssetsForTest(System, Report,
			[&WriteCount](UPackage*, UObject*, const FString& FileName)
			{
				++WriteCount;
				// Model a writer rejecting a read-only package without changing its contents.
				return !IFileManager::Get().IsReadOnly(*FileName) && FFileHelper::SaveStringToFile(TEXT("changed"), *FileName);
			});
		TestFalse(TEXT("Read-only package causes save failure"), bReadOnlySave);
		TestEqual(TEXT("Writes stop at the read-only package"), WriteCount, bReadOnlySystem ? 3 : 1);
		TestEqual(TEXT("Material read-only state restored"), IFileManager::Get().IsReadOnly(*MaterialFile), !bReadOnlySystem);
		TestEqual(TEXT("System read-only state restored"), IFileManager::Get().IsReadOnly(*SystemFile), bReadOnlySystem);
		TestTrue(TEXT("Material bytes readable after read-only failure"), FFileHelper::LoadFileToArray(RestoredBytes, *MaterialFile));
		TestTrue(TEXT("Material bytes restored after read-only failure"), RestoredBytes == OriginalBytes);
		TArray<uint8> RestoredSystemBytes;
		TestTrue(TEXT("System bytes readable after read-only failure"), FFileHelper::LoadFileToArray(RestoredSystemBytes, *SystemFile));
		TestTrue(TEXT("System bytes restored after read-only failure"), RestoredSystemBytes == OriginalSystemBytes);
		TestFalse(TEXT("New dependency absent after read-only failure"), IFileManager::Get().FileExists(*CopyFile));
		TestEqual(TEXT("No rollback errors"), Report.SaveErrors.Num(), 1);
		TestTrue(TEXT("Material made writable for fixture cleanup"), PlatformFile.SetReadOnly(*MaterialFile, false));
		TestTrue(TEXT("System made writable for fixture cleanup"), PlatformFile.SetReadOnly(*SystemFile, false));
	}
	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}
#endif
