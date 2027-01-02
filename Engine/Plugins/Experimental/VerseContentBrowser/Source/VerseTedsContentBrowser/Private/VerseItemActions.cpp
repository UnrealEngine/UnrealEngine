// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseItemActions.h"

#include "VerseAssetActions.h"
#include "VerseAssetUtils.h"
#include "VerseCodeActions.h"
#include "VerseContentSource.h"
#include "VerseDeleteDialog.h"
#include "VerseExtraItems.h"
#include "VerseFileUtils.h"
#include "VerseNewFileMenu.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Api/VerseCodeModelHeld.h"
#include "Api/VerseCodeModelQuery.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "CollectionManagerModule.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Containers/VersePath.h"
#include "ContentBrowserItemWidgets.h"
#include "DataStorage/Features.h"
#include "Editor.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/Application/IMenu.h"
#include "Framework/Application/MenuStack.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ICollectionContainer.h"
#include "ICollectionManager.h"
#include "ISolarisEditorModule.h"
#include "ISolarisModule.h"
#include "Misc/App.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "TedsVersePathRegistry.h"
#include "Types/VerseCodeModelPath.h"
#include "VerseCodeModel.h"
#include "VerseCodeModelSubsystem.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "VerseItemActions"

DEFINE_LOG_CATEGORY_STATIC(LogVerseItemActions, Log, All);

namespace VerseContentBrowser
{
	namespace Private
	{
		/**
		 * Returns the packages and the plugins of Sources which have the longest Verse path at or above VersePath. Returns an empty array
		 * when none is at or above it
		 */
		static TArray<const FVersePackagePath*> FindOwners(FStringView VersePath, const FVerseEditSources& Sources)
		{
			TArray<const FVersePackagePath*> Owners;
			int32 OwnerLen = 0;
			for (const TArray<FVersePackagePath>* Paths : { &Sources.Packages, &Sources.Plugins })
			{
				for (const FVersePackagePath& Candidate : *Paths)
				{
					const int32 CandidateLen = TrimVersePathEnd(Candidate.VersePath).Len();
					if (!IsAtOrBelowVersePath(VersePath, Candidate.VersePath) || CandidateLen < OwnerLen)
					{
						continue;
					}
					if (CandidateLen > OwnerLen)
					{
						Owners.Reset();
						OwnerLen = CandidateLen;
					}
					Owners.Add(&Candidate);
				}
			}
			return Owners;
		}

		/** Returns CheckDiskEdit for the package file of Asset, or for its path with no extension when the file is not on disk, such as a cooked asset */
		static FDiskEditCheck CheckAssetDiskEdit(const FAssetData& Asset, TConstArrayView<FVersePackagePath> Packages, TConstArrayView<FVersePackagePath> Plugins)
		{
			FString AssetFile = FindAssetFileOnDisk(Asset);
			if (AssetFile.IsEmpty() && !FPackageName::TryConvertLongPackageNameToFilename(Asset.PackageName.ToString(), AssetFile))
			{
				return { .Block = EDiskEditBlock::NoRoot };
			}
			return CheckDiskEdit(AssetFile, EDiskEditScope::Path, Packages, Plugins);
		}

		/**
		 * Returns the editable folders of the module at VersePath: the folders of the plugins for a virtual module, else the folders of the
		 * packages and of the plugins, as a content plugin can show its assets in a module of a package. Unset, with the reason of the edit
		 * Verb of the item Name in OutReason, when CheckDiskEdit refuses a folder for a reason other than a read-only package or plugin
		 */
		static TOptional<TArray<FVerseModuleFolder>> FindEditableModuleFolders(FStringView VersePath, EVerseEditItemKind Kind, const FVerseEditSources& Sources,
			const FText& Verb, const FString& Name, FText& OutReason)
		{
			TArray<FVerseModuleFolder> Folders = Kind == EVerseEditItemKind::VirtualModule ? TArray<FVerseModuleFolder>()
				: FindModuleFolders(VersePath, Sources.Packages, &DirectoryExistsInCase);
			for (FVerseModuleFolder& PluginFolder : FindModuleFolders(VersePath, Sources.Plugins, &DirectoryExistsInCase))
			{
				// A plugin with Verse code has a package of the same folder, and the folder is read-only when one of them is
				FVerseModuleFolder* PackageFolder = Folders.FindByPredicate([&PluginFolder](const FVerseModuleFolder& Folder) { return IsSameFolder(Folder.Folder, PluginFolder.Folder); });
				if (!PackageFolder)
				{
					Folders.Add(MoveTemp(PluginFolder));
				}
				else if (PluginFolder.Root->bIsReadOnly)
				{
					PackageFolder->Root = PluginFolder.Root;
				}
			}
			TArray<FVerseModuleFolder> EditableFolders;
			for (FVerseModuleFolder& Folder : Folders)
			{
				if (Folder.Root->bIsReadOnly)
				{
					continue;
				}
				// A read-only package or plugin can sit inside the folder of an editable one, such as a package of Epic inside a plugin of the
				// project, and the edit leaves its folder as it leaves each read-only folder of the module
				const FDiskEditCheck Check = CheckDiskEdit(Folder.Folder, EDiskEditScope::Folder, Sources.Packages, Sources.Plugins);
				if (Check.Block == EDiskEditBlock::ReadOnly)
				{
					continue;
				}
				if (Check.Block != EDiskEditBlock::None)
				{
					OutReason = MakeDiskEditError(Verb, Name, Check);
					return {};
				}
				EditableFolders.Add(MoveTemp(Folder));
			}
			return EditableFolders;
		}

		/**
		 * Returns the reason why a folder edit of the module Name cannot run when a package of Folders holds a legacy .vmodule file, as the
		 * compiler then gives a folder another module, and the folder no longer tells which module an edit changes
		 */
		static TOptional<FText> FindLegacyModuleFilesError(TConstArrayView<FVerseModuleFolder> Folders, const FText& Verb, const FString& Name)
		{
			const FVerseModuleFolder* LegacyFolder = Folders.FindByPredicate([](const FVerseModuleFolder& Folder) { return HoldsLegacyModuleFiles(Folder.Root->DirPath); });
			if (!LegacyFolder)
			{
				return {};
			}
			return FText::Format(LOCTEXT("LegacyModuleFiles", "Cannot {0} ``{1}``: the Verse package ``{2}`` has legacy .vmodule files, which can rename its modules."),
				Verb, FText::FromString(Name), FText::FromString(LegacyFolder->Root->Name));
		}

		/** Returns true for an item which changes the Verse program: each item but an extra asset and a virtual module */
		static bool ChangesVerseProgram(const FVerseEditItem& Item)
		{
			return Item.Kind != EVerseEditItemKind::VirtualModule && (Item.Kind != EVerseEditItemKind::Asset || !Item.bIsExtraAsset);
		}

		/** Returns true for an item whose edit needs a Verse build: an item which changes the Verse program, or a folder with .verse files */
		static bool NeedsVerseBuild(const FVerseEditItem& Item)
		{
			// A virtual module can hold a new .verse file which no build has read yet
			return ChangesVerseProgram(Item) || (!Item.Folder.IsEmpty() && !FVerseCodeActions::FindFolderFiles(Item.Folder).IsEmpty());
		}

		/** The outcome of BuildVerse */
		enum class EVerseBuildOutcome : uint8
		{
			NotBuilt,
			Passed,
			Failed,
		};

		/**
		 * Builds Verse as the Build Verse command does, and returns when the build ends. Builds the digest of the reflected assets first when
		 * bChangesAssets is true. Returns NotBuilt while the editor plays or simulates, because the Build Verse command builds nothing then
		 */
		static EVerseBuildOutcome BuildVerse(bool bChangesAssets)
		{
			ISolarisModule::Get().InvalidateCachedAllVersePackages();
			if (GEditor && (GEditor->PlayWorld || GEditor->bIsSimulatingInEditor))
			{
				return EVerseBuildOutcome::NotBuilt;
			}
			ISolarisEditorModule& SolarisEditor = ISolarisEditorModule::Get();
			// The Verse build after a failed digest build reads the old digest, which still has the deleted assets
			if (bChangesAssets && !SolarisEditor.BuildAssetsDigest())
			{
				return EVerseBuildOutcome::Failed;
			}
			// BuildScripts also returns false when the compiler allows no build, and the Verse Code Model then keeps the state of an earlier
			// build, such as LastBuildFailed. The Verse Code Model takes in the result of each build which runs, failed builds included
			UVerseCodeModelSubsystem* CodeModelSubsystem = UVerseCodeModelSubsystem::Get();
			bool bHasTakenResult = false;
			const FDelegateHandle ProgramChangedHandle = CodeModelSubsystem
				? CodeModelSubsystem->GetMutableCodeModel().Event().OnProgramChanged().AddLambda([&bHasTakenResult]() { bHasTakenResult = true; })
				: FDelegateHandle();
			const bool bHasPassed = SolarisEditor.BuildScripts(ISolarisEditorModule::EBuildScriptsInstigator::User);
			if (CodeModelSubsystem)
			{
				CodeModelSubsystem->GetMutableCodeModel().Event().OnProgramChanged().Remove(ProgramChangedHandle);
			}
			if (bHasPassed)
			{
				return EVerseBuildOutcome::Passed;
			}
			const bool bHasFailed = bHasTakenResult && CodeModelSubsystem && CodeModelSubsystem->GetCodeModel().GetState() == EVerseCodeModelState::LastBuildFailed;
			return bHasFailed ? EVerseBuildOutcome::Failed : EVerseBuildOutcome::NotBuilt;
		}

		/** A package or a plugin which holds a folder read by a folder edit or a text edit */
		struct FRootOfEdit
		{
			/** The folder of the package or the plugin */
			FString RootDir;

			/** The name of the package or the plugin */
			FString RootName;
		};

		/** Returns true for an item whose delete also deletes its declarations in the .verse files above it, such as `Guns := module` */
		static bool DeletesModuleDeclarations(const FVerseEditItem& Item)
		{
			// A virtual module can have a declaration which no Verse build has read yet, as after a failed build
			return Item.Kind == EVerseEditItemKind::FolderModule || Item.Kind == EVerseEditItemKind::VirtualModule;
		}

		/**
		 * Returns the editable packages and plugins of the folders read by the edit of Items: the folder of a folder module or a virtual module,
		 * and the folders of the modules above an item which a text edit searches for its declarations
		 */
		static TArray<FRootOfEdit> FindRootsOfEdits(TConstArrayView<FVerseEditItem> Items, const FVerseEditSources& Sources)
		{
			TArray<FRootOfEdit> Roots;
			auto AddRoot = [&Roots](const FVersePackagePath* Root)
			{
				if (Root && !Root->bIsReadOnly && !Roots.ContainsByPredicate([Root](const FRootOfEdit& Listed) { return IsSameFolder(Listed.RootDir, Root->DirPath); }))
				{
					Roots.Add({ .RootDir = Root->DirPath, .RootName = Root->Name });
				}
			};
			for (const FVerseEditItem& Item : Items)
			{
				if (!Item.Folder.IsEmpty())
				{
					// As FindEditableModuleFolders, a virtual module takes the folders of the plugins only
					const TConstArrayView<FVersePackagePath> Packages = Item.Kind == EVerseEditItemKind::VirtualModule ? TConstArrayView<FVersePackagePath>() : TConstArrayView<FVersePackagePath>(Sources.Packages);
					AddRoot(FindRootOfDiskPath(Item.Folder, Packages, Sources.Plugins));
				}
				// The Verse Code Model finds the file of a definition while it is available, with no folder
				const bool bSearchesDeclarations = DeletesModuleDeclarations(Item) || Item.Kind == EVerseEditItemKind::InlineModule
					|| (Item.Kind == EVerseEditItemKind::VerseDefinition && Sources.CodeModelState != EVerseCodeModelState::Available);
				FString ScopeVersePath = Item.VersePath;
				int32 Slash = INDEX_NONE;
				while (bSearchesDeclarations && ScopeVersePath.FindLastChar(TEXT('/'), Slash) && Slash > 0)
				{
					ScopeVersePath.LeftInline(Slash);
					for (const FVerseModuleFolder& Folder : FindModuleFolders(ScopeVersePath, Sources.Packages, &DirectoryExistsInCase))
					{
						AddRoot(Folder.Root);
					}
				}
			}
			return Roots;
		}

		/** Returns the names of NamesByVersePath which the Verse Code Model still holds after a Verse build */
		static TArray<FString> FindItemsLeftAfterBuild(const TMap<FString, FString>& NamesByVersePath)
		{
			TArray<FString> Names;
			const UVerseCodeModelSubsystem* CodeModelSubsystem = UVerseCodeModelSubsystem::Get();
			if (!CodeModelSubsystem || CodeModelSubsystem->GetCodeModel().GetState() != EVerseCodeModelState::Available)
			{
				return Names;
			}
			for (const TPair<FString, FString>& NameByVersePath : NamesByVersePath)
			{
				UE::Core::FVersePath Path;
				if (UE::Core::FVersePath::TryMake(Path, NameByVersePath.Key) && CodeModelSubsystem->GetCodeModel().Query().GetVersePathKind(Path) != ::EVersePathKind::Unknown)
				{
					Names.Add(NameByVersePath.Value);
				}
			}
			return Names;
		}

		/**
		 * Returns the reason why an edit of EditKind which starts a Verse build cannot run, when UnsavedPaths, the unsaved edits of the Verse Code
		 * Model, hold an edit, such as an edit in the Verse Class Editor, else an empty text. A Verse build drops such an edit, and a delete which
		 * fails can drop an edit inside the deleted item
		 */
		static FText FindEditLostInBuildError(EVerseEditKind EditKind, TConstArrayView<UE::Core::FVersePath> UnsavedPaths)
		{
			return UnsavedPaths.IsEmpty() ? FText() : FText::Format(LOCTEXT("UnsavedEditDropped", "Cannot {0}: ``{1}`` has unsaved changes which will be lost during the Verse build. Save them and try again."),
				GetVerseEditVerb(EditKind), FText::FromString(UnsavedPaths[0].ToString()));
		}

		/**
		 * Returns the delete of Items, or an empty function with the reason in OutReason. Items holds one item for each folder of a module with
		 * folders in several plugins
		 */
		static FVerseEditRun MakeDeleteEdit(TConstArrayView<FVerseEditItem> Items, const FVerseEditSources& Sources, FText& OutReason)
		{
			const FVerseCodeActions CodeActions(Sources);
			// The refusal for an unsaved edit needs no search of declarations, so it goes first, as a menu checks each selected item
			if (!Sources.UnsavedVersePaths.IsEmpty() && Algo::AnyOf(Items, &NeedsVerseBuild))
			{
				OutReason = FindEditLostInBuildError(EVerseEditKind::Delete, Sources.UnsavedVersePaths);
				return {};
			}
			const bool bIsPlaying = GEditor && (GEditor->PlayWorld || GEditor->bIsSimulatingInEditor);
			TArray<FVerseEditItem> AssetItems;
			TArray<TFunction<FString()>> CodeDeletes;
			// A module can have folders and declarations `Name := module` in the .verse files above them, and a delete removes them all
			TMap<FString, TFunction<FString()>> DeclarationDeletesByModule;
			for (const FVerseEditItem& Item : Items)
			{
				if (DeletesModuleDeclarations(Item) && !DeclarationDeletesByModule.Contains(Item.VersePath))
				{
					FText DeclarationsReason;
					TFunction<FString()> DeclarationsDelete = CodeActions.MakeModuleDeclarationsDelete(Item, DeclarationsReason);
					if (!DeclarationsReason.IsEmpty())
					{
						OutReason = MoveTemp(DeclarationsReason);
						return {};
					}
					// A virtual module with no .verse file starts a Verse build only by the delete of its declarations, and the check of Play In
					// Editor in MakeEditOfRows reads only the files of its folder
					if (DeclarationsDelete && bIsPlaying)
					{
						OutReason = FText::Format(LOCTEXT("DeclarationsWhilePlaying", "Cannot delete ``{0}`` while the editor plays."), FText::FromString(Item.Name));
						return {};
					}
					DeclarationDeletesByModule.Add(Item.VersePath, MoveTemp(DeclarationsDelete));
				}
				// While a build runs, the delete of a reflected asset or of the .verse files of a folder would not reach the build, as for the delete
				// of a class, and the build after the delete cannot start
				if (Sources.CodeModelState == EVerseCodeModelState::Building && NeedsVerseBuild(Item))
				{
					OutReason = FText::Format(LOCTEXT("FolderBuildRuns", "Cannot delete ``{0}`` while the Verse build runs."), FText::FromString(Item.Name));
					return {};
				}
				if (FText UnsavedError = CodeActions.FindFolderFilesUnsavedError(EVerseEditKind::Delete, Item); !UnsavedError.IsEmpty())
				{
					OutReason = MoveTemp(UnsavedError);
					return {};
				}
				if (Item.Kind != EVerseEditItemKind::VerseDefinition && Item.Kind != EVerseEditItemKind::InlineModule)
				{
					AssetItems.Add(Item);
					continue;
				}
				TFunction<FString()> Delete = CodeActions.MakeDelete(Item, OutReason);
				if (!Delete)
				{
					return {};
				}
				CodeDeletes.Add(MoveTemp(Delete));
			}
			TSharedPtr<FVerseAssetDelete> AssetDelete = AssetItems.IsEmpty() ? nullptr : MakeAssetDelete(AssetItems, Sources, OutReason);
			if (!AssetItems.IsEmpty() && !AssetDelete)
			{
				return {};
			}
			const bool bDeletesVerseCode = !CodeDeletes.IsEmpty() || Algo::AnyOf(DeclarationDeletesByModule, [](const TPair<FString, TFunction<FString()>>& Pair) { return static_cast<bool>(Pair.Value); })
				|| Algo::AnyOf(AssetItems, [](const FVerseEditItem& Item)
			{
				return !Item.Folder.IsEmpty() && !FVerseCodeActions::FindFolderFiles(Item.Folder).IsEmpty();
			});
			const bool bStartsBuild = bDeletesVerseCode || Algo::AnyOf(AssetItems, &ChangesVerseProgram);
			if (FText UnsavedEditError = bStartsBuild ? FindEditLostInBuildError(EVerseEditKind::Delete, Sources.UnsavedVersePaths) : FText(); !UnsavedEditError.IsEmpty())
			{
				OutReason = MoveTemp(UnsavedEditError);
				return {};
			}
			return [Items = TArray<FVerseEditItem>(Items), RootsOfEdits = FindRootsOfEdits(Items, Sources), AssetItems = MoveTemp(AssetItems), CodeDeletes = MoveTemp(CodeDeletes),
				DeclarationDeletesByModule = MoveTemp(DeclarationDeletesByModule), AssetDelete = MoveTemp(AssetDelete), bStartsBuild, Packages = Sources.Packages, Plugins = Sources.Plugins]
				(const TSharedRef<UE::Editor::ContentBrowser::FItemEditResult>& Result)
			{
				// The checks of the menu read only the folder of a folder delete, as a menu checks many items. The delete reads each file below the
				// folder before its dialog, and again after it, as the disk can change while the dialog waits for the user. An asset takes the check
				// of the menu again, and an asset with no package or plugin takes the owners of its Verse path there
				auto FindDiskEditError = [&AssetItems, &Packages, &Plugins]() -> FText
				{
					for (const FVerseEditItem& Item : AssetItems)
					{
						FDiskEditCheck Check;
						if (!Item.Folder.IsEmpty())
						{
							Check = CheckDiskEdit(Item.Folder, EDiskEditScope::FolderTree, Packages, Plugins);
						}
						else if (Item.Asset.IsValid())
						{
							Check = CheckAssetDiskEdit(Item.Asset, Packages, Plugins);
						}
						if (Check.Block != EDiskEditBlock::None && (!Item.Folder.IsEmpty() || Check.Block != EDiskEditBlock::NoRoot))
						{
							return MakeDiskEditError(GetVerseEditVerb(EVerseEditKind::Delete), Item.Name, Check);
						}
					}
					return FText();
				};
				// The checks of the folders follow the links of each package and plugin, and they change nothing on disk
				if (const FText DiskEditError = [&FindDiskEditError]() { const FScopedFolderQueryCache FolderQueryCache; return FindDiskEditError(); }(); !DiskEditError.IsEmpty())
				{
					Result->SetFailed(DiskEditError);
					return;
				}
				// One dialog lists every item, Verse code and assets, so a cancel leaves every item as it is. The assets load before the dialog,
				// which lists the assets which use them, as the delete dialog of the old Content Browser does
				// The delete dialog waits for a user, and the load of the assets before it costs time, so an unattended editor cancels the
				// delete, as FMessageDialog::Open gives its default answer there
				if (FApp::IsUnattended())
				{
					Result->SetCancelled();
					return;
				}
				if (AssetDelete)
				{
					FText LoadReason;
					const EVerseAssetLoadResult LoadResult = AssetDelete->LoadAssets(LoadReason);
					if (LoadResult == EVerseAssetLoadResult::Cancelled)
					{
						Result->SetCancelled();
						return;
					}
					if (LoadResult == EVerseAssetLoadResult::Failed)
					{
						Result->SetFailed(LoadReason);
						return;
					}
					// An asset of a folder can be reflected in Verse, such as in the folder of a virtual module, and the delete then builds
					if (const FText UnsavedEditError = !bStartsBuild && AssetDelete->HasReflectedAssets() ? FindEditLostInBuildError(EVerseEditKind::Delete, FindUnsavedVersePaths()) : FText(); !UnsavedEditError.IsEmpty())
					{
						Result->SetFailed(UnsavedEditError);
						return;
					}
				}
				const TOptional<FVerseAssetDeleteChoice> Choice = OpenDeleteDialog(Items, AssetDelete);
				if (!Choice.IsSet())
				{
					Result->SetCancelled();
					return;
				}
				// A link above a package can change while the dialog waits for the user
				ForgetResolvedRoots();
				// The checks after the dialog, and the delete of the Verse code, which writes files and deletes no folder, share the links which they
				// follow. The asset delete runs after the cache ends, as it deletes folders and can wait for a dialog of source control
				TOptional<FScopedFolderQueryCache> FolderQueryCache(InPlace);
				if (const FText DiskEditError = FindDiskEditError(); !DiskEditError.IsEmpty())
				{
					Result->SetFailed(DiskEditError);
					return;
				}
				if (const FText AddedAssetError = AssetDelete ? AssetDelete->FindAddedAssetError() : FText(); !AddedAssetError.IsEmpty())
				{
					Result->SetFailed(AddedAssetError);
					return;
				}
				// The checks of the menu read the .vmodule files of the asset registry, which lists a file added on disk some moments later. The
				// walk of each folder of a package costs time, so it runs once, right before the delete
				if (const FRootOfEdit* LegacyRoot = RootsOfEdits.FindByPredicate([](const FRootOfEdit& Root) { return HoldsLegacyModuleFilesOnDisk(Root.RootDir); }))
				{
					Result->SetFailed(FText::Format(LOCTEXT("LegacyModuleFilesOnDisk", "Cannot delete the selected items: the Verse package ``{0}`` has legacy .vmodule files, which can rename its modules."),
						FText::FromString(LegacyRoot->RootName)));
					return;
				}
				// The delete also starts a Verse build for an asset reflected in Verse which is no item, such as an asset added with Add to Pending
				// Deletes of the dialog, and for a .verse file added to a folder while the dialog is open
				const bool bStartsBuildNow = bStartsBuild || (AssetDelete && AssetDelete->HasReflectedAssets()) || Algo::AnyOf(AssetItems, [](const FVerseEditItem& Item)
				{
					return !Item.Folder.IsEmpty() && !FVerseCodeActions::FindFolderFiles(Item.Folder).IsEmpty();
				});
				if (const FText UnsavedEditError = !bStartsBuild && bStartsBuildNow ? FindEditLostInBuildError(EVerseEditKind::Delete, FindUnsavedVersePaths()) : FText(); !UnsavedEditError.IsEmpty())
				{
					Result->SetFailed(UnsavedEditError);
					return;
				}
				// The names of the deleted Verse definitions and modules, which the Verse build after the delete removes
				TMap<FString, FString> DeletedNamesByVersePath;
				for (const TFunction<FString()>& Delete : CodeDeletes)
				{
					if (const FString VersePath = Delete(); !VersePath.IsEmpty())
					{
						const FVerseEditItem* Item = Items.FindByPredicate([&VersePath](const FVerseEditItem& Candidate) { return Candidate.VersePath == VersePath; });
						DeletedNamesByVersePath.Add(VersePath, Item ? Item->Name : VersePath);
					}
				}
				bool bChangesVerseProgram = !DeletedNamesByVersePath.IsEmpty();
				FolderQueryCache.Reset();
				const FVerseAssetDeleteResult AssetResult = AssetDelete ? AssetDelete->Run(Choice.GetValue()) : FVerseAssetDeleteResult();
				const bool bChangesAssets = AssetResult.bHasDeleted;
				if (bChangesAssets)
				{
					// An asset of a folder, an asset added in the delete dialog or a localized variant can be reflected in Verse, and no item tells
					bChangesVerseProgram |= AssetResult.bHasDeletedReflectedAssets || Algo::AnyOf(AssetItems, &ChangesVerseProgram);
				}
				// A virtual module can hold a new .verse file which no build has read yet
				bChangesVerseProgram |= AssetResult.bHasDeletedVerseFiles;
				// The declarations of a module go only when each of its folders is gone, as a folder with an asset which the engine could not
				// delete stays with its .verse files
				for (const TPair<FString, TFunction<FString()>>& DeclarationsDelete : DeclarationDeletesByModule)
				{
					// An asset can share the Verse path of a module, as the asset Props beside the folder Props, and it has no folder
					const bool bHasDeletedEachFolder = !AssetItems.ContainsByPredicate([&DeclarationsDelete, &AssetResult](const FVerseEditItem& Item)
					{
						return DeletesModuleDeclarations(Item) && Item.VersePath == DeclarationsDelete.Key && !AssetResult.DeletedFolders.Contains(Item.Folder);
					});
					if (!bHasDeletedEachFolder)
					{
						continue;
					}
					const bool bHasDeletedDeclarations = DeclarationsDelete.Value && !DeclarationsDelete.Value().IsEmpty();
					bChangesVerseProgram |= bHasDeletedDeclarations;
					const FVerseEditItem* Item = AssetItems.FindByPredicate([&DeclarationsDelete](const FVerseEditItem& Candidate)
					{
						return DeletesModuleDeclarations(Candidate) && Candidate.VersePath == DeclarationsDelete.Key;
					});
					DeletedNamesByVersePath.Add(DeclarationsDelete.Key, Item ? Item->Name : DeclarationsDelete.Key);
				}
				// A module stays in part when one of its folders stays on disk, such as a folder with a file of another type or with an asset which
				// the engine could not delete. A delete which changed nothing leaves each such module whole
				const bool bHasChanged = bChangesVerseProgram || bChangesAssets;
				TArray<FString> PartlyDeletedNames;
				// Two modules can share a name, such as /A/Guns and /B/Guns, so the Verse paths tell which modules have their reason
				TSet<FString> PartlyDeletedVersePaths;
				auto AddPartlyDeleted = [&PartlyDeletedNames, &PartlyDeletedVersePaths](const FVerseEditItem& Item)
				{
					PartlyDeletedNames.AddUnique(Item.Name);
					PartlyDeletedVersePaths.Add(Item.VersePath);
				};
				TArray<FString> NotDeletedNames = AssetResult.AssetsLeft;
				for (const FVerseEditItem& Item : AssetItems)
				{
					if (Item.Folder.IsEmpty() || AssetResult.DeletedFolders.Contains(Item.Folder))
					{
						continue;
					}
					if (bHasChanged)
					{
						AddPartlyDeleted(Item);
					}
					else
					{
						NotDeletedNames.AddUnique(Item.Name);
					}
				}
				// A module also stays in part when it has a folder which the edit leaves, such as a folder of a read-only plugin. No Verse build
				// follows the delete of a virtual module with no .verse file to tell it, so the disk tells it for each module
				for (const FVerseEditItem& Item : AssetItems)
				{
					const bool bIsModuleFolder = Item.Kind == EVerseEditItemKind::FolderModule || Item.Kind == EVerseEditItemKind::VirtualModule;
					if (!bIsModuleFolder || !AssetResult.DeletedFolders.Contains(Item.Folder))
					{
						continue;
					}
					// As FindEditableModuleFolders, a virtual module has folders in the plugins only
					const bool bHasFolderLeft = (Item.Kind == EVerseEditItemKind::FolderModule && !FindModuleFolders(Item.VersePath, Packages, &DirectoryExistsInCase).IsEmpty())
						|| !FindModuleFolders(Item.VersePath, Plugins, &DirectoryExistsInCase).IsEmpty();
					if (bHasFolderLeft)
					{
						AddPartlyDeleted(Item);
					}
				}
				// The reasons of the end of the edit, one on each line of the notification
				TArray<FText> Reasons;
				if (!PartlyDeletedNames.IsEmpty())
				{
					Reasons.Add(FText::Format(LOCTEXT("PartlyDeleted", "Only part of ``{0}`` is deleted: some of its files stay on disk."),
						FText::FromString(FString::Join(PartlyDeletedNames, TEXT("``, ``")))));
				}
				if (!NotDeletedNames.IsEmpty())
				{
					const FText Names = FText::FromString(FString::Join(NotDeletedNames, TEXT("``, ``")));
					Reasons.Add(NotDeletedNames.Num() == 1
						? FText::Format(LOCTEXT("ItemNotDeleted", "``{0}`` is not deleted."), Names)
						: FText::Format(LOCTEXT("ItemsNotDeleted", "``{0}`` are not deleted."), Names));
				}
				// A delete which changed nothing ends with the reasons of its items. A failed delete of Verse code showed its own dialog
				if (!bHasChanged)
				{
					Result->SetFailed(FText::Join(FText::FromString(TEXT("\n")), Reasons));
					return;
				}
				auto SetDoneOrRowChangeFailed = [&Result, &Reasons]()
				{
					if (Reasons.IsEmpty())
					{
						Result->SetDone({});
						return;
					}
					Result->SetRowChangeFailed(FText::Join(FText::FromString(TEXT("\n")), Reasons));
				};
				if (!bChangesVerseProgram)
				{
					SetDoneOrRowChangeFailed();
					return;
				}
				// The edit runs before BulkDeleteItems returns, and Done would clear the reason before the view reads it. The deleted items stay
				// in the Verse Browser until a Verse build passes, so the edit stays at RowChangeFailed
				const EVerseBuildOutcome BuildOutcome = BuildVerse(bChangesAssets);
				if (BuildOutcome == EVerseBuildOutcome::Failed)
				{
					Reasons.Insert(LOCTEXT("DeleteBuildFailed", "The Verse build after the delete failed: other Verse code can still use the deleted items. The Output Log gives the errors."), 0);
					SetDoneOrRowChangeFailed();
					return;
				}
				if (BuildOutcome == EVerseBuildOutcome::NotBuilt)
				{
					Reasons.Insert(LOCTEXT("DeleteNotBuilt", "The items are deleted, but the Verse build did not start. Select Build Verse Code to remove them from the Verse Browser."), 0);
					SetDoneOrRowChangeFailed();
					return;
				}
				// A part of a module can sit where the delete cannot reach it, such as a folder of a read-only plugin, and the module then stays
				// A module with a folder left on disk has its reason already
				for (const FString& VersePath : PartlyDeletedVersePaths)
				{
					DeletedNamesByVersePath.Remove(VersePath);
				}
				const TArray<FString> NamesLeft = FindItemsLeftAfterBuild(DeletedNamesByVersePath);
				if (!NamesLeft.IsEmpty())
				{
					const FText Names = FText::FromString(FString::Join(NamesLeft, TEXT("``, ``")));
					Reasons.Add(NamesLeft.Num() == 1
						? FText::Format(LOCTEXT("ItemLeftAfterDelete", "``{0}`` still exists after the delete: Verse code which the Verse Browser cannot edit, or did not find, still declares it."), Names)
						: FText::Format(LOCTEXT("ItemsLeftAfterDelete", "``{0}`` still exist after the delete: Verse code which the Verse Browser cannot edit, or did not find, still declares them."), Names));
				}
				SetDoneOrRowChangeFailed();
			};
		}

		/** Returns true for an item with a file or a folder of its name. Windows treats two such names which differ only in case as one */
		static bool HasNameOnDisk(const FVerseEditItem& Item)
		{
			return Item.Kind == EVerseEditItemKind::Asset || Item.Kind == EVerseEditItemKind::FolderModule || Item.Kind == EVerseEditItemKind::VirtualModule;
		}

		/** Returns the row of the module or the domain at ParentVersePath, or of its virtual module */
		static UE::Editor::DataStorage::RowHandle FindModuleRow(UE::Editor::DataStorage::ICoreProvider& Storage, FVerseExtraItems& ExtraItems, const FString& ParentVersePath)
		{
			using namespace UE::Editor::DataStorage;

			// A class or a field can have the Verse path of a virtual module, so the kind of the row is tested, as in FVerseExtraItems::FindVerseLocationRow
			const RowHandle ModuleRow = ResolveVersePathRow(Storage, ParentVersePath).GetValueOr(FTedsRowHandle{});
			const UE::Editor::DataStorage::EVersePathKind Kind = Storage.IsRowAvailable(ModuleRow) ? GetVersePathKind(Storage, ModuleRow).GetValueOr(UE::Editor::DataStorage::EVersePathKind::Undetermined) : UE::Editor::DataStorage::EVersePathKind::Undetermined;
			if (Kind == UE::Editor::DataStorage::EVersePathKind::Domain || Kind == UE::Editor::DataStorage::EVersePathKind::Module)
			{
				return ModuleRow;
			}
			for (const RowHandle ExtraRow : ExtraItems.FindItemsByVersePath(ParentVersePath))
			{
				if (Storage.HasColumns<FVerseVirtualModuleTag>(ExtraRow))
				{
					return ExtraRow;
				}
			}
			return InvalidRowHandle;
		}

		/**
		 * Returns true when the module at ParentVersePath holds an item named Name, other than FreedItem and the other rows of its asset, such as
		 * the variable Rock_asset of the class Rock, as a rename of FreedItem frees their names. FreedItem is null for a copy, which frees no name.
		 * NameCase sets how the names compare: with case as Verse does, or without case for a name on disk
		 */
		static bool IsNameTaken(UE::Editor::DataStorage::ICoreProvider& Storage, FVerseExtraItems& ExtraItems, const FString& ParentVersePath,
			const FString& Name, ESearchCase::Type NameCase, const FVerseEditItem* FreedItem)
		{
			using namespace UE::Editor::DataStorage;

			const RowHandle ModuleRow = FindModuleRow(Storage, ExtraItems, ParentVersePath);
			TArray<RowHandle> Rows = GetVersePathChildRows(Storage, ModuleRow).GetValueOr(TArray<RowHandle>());
			if (Storage.IsRowAvailable(ModuleRow))
			{
				Rows.Append(ExtraItems.FindItems(ModuleRow));
			}
			// A field of a .verse file can have the asset of FreedItem as its value, also at the path of its variable, such as Rock_asset for an
			// asset with no variable, and it keeps its name after the rename. After a failed Verse build, IsDefinedInVerseFile cannot tell such a
			// field, so each row keeps its name
			const FString AssetVersePath = FreedItem && FreedItem->Asset.IsValid() ? FPaths::GetPath(FreedItem->VersePath) / FreedItem->Asset.AssetName.ToString() : FString();
			const UVerseCodeModelSubsystem* CodeModelSubsystem = UVerseCodeModelSubsystem::Get();
			const bool bCanTellFile = CodeModelSubsystem && CodeModelSubsystem->GetCodeModel().GetState() == EVerseCodeModelState::Available;
			return Rows.ContainsByPredicate([&Storage, &Name, NameCase, FreedItem, &AssetVersePath, bCanTellFile](RowHandle Row)
			{
				// The view checks many names for the free name of one copy, so the Verse path is read only for a row of the name
				if (!GetVersePathNameString(Storage, Row).Equals(Name, NameCase))
				{
					return false;
				}
				// A copy frees no name, so each row of the name takes it
				if (!FreedItem)
				{
					return true;
				}
				const FString RowVersePath = GetItemVersePath(Storage, Row);
				if (IsSameVersePath(RowVersePath, FreedItem->VersePath))
				{
					return false;
				}
				const bool bIsAssetPath = !AssetVersePath.IsEmpty() && (IsSameVersePath(RowVersePath, AssetVersePath) || IsSameVersePath(RowVersePath, AssetVersePath + TEXT("_asset")));
				return !bIsAssetPath || !bCanTellFile || FindVerseAssetData(Storage, Row).GetSoftObjectPath() != FreedItem->Asset.GetSoftObjectPath() || IsDefinedInVerseFile(RowVersePath);
			});
		}

		/**
		 * Returns why Name is not valid for Item in the module at ParentVersePath, as a Verse build finds a definition ambiguous when it shares
		 * its name with a module around it, or with a definition of such a module. Unset when no such module uses Name. FreedItem does not
		 * count, as for IsNameTaken
		 */
		static TOptional<FText> FindAmbiguousNameError(UE::Editor::DataStorage::ICoreProvider& Storage, FVerseExtraItems& ExtraItems,
			const FVerseEditItem& Item, const FString& ParentVersePath, const FString& Name, const FVerseEditItem* FreedItem)
		{
			if (!ChangesVerseProgram(Item))
			{
				return {};
			}
			// The check runs on each key press of the inline rename, so it reads only the few modules around the item. A name which a module
			// inside ParentVersePath also uses fails the Verse build after the rename, as any other conflict which the checks cannot see
			// The domain itself has no name in the Verse program
			FString ModuleVersePath = ParentVersePath;
			for (FString EnclosingVersePath = FPaths::GetPath(ModuleVersePath); !EnclosingVersePath.IsEmpty(); EnclosingVersePath = FPaths::GetPath(ModuleVersePath))
			{
				if (FPaths::GetCleanFilename(ModuleVersePath).Equals(Name, ESearchCase::CaseSensitive))
				{
					return FText::Format(LOCTEXT("EnclosingModuleName", "A module around the item has the name ``{0}``."), FText::FromString(Name));
				}
				if (IsNameTaken(Storage, ExtraItems, EnclosingVersePath, Name, ESearchCase::CaseSensitive, FreedItem))
				{
					return FText::Format(LOCTEXT("EnclosingName", "``{0}``, a module around ``{1}``, holds an item of this name already."),
						FText::FromString(FPaths::GetCleanFilename(EnclosingVersePath)), FText::FromString(FPaths::GetCleanFilename(ParentVersePath)));
				}
				ModuleVersePath = MoveTemp(EnclosingVersePath);
			}
			return {};
		}

		/**
		 * Returns false with the reason in OutReason when Name cannot name Item, or its copy, in the module at ParentVersePath. FreedItem is the
		 * item whose names the edit frees, as for IsNameTaken
		 */
		static bool VerifyItemName(UE::Editor::DataStorage::ICoreProvider& Storage, FVerseExtraItems& ExtraItems, const FVerseEditItem& Item,
			const FString& ParentVersePath, const FString& Name, const FVerseEditItem* FreedItem, FText& OutReason)
		{
			// The Verse Browser lists an item only at a valid Verse path, so an extra asset or a virtual module named Map-01 would leave the view,
			// though the Content Browser takes that name. A Verse identifier can still be reserved, such as `_`, which FVerseCodeModel::RenameClass
			// refuses too
			if (!UE::Core::FVersePath::IsValidIdent(*Name, &OutReason)
				|| (ChangesVerseProgram(Item) && !VerifyNewVerseFileName(Name, [](const FString&) { return false; }, OutReason)))
			{
				return false;
			}
			if (IsNameTaken(Storage, ExtraItems, ParentVersePath, Name, HasNameOnDisk(Item) ? ESearchCase::IgnoreCase : ESearchCase::CaseSensitive, FreedItem))
			{
				OutReason = FText::Format(LOCTEXT("TakenItemName", "``{0}`` holds an item of this name already."), FText::FromString(FPaths::GetCleanFilename(ParentVersePath)));
				return false;
			}
			if (TOptional<FText> AmbiguousError = FindAmbiguousNameError(Storage, ExtraItems, Item, ParentVersePath, Name, FreedItem))
			{
				OutReason = MoveTemp(AmbiguousError.GetValue());
				return false;
			}
			return true;
		}

		/**
		 * Returns true when the asset reflection gives the asset of Item a variable of its value, such as Rock_asset for Rock. Some kinds of
		 * asset, such as a packed mesh, get only their class
		 */
		static bool HasAssetVariable(UE::Editor::DataStorage::ICoreProvider& Storage, const FVerseEditItem& Item)
		{
			const FString VariableVersePath = FPaths::GetPath(Item.VersePath) / Item.Asset.AssetName.ToString() + TEXT("_asset");
			const UE::Editor::DataStorage::RowHandle VariableRow = ResolveVersePathRow(Storage, VariableVersePath).GetValueOr(FTedsRowHandle{});
			if (Item.bIsExtraAsset || !Storage.IsRowAvailable(VariableRow))
			{
				return false;
			}
			// Another asset can own the Verse path, such as an asset Rock_asset, whose class has that path. A field of a .verse file is not the
			// variable, also with the asset as its value, as the rewrite of its uses would change the uses of a field of the code. A field whose
			// asset the registry has not resolved yet counts as the variable only when the Verse Code Model can tell that no .verse file declares it
			const FSoftObjectPath VariableAssetPath = FindVerseAssetData(Storage, VariableRow).GetSoftObjectPath();
			const UVerseCodeModelSubsystem* CodeModelSubsystem = UVerseCodeModelSubsystem::Get();
			const bool bCanTellFile = CodeModelSubsystem && CodeModelSubsystem->GetCodeModel().GetState() == EVerseCodeModelState::Available;
			return GetVersePathKind(Storage, VariableRow).GetValueOr(UE::Editor::DataStorage::EVersePathKind::Undetermined) == UE::Editor::DataStorage::EVersePathKind::Field
				&& (VariableAssetPath == Item.Asset.GetSoftObjectPath() || (VariableAssetPath.IsNull() && bCanTellFile)) && !IsDefinedInVerseFile(VariableVersePath);
		}

		/**
		 * Returns the Verse names of the asset of Item, or of its copy, named NewName. The asset reflection names the class of the asset and, for
		 * most kinds of asset, the variable of its value, such as Stone and Stone_asset. An extra asset has only its name
		 */
		static TArray<FString, TInlineAllocator<3>> MakeAssetVerseNames(UE::Editor::DataStorage::ICoreProvider& Storage, const FVerseEditItem& Item, const FString& NewName)
		{
			const FString AssetName = MakeAssetName(Item, NewName);
			TArray<FString, TInlineAllocator<3>> Names{ AssetName };
			if (HasAssetVariable(Storage, Item))
			{
				Names.Add(AssetName + TEXT("_asset"));
			}
			Names.AddUnique(AssetName + GetAssetVerseSuffix(Item));
			return Names;
		}

		/**
		 * Returns false with the reason in OutReason when VerifyItemName fails for a Verse name of MakeAssetVerseNames, in the module at
		 * ParentVersePath
		 */
		static bool VerifyAssetNames(UE::Editor::DataStorage::ICoreProvider& Storage, FVerseExtraItems& ExtraItems, const FVerseEditItem& Item,
			const FString& ParentVersePath, const FString& NewName, const FVerseEditItem* FreedItem, FText& OutReason)
		{
			return Algo::AllOf(MakeAssetVerseNames(Storage, Item, NewName), [&Storage, &ExtraItems, &Item, &ParentVersePath, FreedItem, &OutReason](const FString& Name)
			{
				return VerifyItemName(Storage, ExtraItems, Item, ParentVersePath, Name, FreedItem, OutReason);
			});
		}

		/** Returns why NewName cannot name Item after a rename, else unset */
		static TOptional<FText> FindNameError(const FVerseEditItem& Item, const FString& NewName)
		{
			using namespace UE::Editor::DataStorage;

			// Refused as in the Verse Explorer, because Windows treats two folder names which differ only in case as one. The engine renames an
			// asset in its case, as the old Content Browser does
			const bool bIsFolder = Item.Kind == EVerseEditItemKind::FolderModule || Item.Kind == EVerseEditItemKind::VirtualModule;
			if (bIsFolder && NewName.Equals(Item.Name, ESearchCase::IgnoreCase))
			{
				return LOCTEXT("CaseOnlyRename", "A rename can't only change the letter case of a name.");
			}
			// The name checks read the module rows of the Verse path registry, whose reads take the mutable data storage
			ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (!Storage)
			{
				return FText::Format(LOCTEXT("RenameNoDataStorage", "Cannot rename ``{0}`` while the editor shuts down."), FText::FromString(Item.Name));
			}
			const TSharedRef<FVerseExtraItems> ExtraItems = FVerseExtraItems::GetShared(*Storage);
			FText Reason;
			const bool bIsNameFree = Item.Kind == EVerseEditItemKind::Asset
				? VerifyAssetNames(*Storage, ExtraItems.Get(), Item, FPaths::GetPath(Item.VersePath), NewName, &Item, Reason)
				: VerifyItemName(*Storage, ExtraItems.Get(), Item, FPaths::GetPath(Item.VersePath), NewName, &Item, Reason);
			if (!bIsNameFree)
			{
				return Reason;
			}
			// The data sources of the Content Browser check the name of an asset or a folder, such as a character which a file name cannot hold
			if ((Item.Asset.IsValid() || bIsFolder) && !MakeAssetRename(Item, NewName, Reason))
			{
				return Reason;
			}
			return {};
		}

		/**
		 * Returns the name of a read-only package or plugin which holds a folder of the module of Item, as FindItemsToEdit leaves such a folder
		 * out of an edit, else an empty string
		 */
		static FString FindReadOnlyModuleFolderRoot(const FVerseEditItem& Item, const FVerseEditSources& Sources)
		{
			// As FindEditableModuleFolders, a virtual module takes the folders of the plugins only
			TArray<FVerseModuleFolder> Folders = Item.Kind == EVerseEditItemKind::VirtualModule ? TArray<FVerseModuleFolder>() : FindModuleFolders(Item.VersePath, Sources.Packages, &DirectoryExistsInCase);
			Folders.Append(FindModuleFolders(Item.VersePath, Sources.Plugins, &DirectoryExistsInCase));
			for (const FVerseModuleFolder& Folder : Folders)
			{
				if (Folder.Root->bIsReadOnly)
				{
					return Folder.Root->Name;
				}
				if (const FDiskEditCheck Check = CheckDiskEdit(Folder.Folder, EDiskEditScope::Folder, Sources.Packages, Sources.Plugins); Check.Block == EDiskEditBlock::ReadOnly)
				{
					return Check.Root ? Check.Root->Name : FString();
				}
			}
			return FString();
		}

		/** Returns the rows which the Verse content source lists at VersePaths: a Verse path row, else an extra item */
		static TArray<UE::Editor::DataStorage::RowHandle> FindListedRows(UE::Editor::DataStorage::ICoreProvider& Storage, TConstArrayView<FString> VersePaths)
		{
			using namespace UE::Editor::DataStorage;

			const TSharedRef<FVerseExtraItems> ExtraItems = FVerseExtraItems::GetShared(Storage);
			TArray<RowHandle> Rows;
			for (const FString& VersePath : VersePaths)
			{
				const RowHandle Row = ResolveVersePathRow(Storage, VersePath).GetValueOr(FTedsRowHandle{});
				if (Storage.IsRowAvailable(Row) && IsShownVersePathRow(Storage, Row))
				{
					Rows.Add(Row);
				}
				else if (const TArray<RowHandle> ExtraRows = ExtraItems->FindItemsByVersePath(VersePath); !ExtraRows.IsEmpty())
				{
					Rows.Add(ExtraRows[0]);
				}
			}
			return Rows;
		}

		/**
		 * Ends Result once the rows of the items at NewVersePaths show, or after 10 seconds with the rows which show: Done with the rows when
		 * Reasons is empty, else RowChangeFailed with Reasons, one on each line. The rows of a Verse build and of the extra items come some
		 * frames after the edit
		 */
		static void WaitForRows(const TSharedRef<UE::Editor::ContentBrowser::FItemEditResult>& Result, TArray<FString> NewVersePaths, TArray<FText> Reasons)
		{
			constexpr double WaitSeconds = 10.0;
			auto EndWithRows = [Result, NewVersePaths = MoveTemp(NewVersePaths), Reasons = MoveTemp(Reasons), EndSeconds = FPlatformTime::Seconds() + WaitSeconds]()
			{
				using namespace UE::Editor::DataStorage;

				ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
				TArray<RowHandle> Rows = Storage ? FindListedRows(*Storage, NewVersePaths) : TArray<RowHandle>();
				if (Storage && Rows.Num() < NewVersePaths.Num() && FPlatformTime::Seconds() <= EndSeconds)
				{
					return false;
				}
				if (Reasons.IsEmpty())
				{
					Result->SetDone(MoveTemp(Rows));
				}
				else
				{
					Result->SetRowChangeFailed(FText::Join(FText::FromString(TEXT("\n")), Reasons));
				}
				return true;
			};
			// The event of the Verse path registry for the end of a write of its rows is private, and the extra items come over several frames, so
			// the wait reads the rows four times a second, with an end. BuildVerse returns at the end of the build, so the first read finds the
			// rows of the Verse path registry
			if (!EndWithRows())
			{
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([EndWithRows = MoveTemp(EndWithRows)](float) mutable { return !EndWithRows(); }), 0.25f);
			}
		}

		/** What an edit changed, for FinishEdit */
		struct FEditChanges
		{
			/** The Verse paths which the edit changed, whose full names the other .verse files take. Empty for a copy */
			TArray<FVersePathChange> PathChanges;

			/**
			 * The changes of the items whose favorites and palette items move. The Verse Content Browser factory moves the keys of a renamed or
			 * moved asset
			 */
			TArray<FVersePathChange> FavoriteChanges;

			/** The Verse paths of the items after the edit, whose rows end the edit */
			TArray<FString> NewItemVersePaths;

			/** The reasons of the parts of the edit which failed, one on each line of the notification */
			TArray<FText> Reasons;

			/** Whether the edit changed the Verse program, which then needs a Verse build */
			bool bChangesVerseProgram = false;

			/** Whether the edit changed an asset, whose Verse paths the asset digest takes at the Verse build */
			bool bChangesAssets = false;
		};

		/** Returns the reason of a rewrite of full names which could not write the files of UnwrittenFiles, by name */
		static FText MakeNamesNotUpdatedReason(TConstArrayView<FString> UnwrittenFiles)
		{
			return FText::Format(LOCTEXT("NamesNotUpdated", "These files still use the old name: {0}. The Output Log gives the reason."),
				FText::FromString(FString::Join(UnwrittenFiles, TEXT(", "))));
		}

		/** Returns the reason of the end of an edit of EditKind, a rename, a duplicate, a move or a copy, after a Verse build which failed or did not start */
		static FText MakeBuildOutcomeReason(EVerseEditKind EditKind, EVerseBuildOutcome BuildOutcome)
		{
			const bool bHasFailed = BuildOutcome == EVerseBuildOutcome::Failed;
			switch (EditKind)
			{
			case EVerseEditKind::Rename:
				return bHasFailed
					? LOCTEXT("RenameBuildFailed", "The Verse build after the rename failed: other Verse code can still use the old name. The Output Log gives the errors.")
					: LOCTEXT("RenameNotBuilt", "The item is renamed, but the Verse build did not start. Select Build Verse Code to show the new name in the Verse Browser.");
			case EVerseEditKind::Duplicate:
			case EVerseEditKind::Copy:
				return bHasFailed
					? LOCTEXT("CopyBuildFailed", "The Verse build after the copy failed. The Output Log gives the errors.")
					: LOCTEXT("CopyNotBuilt", "The copies are made, but the Verse build did not start. Select Build Verse Code to show them in the Verse Browser.");
			case EVerseEditKind::Move:
				return bHasFailed
					? LOCTEXT("MoveBuildFailed", "The Verse build after the move failed: other Verse code can still use the old paths. The Output Log gives the errors.")
					: LOCTEXT("MoveNotBuilt", "The items are moved, but the Verse build did not start. Select Build Verse Code to show them in their new module.");
			case EVerseEditKind::Delete:
				break;
			}
			return FText();
		}

		/**
		 * Moves the favorites and the palette items of Changes, rewrites the full names of its path changes in the other .verse files and builds
		 * Verse when it changes the Verse program, then ends Result, the result of an edit of EditKind, once the items show at their new Verse
		 * paths
		 */
		static void FinishEdit(const TSharedRef<UE::Editor::ContentBrowser::FItemEditResult>& Result, EVerseEditKind EditKind, FEditChanges Changes)
		{
			using namespace UE::Editor::DataStorage;

			Result->SetSourceChanged();
			// RenameFavorites moves the favorites, which hold only locations, and the palette items, which hold only items. A module has both keys,
			// as /MyGame/Props/ and /MyGame/Props
			ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			for (const FVersePathChange& Change : Changes.FavoriteChanges)
			{
				UE::Core::FVersePath OldPath;
				UE::Core::FVersePath NewPath;
				if (Storage && UE::Core::FVersePath::TryMake(OldPath, Change.OldVersePath) && UE::Core::FVersePath::TryMake(NewPath, Change.NewVersePath))
				{
					const TSharedRef<FVerseExtraItems> ExtraItems = FVerseExtraItems::GetShared(*Storage);
					for (const bool bIsFolder : { false, true })
					{
						if (bIsFolder && !Change.bIsModule)
						{
							continue;
						}
						UE::Editor::ContentBrowser::RenameFavorites(*Storage, FVerseContentSource::ContentSourceName,
							FVerseContentSource::MakePathKey(*Storage, &ExtraItems.Get(), OldPath, FStringView(), bIsFolder),
							FVerseContentSource::MakePathKey(*Storage, &ExtraItems.Get(), NewPath, FStringView(), bIsFolder));
					}
				}
			}
			TArray<FText>& Reasons = Changes.Reasons;
			if (!Changes.bChangesVerseProgram)
			{
				WaitForRows(Result, MoveTemp(Changes.NewItemVersePaths), MoveTemp(Reasons));
				return;
			}
			const TArray<FString> UnwrittenFiles = FVerseCodeActions::RewriteVerseFullNamesInPackages(GatherVerseEditSources(), Changes.PathChanges);
			if (!UnwrittenFiles.IsEmpty())
			{
				Reasons.Add(MakeNamesNotUpdatedReason(UnwrittenFiles));
			}
			// The view reads the reason once the edit ends
			const EVerseBuildOutcome BuildOutcome = BuildVerse(Changes.bChangesAssets);
			if (BuildOutcome != EVerseBuildOutcome::Passed)
			{
				Reasons.Insert(MakeBuildOutcomeReason(EditKind, BuildOutcome), 0);
				Result->SetRowChangeFailed(FText::Join(FText::FromString(TEXT("\n")), Reasons));
				return;
			}
			WaitForRows(Result, MoveTemp(Changes.NewItemVersePaths), MoveTemp(Reasons));
		}

		/** An asset of the folder of a folder rename or move, other than a redirector */
		struct FFolderAsset
		{
			FAssetData Asset;

			/** The Verse path of the asset before the edit, such as /MyGame/Props/Trees/Oak for the asset Oak of the subfolder Trees of Props */
			FString VersePath;

			/** The path of the folder of the asset below the edited folder, such as /Trees, or an empty string for an asset of that folder */
			FString SubPath;

			/** Whether the asset has the variable of its value, such as Oak_asset for Oak, as HasAssetVariable tells */
			bool bHasAssetVariable = false;
		};

		/** Returns the assets of the folder of the folder item Item and of its subfolders, other than redirectors */
		static TArray<FFolderAsset> FindFolderAssetsWithVariables(UE::Editor::DataStorage::ICoreProvider& Storage, const FVerseEditItem& Item)
		{
			TArray<FFolderAsset> FolderAssets;
			FString PackagePath;
			if (!FPackageName::TryConvertFilenameToLongPackageName(Item.Folder / TEXT(""), PackagePath))
			{
				return FolderAssets;
			}
			PackagePath.RemoveFromEnd(TEXT("/"));
			TArray<FAssetData> Assets;
			IAssetRegistry::GetChecked().GetAssetsByPath(FName(PackagePath), Assets, /*bRecursive=*/ true);
			for (FAssetData& Asset : Assets)
			{
				if (Asset.IsRedirector())
				{
					continue;
				}
				FString SubPath = Asset.PackagePath.ToString().RightChop(PackagePath.Len());
				FString VersePath = Item.VersePath + SubPath + TEXT("/") + Asset.AssetName.ToString();
				const bool bHasAssetVariable = HasAssetVariable(Storage, { .Kind = EVerseEditItemKind::Asset, .Name = Asset.AssetName.ToString(), .VersePath = VersePath, .Asset = Asset });
				FolderAssets.Add({ .Asset = MoveTemp(Asset), .VersePath = MoveTemp(VersePath), .SubPath = MoveTemp(SubPath), .bHasAssetVariable = bHasAssetVariable });
			}
			return FolderAssets;
		}

		/**
		 * Returns the Verse path changes of the assets of FolderAssets, the assets of a folder before its rename or move, which reached NewFolder,
		 * the new folder of the module at NewVersePath, with the variable of each asset
		 */
		static TArray<FVersePathChange> MakeMovedAssetChanges(TConstArrayView<FFolderAsset> FolderAssets, const FString& NewFolder, const FString& NewVersePath)
		{
			TArray<FVersePathChange> Changes;
			FString NewPackagePath;
			if (!FPackageName::TryConvertFilenameToLongPackageName(NewFolder / TEXT(""), NewPackagePath))
			{
				return Changes;
			}
			NewPackagePath.RemoveFromEnd(TEXT("/"));
			for (const FFolderAsset& FolderAsset : FolderAssets)
			{
				const FString AssetName = FolderAsset.Asset.AssetName.ToString();
				const FSoftObjectPath NewAssetPath(FTopLevelAssetPath(FName(NewPackagePath + FolderAsset.SubPath + TEXT("/") + AssetName), FolderAsset.Asset.AssetName));
				const FAssetData NewAsset = IAssetRegistry::GetChecked().GetAssetByObjectPath(NewAssetPath);
				if (!NewAsset.IsValid() || NewAsset.IsRedirector())
				{
					continue;
				}
				const FString NewAssetVersePath = NewVersePath + FolderAsset.SubPath + TEXT("/") + AssetName;
				Changes.Add({ .OldVersePath = FolderAsset.VersePath, .NewVersePath = NewAssetVersePath });
				if (FolderAsset.bHasAssetVariable)
				{
					Changes.Add({ .OldVersePath = FolderAsset.VersePath + TEXT("_asset"), .NewVersePath = NewAssetVersePath + TEXT("_asset") });
				}
			}
			return Changes;
		}

		/**
		 * Returns the rename to NewName of the item of Items, or an empty function with the reason in OutReason. Items holds one item, or one
		 * item for each editable folder of a module
		 */
		static FVerseEditRun MakeRenameEdit(TConstArrayView<FVerseEditItem> Items, const FString& NewName, const FVerseEditSources& Sources, FText& OutReason)
		{
			using namespace UE::Editor::DataStorage;

			const FVerseEditItem& Item = Items[0];
			// Each folder of a module with folders in several plugins can hold .verse files. A virtual module can hold an asset which a Verse
			// definition links to, whose new path the asset digest takes at a Verse build
			const bool bNeedsVerseBuild = Algo::AnyOf(Items, [](const FVerseEditItem& FolderItem)
			{
				return NeedsVerseBuild(FolderItem) || (FolderItem.Kind == EVerseEditItemKind::VirtualModule && FolderHoldsReflectedAssets(FolderItem.Folder));
			});
			// While a build runs, the rename of Verse code, of the .verse files of a folder, or of an asset reflected in Verse would not reach the
			// build, and the build after the rename cannot start
			if (Sources.CodeModelState == EVerseCodeModelState::Building && bNeedsVerseBuild)
			{
				OutReason = FText::Format(LOCTEXT("RenameBuildRuns", "Cannot rename ``{0}`` while the Verse build runs."), FText::FromString(Item.Name));
				return {};
			}
			// The Verse build after the rename cannot start during Play In Editor. The check of MakeEditOfRows skips a virtual module whose only
			// link to Verse is a reflected asset
			const bool bIsPlaying = GEditor && (GEditor->PlayWorld || GEditor->bIsSimulatingInEditor);
			if (bIsPlaying && bNeedsVerseBuild)
			{
				OutReason = FText::Format(LOCTEXT("RenameWhilePlaying", "Cannot rename ``{0}`` while the editor plays."), FText::FromString(Item.Name));
				return {};
			}
			if (FText UnsavedEditError = bNeedsVerseBuild ? FindEditLostInBuildError(EVerseEditKind::Rename, Sources.UnsavedVersePaths) : FText(); !UnsavedEditError.IsEmpty())
			{
				OutReason = MoveTemp(UnsavedEditError);
				return {};
			}
			if (TOptional<FText> NameError = NewName.IsEmpty() ? TOptional<FText>() : FindNameError(Item, NewName))
			{
				OutReason = MoveTemp(*NameError);
				return {};
			}
			const FVerseCodeActions CodeActions(Sources);
			if (Item.Kind == EVerseEditItemKind::VerseDefinition || Item.Kind == EVerseEditItemKind::InlineModule)
			{
				TFunction<FString()> Rename = CodeActions.MakeRename(Item, NewName, OutReason);
				if (!Rename)
				{
					return {};
				}
				return [Rename = MoveTemp(Rename), Item, NewName, Packages = Sources.Packages](const TSharedRef<UE::Editor::ContentBrowser::FItemEditResult>& Result)
				{
					const FVersePathChange PlannedChange{ .OldVersePath = Item.VersePath, .NewVersePath = FPaths::GetPath(Item.VersePath) / NewName, .bIsModule = Item.Kind == EVerseEditItemKind::InlineModule };
					if (FText UnsavedUseError = FVerseCodeActions::FindUnsavedUseError(EVerseEditKind::Rename, Packages, { PlannedChange }, Item.Name); !UnsavedUseError.IsEmpty())
					{
						Result->SetFailed(MoveTemp(UnsavedUseError));
						return;
					}
					const FString NewVersePath = Rename();
					if (NewVersePath.IsEmpty())
					{
						Result->SetFailed(FText());
						return;
					}
					const FVersePathChange Change{ .OldVersePath = Item.VersePath, .NewVersePath = NewVersePath, .bIsModule = Item.Kind == EVerseEditItemKind::InlineModule };
					RenameCollectionVersePaths(Change);
					FinishEdit(Result, EVerseEditKind::Rename, { .PathChanges = { Change }, .FavoriteChanges = { Change }, .NewItemVersePaths = { NewVersePath }, .bChangesVerseProgram = true });
				};
			}
			if (Item.Asset.IsValid())
			{
				TFunction<bool()> Rename = MakeAssetRename(Item, NewName, OutReason);
				if (!Rename)
				{
					return {};
				}
				// The asset reflection names the class of the asset and, for most kinds of asset, the variable of its value, such as Rock and
				// Rock_asset, and the Verse Browser lists either one as the asset
				const FString ParentVersePath = FPaths::GetPath(Item.VersePath);
				const FString OldAssetVersePath = ParentVersePath / Item.Asset.AssetName.ToString();
				const FString NewAssetVersePath = ParentVersePath / MakeAssetName(Item, NewName);
				TArray<FVersePathChange> Changes{ { .OldVersePath = OldAssetVersePath, .NewVersePath = NewAssetVersePath } };
				ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
				if (Storage && HasAssetVariable(*Storage, Item))
				{
					// The rewrite applies the changes in order, so a class which takes the old name of its variable, as Rock renamed to Rock_asset, goes
					// after the variable, or the variable change would rewrite the class again
					const FVersePathChange VariableChange{ .OldVersePath = OldAssetVersePath + TEXT("_asset"), .NewVersePath = NewAssetVersePath + TEXT("_asset") };
					Changes.Insert(VariableChange, IsSameVersePath(NewAssetVersePath, VariableChange.OldVersePath) ? 0 : 1);
				}
				return [Rename = MoveTemp(Rename), Changes = MoveTemp(Changes), NewItemVersePath = NewAssetVersePath + GetAssetVerseSuffix(Item), bChangesVerseProgram = ChangesVerseProgram(Item),
					Name = Item.Name, Packages = Sources.Packages](const TSharedRef<UE::Editor::ContentBrowser::FItemEditResult>& Result)
				{
					if (FText UnsavedUseError = bChangesVerseProgram ? FVerseCodeActions::FindUnsavedUseError(EVerseEditKind::Rename, Packages, Changes, Name) : FText(); !UnsavedUseError.IsEmpty())
					{
						Result->SetFailed(MoveTemp(UnsavedUseError));
						return;
					}
					// The engine rename of an asset moves its collection lines, and the Verse Content Browser factory moves the lines of its
					// variable, such as Rock_asset
					if (!Rename())
					{
						Result->SetFailed(FText());
						return;
					}
					FinishEdit(Result, EVerseEditKind::Rename, { .PathChanges = Changes, .NewItemVersePaths = { NewItemVersePath }, .bChangesVerseProgram = bChangesVerseProgram, .bChangesAssets = true });
				};
			}
			// A module can have folders in several plugins and declarations `Name := module` in the .verse files above them, and a rename changes
			// them all. A folder of a read-only package or plugin would keep the old name, and the module would split in two
			if (const FString ReadOnlyRootName = FindReadOnlyModuleFolderRoot(Item, Sources); !ReadOnlyRootName.IsEmpty())
			{
				OutReason = FText::Format(LOCTEXT("ReadOnlyModuleFolder", "Cannot rename ``{0}``: a part of it belongs to ``{1}``, which the project uses but cannot edit."),
					FText::FromString(Item.Name), FText::FromString(ReadOnlyRootName));
				return {};
			}
			TArray<TFunction<bool()>> FolderRenames;
			for (const FVerseEditItem& FolderItem : Items)
			{
				if (FText UnsavedError = CodeActions.FindFolderFilesUnsavedError(EVerseEditKind::Rename, FolderItem); !UnsavedError.IsEmpty())
				{
					OutReason = MoveTemp(UnsavedError);
					return {};
				}
				TFunction<bool()> Rename = MakeAssetRename(FolderItem, NewName, OutReason);
				if (!Rename)
				{
					return {};
				}
				FolderRenames.Add(MoveTemp(Rename));
			}
			FText DeclarationsReason;
			TFunction<FString()> DeclarationsRename = CodeActions.MakeModuleDeclarationsRename(Item, NewName, DeclarationsReason);
			if (!DeclarationsReason.IsEmpty())
			{
				OutReason = MoveTemp(DeclarationsReason);
				return {};
			}
			// A virtual module with no .verse file starts a Verse build only by the rename of its declarations, and the checks of Play In Editor in
			// MakeEditOfRows and of the unsaved edits above read only the files of its folders
			if (DeclarationsRename && bIsPlaying)
			{
				OutReason = FText::Format(LOCTEXT("RenameWhilePlaying", "Cannot rename ``{0}`` while the editor plays."), FText::FromString(Item.Name));
				return {};
			}
			if (FText UnsavedEditError = DeclarationsRename && !bNeedsVerseBuild ? FindEditLostInBuildError(EVerseEditKind::Rename, Sources.UnsavedVersePaths) : FText(); !UnsavedEditError.IsEmpty())
			{
				OutReason = MoveTemp(UnsavedEditError);
				return {};
			}
			const bool bStartsBuild = bNeedsVerseBuild || static_cast<bool>(DeclarationsRename);
			return [FolderRenames = MoveTemp(FolderRenames), DeclarationsRename = MoveTemp(DeclarationsRename), Items = TArray<FVerseEditItem>(Items), NewName,
				bStartsBuild, Packages = Sources.Packages, Plugins = Sources.Plugins](const TSharedRef<UE::Editor::ContentBrowser::FItemEditResult>& Result)
			{
				const FVerseEditItem& Item = Items[0];
				TArray<FString> Folders;
				for (const FVerseEditItem& FolderItem : Items)
				{
					Folders.Add(FolderItem.Folder);
				}
				// The checks of the menu read only the folder, as a menu checks many items. The rename deletes the old .verse files, as a delete does,
				// so it reads each file below the folder first, as the delete does, such as a file with a link on disk to a file outside the folder
				for (const FString& Folder : Folders)
				{
					if (const FDiskEditCheck Check = CheckDiskEdit(Folder, EDiskEditScope::FolderTree, Packages, Plugins); Check.Block != EDiskEditBlock::None)
					{
						Result->SetFailed(MakeDiskEditError(GetVerseEditVerb(EVerseEditKind::Rename), Item.Name, Check));
						return;
					}
				}
				const FVersePathChange Change{ .OldVersePath = Item.VersePath, .NewVersePath = FPaths::GetPath(Item.VersePath) / NewName, .bIsModule = true };
				if (FText UnsavedUseError = bStartsBuild ? FVerseCodeActions::FindUnsavedUseError(EVerseEditKind::Rename, Packages, { Change }, Item.Name) : FText(); !UnsavedUseError.IsEmpty())
				{
					Result->SetFailed(MoveTemp(UnsavedUseError));
					return;
				}
				// A module splits over two names when the rename leaves an asset or a .verse file behind, so the rename refuses before the first
				// folder renames
				if (const TOptional<FText> LockError = FindFolderFileLockError(Folders, GetVerseEditVerb(EVerseEditKind::Rename), Item.Name))
				{
					Result->SetFailed(*LockError);
					return;
				}
				// A folder which renames only in part takes some of its assets and of its .verse files to the new name. The variables of the assets
				// are found before the rename, as the rows of the Verse Browser keep the old paths of the assets until the next Verse build
				TArray<TArray<FVerseCodeActions::FFolderDefinition>> FolderDefinitions;
				for (const FVerseEditItem& FolderItem : Items)
				{
					FolderDefinitions.Add(FVerseCodeActions::FindFolderDefinitions(FolderItem.Folder));
				}
				TArray<TArray<FFolderAsset>> FolderAssets;
				if (UE::Editor::DataStorage::ICoreProvider* RunStorage = UE::Editor::DataStorage::GetMutableDataStorageFeature<UE::Editor::DataStorage::ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName))
				{
					for (const FVerseEditItem& FolderItem : Items)
					{
						FolderAssets.Add(FindFolderAssetsWithVariables(*RunStorage, FolderItem));
					}
				}
				int32 NumRenamed = 0;
				while (NumRenamed < FolderRenames.Num() && FolderRenames[NumRenamed]())
				{
					++NumRenamed;
				}
				// The engine rename can move a part of the assets of a folder, such as when a referencer of an asset cannot be saved, and a disk
				// error can stop a later folder. The module then has items at both names, as in the old Content Browser, which has no undo either.
				// Only the full names of the assets and of the definitions of the .verse files which reached the new name change
				auto EndPartlyRenamed = [&Result, &Item, &Items, &FolderAssets, &FolderDefinitions, &NewName, bStartsBuild]()
				{
					FText Reason = FText::Format(LOCTEXT("ModulePartlyRenamed", "Only part of ``{0}`` is renamed: some of its files keep the old name on disk. The Output Log gives the reason."),
						FText::FromString(Item.Name));
					// The Verse build shows the items at both names, and the views read them again
					if (bStartsBuild)
					{
						TArray<FVersePathChange> MovedPathChanges;
						const FString NewVersePath = FPaths::GetPath(Item.VersePath) / NewName;
						for (int32 Index = 0; Index < FolderAssets.Num(); ++Index)
						{
							MovedPathChanges.Append(MakeMovedAssetChanges(FolderAssets[Index], FPaths::GetPath(Items[Index].Folder) / NewName, NewVersePath));
						}
						for (int32 Index = 0; Index < FolderDefinitions.Num(); ++Index)
						{
							MovedPathChanges.Append(FVerseCodeActions::MakeMovedDefinitionChanges(FolderDefinitions[Index], Items[Index].Folder, Item.VersePath,
								FPaths::GetPath(Items[Index].Folder) / NewName, NewVersePath));
						}
						const TArray<FString> UnwrittenFiles = FVerseCodeActions::RewriteVerseFullNamesInPackages(GatherVerseEditSources(), MovedPathChanges);
						if (!UnwrittenFiles.IsEmpty())
						{
							Reason = FText::Join(FText::FromString(TEXT("\n")), TArray<FText>{ Reason, MakeNamesNotUpdatedReason(UnwrittenFiles) });
						}
						BuildVerse(/*bChangesAssets=*/ true);
					}
					Result->SetRowChangeFailed(Reason);
				};
				if (NumRenamed < FolderRenames.Num())
				{
					// The engine makes the new folder before it moves the assets, so the new folder tells a change only when it holds files
					const FString FailedNewFolder = FPaths::GetPath(Items[NumRenamed].Folder) / NewName;
					const bool bHasChanged = NumRenamed > 0 || FolderHoldsAssets(FailedNewFolder) || !FVerseCodeActions::FindFolderFiles(FailedNewFolder).IsEmpty();
					if (!bHasChanged)
					{
						Result->SetFailed(FText::Format(LOCTEXT("ModuleNotRenamed", "Cannot rename ``{0}``. The Output Log gives the reason."), FText::FromString(Item.Name)));
						return;
					}
					EndPartlyRenamed();
					return;
				}
				// A declaration which keeps the old name splits the module too, and its failed write showed its dialog. When another declaration
				// took the new name, the rename goes on as the rename of an inline module does, and the Verse build tells the split
				if (DeclarationsRename && DeclarationsRename().IsEmpty())
				{
					EndPartlyRenamed();
					return;
				}
				RenameCollectionVersePaths(Change);
				FinishEdit(Result, EVerseEditKind::Rename, { .PathChanges = { Change }, .FavoriteChanges = { Change }, .NewItemVersePaths = { Change.NewVersePath },
					.bChangesVerseProgram = bStartsBuild, .bChangesAssets = true });
			};
		}

		/**
		 * Returns the first name after Name which IsFree takes, in the order of the Duplicate of the view: Rock1 after Rock, Rock3 after Rock2,
		 * Rock06 after Rock05, and 123_2 after 123. Empty when none of the 100 names tried is free. A copy of FindDuplicateName of the view,
		 * which is private to the TedsContentBrowser module, with IsFree in place of CanDuplicateItem, so a paste picks the names which a
		 * Duplicate picks
		 */
		static FString FindNextFreeName(const FString& Name, TFunctionRef<bool(const FString& Candidate)> IsFree)
		{
			int32 DigitsStart = Name.Len();
			while (DigitsStart > 0 && FChar::IsDigit(Name[DigitsStart - 1]))
			{
				--DigitsStart;
			}
			// As in the view, a number too long for an int64 counts as no number
			constexpr int32 MaxDigits = 18;
			const bool bHasNumber = DigitsStart > 0 && Name.Len() - DigitsStart <= MaxDigits;
			const FString Base = bHasNumber ? Name.Left(DigitsStart) : (DigitsStart == 0 ? Name + TEXT("_") : Name);
			const FString Digits = bHasNumber ? Name.RightChop(DigitsStart) : FString();
			int64 Number = (bHasNumber && !Digits.IsEmpty()) ? FCString::Atoi64(*Digits) : (DigitsStart == 0 ? 1 : 0);
			constexpr int32 MaxNames = 100;
			for (int32 Index = 0; Index < MaxNames; ++Index)
			{
				++Number;
				FString Suffix = LexToString(Number);
				while (Suffix.Len() < Digits.Len())
				{
					Suffix.InsertAt(0, TEXT('0'));
				}
				FString Candidate = Base + Suffix;
				if (IsFree(Candidate))
				{
					return Candidate;
				}
			}
			return FString();
		}

		/** Returns the full path of the folder of the package of Asset, or an empty string for a package path of no mount point */
		static FString FindAssetFolder(const FAssetData& Asset)
		{
			FString Folder;
			if (!FPackageName::TryConvertLongPackageNameToFilename(Asset.PackagePath.ToString() / TEXT(""), Folder))
			{
				return FString();
			}
			Folder = FPaths::ConvertRelativePathToFull(Folder);
			FPaths::NormalizeDirectoryName(Folder);
			return Folder;
		}

		/**
		 * Returns the full paths of the folders of the module at VersePath in the packages of Sources. The answer is kept for the rest of the
		 * frame, as the view checks many names for the free name of one copy in one frame
		 */
		static TArray<FString> FindPackageFoldersOfFrame(const FString& VersePath, const FVerseEditSources& Sources)
		{
			static uint64 FoundFrame = MAX_uint64;
			static TMap<FString, TArray<FString>> FoldersByVersePath;
			if (FoundFrame != GFrameCounter)
			{
				FoundFrame = GFrameCounter;
				FoldersByVersePath.Reset();
			}
			if (const TArray<FString>* KeptFolders = FoldersByVersePath.Find(VersePath))
			{
				return *KeptFolders;
			}
			TArray<FString>& Folders = FoldersByVersePath.Add(VersePath);
			for (const FVerseModuleFolder& Folder : FindModuleFolders(VersePath, Sources.Packages, &DirectoryExistsInCase))
			{
				Folders.Add(Folder.Folder);
			}
			return Folders;
		}

		/** Returns the name of the file or the asset of a copy of Item named NewName: the asset name of an asset, else NewName */
		static FString MakeDiskName(const FVerseEditItem& Item, const FString& NewName)
		{
			return Item.Asset.IsValid() ? MakeAssetName(Item, NewName) : NewName;
		}

		/**
		 * Returns why the item of Item, or its copy, cannot take NewName in the module at TargetVersePath, with its file or its asset in the folder
		 * TargetFolder, for an edit of EditKind, else unset. FreedItem is the item whose names the edit frees, as for IsNameTaken. An empty
		 * TargetFolder stands for the folder of the item, or for each folder of the module for the file of a definition
		 */
		static TOptional<FText> FindTransferNameError(const FVerseEditItem& Item, EVerseEditKind EditKind, const FString& TargetVersePath, const FString& TargetFolder,
			const FString& NewName, const FVerseEditItem* FreedItem, const FVerseEditSources& Sources)
		{
			using namespace UE::Editor::DataStorage;

			// The name checks read the module rows of the Verse path registry, whose reads take the mutable data storage
			ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (!Storage)
			{
				return FText::Format(LOCTEXT("TransferNoDataStorage", "Cannot {0} ``{1}`` while the editor shuts down."), GetVerseEditVerb(EditKind), FText::FromString(Item.Name));
			}
			const TSharedRef<FVerseExtraItems> ExtraItems = FVerseExtraItems::GetShared(*Storage);
			FText Reason;
			const bool bIsNameFree = Item.Kind == EVerseEditItemKind::Asset
				? VerifyAssetNames(*Storage, ExtraItems.Get(), Item, TargetVersePath, NewName, FreedItem, Reason)
				: VerifyItemName(*Storage, ExtraItems.Get(), Item, TargetVersePath, NewName, FreedItem, Reason);
			if (!bIsNameFree)
			{
				return Reason;
			}
			// An asset or a file of the name also takes the name, such as a .verse file which no Verse build has read yet. The view checks many
			// names for the free name of one copy, so an asset name is looked up in the asset registry, which lists each package on disk once the
			// discovery of assets ends, and MakeAssetCopy reads the disk before the copy
			if (Item.Kind == EVerseEditItemKind::Asset)
			{
				const FString AssetName = MakeAssetName(Item, NewName);
				FString PackagePath = Item.Asset.PackagePath.ToString();
				TArray<FAssetData> Assets;
				if (!TargetFolder.IsEmpty() && !FPackageName::TryConvertFilenameToLongPackageName(TargetFolder, PackagePath))
				{
					return FText::Format(LOCTEXT("TransferTargetNotMounted", "Cannot {0} ``{1}``: its target has no folder in the Content Browser."),
						GetVerseEditVerb(EditKind), FText::FromString(Item.Name));
				}
				IAssetRegistry::GetChecked().GetAssetsByPackageName(FName(PackagePath / AssetName), Assets);
				// An unsaved copy exists only in memory
				if (!Assets.IsEmpty() || FindPackage(nullptr, *(PackagePath / AssetName)))
				{
					return FText::Format(LOCTEXT("TransferAssetExists", "Cannot {0} ``{1}``: an asset named ``{2}`` already exists in its target folder."),
						GetVerseEditVerb(EditKind), FText::FromString(Item.Name), FText::FromString(AssetName));
				}
				// After a failed Verse build, a .verse file can declare a Verse name of the asset, which then has no row
				const FVerseCodeActions CodeActions(Sources);
				for (const FString& VerseName : MakeAssetVerseNames(*Storage, Item, NewName))
				{
					if (FText DeclaredError = CodeActions.FindNameDeclaredError(Item, TargetVersePath, VerseName, EditKind); !DeclaredError.IsEmpty())
					{
						return DeclaredError;
					}
				}
			}
			else if (Item.Kind == EVerseEditItemKind::VerseDefinition || Item.Kind == EVerseEditItemKind::InlineModule)
			{
				const TArray<FString> Folders = TargetFolder.IsEmpty() ? FindPackageFoldersOfFrame(TargetVersePath, Sources) : TArray<FString>{ TargetFolder };
				if (const FString* Folder = Folders.FindByPredicate([&NewName](const FString& Candidate) { return IFileManager::Get().FileExists(*(Candidate / NewName + TEXT(".verse"))); }))
				{
					return FText::Format(LOCTEXT("TransferFileExists", "Cannot {0} ``{1}``: the file ``{2}.verse`` already exists in ``{3}``."),
						GetVerseEditVerb(EditKind), FText::FromString(Item.Name), FText::FromString(NewName), FText::FromString(FPaths::GetCleanFilename(*Folder)));
				}
				// After a failed Verse build, a .verse file can declare a name which has no row. The files of the module are read once in the frame,
				// as the view checks many names for the free name of one copy
				if (FText DeclaredError = FVerseCodeActions(Sources).FindNameDeclaredError(Item, TargetVersePath, NewName, EditKind); !DeclaredError.IsEmpty())
				{
					return DeclaredError;
				}
			}
			return {};
		}

		/** An item of a duplicate, a move or a copy, with its name after the edit */
		struct FTransferItem
		{
			FVerseEditItem Item;

			/** The name after the edit, or an empty name when the run of a duplicate gives the copy a free name */
			FString NewName;

			/** Whether the asset of Item has the variable of its value, such as Rock_asset for Rock, whose full names move with the asset */
			bool bHasAssetVariable = false;
		};

		/**
		 * Returns NewName, the name of a copy of Item, with the Verse suffix of its asset after the end number, such as Rock1_asset for
		 * Rock_asset1. The Duplicate of the view and the free names of a copy give such a name to a copy of the variable Rock_asset, and the
		 * asset of that copy is Rock1
		 */
		static FString MakeCopyName(const FVerseEditItem& Item, const FString& NewName)
		{
			const FString VerseSuffix = GetAssetVerseSuffix(Item);
			int32 NumberStart = NewName.Len();
			while (NumberStart > 0 && FChar::IsDigit(NewName[NumberStart - 1]))
			{
				--NumberStart;
			}
			const FStringView NameBeforeNumber = FStringView(NewName).Left(NumberStart);
			if (VerseSuffix.IsEmpty() || NumberStart == NewName.Len() || !NameBeforeNumber.EndsWith(VerseSuffix, ESearchCase::CaseSensitive))
			{
				return NewName;
			}
			return FString(NameBeforeNumber.LeftChop(VerseSuffix.Len())) + NewName.RightChop(NumberStart) + VerseSuffix;
		}

		/**
		 * Returns the duplicate of Items, or an empty function with the reason in OutReason. NewNames holds the name of the copy of each item, in
		 * the order of Items, and the run gives a free name to an item with no name
		 */
		static FVerseEditRun MakeDuplicateEdit(TConstArrayView<FVerseEditItem> Items, TConstArrayView<FString> NewNames, const FVerseEditSources& Sources, FText& OutReason)
		{
			// The view duplicates each selected row, and the class Rock and its variable Rock_asset are one asset, which gets one copy
			TArray<FTransferItem> Copies;
			for (int32 Index = 0; Index < Items.Num(); ++Index)
			{
				const FVerseEditItem& Item = Items[Index];
				// The old Content Browser cannot duplicate a folder, so no module duplicates, also a module declared in a .verse file
				if (Item.Kind != EVerseEditItemKind::VerseDefinition && Item.Kind != EVerseEditItemKind::Asset)
				{
					OutReason = FText::Format(LOCTEXT("ModuleDuplicate", "Cannot duplicate ``{0}``: the Verse Browser cannot duplicate a module."), FText::FromString(Item.Name));
					return {};
				}
				const bool bIsCopied = Item.Asset.IsValid() && Copies.ContainsByPredicate([&Item](const FTransferItem& Copy)
				{
					return Copy.Item.Asset.GetSoftObjectPath() == Item.Asset.GetSoftObjectPath();
				});
				if (!bIsCopied)
				{
					Copies.Add({ .Item = Item, .NewName = NewNames.IsValidIndex(Index) ? MakeCopyName(Item, NewNames[Index]) : FString() });
				}
			}
			// While a build runs, a copy of Verse code or of a reflected asset would not reach the build, and the build after the copy cannot start
			const FTransferItem* BuiltCopy = Copies.FindByPredicate([](const FTransferItem& Copy) { return NeedsVerseBuild(Copy.Item); });
			if (BuiltCopy && Sources.CodeModelState == EVerseCodeModelState::Building)
			{
				OutReason = FText::Format(LOCTEXT("DuplicateBuildRuns", "Cannot duplicate ``{0}`` while the Verse build runs."), FText::FromString(BuiltCopy->Item.Name));
				return {};
			}
			if (FText UnsavedEditError = BuiltCopy ? FindEditLostInBuildError(EVerseEditKind::Duplicate, Sources.UnsavedVersePaths) : FText(); !UnsavedEditError.IsEmpty())
			{
				OutReason = MoveTemp(UnsavedEditError);
				return {};
			}
			const FVerseCodeActions CodeActions(Sources);
			for (int32 Index = 0; Index < Copies.Num(); ++Index)
			{
				const FVerseEditItem& Item = Copies[Index].Item;
				const FString& NewName = Copies[Index].NewName;
				const FString ParentVersePath = FPaths::GetPath(Item.VersePath);
				if (!NewName.IsEmpty())
				{
					// Two copies of one name in one module would take one file or one asset
					const bool bIsNameInEdit = Algo::AnyOf(MakeArrayView(Copies.GetData(), Index), [&Item, &NewName, &ParentVersePath](const FTransferItem& Other)
					{
						return IsSameVersePath(FPaths::GetPath(Other.Item.VersePath), ParentVersePath) && MakeDiskName(Other.Item, Other.NewName).Equals(MakeDiskName(Item, NewName), ESearchCase::IgnoreCase);
					});
					if (bIsNameInEdit)
					{
						OutReason = FText::Format(LOCTEXT("DuplicateSameName", "Cannot duplicate ``{0}``: another copy takes the name ``{1}``."), FText::FromString(Item.Name), FText::FromString(NewName));
						return {};
					}
					if (TOptional<FText> NameError = FindTransferNameError(Item, EVerseEditKind::Duplicate, ParentVersePath, FString(), NewName, /*FreedItem=*/ nullptr, Sources))
					{
						OutReason = MoveTemp(*NameError);
						return {};
					}
				}
				const bool bCanCopy = Item.Kind == EVerseEditItemKind::VerseDefinition
					? static_cast<bool>(CodeActions.MakeTransfer(Item, { .VersePath = ParentVersePath }, NewName, EVerseEditKind::Duplicate, OutReason))
					: static_cast<bool>(MakeAssetCopy(Item, FindAssetFolder(Item.Asset), NewName.IsEmpty() ? FString() : MakeAssetName(Item, NewName), EVerseEditKind::Duplicate, OutReason));
				if (!bCanCopy)
				{
					return {};
				}
			}
			return [Copies = MoveTemp(Copies)](const TSharedRef<UE::Editor::ContentBrowser::FItemEditResult>& Result)
			{
				// A copy without a name takes its free name now, with the names of the copies made before it
				const FVerseEditSources& RunSources = GatherVerseEditSources();
				const FVerseCodeActions RunCodeActions(RunSources);
				FEditChanges Changes;
				TArray<FString> NotCopiedNames;
				// The rows of a copy come only after the Verse build, so the Verse paths of the copies made so far also take their names
				TArray<FString> CopyVersePaths;
				for (const FTransferItem& Copy : Copies)
				{
					const FVerseEditItem& Item = Copy.Item;
					const FString ParentVersePath = FPaths::GetPath(Item.VersePath);
					FString NewName = Copy.NewName;
					if (NewName.IsEmpty())
					{
						// The search changes nothing on disk, and each name reads the same folders
						const FScopedFolderQueryCache FolderQueryCache;
						NewName = MakeCopyName(Item, FindNextFreeName(Item.Name, [&Item, &ParentVersePath, &CopyVersePaths, &RunSources](const FString& Candidate)
						{
							const FString CopyName = MakeCopyName(Item, Candidate);
							const FString CandidateVersePath = ParentVersePath / MakeDiskName(Item, CopyName);
							return !CopyVersePaths.ContainsByPredicate([&CandidateVersePath](const FString& VersePath) { return VersePath.Equals(CandidateVersePath, ESearchCase::IgnoreCase); })
								&& !FindTransferNameError(Item, EVerseEditKind::Duplicate, ParentVersePath, FString(), CopyName, /*FreedItem=*/ nullptr, RunSources);
						}));
					}
					FText Reason;
					FString NewVersePath;
					if (NewName.IsEmpty())
					{
						Reason = FText::Format(LOCTEXT("DuplicateNoFreeName", "No copy of ``{0}``: each name tried for the copy is taken."), FText::FromString(Item.Name));
					}
					else if (Item.Kind == EVerseEditItemKind::VerseDefinition)
					{
						const TFunction<FString()> CodeCopy = RunCodeActions.MakeTransfer(Item, { .VersePath = ParentVersePath }, NewName, EVerseEditKind::Duplicate, Reason);
						NewVersePath = CodeCopy ? CodeCopy() : FString();
					}
					else
					{
						const FString AssetName = MakeAssetName(Item, NewName);
						const TFunction<bool()> AssetCopy = MakeAssetCopy(Item, FindAssetFolder(Item.Asset), AssetName, EVerseEditKind::Duplicate, Reason);
						NewVersePath = AssetCopy && AssetCopy() ? ParentVersePath / AssetName + GetAssetVerseSuffix(Item) : FString();
					}
					if (NewVersePath.IsEmpty())
					{
						// A failed write of Verse code showed its own dialog
						if (!Reason.IsEmpty())
						{
							Changes.Reasons.Add(MoveTemp(Reason));
						}
						NotCopiedNames.Add(Item.Name);
						continue;
					}
					CopyVersePaths.Add(ParentVersePath / MakeDiskName(Item, NewName));
					Changes.NewItemVersePaths.Add(MoveTemp(NewVersePath));
					Changes.bChangesVerseProgram |= ChangesVerseProgram(Item);
					Changes.bChangesAssets |= Item.Asset.IsValid();
				}
				if (!NotCopiedNames.IsEmpty() && Changes.Reasons.IsEmpty())
				{
					Changes.Reasons.Add(FText::Format(LOCTEXT("NotDuplicated", "Cannot duplicate ``{0}``. The Output Log gives the reason."),
						FText::FromString(FString::Join(NotCopiedNames, TEXT("``, ``")))));
				}
				if (Changes.NewItemVersePaths.IsEmpty())
				{
					Result->SetFailed(FText::Join(FText::FromString(TEXT("\n")), Changes.Reasons));
					return;
				}
				FinishEdit(Result, EVerseEditKind::Duplicate, MoveTemp(Changes));
			};
		}

		/**
		 * Returns the Verse names which TransferItem takes after the edit: the class of its asset, the variable of its value when it has one, and
		 * its own name, such as Rock, Rock_asset, or its name for an item with no asset
		 */
		static TArray<FString, TInlineAllocator<3>> MakeVerseNames(const FTransferItem& TransferItem)
		{
			if (!TransferItem.Item.Asset.IsValid())
			{
				return { TransferItem.NewName };
			}
			const FString AssetName = MakeAssetName(TransferItem.Item, TransferItem.NewName);
			TArray<FString, TInlineAllocator<3>> Names{ AssetName };
			if (TransferItem.bHasAssetVariable)
			{
				Names.Add(AssetName + TEXT("_asset"));
			}
			Names.AddUnique(AssetName + GetAssetVerseSuffix(TransferItem.Item));
			return Names;
		}

		/** Returns true for an item which moves or copies through MakeAssetTransfer: a folder, or the asset of a move */
		static bool IsAssetTransfer(const FVerseEditItem& Item, EVerseEditKind EditKind)
		{
			return !Item.Folder.IsEmpty() || (Item.Kind == EVerseEditItemKind::Asset && EditKind == EVerseEditKind::Move);
		}

		/** Returns the Verse paths which the move of TransferItem into the module at TargetVersePath changes, for the rewrite of full names */
		static TArray<FVersePathChange> MakeMoveChanges(const FTransferItem& TransferItem, const FString& TargetVersePath)
		{
			const FVerseEditItem& Item = TransferItem.Item;
			if (Item.Kind != EVerseEditItemKind::Asset)
			{
				const bool bIsModule = Item.Kind != EVerseEditItemKind::VerseDefinition;
				return { { .OldVersePath = Item.VersePath, .NewVersePath = TargetVersePath / TransferItem.NewName, .bIsModule = bIsModule } };
			}
			const FString AssetName = Item.Asset.AssetName.ToString();
			const FString OldAssetVersePath = FPaths::GetPath(Item.VersePath) / AssetName;
			TArray<FVersePathChange> Changes{ { .OldVersePath = OldAssetVersePath, .NewVersePath = TargetVersePath / AssetName } };
			if (TransferItem.bHasAssetVariable)
			{
				Changes.Add({ .OldVersePath = OldAssetVersePath + TEXT("_asset"), .NewVersePath = TargetVersePath / AssetName + TEXT("_asset") });
			}
			return Changes;
		}

		/**
		 * Returns why Item cannot move into Target, a folder of the module TargetItem, or be copied there for a copy, else unset: Target is inside
		 * Item, Item is in TargetItem already (a copy which is no folder takes a free name there), or Target has no folder for Item. Reads no disk
		 */
		static TOptional<FText> FindTransferPlaceError(const FVerseEditItem& Item, const FVerseEditItem& TargetItem, const FVerseEditTarget& Target, EVerseEditKind EditKind)
		{
			const FText Verb = GetVerseEditVerb(EditKind);
			const FText Name = FText::FromString(Item.Name);
			if (IsAtOrBelowVersePath(Target.VersePath, Item.VersePath))
			{
				return FText::Format(LOCTEXT("TargetInsideItem", "Cannot {0} ``{1}`` into itself."), Verb, Name);
			}
			const bool bIsInPlace = IsSameVersePath(FPaths::GetPath(Item.VersePath), Target.VersePath);
			const bool bTakesFreeName = EditKind != EVerseEditKind::Move && Item.Folder.IsEmpty();
			if (!bTakesFreeName && bIsInPlace)
			{
				return FText::Format(LOCTEXT("TargetIsParent", "Cannot {0} ``{1}``: it is in ``{2}`` already."), Verb, Name, FText::FromString(TargetItem.Name));
			}
			// A module of a .verse file has no folder, so only a copy of a definition or an inline module of that module stays in its file
			const bool bIsCode = Item.Kind == EVerseEditItemKind::VerseDefinition || Item.Kind == EVerseEditItemKind::InlineModule;
			if (Target.Folder.IsEmpty() && !(bIsCode && bIsInPlace))
			{
				return FText::Format(LOCTEXT("TargetHasNoFolder", "Cannot {0} ``{1}`` into ``{2}``: a module of a .verse file has no folder on disk."), Verb, Name, FText::FromString(TargetItem.Name));
			}
			return {};
		}

		/**
		 * Returns true when the move or the copy of Item starts a Verse build: Verse code, a reflected asset, a folder with .verse files, or a
		 * virtual module which holds an asset which a Verse definition links to, whose new path the asset digest takes at a Verse build
		 */
		static bool StartsTransferBuild(const FVerseEditItem& Item)
		{
			return NeedsVerseBuild(Item) || (Item.Kind == EVerseEditItemKind::VirtualModule && FolderHoldsReflectedAssets(Item.Folder));
		}

		/**
		 * Returns why the move or the copy of Item cannot start its Verse build, else an empty text: a Verse build runs, the editor plays, or an
		 * unsaved edit would be lost in the build. An item which starts no Verse build, such as an extra asset, moves as in the old Content Browser
		 */
		static FText FindTransferBuildError(const FVerseEditItem& Item, EVerseEditKind EditKind, const FVerseEditSources& Sources)
		{
			if (!StartsTransferBuild(Item))
			{
				return FText();
			}
			const FText Verb = GetVerseEditVerb(EditKind);
			// While a build runs, the edit would not reach the build, and the build after the edit cannot start
			if (Sources.CodeModelState == EVerseCodeModelState::Building)
			{
				return FText::Format(LOCTEXT("TransferItemBuildRuns", "Cannot {0} ``{1}`` while the Verse build runs."), Verb, FText::FromString(Item.Name));
			}
			if (GEditor && (GEditor->PlayWorld || GEditor->bIsSimulatingInEditor))
			{
				return FText::Format(LOCTEXT("TransferItemWhilePlaying", "Cannot {0} ``{1}`` while the editor plays."), Verb, FText::FromString(Item.Name));
			}
			return FindEditLostInBuildError(EditKind, Sources.UnsavedVersePaths);
		}

		/**
		 * Returns why Item cannot move into Target, or be copied there for a copy, with the name NewName, else an empty text. Runs the checks of
		 * the edit for one item which come after its place and its name, so the view refuses each item which the edit would refuse. An empty
		 * NewName stands for the free name which the run of a copy gives to an item which is no folder
		 */
		static FText FindTransferItemError(const FVerseEditItem& Item, const FVerseEditTarget& Target, const FString& NewName, EVerseEditKind EditKind,
			const FVerseCodeActions& CodeActions, const FVerseEditSources& Sources)
		{
			if (FText BuildError = FindTransferBuildError(Item, EditKind, Sources); !BuildError.IsEmpty())
			{
				return BuildError;
			}
			const bool bIsMove = EditKind == EVerseEditKind::Move;
			const bool bIsFolder = !Item.Folder.IsEmpty();
			FText Reason;
			if (Item.Kind == EVerseEditItemKind::VerseDefinition || Item.Kind == EVerseEditItemKind::InlineModule)
			{
				CodeActions.MakeTransfer(Item, Target, NewName, EditKind, Reason);
				return Reason;
			}
			// A move takes the .verse files of the folder away, and a save of their unsaved text would write them at the old path again. A copy
			// reads the files on disk, which have no unsaved text
			if (FText UnsavedError = bIsFolder ? CodeActions.FindFolderFilesUnsavedError(EditKind, Item) : FText(); !UnsavedError.IsEmpty())
			{
				return UnsavedError;
			}
			if (bIsFolder && bIsMove)
			{
				const FText Name = FText::FromString(Item.Name);
				// A folder of the module in a read-only package or plugin would stay, and the module would split in two
				if (const FString ReadOnlyRootName = FindReadOnlyModuleFolderRoot(Item, Sources); !ReadOnlyRootName.IsEmpty())
				{
					return FText::Format(LOCTEXT("ReadOnlyModuleFolderMove", "Cannot move ``{0}``: a part of it belongs to ``{1}``, which the project uses but cannot edit."),
						Name, FText::FromString(ReadOnlyRootName));
				}
				// A declaration `Name := module` above the folder, such as one which makes the module public, would stay at the old path
				if (CodeActions.MakeModuleDeclarationsDelete(Item, Reason))
				{
					return FText::Format(LOCTEXT("ModuleDeclaredAbove", "Cannot move ``{0}``: a .verse file above its folder declares it, such as ``{0} := module``."), Name);
				}
				if (!Reason.IsEmpty())
				{
					return Reason;
				}
				// A folder module is internal, so the code of its old parent can lose its access to it, as the Verse Explorer checks for a folder
				const bool bHasVerseLinks = NeedsVerseBuild(Item) || FolderHoldsReflectedAssets(Item.Folder);
				if (FText AccessError = bHasVerseLinks ? CodeActions.FindMoveAccessError(Item.Name, Item.VersePath, Target.VersePath / NewName, Target, { Item.Folder, Target.Folder }) : FText();
					!AccessError.IsEmpty())
				{
					return AccessError;
				}
			}
			else if (!bIsFolder && bIsMove && ChangesVerseProgram(Item))
			{
				// The Verse code which uses a reflected asset names its new module after the move, as it does for a class of a .verse file. The
				// folder of the package tells the plugin of the asset also for an asset with no file on disk yet, such as a new asset not saved
				const FString AssetFolder = FindAssetFolder(Item.Asset);
				if (AssetFolder.IsEmpty())
				{
					return FText::Format(LOCTEXT("AssetNoFolder", "Cannot move ``{0}``: its package has no folder on disk."), FText::FromString(Item.Name));
				}
				if (FText AccessError = CodeActions.FindMoveAccessError(Item.Name, FPaths::GetPath(Item.VersePath), Target.VersePath, Target, { AssetFolder, Target.Folder }); !AccessError.IsEmpty())
				{
					return AccessError;
				}
			}
			else if (!bIsFolder && !bIsMove)
			{
				MakeAssetCopy(Item, Target.Folder, NewName.IsEmpty() ? FString() : MakeAssetName(Item, NewName), EditKind, Reason);
				return Reason;
			}
			MakeAssetTransfer(MakeArrayView(&Item, 1), Target, EditKind, Reason);
			return Reason;
		}

		/** The move or the copy of items into one target, with the count of the items which it refuses */
		struct FTargetTransfer
		{
			FVerseEditRun Run;
			int32 NumRefused = 0;
		};

		/**
		 * Returns the move or the copy of Items into Target, a folder of the module TargetItem, or an empty run with the reason in OutReason.
		 * A moved item keeps its name, and a copied item which is no folder takes a free name when its name is taken, as a paste of the old
		 * Content Browser does. A folder keeps its name, as the engine copies a folder into a folder of the same name
		 */
		static FTargetTransfer MakeTransferIntoTarget(TConstArrayView<FVerseEditItem> Items, const FVerseEditItem& TargetItem, const FVerseEditTarget& Target,
			EVerseEditKind EditKind, const FVerseEditSources& Sources, FText& OutReason)
		{
			using namespace UE::Editor::DataStorage;

			const bool bIsMove = EditKind == EVerseEditKind::Move;
			const FText Verb = GetVerseEditVerb(EditKind);
			ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (!Storage)
			{
				OutReason = FText::Format(LOCTEXT("TransferItemsNoDataStorage", "Cannot {0} items while the editor shuts down."), Verb);
				return {};
			}
			const FVerseCodeActions CodeActions(Sources);
			TArray<FTransferItem> TransferItems;
			// As the drop of the old Content Browser, the edit runs on the items which pass their checks, and the notification gives the reason of
			// each other item. The view checks each item alone, so the checks here also catch two items of one name
			TArray<FText> RefusedReasons;
			TArray<FString> RefusedModulePaths;
			auto Refuse = [&TransferItems, &RefusedReasons, &RefusedModulePaths](const FVerseEditItem& Item, FText Reason)
			{
				RefusedReasons.Add(MoveTemp(Reason));
				// A module with folders in several plugins moves whole or not at all, else the module would split over two paths
				if (!Item.Folder.IsEmpty())
				{
					RefusedModulePaths.Add(Item.VersePath);
					TransferItems.RemoveAll([&Item](const FTransferItem& Other) { return !Other.Item.Folder.IsEmpty() && IsSameVersePath(Other.Item.VersePath, Item.VersePath); });
				}
			};
			for (const FVerseEditItem& Item : Items)
			{
				const bool bIsRefusedModule = !Item.Folder.IsEmpty() && RefusedModulePaths.ContainsByPredicate([&Item](const FString& VersePath) { return IsSameVersePath(VersePath, Item.VersePath); });
				if (bIsRefusedModule)
				{
					continue;
				}
				if (TOptional<FText> PlaceError = FindTransferPlaceError(Item, TargetItem, Target, EditKind))
				{
					Refuse(Item, MoveTemp(*PlaceError));
					continue;
				}
				const FText Name = FText::FromString(Item.Name);
				const bool bIsFolder = !Item.Folder.IsEmpty();
				const bool bTakesFreeName = !bIsMove && !bIsFolder;
				// The folders of one module in several plugins go to one folder, so they share one name
				const bool bIsOtherFolderOfModule = TransferItems.ContainsByPredicate([&Item](const FTransferItem& Other) { return IsSameVersePath(Other.Item.VersePath, Item.VersePath); });
				const bool bHasAssetVariable = Item.Kind == EVerseEditItemKind::Asset && HasAssetVariable(*Storage, Item);
				auto FindNameError = [&Item, EditKind, &Target, &TransferItems, bIsMove, bIsOtherFolderOfModule, bHasAssetVariable, &Sources, &Verb, &Name](const FString& Candidate) -> TOptional<FText>
				{
					// The rows of the items of the edit in the target come only after the edit, so two items of one name check each other here, by
					// the names on disk and by the Verse names, such as the variable Rock_asset of an asset Rock beside a class Rock_asset
					const TArray<FString, TInlineAllocator<3>> CandidateNames = MakeVerseNames({ .Item = Item, .NewName = Candidate, .bHasAssetVariable = bHasAssetVariable });
					const bool bIsNameInEdit = !bIsOtherFolderOfModule && TransferItems.ContainsByPredicate([&Item, &Candidate, &CandidateNames](const FTransferItem& Other)
					{
						const TArray<FString, TInlineAllocator<3>> OtherNames = MakeVerseNames(Other);
						return MakeDiskName(Other.Item, Other.NewName).Equals(MakeDiskName(Item, Candidate), ESearchCase::IgnoreCase)
							|| Algo::AnyOf(CandidateNames, [&OtherNames](const FString& CandidateName) { return OtherNames.Contains(CandidateName); });
					});
					if (bIsNameInEdit)
					{
						return FText::Format(LOCTEXT("TransferSameName", "Cannot {0} ``{1}``: another item of the selection takes the name ``{2}``."), Verb, Name, FText::FromString(Candidate));
					}
					return FindTransferNameError(Item, EditKind, Target.VersePath, Target.Folder, Candidate, bIsMove ? &Item : nullptr, Sources);
				};
				FString NewName = Item.Name;
				TOptional<FText> NameError = FindNameError(NewName);
				if (NameError && bTakesFreeName)
				{
					NewName = MakeCopyName(Item, FindNextFreeName(Item.Name, [&Item, &FindNameError](const FString& Candidate) { return !FindNameError(MakeCopyName(Item, Candidate)); }));
					NameError = NewName.IsEmpty()
						? FText::Format(LOCTEXT("TransferNoFreeName", "Cannot {0} ``{1}``: ``{2}`` holds an item of each name tried."), Verb, Name, FText::FromString(TargetItem.Name))
						: TOptional<FText>();
				}
				if (NameError)
				{
					Refuse(Item, MoveTemp(*NameError));
					continue;
				}
				if (FText ItemError = FindTransferItemError(Item, Target, NewName, EditKind, CodeActions, Sources); !ItemError.IsEmpty())
				{
					Refuse(Item, MoveTemp(ItemError));
					continue;
				}
				TransferItems.Add({ .Item = Item, .NewName = MoveTemp(NewName), .bHasAssetVariable = bHasAssetVariable });
			}
			if (TransferItems.IsEmpty())
			{
				OutReason = RefusedReasons.IsEmpty() ? FText() : RefusedReasons[0];
				return {};
			}
			const bool bStartsBuild = Algo::AnyOf(TransferItems, [](const FTransferItem& TransferItem) { return StartsTransferBuild(TransferItem.Item); });
			const int32 NumRefused = RefusedReasons.Num();
			FVerseEditRun Run = [CheckedItems = MoveTemp(TransferItems), RefusedReasons = MoveTemp(RefusedReasons), Target, EditKind, bIsMove, bStartsBuild, Packages = Sources.Packages,
				Plugins = Sources.Plugins](const TSharedRef<UE::Editor::ContentBrowser::FItemEditResult>& Result)
			{
				const FText Verb = GetVerseEditVerb(EditKind);
				// The disk can change between the check and the run, such as while the drop menu is open, so each item is checked again with the
				// current sources. As at the check, an item which fails is left out with its reason, and the other items run
				const FVerseEditSources& RunSources = GatherVerseEditSources();
				const FVerseCodeActions RunCodeActions(RunSources);
				auto FindRunError = [&Verb, &RunCodeActions, &Target, EditKind, bIsMove, bStartsBuild, &Packages, &Plugins](const FTransferItem& TransferItem) -> FText
				{
					const FVerseEditItem& Item = TransferItem.Item;
					if (bIsMove && !Item.Folder.IsEmpty())
					{
						// The checks of the drop check no link on disk below the folder of a folder move. The move deletes the old .verse files, as a
						// delete does, so it checks each file below the folder first, such as a file with a link on disk to a file outside the folder
						if (const FDiskEditCheck Check = CheckDiskEdit(Item.Folder, EDiskEditScope::FolderTree, Packages, Plugins); Check.Block != EDiskEditBlock::None)
						{
							return MakeDiskEditError(Verb, Item.Name, Check);
						}
						// A module splits over two folders when the move leaves an asset or a .verse file behind, so the move refuses the folder before
						// any change
						if (const TOptional<FText> LockError = FindFolderFileLockError(MakeArrayView(&Item.Folder, 1), Verb, Item.Name))
						{
							return *LockError;
						}
					}
					if (FText UnsavedUseError = bIsMove && bStartsBuild ? FVerseCodeActions::FindUnsavedUseError(EditKind, Packages, MakeMoveChanges(TransferItem, Target.VersePath), Item.Name) : FText();
						!UnsavedUseError.IsEmpty())
					{
						return UnsavedUseError;
					}
					return Item.Folder.IsEmpty() ? FText() : RunCodeActions.FindFolderFilesUnsavedError(EditKind, Item);
				};
				TArray<FText> RunRefusedReasons = RefusedReasons;
				TArray<FString> RefusedModulePaths;
				TArray<bool> Passes;
				for (const FTransferItem& TransferItem : CheckedItems)
				{
					FText RunError = FindRunError(TransferItem);
					Passes.Add(RunError.IsEmpty());
					if (RunError.IsEmpty())
					{
						continue;
					}
					RunRefusedReasons.Add(MoveTemp(RunError));
					// A module with folders in several plugins moves whole or not at all
					if (!TransferItem.Item.Folder.IsEmpty())
					{
						RefusedModulePaths.Add(TransferItem.Item.VersePath);
					}
				}
				TArray<FTransferItem> TransferItems;
				for (int32 Index = 0; Index < CheckedItems.Num(); ++Index)
				{
					const FTransferItem& TransferItem = CheckedItems[Index];
					const bool bIsRefusedModule = !TransferItem.Item.Folder.IsEmpty()
						&& RefusedModulePaths.ContainsByPredicate([&TransferItem](const FString& VersePath) { return IsSameVersePath(VersePath, TransferItem.Item.VersePath); });
					if (Passes[Index] && !bIsRefusedModule)
					{
						TransferItems.Add(TransferItem);
					}
				}
				if (TransferItems.IsEmpty())
				{
					Result->SetFailed(FText::Join(FText::FromString(TEXT("\n")), RunRefusedReasons));
					return;
				}
				FEditChanges Changes{ .Reasons = MoveTemp(RunRefusedReasons) };
				TArray<FString> NotTransferredNames;
				TArray<FString> PartlyTransferredNames;
				auto AddTransferred = [&Changes, &Target, bIsMove](const FTransferItem& TransferItem, const FString& NewVersePath)
				{
					Changes.NewItemVersePaths.AddUnique(NewVersePath);
					if (!bIsMove)
					{
						return;
					}
					const TArray<FVersePathChange> ItemChanges = MakeMoveChanges(TransferItem, Target.VersePath);
					Changes.PathChanges.Append(ItemChanges);
					// The engine move of an asset moves its collection lines, and the Verse Content Browser factory moves its favorites and the lines
					// of its variable
					if (TransferItem.Item.Kind != EVerseEditItemKind::Asset && !Changes.FavoriteChanges.ContainsByPredicate([&ItemChanges](const FVersePathChange& Change) { return Change.OldVersePath == ItemChanges[0].OldVersePath; }))
					{
						Changes.FavoriteChanges.Add(ItemChanges[0]);
						RenameCollectionVersePaths(ItemChanges[0]);
					}
				};
				TArray<FVerseEditItem> AssetTransferItems;
				for (const FTransferItem& TransferItem : TransferItems)
				{
					const FVerseEditItem& Item = TransferItem.Item;
					if (IsAssetTransfer(Item, EditKind))
					{
						AssetTransferItems.Add(Item);
						continue;
					}
					FText Reason;
					FString NewVersePath;
					if (Item.Kind == EVerseEditItemKind::VerseDefinition || Item.Kind == EVerseEditItemKind::InlineModule)
					{
						const TFunction<FString()> CodeTransfer = RunCodeActions.MakeTransfer(Item, Target, TransferItem.NewName, EditKind, Reason);
						NewVersePath = CodeTransfer ? CodeTransfer() : FString();
					}
					else
					{
						const FString AssetName = MakeAssetName(Item, TransferItem.NewName);
						const TFunction<bool()> AssetCopy = MakeAssetCopy(Item, Target.Folder, AssetName, EditKind, Reason);
						NewVersePath = AssetCopy && AssetCopy() ? Target.VersePath / AssetName + GetAssetVerseSuffix(Item) : FString();
						Changes.bChangesAssets |= !NewVersePath.IsEmpty();
					}
					UE_CLOGF(!Reason.IsEmpty(), LogVerseItemActions, Warning, "%ls", *Reason.ToString());
					if (NewVersePath.IsEmpty())
					{
						NotTransferredNames.AddUnique(Item.Name);
						continue;
					}
					AddTransferred(TransferItem, NewVersePath);
				}
				if (!AssetTransferItems.IsEmpty())
				{
					FText Reason;
					const TFunction<TArray<FVerseEditItem>()> AssetTransfer = MakeAssetTransfer(AssetTransferItems, Target, EditKind, Reason);
					UE_CLOGF(!Reason.IsEmpty(), LogVerseItemActions, Warning, "%ls", *Reason.ToString());
					// A folder which moves only in part takes some of its assets and of its .verse files to its new folder. The variables of the assets
					// are found before the move, as the rows of the Verse Browser keep the old paths of the assets until the next Verse build
					TMap<FString, TArray<FFolderAsset>> FolderAssetsByFolder;
					TMap<FString, TArray<FVerseCodeActions::FFolderDefinition>> FolderDefinitionsByFolder;
					// The `using` lines of the .verse files are read before the move or the copy, from the old module
					TMap<FString, TArray<FVerseCodeActions::FQualifiedFile>> QualifiedFilesByFolder;
					UE::Editor::DataStorage::ICoreProvider* RunStorage = UE::Editor::DataStorage::GetMutableDataStorageFeature<UE::Editor::DataStorage::ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName);
					for (const FVerseEditItem& Item : AssetTransferItems)
					{
						if (Item.Folder.IsEmpty())
						{
							continue;
						}
						QualifiedFilesByFolder.Add(Item.Folder, RunCodeActions.QualifyFolderFileUsings(Item));
						if (bIsMove)
						{
							FolderDefinitionsByFolder.Add(Item.Folder, FVerseCodeActions::FindFolderDefinitions(Item.Folder));
						}
						if (bIsMove && RunStorage)
						{
							FolderAssetsByFolder.Add(Item.Folder, FindFolderAssetsWithVariables(*RunStorage, Item));
						}
					}
					const TArray<FVerseEditItem> ReachedItems = AssetTransfer ? AssetTransfer() : TArray<FVerseEditItem>();
					TArray<FString> UnqualifiedFiles;
					for (const TPair<FString, TArray<FVerseCodeActions::FQualifiedFile>>& QualifiedFiles : QualifiedFilesByFolder)
					{
						UnqualifiedFiles.Append(FVerseCodeActions::WriteQualifiedFiles(QualifiedFiles.Value, QualifiedFiles.Key, Target.Folder / FPaths::GetCleanFilename(QualifiedFiles.Key)));
					}
					if (!UnqualifiedFiles.IsEmpty())
					{
						Changes.Reasons.Add(FText::Format(LOCTEXT("UsingsNotQualified", "These files keep `using` lines which can name other modules at their new place: {0}. The Output Log gives the reason."),
							FText::FromString(FString::Join(UnqualifiedFiles, TEXT(", ")))));
					}
					for (const FTransferItem& TransferItem : TransferItems)
					{
						const FVerseEditItem& Item = TransferItem.Item;
						if (!IsAssetTransfer(Item, EditKind))
						{
							continue;
						}
						auto IsReached = [&ReachedItems](const FVerseEditItem& Candidate)
						{
							return ReachedItems.ContainsByPredicate([&Candidate](const FVerseEditItem& Reached)
							{
								return Reached.VersePath == Candidate.VersePath && Reached.Folder == Candidate.Folder && Reached.Asset.GetSoftObjectPath() == Candidate.Asset.GetSoftObjectPath();
							});
						};
						// A module with folders in several plugins moves whole only when each of its folders reached the target, else the full names of
						// the code of a folder left behind would name the new path
						const bool bIsReached = IsReached(Item) && (Item.Folder.IsEmpty() || Algo::AllOf(TransferItems, [&Item, &IsReached](const FTransferItem& Other)
						{
							return Other.Item.Folder.IsEmpty() || !IsSameVersePath(Other.Item.VersePath, Item.VersePath) || IsReached(Other.Item);
						}));
						const FString NewVersePath = Item.Folder.IsEmpty() ? Target.VersePath / Item.Asset.AssetName.ToString() + GetAssetVerseSuffix(Item) : Target.VersePath / TransferItem.NewName;
						if (bIsReached)
						{
							Changes.bChangesAssets = true;
							AddTransferred(TransferItem, NewVersePath);
							continue;
						}
						// The engine makes the new folder before it moves or copies the assets, so the new folder counts as a change only when it holds
						// files. The module then has items in both folders, as in the old Content Browser, which has no undo either. The full names of the
						// module, its favorites and its collection lines stay. Only the full names of the assets and of the definitions of the .verse files
						// which reached the new folder change, such as the .verse files which a data source moved with the folder, or each file of another
						// folder of the module which moved whole
						const FString NewFolder = Item.Folder.IsEmpty() ? FString() : Target.Folder / FPaths::GetCleanFilename(Item.Folder);
						const bool bIsPartlyTransferred = !NewFolder.IsEmpty() && (IsReached(Item) || FolderHoldsAssets(NewFolder) || !FVerseCodeActions::FindFolderFiles(NewFolder).IsEmpty());
						if (bIsPartlyTransferred)
						{
							Changes.bChangesAssets = true;
							PartlyTransferredNames.AddUnique(Item.Name);
							Changes.NewItemVersePaths.AddUnique(NewVersePath);
							if (const TArray<FFolderAsset>* FolderAssets = FolderAssetsByFolder.Find(Item.Folder))
							{
								Changes.PathChanges.Append(MakeMovedAssetChanges(*FolderAssets, NewFolder, NewVersePath));
							}
							if (const TArray<FVerseCodeActions::FFolderDefinition>* FolderDefinitions = FolderDefinitionsByFolder.Find(Item.Folder))
							{
								Changes.PathChanges.Append(FVerseCodeActions::MakeMovedDefinitionChanges(*FolderDefinitions, Item.Folder, Item.VersePath, NewFolder, NewVersePath));
							}
						}
						else
						{
							NotTransferredNames.AddUnique(Item.Name);
						}
					}
				}
				if (!PartlyTransferredNames.IsEmpty())
				{
					const FText Names = FText::FromString(FString::Join(PartlyTransferredNames, TEXT("``, ``")));
					Changes.Reasons.Add(bIsMove
						? FText::Format(LOCTEXT("PartlyMoved", "Only part of ``{0}`` is moved: some of its files stay in the old folder on disk. The Output Log gives the reason."), Names)
						: FText::Format(LOCTEXT("PartlyCopied", "Only part of ``{0}`` is copied: some of its files are missing in the copy. The Output Log gives the reason."), Names));
				}
				if (!NotTransferredNames.IsEmpty())
				{
					Changes.Reasons.Add(FText::Format(LOCTEXT("NotTransferred", "Cannot {0} ``{1}``. The Output Log gives the reason."),
						Verb, FText::FromString(FString::Join(NotTransferredNames, TEXT("``, ``")))));
				}
				if (Changes.NewItemVersePaths.IsEmpty())
				{
					Result->SetFailed(FText::Join(FText::FromString(TEXT("\n")), Changes.Reasons));
					return;
				}
				// The checks of the run can leave out each item which starts a Verse build
				Changes.bChangesVerseProgram = Algo::AnyOf(TransferItems, [](const FTransferItem& TransferItem) { return StartsTransferBuild(TransferItem.Item); });
				FinishEdit(Result, EditKind, MoveTemp(Changes));
			};
			return { .Run = MoveTemp(Run), .NumRefused = NumRefused };
		}

		/** The module which receives a move or a copy, with each folder of the module which can take the items */
		struct FTransferTargets
		{
			FVerseEditItem TargetItem;

			/** One target for each editable folder of TargetItem, or one target with no folder for an inline module */
			TArray<FVerseEditTarget> Targets;

			/** The editable folders of TargetItem, with their packages and plugins */
			TArray<FVerseModuleFolder> Folders;
		};

		/**
		 * Returns the module of TargetRow and its targets for a move or a copy of EditKind, or unset with the reason in OutReason: TargetRow is no
		 * module, or the project can edit none of its folders. Reads the folders of the module, and no file. The caller checks the legacy
		 * .vmodule files of the packages of the folders
		 */
		static TOptional<FTransferTargets> FindTransferTargets(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle TargetRow,
			EVerseEditKind EditKind, const FVerseEditSources& Sources, FText& OutReason)
		{
			const FText Verb = GetVerseEditVerb(EditKind);
			TOptional<FVerseEditItem> TargetItem = MakeVerseEditItem(Storage, TargetRow, Sources);
			const bool bIsModule = TargetItem.IsSet() && TargetItem->Kind != EVerseEditItemKind::Asset && TargetItem->Kind != EVerseEditItemKind::VerseDefinition;
			if (!bIsModule)
			{
				// The view shows its own reason when a refresh removed the target
				if (Storage.IsRowAvailable(TargetRow))
				{
					OutReason = FText::Format(LOCTEXT("TargetNotModule", "Cannot {0} items into ``{1}``: it is not a module."), Verb, FText::FromString(GetVersePathNameString(Storage, TargetRow)));
				}
				return {};
			}
			const FText TargetReadOnlyError = FText::Format(LOCTEXT("TargetReadOnly", "Cannot {0} items into ``{1}``: the project cannot edit it."), Verb, FText::FromString(TargetItem->Name));
			// Several packages and plugins can share the Verse path of the module, and an editable one above a read-only one can still hold a folder
			// of the module, as FindSharedEditError takes any editable package or plugin at or above a module
			const FVersePackagePath* EditableRoot = nullptr;
			for (const TArray<FVersePackagePath>* Roots : { &Sources.Packages, &Sources.Plugins })
			{
				for (const FVersePackagePath& Root : *Roots)
				{
					const bool bIsDeeper = !EditableRoot || TrimVersePathEnd(Root.VersePath).Len() > TrimVersePathEnd(EditableRoot->VersePath).Len();
					if (!Root.bIsReadOnly && IsAtOrBelowVersePath(TargetItem->VersePath, Root.VersePath) && bIsDeeper)
					{
						EditableRoot = &Root;
					}
				}
			}
			if (!EditableRoot)
			{
				OutReason = TargetReadOnlyError;
				return {};
			}
			FTransferTargets Result{ .TargetItem = MoveTemp(*TargetItem) };
			if (Result.TargetItem.Kind == EVerseEditItemKind::InlineModule)
			{
				Result.Targets.Add({ .VersePath = Result.TargetItem.VersePath, .RootVersePath = EditableRoot->VersePath, .RootName = EditableRoot->Name });
				return Result;
			}
			TOptional<TArray<FVerseModuleFolder>> Folders = FindEditableModuleFolders(Result.TargetItem.VersePath, Result.TargetItem.Kind, Sources, Verb, Result.TargetItem.Name, OutReason);
			if (!Folders.IsSet())
			{
				return {};
			}
			if (Folders->IsEmpty())
			{
				OutReason = TargetReadOnlyError;
				return {};
			}
			for (const FVerseModuleFolder& Folder : *Folders)
			{
				Result.Targets.Add({ .VersePath = Result.TargetItem.VersePath, .Folder = Folder.Folder, .RootVersePath = Folder.Root->VersePath, .RootName = Folder.Root->Name });
			}
			Result.Folders = MoveTemp(*Folders);
			return Result;
		}

		/**
		 * Returns the move or the copy of Items into the module of TargetRow, or an empty function with the reason in OutReason. For a module
		 * with editable folders in several packages or plugins, the edit opens a menu which asks which one receives the items
		 */
		static FVerseEditRun MakeTransferEdit(const UE::Editor::DataStorage::ICoreProvider& Storage, TConstArrayView<FVerseEditItem> Items,
			UE::Editor::DataStorage::RowHandle TargetRow, EVerseEditKind EditKind, const FVerseEditSources& Sources, FText& OutReason)
		{
			const FText Verb = GetVerseEditVerb(EditKind);
			const TOptional<FTransferTargets> TransferTargets = FindTransferTargets(Storage, TargetRow, EditKind, Sources, OutReason);
			if (!TransferTargets.IsSet())
			{
				return {};
			}
			const FVerseEditItem& TargetItem = TransferTargets->TargetItem;
			const TArray<FVerseEditTarget>& Targets = TransferTargets->Targets;
			if (const TOptional<FText> LegacyError = FindLegacyModuleFilesError(TransferTargets->Folders, Verb, TargetItem.Name))
			{
				OutReason = LegacyError.GetValue();
				return {};
			}
			TArray<TPair<FString, FTargetTransfer>> TargetTransfers;
			FText FirstReason;
			for (const FVerseEditTarget& Target : Targets)
			{
				FText Reason;
				if (FTargetTransfer Transfer = MakeTransferIntoTarget(Items, TargetItem, Target, EditKind, Sources, Reason); Transfer.Run)
				{
					TargetTransfers.Emplace(Target.RootName, MoveTemp(Transfer));
				}
				else if (FirstReason.IsEmpty())
				{
					FirstReason = MoveTemp(Reason);
				}
			}
			// A folder which refuses some of the items is offered only when no folder takes all of them
			const bool bHasFullTransfer = TargetTransfers.ContainsByPredicate([](const TPair<FString, FTargetTransfer>& Transfer) { return Transfer.Value.NumRefused == 0; });
			TArray<TPair<FString, FVerseEditRun>> Transfers;
			for (TPair<FString, FTargetTransfer>& Transfer : TargetTransfers)
			{
				if (!bHasFullTransfer || Transfer.Value.NumRefused == 0)
				{
					Transfers.Emplace(Transfer.Key, MoveTemp(Transfer.Value.Run));
				}
			}
			if (Transfers.IsEmpty())
			{
				OutReason = MoveTemp(FirstReason);
				return {};
			}
			if (Transfers.Num() == 1)
			{
				return MoveTemp(Transfers[0].Value);
			}
			return [Transfers = MoveTemp(Transfers), Verb](const TSharedRef<UE::Editor::ContentBrowser::FItemEditResult>& Result)
			{
				// A picked edit can stay Pending while it runs, such as while a dialog of source control waits for the user
				const TSharedRef<bool> bIsPicked = MakeShared<bool>(false);
				FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/ true, /*InCommandList=*/ nullptr);
				MenuBuilder.BeginSection("TargetRoot", FText::Format(LOCTEXT("TargetRootHeading", "{0} into the folder of"), Verb));
				for (const TPair<FString, FVerseEditRun>& Transfer : Transfers)
				{
					MenuBuilder.AddMenuEntry(FText::FromString(Transfer.Key),
						FText::Format(LOCTEXT("TargetRootToolTip", "Put the items in the folder of ``{0}`` on disk."), FText::FromString(Transfer.Key)),
						FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([Run = Transfer.Value, Result, bIsPicked]()
						{
							*bIsPicked = true;
							Run(Result);
						})));
				}
				MenuBuilder.EndSection();
				// The entry of the drop menu closes the drop menu before it runs, so this menu opens on top of no other menu
				const TSharedPtr<SWindow> Window = FSlateApplication::Get().GetActiveTopLevelRegularWindow();
				const TSharedPtr<IMenu> Menu = Window ? FSlateApplication::Get().PushMenu(Window.ToSharedRef(), FWidgetPath(), MenuBuilder.MakeWidget(),
					FSlateApplication::Get().GetCursorPos(), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu)) : nullptr;
				if (!Menu)
				{
					Result->SetCancelled();
					return;
				}
				// A menu closes before its entry runs, so a close with no pick shows on the next frame, with the edit still pending
				Menu->GetOnMenuDismissed().AddLambda([Result, bIsPicked](TSharedRef<IMenu>)
				{
					FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Result, bIsPicked](float)
					{
						if (!*bIsPicked)
						{
							Result->SetCancelled();
						}
						return false;
					}));
				});
			};
		}

		static FVerseEditRun MakeEditOfRows(const UE::Editor::DataStorage::ICoreProvider& Storage, const FVerseEdit& Edit, const FVerseEditSources& Sources, FText& OutReason)
		{
			const FText Verb = GetVerseEditVerb(Edit.Kind);
			// As in the old Content Browser, a rename takes one item
			if (Edit.Kind == EVerseEditKind::Rename && Edit.Rows.Num() != 1)
			{
				OutReason = LOCTEXT("RenameOneItem", "Select one item to rename.");
				return {};
			}
			// The asset registry lists the assets and the legacy .vmodule files of a folder only after its discovery, and the engine moves or
			// deletes an asset only after it, in a dialog which waits
			if (IAssetRegistry::GetChecked().IsGathering())
			{
				OutReason = FText::Format(LOCTEXT("AssetsLoading", "Cannot {0} items while the Content Browser discovers assets."), Verb);
				return {};
			}
			TArray<FVerseEditItem> Items;
			for (const UE::Editor::DataStorage::RowHandle Row : Edit.Rows)
			{
				TOptional<FVerseEditItem> Item = MakeVerseEditItem(Storage, Row, Sources);
				if (!Item.IsSet())
				{
					// A row which a refresh removed is no item any more, so it gets no reason. A row with no name, such as the All folder selected
					// with a module, gets one
					const FString Name = GetVersePathNameString(Storage, Row);
					if (!Name.IsEmpty())
					{
						OutReason = FText::Format(LOCTEXT("NotEditable", "Cannot {0} ``{1}``: the Verse Browser edits only modules, classes, interfaces, structs and assets."),
							Verb, FText::FromString(Name));
					}
					else if (Storage.IsRowAvailable(Row))
					{
						OutReason = FText::Format(LOCTEXT("NotEditableRow", "Cannot {0} the selected items: the Verse Browser edits only modules, classes, interfaces, structs and assets."), Verb);
					}
					return {};
				}
				if (TOptional<FText> Error = FindSharedEditError(Item.GetValue(), Edit.Kind, Sources))
				{
					OutReason = MoveTemp(Error.GetValue());
					return {};
				}
				Items.Add(MoveTemp(Item.GetValue()));
			}
			// A duplicate takes no module, and its names follow the order of its rows, so it keeps each item
			TOptional<TArray<FVerseEditItem>> EditedItems;
			if (Edit.Kind == EVerseEditKind::Duplicate)
			{
				EditedItems = MoveTemp(Items);
			}
			else
			{
				EditedItems = FindItemsToEdit(MoveTemp(Items), Edit.Kind, Sources, OutReason);
			}
			if (!EditedItems.IsSet() || EditedItems->IsEmpty())
			{
				return {};
			}
			// The Verse build which follows an edit cannot start during Play In Editor, and the Verse Code Model then keeps the old files. An
			// extra asset, or a virtual module with no .verse file, starts no Verse build, so it edits as in the old Content Browser. The delete
			// of a virtual module also checks its declarations
			const bool bIsPlaying = GEditor && (GEditor->PlayWorld || GEditor->bIsSimulatingInEditor);
			if (const FVerseEditItem* CodeItem = bIsPlaying ? EditedItems->FindByPredicate(&NeedsVerseBuild) : nullptr)
			{
				OutReason = FText::Format(LOCTEXT("EditWhilePlaying", "Cannot {0} ``{1}`` while the editor plays."), Verb, FText::FromString(CodeItem->Name));
				return {};
			}
			switch (Edit.Kind)
			{
			case EVerseEditKind::Rename:
				return MakeRenameEdit(*EditedItems, Edit.NewNames.IsEmpty() ? FString() : Edit.NewNames[0], Sources, OutReason);
			case EVerseEditKind::Duplicate:
				return MakeDuplicateEdit(*EditedItems, Edit.NewNames, Sources, OutReason);
			case EVerseEditKind::Delete:
				return MakeDeleteEdit(*EditedItems, Sources, OutReason);
			case EVerseEditKind::Move:
			case EVerseEditKind::Copy:
				return MakeTransferEdit(Storage, *EditedItems, Edit.TargetLocation, Edit.Kind, Sources, OutReason);
			}
			return {};
		}
	} // namespace Private

	FText GetVerseEditVerb(EVerseEditKind EditKind)
	{
		switch (EditKind)
		{
		case EVerseEditKind::Rename:
			return LOCTEXT("RenameVerb", "rename");
		case EVerseEditKind::Duplicate:
			return LOCTEXT("DuplicateVerb", "duplicate");
		case EVerseEditKind::Delete:
			return LOCTEXT("DeleteVerb", "delete");
		case EVerseEditKind::Move:
			return LOCTEXT("MoveVerb", "move");
		case EVerseEditKind::Copy:
			return LOCTEXT("CopyVerb", "copy");
		}
		return FText();
	}

	const FVerseEditSources& GatherVerseEditSources()
	{
		static uint64 GatheredFrame = MAX_uint64;
		static FVerseEditSources GatheredSources;
		if (GatheredFrame == GFrameCounter)
		{
			return GatheredSources;
		}
		FVerseEditSources Sources;
		Sources.Packages = FindVersePackagePaths();
		// As in the Add menu, the first Verse file of a plugin with no package goes to the content folder of the plugin
		Sources.Packages.Append(FindVersePluginsWithNoPackage(Sources.Packages, FindVerseCodePluginPaths()));
		Sources.Plugins = FindVersePluginPaths();
		// The Verse Browser shows the items of a plugin of Epic in a read-only domain as read-only, so no edit changes them either
		for (FVersePackagePath& Plugin : Sources.Plugins)
		{
			Plugin.bIsReadOnly = IsReadOnlyVersePlugin(Plugin, Sources.Packages);
		}
		if (const UVerseCodeModelSubsystem* CodeModelSubsystem = UVerseCodeModelSubsystem::Get())
		{
			Sources.CodeModelState = CodeModelSubsystem->GetCodeModel().GetState();
		}
		GatheredFrame = GFrameCounter;
		GatheredSources = MoveTemp(Sources);
		// FindUnsavedVersePaths reads the packages of the sources to find the file of an edit, so it runs once the packages are kept
		GatheredSources.UnsavedVersePaths = FindUnsavedVersePaths();
		return GatheredSources;
	}

	TOptional<FVerseEditItem> MakeVerseEditItem(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row,
		const FVerseEditSources& Sources)
	{
		using namespace UE::Editor::DataStorage;

		if (!Storage.IsRowAvailable(Row))
		{
			return {};
		}
		FVerseEditItem Item{ .Name = GetVersePathNameString(Storage, Row), .VersePath = GetItemVersePath(Storage, Row) };
		if (Item.VersePath.IsEmpty())
		{
			return {};
		}
		if (Storage.HasColumns<FVerseExtraItemColumn>(Row))
		{
			if (Storage.HasColumns<FVerseVirtualModuleTag>(Row))
			{
				Item.Kind = EVerseEditItemKind::VirtualModule;
				Item.Folder = FindPathOnDisk(Storage, MakeItemDiskSource(Storage, Row), Sources.Packages, Sources.Plugins);
				return Item;
			}
			Item.Kind = EVerseEditItemKind::Asset;
			Item.Asset = FindVerseAssetData(Storage, Row);
			Item.bIsExtraAsset = true;
			return Item.Asset.IsValid() ? TOptional<FVerseEditItem>(MoveTemp(Item)) : TOptional<FVerseEditItem>();
		}
		switch (GetVersePathKind(Storage, Row).GetValueOr(UE::Editor::DataStorage::EVersePathKind::Undetermined))
		{
		case UE::Editor::DataStorage::EVersePathKind::Domain:
			Item.Kind = EVerseEditItemKind::Domain;
			Item.Folder = FindPathOnDisk(Storage, MakeItemDiskSource(Storage, Row), Sources.Packages, Sources.Plugins);
			return Item;
		case UE::Editor::DataStorage::EVersePathKind::Module:
		{
			// The folder of the module in any package or plugin at or above it makes a folder module, as FindItemsToEdit edits the folder of
			// each package and plugin. A content plugin can hold a folder of assets at the path of a module declared in a .verse file
			TArray<FVerseModuleFolder> Folders = FindModuleFolders(Item.VersePath, Sources.Packages, &DirectoryExistsInCase);
			if (Folders.IsEmpty())
			{
				Folders = FindModuleFolders(Item.VersePath, Sources.Plugins, &DirectoryExistsInCase);
			}
			Item.Kind = Folders.IsEmpty() ? EVerseEditItemKind::InlineModule : EVerseEditItemKind::FolderModule;
			Item.Folder = Folders.IsEmpty() ? FString() : Folders[0].Folder;
			return Item;
		}
		case UE::Editor::DataStorage::EVersePathKind::Class:
		case UE::Editor::DataStorage::EVersePathKind::Interface:
			Item.Asset = FindVerseAssetData(Storage, Row);
			Item.Kind = Item.Asset.IsValid() ? EVerseEditItemKind::Asset : EVerseEditItemKind::VerseDefinition;
			return Item;
		case UE::Editor::DataStorage::EVersePathKind::Field:
		{
			// The view shows a field for the variable of an asset, such as Rock_asset, and for a field of a .verse file whose value is an asset. An
			// edit of the second would edit the asset of its value, so it is no item, also at the path of a variable, such as Rock_asset for an
			// asset with no variable. After a failed Verse build, IsDefinedInVerseFile cannot tell the file, and the field counts as the variable,
			// which most kinds of asset have
			Item.Asset = FindVerseAssetData(Storage, Row);
			Item.Kind = EVerseEditItemKind::Asset;
			const FString VariableVersePath = FPackageName::GetVersePath(Item.Asset.GetSoftObjectPath().GetAssetPath()).ToString() + TEXT("_asset");
			const bool bIsAssetVariable = Item.Asset.IsValid() && IsSameVersePath(VariableVersePath, Item.VersePath) && !IsDefinedInVerseFile(Item.VersePath);
			return bIsAssetVariable ? TOptional<FVerseEditItem>(MoveTemp(Item)) : TOptional<FVerseEditItem>();
		}
		default:
			return {};
		}
	}

	TOptional<FText> FindSharedEditError(const FVerseEditItem& Item, EVerseEditKind EditKind, const FVerseEditSources& Sources)
	{
		const FText Verb = GetVerseEditVerb(EditKind);
		const FText Name = FText::FromString(Item.Name);
		const TArray<const FVersePackagePath*> Owners = Private::FindOwners(Item.VersePath, Sources);
		if (Owners.IsEmpty())
		{
			return Item.Kind == EVerseEditItemKind::Domain
				? FText::Format(LOCTEXT("Domain", "Cannot {0} ``{1}``: it is a Verse domain."), Verb, Name)
				: FText::Format(LOCTEXT("NoOwner", "Cannot {0} ``{1}``: no Verse package or plugin of the project holds it."), Verb, Name);
		}
		// Several plugins can share the Verse path of the item, and an edit changes the files of the editable ones. A module can also have a
		// folder in a package above the deepest one, such as /MyGame holds a folder Shooter/Guns beside the package /MyGame/Shooter, so any
		// editable package or plugin at or above a module lets FindItemsToEdit look for its editable folders. The declaration of an inline module
		// or of a class can sit in such a package too, and the delete reads the file of the class or only the editable files
		const bool bIsFolder = Item.Kind == EVerseEditItemKind::Domain || Item.Kind == EVerseEditItemKind::FolderModule || Item.Kind == EVerseEditItemKind::VirtualModule;
		auto IsEditableRoot = [&Item](const FVersePackagePath& Root) { return !Root.bIsReadOnly && IsAtOrBelowVersePath(Item.VersePath, Root.VersePath); };
		auto IsEditableOwner = [](const FVersePackagePath* Owner) { return !Owner->bIsReadOnly; };
		bool bIsReadOnly = false;
		if (bIsFolder || Item.Kind == EVerseEditItemKind::InlineModule || Item.Kind == EVerseEditItemKind::VerseDefinition)
		{
			bIsReadOnly = !Sources.Packages.ContainsByPredicate(IsEditableRoot) && !Sources.Plugins.ContainsByPredicate(IsEditableRoot);
		}
		else if (Item.Asset.IsValid())
		{
			// An asset belongs to the package or the plugin which holds its file, as another one can share its Verse path. An asset with no
			// such package or plugin takes the owners of its Verse path
			const FDiskEditCheck AssetCheck = Private::CheckAssetDiskEdit(Item.Asset, Sources.Packages, Sources.Plugins);
			if (AssetCheck.Block != EDiskEditBlock::None && AssetCheck.Block != EDiskEditBlock::NoRoot)
			{
				return MakeDiskEditError(Verb, Item.Name, AssetCheck);
			}
			bIsReadOnly = !AssetCheck.Root && !Owners.ContainsByPredicate(IsEditableOwner);
		}
		else
		{
			bIsReadOnly = !Owners.ContainsByPredicate(IsEditableOwner);
		}
		if (bIsReadOnly)
		{
			return FText::Format(LOCTEXT("ReadOnlyItem", "Cannot {0} ``{1}``: it belongs to ``{2}``, which the project uses but cannot edit."), Verb, Name, FText::FromString(Owners[0]->Name));
		}
		if (!bIsFolder && Item.Kind != EVerseEditItemKind::InlineModule)
		{
			return {};
		}
		if (bIsFolder && IsSameVersePath(Owners[0]->VersePath, Item.VersePath))
		{
			return FText::Format(LOCTEXT("PluginRoot", "Cannot {0} ``{1}``: it is the root of the plugin ``{2}``."), Verb, Name, FText::FromString(Owners[0]->Name));
		}
		// An edit of a module which holds the root of a plugin would change the Verse path of that whole plugin, or delete it
		for (const TArray<FVersePackagePath>* Paths : { &Sources.Packages, &Sources.Plugins })
		{
			const FVersePackagePath* InnerRoot = Paths->FindByPredicate([&Item](const FVersePackagePath& Path)
			{
				return !IsSameVersePath(Path.VersePath, Item.VersePath) && IsAtOrBelowVersePath(Path.VersePath, Item.VersePath);
			});
			if (InnerRoot)
			{
				return FText::Format(LOCTEXT("HoldsPluginRoot", "Cannot {0} ``{1}``: it holds the root of the plugin ``{2}``."), Verb, Name, FText::FromString(InnerRoot->Name));
			}
		}
		return {};
	}

	TOptional<FText> FindRenameNameError(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row, const FString& NewName)
	{
		const FVerseEditSources& Sources = GatherVerseEditSources();
		const TOptional<FVerseEditItem> Item = MakeVerseEditItem(Storage, Row, Sources);
		if (!Item.IsSet())
		{
			return LOCTEXT("RenameNoItem", "Cannot rename the selected item: the Verse Browser edits only modules, classes, interfaces, structs and assets.");
		}
		if (TOptional<FText> SharedError = FindSharedEditError(*Item, EVerseEditKind::Rename, Sources))
		{
			return SharedError;
		}
		if (TOptional<FText> NameError = Private::FindNameError(*Item, NewName))
		{
			return NameError;
		}
		// The rename of a class alone in the file of its name refuses a name which changes only the letter case, and only the reads of the
		// rename tell if the file holds the class alone. They run only for such a name, as the check runs on each key press
		if (Item->Kind == EVerseEditItemKind::VerseDefinition && NewName.Equals(Item->Name, ESearchCase::IgnoreCase) && !NewName.Equals(Item->Name, ESearchCase::CaseSensitive))
		{
			FText Reason;
			if (!FVerseCodeActions(Sources).MakeRename(*Item, NewName, Reason) && !Reason.IsEmpty())
			{
				return Reason;
			}
		}
		return {};
	}

	TOptional<FText> FindDuplicateNameError(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row, const FString& NewName)
	{
		const FVerseEditSources& Sources = GatherVerseEditSources();
		const TOptional<FVerseEditItem> Item = MakeVerseEditItem(Storage, Row, Sources);
		if (!Item.IsSet())
		{
			return LOCTEXT("DuplicateNoItem", "Cannot duplicate the selected item: the Verse Browser edits only modules, classes, interfaces, structs and assets.");
		}
		if (TOptional<FText> SharedError = FindSharedEditError(*Item, EVerseEditKind::Duplicate, Sources))
		{
			return SharedError;
		}
		if (Item->Kind != EVerseEditItemKind::VerseDefinition && Item->Kind != EVerseEditItemKind::Asset)
		{
			return FText::Format(LOCTEXT("ModuleDuplicate", "Cannot duplicate ``{0}``: the Verse Browser cannot duplicate a module."), FText::FromString(Item->Name));
		}
		return Private::FindTransferNameError(*Item, EVerseEditKind::Duplicate, FPaths::GetPath(Item->VersePath), FString(), Private::MakeCopyName(*Item, NewName), /*FreedItem=*/ nullptr, Sources);
	}

	TOptional<FText> FindTransferError(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row, UE::Editor::DataStorage::RowHandle TargetRow,
		EVerseEditKind EditKind)
	{
		const FVerseEditSources& Sources = GatherVerseEditSources();
		const TOptional<FVerseEditItem> Item = MakeVerseEditItem(Storage, Row, Sources);
		if (!Item.IsSet())
		{
			return FText::Format(LOCTEXT("TransferNoItem", "Cannot {0} the selected item: the Verse Browser edits only modules, classes, interfaces, structs and assets."),
				GetVerseEditVerb(EditKind));
		}
		if (TOptional<FText> SharedError = FindSharedEditError(*Item, EditKind, Sources))
		{
			return SharedError;
		}
		// The edit of the rows refuses each item while the Content Browser discovers assets, as MakeEditOfRows does
		if (IAssetRegistry::GetChecked().IsGathering())
		{
			return FText::Format(LOCTEXT("AssetsLoading", "Cannot {0} items while the Content Browser discovers assets."), GetVerseEditVerb(EditKind));
		}
		FText TargetReason;
		const TOptional<Private::FTransferTargets> TransferTargets = Private::FindTransferTargets(Storage, TargetRow, EditKind, Sources, TargetReason);
		if (!TransferTargets.IsSet())
		{
			return TargetReason;
		}
		if (const TOptional<FText> LegacyError = Private::FindLegacyModuleFilesError(TransferTargets->Folders, GetVerseEditVerb(EditKind), TransferTargets->TargetItem.Name))
		{
			return LegacyError;
		}
		// The checks change nothing on disk, and the checks of the folders of one module read the same parent folder
		const FScopedFolderQueryCache FolderQueryCache;
		// A moved item and a folder keep their name, and a copy of another item takes a free name when its name is taken
		const bool bKeepsName = EditKind == EVerseEditKind::Move || !Item->Folder.IsEmpty();
		const FVerseCodeActions CodeActions(Sources);
		TOptional<FText> FirstError;
		for (const FVerseEditTarget& Target : TransferTargets->Targets)
		{
			TOptional<FText> Error = Private::FindTransferPlaceError(*Item, TransferTargets->TargetItem, Target, EditKind);
			if (!Error && bKeepsName)
			{
				Error = Private::FindTransferNameError(*Item, EditKind, Target.VersePath, Target.Folder, Item->Name, EditKind == EVerseEditKind::Move ? &Item.GetValue() : nullptr, Sources);
			}
			if (!Error)
			{
				if (FText ItemError = Private::FindTransferItemError(*Item, Target, bKeepsName ? Item->Name : FString(), EditKind, CodeActions, Sources); !ItemError.IsEmpty())
				{
					Error = MoveTemp(ItemError);
				}
			}
			if (!Error)
			{
				return {};
			}
			if (!FirstError)
			{
				FirstError = MoveTemp(Error);
			}
		}
		return FirstError;
	}

	TOptional<TArray<FVerseEditItem>> FindItemsToEdit(TArray<FVerseEditItem> Items, EVerseEditKind EditKind, const FVerseEditSources& Sources, FText& OutReason)
	{
		using namespace Private;

		// Drops each item which another item already covers: the class Rock and its variable Rock_asset are one asset, and the edit of
		// a module also edits the Verse code in the module. Only a module holds other items. An asset in a module can have its file in
		// another folder, so an asset waits for the folders of the modules below
		for (int32 Index = Items.Num() - 1; Index >= 0; --Index)
		{
			const FVerseEditItem& Item = Items[Index];
			const bool bIsInOtherItem = Algo::AnyOf(Items, [&Item](const FVerseEditItem& Other)
			{
				const bool bIsModule = Other.Kind == EVerseEditItemKind::FolderModule || Other.Kind == EVerseEditItemKind::InlineModule
					|| Other.Kind == EVerseEditItemKind::VirtualModule || Other.Kind == EVerseEditItemKind::Domain;
				return &Other != &Item && ((Item.Asset.IsValid() && Other.Asset.IsValid() && &Other < &Item && Other.Asset.GetSoftObjectPath() == Item.Asset.GetSoftObjectPath())
					|| (bIsModule && !Item.Asset.IsValid() && !IsSameVersePath(Other.VersePath, Item.VersePath) && IsAtOrBelowVersePath(Item.VersePath, Other.VersePath)));
			});
			if (bIsInOtherItem)
			{
				Items.RemoveAt(Index);
			}
		}
		// A module can have a folder in several plugins, such as the folder Guns of the plugin MyGame and of the plugin ShooterKit, and an
		// edit of the module edits each editable folder
		TArray<FVerseEditItem> FolderItems;
		for (const FVerseEditItem& Item : Items)
		{
			const bool bHasFolders = Item.Kind == EVerseEditItemKind::FolderModule || Item.Kind == EVerseEditItemKind::VirtualModule;
			if (!bHasFolders)
			{
				FolderItems.Add(Item);
				continue;
			}
			const TOptional<TArray<FVerseModuleFolder>> Folders = FindEditableModuleFolders(Item.VersePath, Item.Kind, Sources, GetVerseEditVerb(EditKind), Item.Name, OutReason);
			if (!Folders.IsSet())
			{
				return {};
			}
			if (Folders->IsEmpty())
			{
				OutReason = FText::Format(LOCTEXT("NoEditableFolder", "Cannot {0} ``{1}``: the project can edit none of its folders."), GetVerseEditVerb(EditKind), FText::FromString(Item.Name));
				return {};
			}
			if (const TOptional<FText> LegacyError = FindLegacyModuleFilesError(*Folders, GetVerseEditVerb(EditKind), Item.Name))
			{
				OutReason = LegacyError.GetValue();
				return {};
			}
			for (const FVerseModuleFolder& Folder : *Folders)
			{
				FVerseEditItem& FolderItem = FolderItems.Add_GetRef(Item);
				FolderItem.Folder = Folder.Folder;
			}
		}
		// The edit of a module folder edits each asset of the folder, and an asset of the module with its file elsewhere, such as the asset
		// of a field, stays an item of its own
		TArray<FVerseEditItem> EditedItems;
		for (const FVerseEditItem& Item : FolderItems)
		{
			const FString AssetFile = Item.Asset.IsValid() ? FindAssetFileOnDisk(Item.Asset) : FString();
			const bool bIsInModuleFolder = !AssetFile.IsEmpty() && FolderItems.ContainsByPredicate([&Item, &AssetFile](const FVerseEditItem& Other)
			{
				return !Other.Folder.IsEmpty() && !IsSameVersePath(Other.VersePath, Item.VersePath) && IsAtOrBelowVersePath(Item.VersePath, Other.VersePath)
					&& FPaths::IsUnderDirectory(AssetFile, Other.Folder);
			});
			if (!bIsInModuleFolder)
			{
				EditedItems.Add(Item);
			}
		}
		return EditedItems;
	}

	FVerseEditRun MakeVerseItemEdit(const UE::Editor::DataStorage::ICoreProvider& Storage, const FVerseEdit& Edit, FText* OutReason)
	{
		// The checks of sibling modules read the same parent folder, and the checks change nothing on disk. The edit runs after the cache ends
		const FScopedFolderQueryCache FolderQueryCache;
		FText Reason;
		FVerseEditRun Action = Private::MakeEditOfRows(Storage, Edit, GatherVerseEditSources(), Reason);
		if (!Action && OutReason)
		{
			*OutReason = MoveTemp(Reason);
		}
		return Action;
	}

	namespace Private
	{
		static TArray<FVersePathChange>& GetPendingCollectionChanges()
		{
			static TArray<FVersePathChange> PendingChanges;
			return PendingChanges;
		}

		/** Replaces the Verse paths of the pending collection changes in each static collection which the user can edit */
		static void RenamePendingCollectionVersePaths()
		{
			const TArray<FVersePathChange> Changes = MoveTemp(GetPendingCollectionChanges());
			GetPendingCollectionChanges().Reset();
			if (!FModuleManager::Get().IsModuleLoaded("CollectionManager"))
			{
				return;
			}
			TArray<TSharedPtr<ICollectionContainer>> Containers;
			FCollectionManagerModule::GetModule().Get().GetCollectionContainers(Containers);
			for (const TSharedPtr<ICollectionContainer>& Container : Containers)
			{
				TArray<FCollectionNameType> Collections;
				Container->GetCollections(Collections);
				for (const FCollectionNameType& Collection : Collections)
				{
					TArray<UE::Core::FVersePath> VersePaths;
					if (Container->IsReadOnly(Collection.Type) || !Container->GetVersePathsInCollection(Collection.Name, Collection.Type, VersePaths))
					{
						continue;
					}
					TArray<UE::Core::FVersePath> OldPaths;
					TArray<UE::Core::FVersePath> NewPaths;
					for (const UE::Core::FVersePath& VersePath : VersePaths)
					{
						const FString Path = VersePath.ToString();
						for (const FVersePathChange& Change : Changes)
						{
							UE::Core::FVersePath NewPath;
							if (const FString NewPathText = RenameVersePath(Path, Change); !NewPathText.IsEmpty() && UE::Core::FVersePath::TryMake(NewPath, NewPathText))
							{
								OldPaths.Add(VersePath);
								NewPaths.Add(MoveTemp(NewPath));
								break;
							}
						}
					}
					if (OldPaths.IsEmpty())
					{
						continue;
					}
					// The new Verse paths go in first, so a failed add loses no Verse path. A new path already in the collection needs no add, and
					// an old path which is also a new one stays, as for B renamed to C and A renamed to B before the next frame
					const TSet<UE::Core::FVersePath> HeldPaths(VersePaths);
					const TSet<UE::Core::FVersePath> NewPathSet(NewPaths);
					NewPaths.RemoveAll([&HeldPaths](const UE::Core::FVersePath& NewPath) { return HeldPaths.Contains(NewPath); });
					OldPaths.RemoveAll([&NewPathSet](const UE::Core::FVersePath& OldPath) { return NewPathSet.Contains(OldPath); });
					if (!NewPaths.IsEmpty() && !Container->AddToCollection(Collection.Name, Collection.Type, NewPaths))
					{
						UE_LOGF(LogVerseItemActions, Warning, "Could not add the renamed items to the collection '%ls', which keeps their old Verse paths.", *Collection.Name.ToString());
						continue;
					}
					UE_CLOGF(!OldPaths.IsEmpty() && !Container->RemoveFromCollection(Collection.Name, Collection.Type, OldPaths), LogVerseItemActions, Warning,
						"Could not remove the old Verse paths of the renamed items from the collection '%ls'.", *Collection.Name.ToString());
				}
			}
		}
	} // namespace Private

	FString RenameVersePath(FStringView VersePath, const FVersePathChange& Change)
	{
		const bool bIsChanged = Change.bIsModule ? IsAtOrBelowVersePath(VersePath, Change.OldVersePath) : IsSameVersePath(VersePath, Change.OldVersePath);
		return bIsChanged ? Change.NewVersePath + TrimVersePathEnd(VersePath).RightChop(TrimVersePathEnd(Change.OldVersePath).Len()) : FString();
	}

	void RenameCollectionVersePaths(const FVersePathChange& Change)
	{
		TArray<FVersePathChange>& PendingChanges = Private::GetPendingCollectionChanges();
		PendingChanges.Add(Change);
		// The asset registry reports the assets of one rename one by one, and a read of the Verse paths of a collection resolves each item of
		// the collection. Therefore RenamePendingCollectionVersePaths reads each collection once on the next frame, for all the changes
		if (PendingChanges.Num() == 1)
		{
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
			{
				Private::RenamePendingCollectionVersePaths();
				return false;
			}));
		}
	}
} // namespace VerseContentBrowser

#undef LOCTEXT_NAMESPACE
