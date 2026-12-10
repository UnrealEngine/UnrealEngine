// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Exporter/PVExportHelper.h"
#include "IAssetTools.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/NamePermissionList.h"
#include "Misc/ScopeExit.h"
#include "Params/PVExportParams.h"

namespace UE::ProceduralVegetationEditor::ExportTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	struct FNaniteCase
	{
		const TCHAR* Name;
		bool bEnableNanite;
		bool bCreateNaniteFoliage;
		bool bVoxelize;
		bool bNaniteSupported;
		bool bNaniteFoliageSupported;
		bool bNaniteVoxelsSupported;
		int32 NumLODs;
		bool bHasFoliage;

		/** A phrase from each expected warning, in order. */
		TArray<const TCHAR*> ExpectedWarnings;
	};
}

// Every combination the export can meet, since one machine can't produce them all for real.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPVEExportNaniteWarningsTest, "PVE.EditorSubsystem.Export.NaniteWarnings", UE::ProceduralVegetationEditor::ExportTests::TestFlags)
bool FPVEExportNaniteWarningsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ProceduralVegetationEditor::ExportTests;

	const FNaniteCase Cases[] =
	{
		{ TEXT("Nanite off"), false, true, true, false, false, false, 3, true, {} },
		{ TEXT("Nanite on and supported, one LOD"), true, true, true, true, true, true, 1, true, {} },
		{ TEXT("No Nanite support"), true, false, false, false, false, false, 1, true, { TEXT("without Nanite") } },
		{ TEXT("No Nanite support, foliage merged"), true, true, false, false, false, false, 1, true, { TEXT("doesn't support Nanite. Its foliage was merged") } },
		{ TEXT("No Nanite support keeps every LOD"), true, false, false, false, false, false, 3, false, { TEXT("without Nanite") } },
		{ TEXT("No Nanite support covers Voxelize"), true, false, true, false, false, false, 1, true, { TEXT("without Nanite") } },
		{ TEXT("No Nanite foliage support"), true, true, false, true, false, false, 1, true, { TEXT("Nanite Foliage isn't enabled") } },
		{ TEXT("Nanite foliage not requested"), true, false, false, true, false, false, 1, true, {} },
		{ TEXT("No foliage to merge"), true, true, false, true, false, false, 1, false, {} },
		{ TEXT("No voxel support"), true, false, true, true, false, false, 1, true, { TEXT("without Voxelize shape preservation") } },
		{ TEXT("Voxels allowed without Nanite foliage"), true, false, true, true, false, true, 1, true, {} },
		{ TEXT("Nanite writes only LOD 0"), true, true, true, true, true, true, 3, true, { TEXT("only LOD 0 of the 3 LODs") } },
		{ TEXT("Merged foliage, no voxels and LOD 0 only"), true, true, true, true, false, false, 2, true,
			{ TEXT("Nanite Foliage isn't enabled"), TEXT("without Voxelize shape preservation"), TEXT("only LOD 0 of the 2 LODs") } },
	};

	for (const FNaniteCase& Case : Cases)
	{
		FPVExportParams Params;
		Params.MeshName = TEXT("TestMesh");
		Params.bEnableNanite = Case.bEnableNanite;
		Params.bCreateNaniteFoliage = Case.bCreateNaniteFoliage;
		Params.NaniteShapePreservation = Case.bVoxelize ? ENaniteShapePreservation::Voxelize : ENaniteShapePreservation::None;

		PV::Export::Internal::FNaniteExportSupport Support;
		Support.bNaniteSupported = Case.bNaniteSupported;
		Support.bNaniteFoliageSupported = Case.bNaniteFoliageSupported;
		Support.bNaniteVoxelsSupported = Case.bNaniteVoxelsSupported;

		const TArray<FString> Warnings = PV::Export::Internal::GatherNaniteWarnings(Params, Support, Case.NumLODs, Case.bHasFoliage);

		if (!TestEqual(FString::Printf(TEXT("%s: number of warnings. Got: %s"), Case.Name, *FString::Join(Warnings, TEXT(" | "))), Warnings.Num(), Case.ExpectedWarnings.Num()))
		{
			continue;
		}
		for (int32 Index = 0; Index < Warnings.Num(); ++Index)
		{
			TestTrue(FString::Printf(TEXT("%s: warning %d mentions \"%s\". Got: %s"), Case.Name, Index, Case.ExpectedWarnings[Index], *Warnings[Index]),
				Warnings[Index].Contains(Case.ExpectedWarnings[Index]));
		}
	}
	return true;
}

// Engine content and engine plugins are covered by the Python tests; these cases need the editor's permission list or a project plugin.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPVEExportFolderGuardTest, "PVE.EditorSubsystem.Export.FolderGuard", UE::ProceduralVegetationEditor::ExportTests::TestFlags)
bool FPVEExportFolderGuardTest::RunTest(const FString& Parameters)
{
	using namespace PV::Export::Internal;

	FString Reason;
	TestTrue(TEXT("Project content can be exported to"), CanExportTo(TEXT("/Game/PVE_FolderGuardTest"), Reason));

	// Game feature plugins are project plugins, so project plugins must stay allowed.
	const TArray<TSharedRef<IPlugin>> Plugins = IPluginManager::Get().GetEnabledPluginsWithContent();
	if (const TSharedRef<IPlugin>* ProjectPlugin = Plugins.FindByPredicate([](const TSharedRef<IPlugin>& Plugin) { return Plugin->GetLoadedFrom() == EPluginLoadedFrom::Project; }))
	{
		const FString PluginFolder = (*ProjectPlugin)->GetMountedAssetPath() / TEXT("PVE_FolderGuardTest");
		TestTrue(FString::Printf(TEXT("A project plugin's content can be exported to: %s"), *PluginFolder), CanExportTo(PluginFolder, Reason));
	}
	else
	{
		AddInfo(TEXT("No project plugin with content is enabled, so the project plugin case wasn't tested."));
	}

	const FName PermissionOwner(TEXT("PVEExportFolderGuardTest"));
	const FString ReadOnlyFolder(TEXT("/Game/PVE_FolderGuardTest/ReadOnly"));
	IAssetTools::Get().GetWritableFolderPermissionList()->AddDenyListItem(PermissionOwner, FStringView(ReadOnlyFolder));
	ON_SCOPE_EXIT
	{
		IAssetTools::Get().GetWritableFolderPermissionList()->UnregisterOwner(PermissionOwner);
	};
	TestFalse(TEXT("A read-only folder is refused"), CanExportTo(ReadOnlyFolder, Reason));
	TestTrue(TEXT("A folder next to the read-only one can be exported to"), CanExportTo(TEXT("/Game/PVE_FolderGuardTest/Writable"), Reason));

	// The guard runs before the other checks, so a protected folder is reported as such even with an invalid mesh name.
	FExportTarget Target;
	Target.NodeName = TEXT("ExportA");
	Target.Params.ContentBrowserFolder.Path = ReadOnlyFolder;
	FString Error;
	TestFalse(TEXT("CheckExportTargets refuses a read-only folder"), CheckExportTargets({ Target }, /*bOverwriteExisting=*/false, Error));
	TestTrue(FString::Printf(TEXT("The error is the folder guard's. Got: %s"), *Error), Error.Contains(TEXT("this editor doesn't allow writing there")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
