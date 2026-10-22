// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Misc/AutomationTest.h"
#include "AssetToolsModule.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMetaDataCompare.h"
#include "EntityMetaDataPackageScan.h"
#include "EntityMetaDataStore.h"
#include "EntityTestUtils.h"
#include "EntityTransformMetadata.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringOutputDevice.h"
#include "SceneGraphUtil.h"
#include "TransformEntityComponent.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/SoftObjectPath.h"

/**
 * Tests that a package's entity metadata gathered from its loaded objects matches what reading its file gives. The other
 * EntityMetaData tests live in the module itself; this one needs the entity test world of EntityTestSuite.
 */
namespace FEntityMetaDataSubsystemTests
{
	using namespace UE::EntityMetaData;

	BEGIN_DEFINE_SPEC(FEntityMetaDataSubsystemTestFixture, "SceneGraph.EditorWorkflows.EntityMetaData", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	END_DEFINE_SPEC(FEntityMetaDataSubsystemTestFixture)

	void FEntityMetaDataSubsystemTestFixture::Define()
	{
		Describe("LiveGathering", [this]()
		{
			It("GathersASavedPackageFromItsObjects", [this]()
			{
				FEntityTestHelpers::FEntityTestContext TestContext;
				UWorld* World = TestContext.TestWorld;
				if (!World)
				{
					AddError(TEXT("No test world"));
					return;
				}

				UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);

				verse::entity* Entity = NewObject<verse::entity>(World);
				UPackage* Package = World->GetPackage();
				const bool bWasDirty = Package->IsDirty();
				const bool bWasNewlyCreated = Package->HasAnyPackageFlags(PKG_NewlyCreated);
				ON_SCOPE_EXIT
				{
					Package->SetDirtyFlag(bWasDirty);
					if (bWasNewlyCreated)
					{
						Package->SetPackageFlags(PKG_NewlyCreated);
					}
					FEntityTestHelpers::RemoveTedsEntityData(Entity);
					FEntityAutomationAccess::Shutdown(Entity, World);
					UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
				};

				// The test world's package stands for a package loaded from its file and not modified since
				Package->SetDirtyFlag(false);
				Package->ClearPackageFlags(PKG_NewlyCreated);
				Package->MarkAsFullyLoaded();
				const FName PackageName = Package->GetFName();
				if (!TestTrue(TEXT("The package counts as clean and loaded"), FindCleanLoadedPackage(PackageName) == Package))
				{
					return;
				}

				FPackageContents Contents;
				GatherLivePackageContents(*Package, PackageName, FScanOptions(), Contents);
				TestTrue(TEXT("Marked as gathered live"), Contents.bGatheredLive);

				const FSoftObjectPath EntityPath(Entity);
				const FPackageEntity* Gathered = Contents.Entities.FindByPredicate([&EntityPath](const FPackageEntity& Candidate)
				{
					return Candidate.Path == EntityPath;
				});
				if (!TestNotNull(TEXT("The entity was gathered"), Gathered))
				{
					return;
				}
				TestEqual(TEXT("Class"), Gathered->ClassPath, Entity->GetClass()->GetClassPathName());
				TestFalse(TEXT("Not saved externally"), Gathered->bExternalPackage);

				// Reading always goes to the file, even for a clean loaded package; it has none here
				AddExpectedMessage(TEXT("Could not open"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, /*bIsRegex*/ false);
				FScanResult Result;
				TestFalse(TEXT("Reading ignores the live objects"), ReadPackageContents(TEXT("/NoSuchPackage.umap"), PackageName, FScanOptions(), Contents, &Result));
				TestEqual(TEXT("Nothing could be read"), Result.NumPackagesRead, 0);

				// A modified package no longer matches its file: a save handler falls back to reading it
				Package->SetDirtyFlag(true);
				TestNull(TEXT("A dirty package is not used"), FindCleanLoadedPackage(PackageName));
			});
		});

		Describe("DiskRoundTrip", [this]()
		{
			// What the scan reads from saved files (the world, then the external entity packages found in the folders their owners'
			// paths name) is what gathering the loaded objects gives: the invariant the save handler relies on when it gathers
			// instead of reading. The tree: Parent (world package) owns Child externally; Child keeps Mid in its own package, and
			// Mid owns Leaf externally, so Leaf is found in <World>/Parent/Child/Mid. A redirector left in Parent's folder is skipped.
			It("ReadsBackWhatTheLoadedPackagesGather", [this]()
			{
				FEntityTestHelpers::FEntityTestContext TestContext(EWorldType::Editor, /*bSetAsGWorld*/ false, /*bBeginPlay*/ false);
				UWorld* World = TestContext.TestWorld;
				if (!World)
				{
					AddError(TEXT("No test world"));
					return;
				}

				// SavePackage refuses packages outside the writable folders (UEditorEngine::IsPackageOKToSave), which /Temp is not; the
				// external entity package names derive from the world package name, so it moves before any entity is externalized
				UPackage* WorldPackage = World->GetPackage();
				const FString WritablePackageName = FString::Printf(TEXT("/EntityFrameworkEditorTests/EntityMetaDataRoundTrip_%s"), *FGuid::NewGuid().ToString());
				if (!TestTrue(TEXT("The test package is in a writable folder"),
					FAssetToolsModule::GetModule().Get().GetWritableFolderPermissionList()->PassesStartsWithFilter(WritablePackageName)))
				{
					return;
				}
				WorldPackage->Rename(*WritablePackageName, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);

				IConsoleVariable* MetadataEnabledCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Entity.PackageStructuredMetadataEnabled"));
				if (!TestNotNull(TEXT("Entity.PackageStructuredMetadataEnabled is registered"), MetadataEnabledCVar))
				{
					return;
				}
				MetadataEnabledCVar->Set(true, ECVF_SetByCode);
				const FString TempDirectory = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("EntityMetaDataRoundTrip"));
				IFileManager::Get().DeleteDirectory(*TempDirectory, /*RequireExists*/ false, /*Tree*/ true);
				ON_SCOPE_EXIT
				{
					MetadataEnabledCVar->Unset(ECVF_SetByCode);
					IFileManager::Get().DeleteDirectory(*TempDirectory, /*RequireExists*/ false, /*Tree*/ true);
				};

				UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
				verse::entity* Parent = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World));
				verse::entity* Child = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(Parent));
				verse::entity* Mid = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(Child));
				verse::entity* Leaf = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(Mid));
				ON_SCOPE_EXIT
				{
					for (verse::entity* Entity : { Leaf, Mid, Child, Parent })
					{
						if (Entity)
						{
							FEntityTestHelpers::RemoveTedsEntityData(Entity);
							FEntityAutomationAccess::Shutdown(Entity, World);
						}
					}
					UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
				};
				// Metadata for the parent (world package), the child (its own package) and the leaf (its own package, two levels down)
				const FTransform ParentTransform(FVector(100.0, 0.0, 0.0));
				const FTransform ChildLocalTransform(FRotator(0.0, 45.0, 0.0), FVector(0.0, 50.0, 0.0));
				const FTransform LeafLocalTransform(FVector(0.0, 0.0, 25.0));
				verse::transform_component* ParentTransformComponent = FEntityAutomationAccess::CreateComponent<verse::transform_component>(Parent);
				verse::transform_component* ChildTransformComponent = FEntityAutomationAccess::CreateComponent<verse::transform_component>(Child);
				verse::transform_component* LeafTransformComponent = FEntityAutomationAccess::CreateComponent<verse::transform_component>(Leaf);
				if (!TestNotNull(TEXT("Parent transform"), ParentTransformComponent) || !TestNotNull(TEXT("Child transform"), ChildTransformComponent)
					|| !TestNotNull(TEXT("Leaf transform"), LeafTransformComponent))
				{
					return;
				}
				ParentTransformComponent->SetGlobalFTransform(ParentTransform);
				ChildTransformComponent->SetLocalFTransform(ChildLocalTransform);
				LeafTransformComponent->SetLocalFTransform(LeafLocalTransform);

				Parent->SetSaveOwnedEntitiesAsExternalFiles(true);
				UE::EntityOverrideHelpers::CreateExternalObjectPackage(Parent, Child, /*bCanDirty*/ false);
				Mid->SetSaveOwnedEntitiesAsExternalFiles(true);
				UE::EntityOverrideHelpers::CreateExternalObjectPackage(Mid, Leaf, /*bCanDirty*/ false);
				UPackage* ChildPackage = Child->GetExternalPackage();
				UPackage* LeafPackage = Leaf->GetExternalPackage();
				if (!TestNotNull(TEXT("The child is saved in its own package"), ChildPackage) || !TestNotNull(TEXT("The leaf is saved in its own package"), LeafPackage))
				{
					return;
				}
				TestEqual(TEXT("Mid stays in the child's package"), Mid->GetPackage(), ChildPackage);
				TestTrue(TEXT("The leaf package nests under the child's, in Mid's folder"),
					LeafPackage->GetName().StartsWith(ChildPackage->GetName() + TEXT("/") + Mid->GetName() + TEXT("/")));

				// Save both under the temporary folder with the layout the scan expects: <World>.umap and <World>/<Child>.uasset.
				// SavePackage only saves a fully loaded package, finds no exports under the test context's transient package, and needs
				// RF_Standalone on the world as the asset
				WorldPackage->MarkAsFullyLoaded();
				WorldPackage->ClearFlags(RF_Transient);
				World->SetFlags(RF_Standalone);
				ON_SCOPE_EXIT
				{
					World->ClearFlags(RF_Standalone);
					WorldPackage->SetFlags(RF_Transient);
				};
				// SavePackage writes the structured metadata only with the package offset table (save.PackageOffsetTableEnabled, off by
				// default, and only registered in builds with WITH_OFFSET_TABLE): either way the gathered side must hold what the files hold
				IConsoleVariable* OffsetTableCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("save.PackageOffsetTableEnabled"));
				ON_SCOPE_EXIT
				{
					if (OffsetTableCVar)
					{
						OffsetTableCVar->Unset(ECVF_SetByCode);
					}
				};
				for (const bool bWithOffsetTable : { false, true })
				{
					if (!OffsetTableCVar)
					{
						if (bWithOffsetTable)
						{
							AddInfo(TEXT("No package offset table in this build: the structured metadata round trip is not covered"));
							break;
						}
					}
					else
					{
						OffsetTableCVar->Set(bWithOffsetTable, ECVF_SetByCode);
					}
					TArray<UPackage*> LoadedPackages;
					CollectLoadedEntityPackages(*WorldPackage, LoadedPackages);
					TestEqual(TEXT("The world, child and leaf packages are loaded"), LoadedPackages.Num(), 3);
					FString WorldFilename;
					FEntityMetaDataStore Gathered;
					for (UPackage* Package : LoadedPackages)
					{
						const bool bWorldPackage = Package == WorldPackage;
						const FString Filename = TempDirectory / Package->GetName().RightChop(1)
							+ (bWorldPackage ? FPackageName::GetMapPackageExtension() : FPackageName::GetAssetPackageExtension());
						FSavePackageArgs SaveArgs;
						SaveArgs.TopLevelFlags = RF_Standalone;
						SaveArgs.SaveFlags = SAVE_KeepDirty | SAVE_KeepPersistentGUID | SAVE_BulkDataByReference;
						FStringOutputDevice SaveErrors;
						SaveArgs.Error = &SaveErrors;
						SaveArgs.bSlowTask = false;
						const FSavePackageResultStruct Result = GEditor->Save(Package, bWorldPackage ? World : nullptr, *Filename, SaveArgs);
						if (!TestTrue(FString::Printf(TEXT("Saved '%s' (result %d): %s"), *Package->GetName(), static_cast<int32>(Result.Result), *SaveErrors), Result.Result == ESavePackageResult::Success))
						{
							return;
						}
						if (bWorldPackage)
						{
							WorldFilename = Filename;
						}

						FPackageContents Contents;
						GatherLivePackageContents(*Package, Package->GetFName(), FScanOptions(), Contents);
						Gathered.ApplyPackage(Contents);
					}

					// What renaming Child would leave in Parent's folder: a redirector under the old name, found by the listing
					const FString RedirectorPackageName = FPaths::GetPath(ChildPackage->GetName()) / TEXT("RenamedChild");
					{
						UPackage* RedirectorPackage = CreatePackage(*RedirectorPackageName);
						RedirectorPackage->MarkAsFullyLoaded();
						UObjectRedirector* Redirector = NewObject<UObjectRedirector>(RedirectorPackage, TEXT("RenamedChild"), RF_Public | RF_Standalone);
						// Any public destination: the scan only looks at the class, and the moved entity is private to the map
						Redirector->DestinationObject = LoadObject<UObject>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
						FSavePackageArgs SaveArgs;
						SaveArgs.TopLevelFlags = RF_Standalone;
						SaveArgs.SaveFlags = SAVE_BulkDataByReference;
						FStringOutputDevice SaveErrors;
						SaveArgs.Error = &SaveErrors;
						SaveArgs.bSlowTask = false;
						const FString Filename = TempDirectory / RedirectorPackageName.RightChop(1) + FPackageName::GetAssetPackageExtension();
						const FSavePackageResultStruct Result = GEditor->Save(RedirectorPackage, Redirector, *Filename, SaveArgs);
						Redirector->ClearFlags(RF_Standalone);
						if (!TestTrue(FString::Printf(TEXT("Saved the redirector (result %d): %s"), static_cast<int32>(Result.Result), *SaveErrors),
							Result.Result == ESavePackageResult::Success))
						{
							return;
						}
					}

					FEntityMetaDataStore Read;
					FScanResult ScanResult;
					if (!TestTrue(TEXT("The saved world reads back"), ScanPackageMetaData(WorldFilename, WorldPackage->GetFName(), FScanOptions(), Read, &ScanResult)))
					{
						return;
					}
					TestEqual(TEXT("Every package is opened once, the redirector included"), ScanResult.NumPackagesRead, 4);
					TestFalse(TEXT("The redirector is not applied"), Read.HasPackage(FName(RedirectorPackageName)));

					const FEntityMetaDataId ReadLeaf = Read.FindEntity(FSoftObjectPath(Leaf));
					if (TestTrue(TEXT("The leaf was found through Mid's folder"), ReadLeaf.IsSet()))
					{
						TestEqual(TEXT("The leaf's parent"), Read.GetParent(ReadLeaf), Read.FindEntity(FSoftObjectPath(Mid)));
						TestEqual(TEXT("The leaf's package"), Read.GetPackageName(ReadLeaf), LeafPackage->GetFName());
						const FEntityTransformMetadata* LeafTransform = Read.FindMetadata<FEntityTransformMetadata>(ReadLeaf);
						if (bWithOffsetTable && TestNotNull(TEXT("The leaf's transform was read"), LeafTransform))
						{
							TestTrue(TEXT("The leaf's local transform"), LeafTransform->LocalTransform.Equals(LeafLocalTransform));
						}
					}

					const FEntityMetaDataId ReadChild = Read.FindEntity(FSoftObjectPath(Child));
					if (!TestTrue(TEXT("The child was found through the folder"), ReadChild.IsSet()))
					{
						return;
					}
					TestEqual(TEXT("The child's parent"), Read.GetParent(ReadChild), Read.FindEntity(FSoftObjectPath(Parent)));
					TestEqual(TEXT("The child's package"), Read.GetPackageName(ReadChild), ChildPackage->GetFName());
					const FEntityTransformMetadata* ReadTransform = Read.FindMetadata<FEntityTransformMetadata>(ReadChild);
					if (!bWithOffsetTable)
					{
						TestNull(TEXT("Without the offset table the file has no structured metadata"), ReadTransform);
					}
					else if (TestNotNull(TEXT("The child's transform was read"), ReadTransform))
					{
						TestTrue(TEXT("The child's local transform"), ReadTransform->LocalTransform.Equals(ChildLocalTransform));
					}

					TArray<FEntityMetaDataDiff> Diffs;
					CompareStores(Read, Gathered, FCompareOptions(), Diffs);
					for (const FEntityMetaDataDiff& Diff : Diffs)
					{
						AddError(FString::Printf(TEXT("%s offset table: %s: %s"), bWithOffsetTable ? TEXT("With") : TEXT("Without"), *Diff.EntityPath.ToString(), *Diff.Detail));
					}
				}
			});
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
