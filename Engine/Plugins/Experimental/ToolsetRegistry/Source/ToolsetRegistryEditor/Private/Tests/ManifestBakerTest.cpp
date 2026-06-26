// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "ManifestBakerTest.h"

#include "CoreMinimal.h"
#include "EditorAssetLibrary.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#include "Tests/ToolsetRegistryTestFlags.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/PluginManifestBaker.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	const FName TestPluginName(TEXT("ToolsetRegistry"));
	const FName TestToolsetKey(TEXT("ToolsetRegistryEditor.ManifestBakerTestToolset"));
	const FString SavedManifestPackagePath(TEXT("/ToolsetRegistry/Generated/ToolsetManifest"));

	// Removes the on-disk manifest asset and any orphaned package file. Idempotent so it can
	// run both before and after each save-spec test, defending against artifacts left behind
	// by an earlier crashed run.
	void CleanupSavedManifestArtifact()
	{
		// If a manifest package is still loaded and dirty (DeleteAsset doesn't always unload
		// it, and removing the file underneath leaves the in-memory copy "modified"), the
		// next "save dirty packages" sweep will prompt. Clear the flag before deletion.
		if (UPackage* Loaded = FindPackage(nullptr, *SavedManifestPackagePath))
		{
			Loaded->SetDirtyFlag(false);
		}
		if (UEditorAssetLibrary::DoesAssetExist(SavedManifestPackagePath))
		{
			UEditorAssetLibrary::DeleteAsset(SavedManifestPackagePath);
		}
		const FString FilePath = FPackageName::LongPackageNameToFilename(
			SavedManifestPackagePath, FPackageName::GetAssetPackageExtension());
		if (FPaths::FileExists(FilePath))
		{
			IFileManager::Get().Delete(
				*FilePath, /*RequireExists=*/false, /*EvenReadOnly=*/true);
		}
		// Re-check after the file delete in case DeleteAsset reloaded or re-dirtied
		// the package as part of its bookkeeping.
		if (UPackage* Loaded = FindPackage(nullptr, *SavedManifestPackagePath))
		{
			Loaded->SetDirtyFlag(false);
		}
	}

	struct FScopedRegistration
	{
		TSubclassOf<UToolsetDefinition> Class;
		explicit FScopedRegistration(TSubclassOf<UToolsetDefinition> InClass)
			: Class(InClass)
		{
			UToolsetRegistry::RegisterToolsetClass(Class);
		}
		~FScopedRegistration()
		{
			UToolsetRegistry::UnregisterToolsetClass(Class);
		}
	};

	FToolsetManifestEntry* FindToolsetEntryOrError(
		FAutomationTestBase& Test, UToolsetRegistryManifest* Manifest)
	{
		if (!Manifest)
		{
			Test.AddError(TEXT("Manifest missing"));
			return nullptr;
		}
		FToolsetManifestEntry* Entry = Manifest->Toolsets.Find(TestToolsetKey);
		if (!Entry)
		{
			Test.AddError(FString::Printf(
				TEXT("Toolset entry %s missing"), *TestToolsetKey.ToString()));
		}
		return Entry;
	}

	FToolsetToolManifestEntry* FindToolOrError(
		FAutomationTestBase& Test, UToolsetRegistryManifest* Manifest, FName ToolName)
	{
		FToolsetManifestEntry* Entry = FindToolsetEntryOrError(Test, Manifest);
		if (!Entry)
		{
			return nullptr;
		}
		FToolsetToolManifestEntry* Tool = Entry->Tools.Find(ToolName);
		if (!Tool)
		{
			Test.AddError(FString::Printf(
				TEXT("Tool entry %s missing"), *ToolName.ToString()));
		}
		return Tool;
	}
}

BEGIN_DEFINE_SPEC(FManifestBakerSpec, "AIAssistant.ToolsetRegistry.ManifestBaker",
	ToolsetRegistryTest::Flags)
	TUniquePtr<FScopedRegistration> Registration;
	TStrongObjectPtr<UToolsetRegistryManifest> Manifest;
END_DEFINE_SPEC(FManifestBakerSpec)

void FManifestBakerSpec::Define()
{
	using namespace UE::ToolsetRegistry;

	Describe(TEXT("BakeManifestForPlugin"), [this]()
	{
		It(TEXT("returns null for an unknown plugin"), [this]()
		{
			TestNull(TEXT("Unknown plugin manifest"),
				BakeManifestForPlugin(
					TEXT("DefinitelyNotAPluginName"), GetTransientPackage()));
		});

		Describe(TEXT("with the test toolset registered"), [this]()
		{
			BeforeEach([this]()
			{
				Registration = MakeUnique<FScopedRegistration>(
					UManifestBakerTestToolset::StaticClass());
				Manifest = TStrongObjectPtr(BakeManifestForPlugin(
					TestPluginName, GetTransientPackage()));
			});

			AfterEach([this]()
			{
				Manifest.Reset();
				Registration.Reset();
			});

			It(TEXT("produces a non-null manifest"), [this]()
			{
				TestNotNull(TEXT("Manifest"), Manifest.Get());
			});

			It(TEXT("sets PluginName"), [this]()
			{
				if (!Manifest.IsValid()) { AddError(TEXT("Manifest missing")); return; }
				TestEqual(TEXT("PluginName"), Manifest->PluginName, TestPluginName);
			});

			Describe(TEXT("the test toolset entry"), [this]()
			{
				It(TEXT("is present in the manifest"), [this]()
				{
					FindToolsetEntryOrError(*this, Manifest.Get());
				});

				It(TEXT("has a non-empty JSON schema"), [this]()
				{
					if (FToolsetManifestEntry* Entry =
						FindToolsetEntryOrError(*this, Manifest.Get()))
					{
						TestFalse(TEXT("JsonSchema empty"), Entry->JsonSchema.IsEmpty());
					}
				});

				It(TEXT("has a non-empty description"), [this]()
				{
					if (FToolsetManifestEntry* Entry =
						FindToolsetEntryOrError(*this, Manifest.Get()))
					{
						TestFalse(TEXT("Description empty"), Entry->Description.IsEmpty());
					}
				});

				It(TEXT("excludes functions marked AIIgnore"), [this]()
				{
					if (FToolsetManifestEntry* Entry =
						FindToolsetEntryOrError(*this, Manifest.Get()))
					{
						TestNull(TEXT("AIIgnore function entry"),
							Entry->Tools.Find(FName("NotATool")));
					}
				});
			});

			Describe(TEXT("DocumentedTool"), [this]()
			{
				It(TEXT("has no WorldContext override"), [this]()
				{
					if (FToolsetToolManifestEntry* Tool = FindToolOrError(
						*this, Manifest.Get(), FName("DocumentedTool")))
					{
						TestEqual(TEXT("WorldContextParamName"),
							Tool->WorldContextParamName, NAME_None);
					}
				});
			});

			Describe(TEXT("ToolWithDefault"), [this]()
			{
				It(TEXT("does not mark a non-null-default param as nullable"), [this]()
				{
					if (FToolsetToolManifestEntry* Tool = FindToolOrError(
						*this, Manifest.Get(), FName("ToolWithDefault")))
					{
						TestFalse(TEXT("Value in NullableParams"),
							Tool->NullableParams.Contains(FName("Value")));
					}
				});
			});

			Describe(TEXT("ToolWithNullableRef"), [this]()
			{
				It(TEXT("marks null-default params as nullable"), [this]()
				{
					if (FToolsetToolManifestEntry* Tool = FindToolOrError(
						*this, Manifest.Get(), FName("ToolWithNullableRef")))
					{
						TestTrue(TEXT("MaybeNull in NullableParams"),
							Tool->NullableParams.Contains(FName("MaybeNull")));
					}
				});
			});

			Describe(TEXT("ToolWithWorldContext"), [this]()
			{
				It(TEXT("captures the WorldContext name override"), [this]()
				{
					if (FToolsetToolManifestEntry* Tool = FindToolOrError(
						*this, Manifest.Get(), FName("ToolWithWorldContext")))
					{
						TestEqual(TEXT("WorldContextParamName"),
							Tool->WorldContextParamName, FName("WorldRef"));
					}
				});
			});

			Describe(TEXT("AICallable-only tools"), [this]()
			{
				It(TEXT("is not marked runtime-callable"), [this]()
				{
					if (FToolsetToolManifestEntry* Tool = FindToolOrError(
						*this, Manifest.Get(), FName("DocumentedTool")))
					{
						TestFalse(TEXT("bRuntimeCallable"), Tool->bRuntimeCallable);
					}
				});
			});

			Describe(TEXT("AIRuntimeCallable tools"), [this]()
			{
				It(TEXT("appears in the toolset entry"), [this]()
				{
					FindToolOrError(*this, Manifest.Get(), FName("RuntimeTool"));
				});

				It(TEXT("is marked runtime-callable"), [this]()
				{
					if (FToolsetToolManifestEntry* Tool = FindToolOrError(
						*this, Manifest.Get(), FName("RuntimeTool")))
					{
						TestTrue(TEXT("bRuntimeCallable"), Tool->bRuntimeCallable);
					}
				});
			});

		});
	});

	Describe(TEXT("FilterManifestToRuntimeCallable"), [this]()
	{
		BeforeEach([this]()
		{
			Registration = MakeUnique<FScopedRegistration>(
				UManifestBakerTestToolset::StaticClass());
			Manifest = TStrongObjectPtr(BakeManifestForPlugin(
				TestPluginName, GetTransientPackage()));
		});

		AfterEach([this]()
		{
			Manifest.Reset();
			Registration.Reset();
		});

		It(TEXT("drops AICallable-only tools from Entry.Tools"), [this]()
		{
			if (!Manifest.IsValid()) { AddError(TEXT("Manifest missing")); return; }
			FilterManifestToRuntimeCallable(Manifest.Get());
			FToolsetManifestEntry* Entry =
				FindToolsetEntryOrError(*this, Manifest.Get());
			if (!Entry) { return; }
			TestTrue(TEXT("RuntimeTool kept"),
				Entry->Tools.Contains(FName("RuntimeTool")));
			TestFalse(TEXT("DocumentedTool dropped"),
				Entry->Tools.Contains(FName("DocumentedTool")));
			TestFalse(TEXT("ToolWithDefault dropped"),
				Entry->Tools.Contains(FName("ToolWithDefault")));
		});

		It(TEXT("rebuilds the catalog tools array to match"), [this]()
		{
			if (!Manifest.IsValid()) { AddError(TEXT("Manifest missing")); return; }
			FilterManifestToRuntimeCallable(Manifest.Get());
			FToolsetManifestEntry* Entry =
				FindToolsetEntryOrError(*this, Manifest.Get());
			if (!Entry) { return; }
			const TSharedPtr<FJsonObject> Schema =
				UE::ToolsetRegistry::Internal::JsonStringToJsonObject(Entry->JsonSchema);
			const TArray<TSharedPtr<FJsonValue>>* CatalogTools = nullptr;
			if (!Schema.IsValid() ||
				!Schema->TryGetArrayField(TEXT("tools"), CatalogTools))
			{
				AddError(TEXT("Catalog tools array missing"));
				return;
			}
			TestEqual(TEXT("Catalog tools count matches Tools.Num()"),
				CatalogTools->Num(), Entry->Tools.Num());
		});

		It(TEXT("drops toolset entries with no surviving tools"), [this]()
		{
			if (!Manifest.IsValid()) { AddError(TEXT("Manifest missing")); return; }
			// Synthesise an entry with only an AICallable-only tool to prove the entry-level
			// drop path runs. Re-using the fixture's DocumentedTool entry is enough.
			FToolsetManifestEntry* Source = Manifest->Toolsets.Find(TestToolsetKey);
			if (!Source) { AddError(TEXT("Fixture entry missing")); return; }
			FToolsetManifestEntry AICallableOnly = *Source;
			AICallableOnly.Tools.Reset();
			if (FToolsetToolManifestEntry* DocTool = Source->Tools.Find(FName("DocumentedTool")))
			{
				AICallableOnly.Tools.Add(FName("DocumentedTool"), *DocTool);
			}
			const FName SyntheticKey(TEXT("Synthetic.AICallableOnlyToolset"));
			Manifest->Toolsets.Add(SyntheticKey, MoveTemp(AICallableOnly));

			FilterManifestToRuntimeCallable(Manifest.Get());
			TestFalse(TEXT("Synthetic entry dropped"),
				Manifest->Toolsets.Contains(SyntheticKey));
		});
	});

	Describe(TEXT("SaveManifestForPlugin"), [this]()
	{
		BeforeEach([this]()
		{
			CleanupSavedManifestArtifact();
		});

		AfterEach([this]()
		{
			CleanupSavedManifestArtifact();
		});

		It(TEXT("returns null for an unknown plugin"), [this]()
		{
			AddExpectedError(TEXT("Plugin DefinitelyNotAPluginName not found"),
				EAutomationExpectedErrorFlags::Contains, 1);
			TestNull(TEXT("Unknown plugin manifest"),
				SaveManifestForPlugin(TEXT("DefinitelyNotAPluginName")));
		});

		Describe(TEXT("with the test toolset registered"), [this]()
		{
			BeforeEach([this]()
			{
				Registration = MakeUnique<FScopedRegistration>(
					UManifestBakerTestToolset::StaticClass());
			});

			AfterEach([this]()
			{
				Registration.Reset();
			});

			It(TEXT("writes the manifest asset to disk with the test toolset entry"), [this]()
			{
				UToolsetRegistryManifest* Saved = SaveManifestForPlugin(TestPluginName);
				if (!TestNotNull(TEXT("Saved manifest"), Saved))
				{
					return;
				}

				const FString FilePath = FPackageName::LongPackageNameToFilename(
					SavedManifestPackagePath, FPackageName::GetAssetPackageExtension());
				TestTrue(TEXT("File exists on disk"), FPaths::FileExists(FilePath));
				TestEqual(TEXT("PluginName"), Saved->PluginName, TestPluginName);
				TestTrue(TEXT("Test toolset entry present"),
					Saved->Toolsets.Contains(TestToolsetKey));
			});

			It(TEXT("can be invoked twice without colliding on the existing asset"), [this]()
			{
				UToolsetRegistryManifest* First =
					SaveManifestForPlugin(TestPluginName);
				if (!TestNotNull(TEXT("First save"), First))
				{
					return;
				}
				UToolsetRegistryManifest* Second =
					SaveManifestForPlugin(TestPluginName);
				TestNotNull(TEXT("Second save"), Second);
			});
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS

#endif // WITH_EDITOR
