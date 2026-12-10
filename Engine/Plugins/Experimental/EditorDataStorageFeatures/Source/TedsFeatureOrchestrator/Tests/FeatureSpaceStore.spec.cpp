// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Styling/AppStyle.h"
#include "TedsFeatureOrchestratorSpaceModel.h"
#include "TedsFeatureOrchestratorSpaceStore.h"

namespace UE::Editor::DataStorage::FeatureOrchestrator::Tests
{
	BEGIN_DEFINE_SPEC(FFeatureSpaceStoreSpec,
		"Editor.DataStorage.FeatureOrchestrator.SpaceStore",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		const FName TabA = TEXT("SpaceStoreSpec.TabA");
		const FName TabB = TEXT("SpaceStoreSpec.TabB");
		const FName SpaceId = TEXT("SpaceStoreSpec.Space");

		/** Unique per test, so user data is never touched. ProjectShared is skipped because it goes through source control. */
		FName Key;
		TSharedPtr<IFeatureSpaceStore> Store;

		static FFeatureSpaceDefinition MakeSpace(FName Id, EFeatureSpaceLocation Location, std::initializer_list<FName> OpenTabs)
		{
			const TSharedRef<FTabManager::FStack> Stack = FTabManager::NewStack();
			for (const FName Tab : OpenTabs)
			{
				Stack->AddTab(Tab, ETabState::OpenedTab);
			}

			FFeatureSpaceDefinition Space;
			Space.SpaceId = Id;
			Space.DisplayName = FText::FromString(TEXT("Spec Space"));
			Space.Layout = FTabManager::NewLayout("FeatureSpaceStoreSpec")->AddArea(FTabManager::NewPrimaryArea()->Split(Stack));
			Space.Location = Location;
			return Space;
		}

		const FFeatureSpaceDefinition* FindRead(const TArray<FFeatureSpaceDefinition>& Read, const FFeatureSpaceRef& Ref) const
		{
			return Read.FindByPredicate([&Ref](const FFeatureSpaceDefinition& Space) { return Space.GetRef() == Ref; });
		}

	END_DEFINE_SPEC(FFeatureSpaceStoreSpec)

	void FFeatureSpaceStoreSpec::Define()
	{
		BeforeEach([this]
		{
			Key = FName(*FString::Printf(TEXT("SpaceStoreSpec_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
			Store = GetFileSpaceStore(Key);
		});

		AfterEach([this]
		{
			for (const EFeatureSpaceLocation Location : { EFeatureSpaceLocation::User, EFeatureSpaceLocation::ProjectLocal })
			{
				IFileManager::Get().DeleteDirectory(*GetSpaceStoreDirectory(Key, Location), false, true);
			}
			Store.Reset();
		});

		It("Is one store per key", [this]
		{
			TestTrue(TEXT("The same key gives the same store"), GetFileSpaceStore(Key) == Store);
			TestNull(TEXT("None gives no store"), GetFileSpaceStore(NAME_None).Get());
		});

		It("Keeps spaces in the editor's settings directories", [this]
		{
			const FString UserRoot = FPaths::ConvertRelativePathToFull(FPaths::GetProductUserSettingsDir() / TEXT("Editor"));
			const FString LocalRoot = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Editor"));
			const FString SharedRoot = FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir() / TEXT("Editor"));

			TestTrue(TEXT("User is under the user's Editor settings"), GetSpaceStoreDirectory(Key, EFeatureSpaceLocation::User).StartsWith(UserRoot));
			TestTrue(TEXT("ProjectLocal is under the project's Saved directory"), GetSpaceStoreDirectory(Key, EFeatureSpaceLocation::ProjectLocal).StartsWith(LocalRoot));
			TestTrue(TEXT("ProjectShared is under the project's Config directory"), GetSpaceStoreDirectory(Key, EFeatureSpaceLocation::ProjectShared).StartsWith(SharedRoot));
			TestTrue(TEXT("BuiltIn is never kept"), GetSpaceStoreDirectory(Key, EFeatureSpaceLocation::BuiltIn).IsEmpty());
		});

		It("Reads back what it wrote, location by location", [this]
		{
			FFeatureSpaceDefinition User = MakeSpace(SpaceId, EFeatureSpaceLocation::User, { TabA, TabB });
			User.BasedOn = TEXT("SpaceStoreSpec.Base");
			User.OptionalTabs = { TabB };
			User.Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "MainFrame.LoadLayout");
			const FFeatureSpaceDefinition Local = MakeSpace(SpaceId, EFeatureSpaceLocation::ProjectLocal, { TabA });

			TestTrue(TEXT("User is written"), Store->WriteSpace(User).IsEmpty());
			TestTrue(TEXT("ProjectLocal is written"), Store->WriteSpace(Local).IsEmpty());

			const TArray<FFeatureSpaceDefinition> Read = Store->ReadSpaces();
			TestEqual(TEXT("Both are read back"), Read.Num(), 2);

			const FFeatureSpaceDefinition* ReadUser = FindRead(Read, User.GetRef());
			if (TestNotNull(TEXT("User is read back"), ReadUser))
			{
				TestEqual(TEXT("Its name"), ReadUser->DisplayName.ToString(), User.DisplayName.ToString());
				TestEqual(TEXT("What it is based on"), ReadUser->BasedOn, User.BasedOn);
				TestTrue(TEXT("Its optional tabs"), ReadUser->OptionalTabs.Num() == 1 && ReadUser->OptionalTabs.Contains(TabB));
				TestTrue(TEXT("Its icon"), ReadUser->Icon == User.Icon);
				TestEqual(TEXT("Its layout"), ReadUser->Layout->ToString(), User.Layout->ToString());
			}
			TestNotNull(TEXT("ProjectLocal is read back"), FindRead(Read, Local.GetRef()));
		});

		It("Removes a space at one location only", [this]
		{
			const FFeatureSpaceDefinition User = MakeSpace(SpaceId, EFeatureSpaceLocation::User, { TabA });
			const FFeatureSpaceDefinition Local = MakeSpace(SpaceId, EFeatureSpaceLocation::ProjectLocal, { TabA });
			Store->WriteSpace(User);
			Store->WriteSpace(Local);

			TestTrue(TEXT("It is removed"), Store->RemoveSpace(SpaceId, EFeatureSpaceLocation::User).IsEmpty());
			TestFalse(TEXT("Its file is gone"), IFileManager::Get().FileExists(*GetSpaceStoreFilename(Key, SpaceId, EFeatureSpaceLocation::User)));

			const TArray<FFeatureSpaceDefinition> Read = Store->ReadSpaces();
			TestNull(TEXT("User is gone"), FindRead(Read, User.GetRef()));
			TestNotNull(TEXT("ProjectLocal stays"), FindRead(Read, Local.GetRef()));
			TestTrue(TEXT("Removing what isn't there is no problem"), Store->RemoveSpace(SpaceId, EFeatureSpaceLocation::User).IsEmpty());
		});

		It("Refuses built-ins", [this]
		{
			TestFalse(TEXT("A built-in isn't written"), Store->WriteSpace(MakeSpace(SpaceId, EFeatureSpaceLocation::BuiltIn, { TabA })).IsEmpty());
			TestFalse(TEXT("A built-in isn't removed"), Store->RemoveSpace(SpaceId, EFeatureSpaceLocation::BuiltIn).IsEmpty());
		});

		It("Reports every change", [this]
		{
			int32 Reports = 0;
			const FDelegateHandle Handle = Store->OnSpacesChanged()->AddLambda([&Reports]() { ++Reports; });

			Store->WriteSpace(MakeSpace(SpaceId, EFeatureSpaceLocation::User, { TabA }));
			TestEqual(TEXT("Writing reports"), Reports, 1);
			Store->RemoveSpace(SpaceId, EFeatureSpaceLocation::User);
			TestEqual(TEXT("Removing reports"), Reports, 2);

			Store->OnSpacesChanged()->Remove(Handle);
		});

		It("Reads a space whose icon was saved without its style", [this]
		{
			// An icon saved without its style is found in any style.
			const FString Record = TEXT(R"json({
				"id": "SpaceStoreSpec.Record",
				"name": "Record",
				"basedOn": "SpaceStoreSpec.Base",
				"content": {
					"layout": { "Type": "Layout", "Name": "Record", "PrimaryAreaIndex": 0, "Areas": [ { "Type": "Area", "Orientation": "Orient_Horizontal", "WindowPlacement": "Placement_NoWindow", "SizeCoefficient": 1, "Nodes": [ { "Type": "Stack", "SizeCoefficient": 1, "HideTabWell": false, "Tabs": [ { "TabId": "SpaceStoreSpec.TabA", "TabState": "OpenedTab" } ] } ] } ] },
					"optional": [],
					"contextual": [ "SpaceStoreSpec.TabB" ],
					"icon": "MainFrame.LoadLayout"
				}
			})json");
			const FFeatureSpaceRef RecordRef{ .SpaceId = TEXT("SpaceStoreSpec.Record"), .Location = EFeatureSpaceLocation::ProjectLocal };
			FFileHelper::SaveStringToFile(Record, *GetSpaceStoreFilename(Key, RecordRef.SpaceId, RecordRef.Location));

			const TArray<FFeatureSpaceDefinition> Read = Store->ReadSpaces();
			const FFeatureSpaceDefinition* ReadRecord = FindRead(Read, RecordRef);
			if (TestNotNull(TEXT("The space is read"), ReadRecord))
			{
				TestTrue(TEXT("Its contextual tabs"), ReadRecord->ContextualTabs.Contains(TabB));
				TestTrue(TEXT("Its icon is found by its brush"), ReadRecord->Icon.IsSet() && ReadRecord->Icon.GetStyleName() == FName("MainFrame.LoadLayout"));
			}
		});

		It("Is offered to a space model, which follows what is written through it", [this]
		{
			FFeatureSpaceModel Model;
			Model.SetStore(Store);
			const FFeatureSpaceDefinition User = MakeSpace(SpaceId, EFeatureSpaceLocation::User, { TabA });

			Store->WriteSpace(User);
			TestTrue(TEXT("The written space is registered"), Model.GetSpaces()->Get().ContainsByPredicate([&User](const TSharedRef<const FFeatureSpaceDefinition>& Space) { return Space->GetRef() == User.GetRef(); }));

			Store->RemoveSpace(SpaceId, EFeatureSpaceLocation::User);
			TestTrue(TEXT("The removed space is withdrawn"), Model.GetSpaces()->Get().IsEmpty());
		});
	}
}

#endif
