// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseContextMenu.h"

#include "VerseAssetUtils.h"
#include "VerseContentBrowserClassOpener.h"

#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Features/IModularFeatures.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Styling/AppStyle.h"
#include "TedsVersePathRegistry.h"
#include "Textures/SlateIcon.h"

#define LOCTEXT_NAMESPACE "VerseContextMenu"

namespace VerseContentBrowser
{
	namespace Private
	{
		/** Returns false for the root, whose Verse path is "/", and for a row which is not a live Verse path row */
		static bool HasVersePath(UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row)
		{
			const TValueOrError<FString, UE::UnifiedError::FError> VersePath = UE::Editor::DataStorage::GetVersePathStringForRow(Storage, Row);
			return VersePath.HasValue() && VersePath.GetValue().Len() > 1;
		}

		/** Returns the Verse path of each live Verse path row of VersePathRows */
		static TArray<FString> GetVersePaths(UE::Editor::DataStorage::ICoreProvider& Storage, TConstArrayView<UE::Editor::DataStorage::RowHandle> VersePathRows)
		{
			TArray<FString> VersePaths;
			for (const UE::Editor::DataStorage::RowHandle Row : VersePathRows)
			{
				if (TValueOrError<FString, UE::UnifiedError::FError> VersePath = UE::Editor::DataStorage::GetVersePathStringForRow(Storage, Row);
					VersePath.HasValue())
				{
					VersePaths.Add(VersePath.StealValue());
				}
			}
			return VersePaths;
		}

		/** Returns the Verse path row of each of VersePaths which has one */
		static TArray<UE::Editor::DataStorage::RowHandle> FindVersePathRows(const UE::Editor::DataStorage::ICoreProvider& Storage, TConstArrayView<FString> VersePaths)
		{
			using namespace UE::Editor::DataStorage;

			const FName VersePathDomain = GetVersePathRootMapping().Key;
			TArray<RowHandle> Rows;
			for (const FString& VersePath : VersePaths)
			{
				const RowHandle Row = Storage.LookupMappedRow(VersePathDomain, FMapKey(NormalizeVersePathForLookup(VersePath)));
				if (Storage.IsRowAssigned(Row))
				{
					Rows.Add(Row);
				}
			}
			return Rows;
		}
	} // namespace Private

	bool FillContextMenu(
		FMenuBuilder& MenuBuilder,
		UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<UE::Editor::DataStorage::RowHandle> SelectedRows)
	{
		using namespace UE::Editor::DataStorage;

		TArray<RowHandle> Rows(SelectedRows);
		Rows.RemoveAll([&Storage](RowHandle Row)
		{
			return !Private::HasVersePath(Storage, Row);
		});
		if (Rows.IsEmpty())
		{
			return false;
		}

		TArray<RowHandle> RowsWithAsset = Rows.FilterByPredicate([&Storage](RowHandle Row)
		{
			return FindVerseAssetData(Storage, Row).IsValid();
		});

		TArray<FString> ClassPaths = GetClassPaths(Storage, Rows);

		// The section names are those of the asset menu of the Content Browser. Open keeps the Verse path of each selected row, also of
		// a row with no asset yet, and finds the rows again on a click, because a compile can replace the rows while the menu is open
		const bool bHasOpenEntry = !RowsWithAsset.IsEmpty() || !ClassPaths.IsEmpty();
		if (bHasOpenEntry)
		{
			MenuBuilder.BeginSection("CommonAssetActions", LOCTEXT("CommonAssetActionsSection", "Common"));
		}
		if (!RowsWithAsset.IsEmpty())
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("Open", "Open"),
				LOCTEXT("OpenToolTip", "Opens the selected assets in their editors."),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit"),
				FUIAction(FExecuteAction::CreateLambda([VersePaths = Private::GetVersePaths(Storage, Rows)]()
				{
					// The data storage can shut down while the menu is open
					if (const ICoreProvider* ClickStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName))
					{
						OpenAssetEditorForRows(Private::FindVersePathRows(*ClickStorage, VersePaths));
					}
				})),
				"Open");
		}
		if (!ClassPaths.IsEmpty())
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("OpenInVerseClassEditor", "Open in Verse Class Editor"),
				LOCTEXT("OpenInVerseClassEditorToolTip", "Opens the selected classes and interfaces in the Verse Class Editor."),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit"),
				FUIAction(FExecuteAction::CreateLambda([ClassPaths = MoveTemp(ClassPaths)]()
				{
					OpenClassPaths(ClassPaths);
				})),
				"OpenInVerseClassEditor");
		}
		if (bHasOpenEntry)
		{
			MenuBuilder.EndSection();
		}

		MenuBuilder.BeginSection("AssetContextExploreMenuOptions", LOCTEXT("ExploreSection", "Explore"));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CopyVersePath", "Copy Verse Path"),
			LOCTEXT("CopyVersePathToolTip", "Copies the Verse paths of the selection to the clipboard."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
			FUIAction(FExecuteAction::CreateLambda([VersePathsText = GetVersePathsText(Storage, Rows)]()
			{
				FPlatformApplicationMisc::ClipboardCopy(*VersePathsText);
			})),
			"CopyVersePath");
		MenuBuilder.EndSection();

		return true;
	}

	TArray<FString> GetClassPaths(UE::Editor::DataStorage::ICoreProvider& Storage, TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows)
	{
		using namespace UE::Editor::DataStorage;

		if (!IModularFeatures::Get().IsModularFeatureAvailable(IVerseContentBrowserClassOpener::GetModularFeatureName()))
		{
			return {};
		}
		TArray<RowHandle> ClassRows(Rows);
		ClassRows.RemoveAll([&Storage](RowHandle Row)
		{
			const EVersePathKind Kind = GetVersePathKind(Storage, Row).GetValueOr(EVersePathKind::Undetermined);
			return Kind != EVersePathKind::Class && Kind != EVersePathKind::Interface;
		});
		return Private::GetVersePaths(Storage, ClassRows);
	}

	void OpenClassPaths(TConstArrayView<FString> ClassPaths)
	{
		const FName FeatureName = IVerseContentBrowserClassOpener::GetModularFeatureName();
		if (!IModularFeatures::Get().IsModularFeatureAvailable(FeatureName))
		{
			return;
		}
		IVerseContentBrowserClassOpener& Opener = IModularFeatures::Get().GetModularFeature<IVerseContentBrowserClassOpener>(FeatureName);
		for (const FString& ClassPath : ClassPaths)
		{
			Opener.OpenClass(ClassPath);
		}
	}

	FString GetVersePathsText(UE::Editor::DataStorage::ICoreProvider& Storage, TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows)
	{
		TArray<UE::Editor::DataStorage::RowHandle> VersePathRows(Rows);
		VersePathRows.RemoveAll([&Storage](UE::Editor::DataStorage::RowHandle Row)
		{
			return !Private::HasVersePath(Storage, Row);
		});
		return FString::Join(Private::GetVersePaths(Storage, VersePathRows), LINE_TERMINATOR);
	}
} // namespace VerseContentBrowser

#undef LOCTEXT_NAMESPACE
