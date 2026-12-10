// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/IAssetRegistry.h"
#include "AssetScriptingUtils.h"
#include "ConversationCompiler.h"
#include "ConversationDatabase.h"
#include "ConversationGraph.h"
#include "ConversationGraphNode.h"
#include "ConversationGraphUtils.h"
#include "ConversationLinkNode.h"
#include "ConversationRegistry.h"
#include "ConversationScriptingTestFixture.h"
#include "ConversationScriptingTestTypes.h"
#include "Editor.h"
#include "Engine/AssetManager.h"
#include "IAssetTools.h"
#include "Misc/NamePermissionList.h"
#include "PackageTools.h"
#include "Scripting/ConversationEditingSubsystem.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

BEGIN_DEFINE_SPEC(FConversationEditingSubsystemQueriesSpec, "System.AI.Scripting.Conversation.Queries"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	using FSubsystem = UConversationEditingSubsystem;
	using FProvider = FConversationEntryTagProvider;
	using EResolution = EConversationEntryTagResolution;

	TUniquePtr<UE::ConversationScriptingTest::FAssetSandbox> Sandbox;
	/** Whether this spec registered the ConversationDatabase primary asset type, as opposed to finding the project's. */
	bool bOwnsPrimaryAssetType = false;
	/** The type info the sandbox scan was registered with, handed back on removal; set while the scan path is registered. */
	TOptional<FPrimaryAssetTypeInfo> RegisteredTypeInfo;

	/** Databases A (T1 -> link to T2), B (T2 -> task), C (T3, unlinked), saved so the asset registry carries their tags. */
	UConversationDatabase* A = nullptr;
	UConversationDatabase* B = nullptr;
	UConversationDatabase* C = nullptr;
	FGuid TaskOfB;
	FGuid EntryOfB;

	static FPrimaryAssetType DatabaseType()
	{
		return FPrimaryAssetType(UConversationDatabase::StaticClass()->GetFName());
	}

	static FGameplayTag Tag(int32 Index)
	{
		return UE::ConversationScriptingTest::ProjectTag(Index);
	}

	/** The virtual object path the queries report (Package.Asset, as the asset registry names it). */
	static FString VirtualPathOf(const UObject& Asset)
	{
		return AssetScriptingUtils::ConvertToVirtualPath(Asset.GetPathName());
	}

	/** The asset manager scans the sandbox for ConversationDatabase primary assets, as a project's PrimaryAssetTypesToScan entry would. */
	void RegisterPrimaryAssetType()
	{
		UAssetManager& AssetManager = UAssetManager::Get();
		FPrimaryAssetTypeInfo Existing;
		bOwnsPrimaryAssetType = !AssetManager.GetPrimaryAssetTypeInfo(DatabaseType(), Existing);
		RegisteredTypeInfo = bOwnsPrimaryAssetType
			? FPrimaryAssetTypeInfo(DatabaseType().GetName(), UConversationDatabase::StaticClass()
				, /*bHasBlueprintClasses*/ false, /*bIsEditorOnly*/ false)
			: Existing;
		AssetManager.ScanPathsForPrimaryAssets(DatabaseType(), { Sandbox->Folder() }, &RegisteredTypeInfo.GetValue());
	}

	/** Undoes RegisterPrimaryAssetType with the values it registered; nothing when it did not run. */
	void UnregisterPrimaryAssetType()
	{
		if (!RegisteredTypeInfo.IsSet())
		{
			return;
		}
		UAssetManager& AssetManager = UAssetManager::Get();
		if (bOwnsPrimaryAssetType)
		{
			AssetManager.RemovePrimaryAssetType(DatabaseType());
		}
		else
		{
			const FPrimaryAssetTypeInfo& Info = RegisteredTypeInfo.GetValue();
			AssetManager.RemovePrimaryAssetsForTypeInMountPoint(DatabaseType(), Sandbox->Folder());
			AssetManager.RemoveScanPathsForPrimaryAssets(DatabaseType(), { Sandbox->Folder() }, Info.AssetBaseClassLoaded
				, Info.bHasBlueprintClasses, Info.bIsEditorOnly);
		}
		RegisteredTypeInfo.Reset();
	}

	/** Writes a link node's protected RemoteEntryTag as the details panel does. */
	void SetRemoteEntryTag(UConversationLinkNode& LinkNode, const FGameplayTag& RemoteTag)
	{
		FStructProperty* TagProperty =
			CastField<FStructProperty>(UConversationLinkNode::StaticClass()->FindPropertyByName(TEXT("RemoteEntryTag")));
		if (!TestNotNull(TEXT("UConversationLinkNode::RemoteEntryTag, a struct property"), TagProperty))
		{
			return;
		}
		*TagProperty->ContainerPtrToValuePtr<FGameplayTag>(&LinkNode) = RemoteTag;
	}

	/** A database with one graph: an entry point for EntryTag linked to a node of LinkedClass; a link node names RemoteTag. */
	UConversationDatabase* MakeDatabase(const FGameplayTag& EntryTag, UClass* LinkedClass, const FGameplayTag& RemoteTag
		, FGuid* OutLinkedGuid = nullptr, FGuid* OutEntryGuid = nullptr)
	{
		using namespace UE::ConversationScriptingTest;
		UConversationDatabase* Database = Sandbox->CreateDatabase();
		if (!Database)
		{
			return nullptr;
		}
		UConversationGraph* Graph = AddGraph(*Database);
		UConversationGraphNode* Entry = AddEntryPoint(*Graph, EntryTag);
		if (OutEntryGuid)
		{
			*OutEntryGuid = Entry->NodeGuid;
		}
		if (LinkedClass)
		{
			UConversationGraphNode* Linked = AddTask(*Graph, LinkedClass, 300, 0);
			Link(*Entry, *Linked);
			if (UConversationLinkNode* LinkNode = Linked->GetRuntimeNode<UConversationLinkNode>())
			{
				SetRemoteEntryTag(*LinkNode, RemoteTag);
			}
			if (OutLinkedGuid)
			{
				*OutLinkedGuid = Linked->NodeGuid;
			}
		}
		Compile(*Database);
		return Database;
	}

	/** Builds and saves the three fixture databases; false when the project lacks the tags or the save fails. */
	bool MakeFixture()
	{
		if (!TestTrue(TEXT("The project registers at least four gameplay tags"), Tag(3).IsValid()))
		{
			return false;
		}
		A = MakeDatabase(Tag(0), UConversationLinkNode::StaticClass(), Tag(1));
		B = MakeDatabase(Tag(1), UConversationScriptingTestTask::StaticClass(), FGameplayTag(), &TaskOfB, &EntryOfB);
		C = MakeDatabase(Tag(2), nullptr, FGameplayTag());
		if (!TestNotNull(TEXT("A"), A) || !TestNotNull(TEXT("B"), B) || !TestNotNull(TEXT("C"), C))
		{
			return false;
		}
		if (!TestTrue(TEXT("Fixture saved"), Sandbox->SaveDirtyPackages()))
		{
			return false;
		}
		RegisterPrimaryAssetType();
		FPrimaryAssetTypeInfo Registered;
		return TestTrue(TEXT("ConversationDatabase primary asset type registered")
			, UAssetManager::Get().GetPrimaryAssetTypeInfo(DatabaseType(), Registered));
	}

	void ForceCompilerVersion(UConversationDatabase& Target, int32 Version)
	{
		UE::ConversationScriptingTest::ForceCompilerVersion(*this, Target, Version);
	}

	static const FProvider* FindProvider(const TArray<FProvider>& Providers, const UObject& Database)
	{
		const FString Path = VirtualPathOf(Database);
		return Providers.FindByPredicate([&Path](const FProvider& Provider) { return Provider.DatabasePath == Path; });
	}

	static FProvider Row(bool bActive, bool bLoaded, bool bWithDestinations, bool bOutOfDate)
	{
		FProvider Provider;
		Provider.bActive = bActive;
		Provider.bLoaded = bLoaded;
		Provider.bCompiledDataOutOfDate = bOutOfDate;
		if (bWithDestinations)
		{
			Provider.DestinationGuids.Add(FGuid::NewGuid());
		}
		return Provider;
	}

	void ExpectRaise(const TCHAR* What, const TCHAR* Expected, TFunction<void()>&& Call)
	{
		UE::ConversationScriptingTest::ExpectRaise(*this, What, Expected, MoveTemp(Call));
	}
END_DEFINE_SPEC(FConversationEditingSubsystemQueriesSpec)

void FConversationEditingSubsystemQueriesSpec::Define()
{
	using namespace UE::ConversationScriptingTest;

	BeforeEach([this]()
	{
		Sandbox = MakeUnique<FAssetSandbox>();
		A = B = C = nullptr;
		TaskOfB.Invalidate();
		EntryOfB.Invalidate();
		bOwnsPrimaryAssetType = false;
		RegisteredTypeInfo.Reset();
		IAssetRegistry::GetChecked().WaitForCompletion();
	});

	AfterEach([this]()
	{
		UnregisterPrimaryAssetType();
		A = B = C = nullptr;
		Sandbox.Reset();
	});

	Describe("ResolveEntryTag", [this]()
	{
		It("lists the providers of a tag with their state and says why the tag does not resolve", [this]()
		{
			if (!MakeFixture())
			{
				return;
			}
			const FConversationEntryTagResolutionResult Result = FSubsystem::ResolveEntryTag(Tag(1));
			TestEqual(TEXT("One provider"), Result.Providers.Num(), 1);
			const FProvider* Provider = FindProvider(Result.Providers, *B);
			if (!TestNotNull(TEXT("B provides T2"), Provider))
			{
				return;
			}
			TestTrue(TEXT("Virtual path"), Provider->DatabasePath.StartsWith(TEXT("/All/")));
			TestFalse(TEXT("Not active: the sandbox is no game feature plugin"), Provider->bActive);
			TestTrue(TEXT("In memory"), Provider->bLoaded);
			TestFalse(TEXT("Current"), Provider->bCompiledDataOutOfDate);
			TestEqual(TEXT("Entry node from the registry tag is B's entry point"), Provider->EntryNodeGuids, TArray<FGuid>({ EntryOfB }));
			TestEqual(TEXT("Destination is B's task"), Provider->DestinationGuids, TArray<FGuid>({ TaskOfB }));
			TestTrue(TEXT("No active provider"), Result.Resolution == EResolution::NoActiveProvider);
			TestTrue(TEXT("Description names the count"), Result.Description.Contains(TEXT("1 database")));
			TestTrue(TEXT("Tag echoed"), Result.EntryTag == Tag(1));


			const FConversationEntryTagResolutionResult None = FSubsystem::ResolveEntryTag(Tag(3));
			TestEqual(TEXT("Unprovided tag has no provider"), None.Providers.Num(), 0);
			TestTrue(TEXT("Unprovided tag resolves to NoProvider"), None.Resolution == EResolution::NoProvider);

			ForceCompilerVersion(*B, FConversationCompiler::GetCompilerVersion() - 1);
			const FConversationEntryTagResolutionResult StaleResult = FSubsystem::ResolveEntryTag(Tag(1));
			const FProvider* Stale = FindProvider(StaleResult.Providers, *B);
			if (TestNotNull(TEXT("B still provides T2"), Stale))
			{
				TestTrue(TEXT("Forced-low version reads as out of date"), Stale->bCompiledDataOutOfDate);
			}

			ExpectRaise(TEXT("Invalid tag"), TEXT("invalid"), []()
			{
				FSubsystem::ResolveEntryTag(FGameplayTag());
			});
		});

		It("reports an unloaded provider as not loaded and does not load an inactive one on request", [this]()
		{
			if (!MakeFixture())
			{
				return;
			}
			const FString PathOfC = VirtualPathOf(*C);
			FText Error;
			if (!TestTrue(TEXT("C unloaded"), UPackageTools::UnloadPackages({ C->GetOutermost() }, Error)))
			{
				AddInfo(Error.ToString());
				return;
			}
			C = nullptr;
			const TArray<FProvider> Unloaded = FSubsystem::ResolveEntryTag(Tag(2)).Providers;
			if (!TestEqual(TEXT("One provider of T3"), Unloaded.Num(), 1))
			{
				return;
			}
			TestEqual(TEXT("Still the same database"), Unloaded[0].DatabasePath, PathOfC);
			TestFalse(TEXT("Not loaded"), Unloaded[0].bLoaded);
			TestEqual(TEXT("No destinations read"), Unloaded[0].DestinationGuids.Num(), 0);
			TestTrue(TEXT("Entry node still known from the registry tag"), Unloaded[0].EntryNodeGuids.Num() == 1);
			TestTrue(TEXT("Not loaded, so not resolvable, but inactive comes first")
				, FSubsystem::ResolveEntryTag(Tag(2)).Resolution == EResolution::NoActiveProvider);

			// bLoadProviders loads active providers only; the sandbox is not one, so the load branch and its failure raise are not
			// exercisable here: that needs an active game feature plugin
			AddInfo(TEXT("The active-provider load of bLoadProviders is not exercisable in this fixture: no active game feature plugin."));
			const TArray<FProvider> Requested = FSubsystem::ResolveEntryTag(Tag(2), /*bLoadProviders*/ true).Providers;
			if (TestEqual(TEXT("One provider of T3 on request"), Requested.Num(), 1))
			{
				TestFalse(TEXT("Inactive provider left unloaded on request"), Requested[0].bLoaded);
				TestEqual(TEXT("No destinations read on request"), Requested[0].DestinationGuids.Num(), 0);
			}
		});
	});

	Describe("Links", [this]()
	{
		It("lists outbound and inbound links through entry tags, self-links in both", [this]()
		{
			if (!MakeFixture())
			{
				return;
			}
			const TArray<FConversationDatabaseLink> Outbound = FSubsystem::GetLinkedDatabases(A);
			if (TestEqual(TEXT("A has one outbound link"), Outbound.Num(), 1))
			{
				TestEqual(TEXT("A links to B"), Outbound[0].DatabasePath, VirtualPathOf(*B));
				TestTrue(TEXT("A links through T2"), Outbound[0].EntryTag == Tag(1));
				TestFalse(TEXT("B is not active"), Outbound[0].bActive);
			}
			const TArray<FConversationDatabaseLink> Inbound = FSubsystem::GetLinkingDatabases(B);
			if (TestEqual(TEXT("B has one inbound link"), Inbound.Num(), 1))
			{
				TestEqual(TEXT("B is linked from A"), Inbound[0].DatabasePath, VirtualPathOf(*A));
				TestTrue(TEXT("B is linked through T2"), Inbound[0].EntryTag == Tag(1));
			}
			TestEqual(TEXT("C links nowhere"), FSubsystem::GetLinkedDatabases(C).Num(), 0);
			TestEqual(TEXT("Nothing links into A"), FSubsystem::GetLinkingDatabases(A).Num(), 0);

			UConversationDatabase* Self = MakeDatabase(Tag(3), UConversationLinkNode::StaticClass(), Tag(3));
			if (!TestNotNull(TEXT("Self-linking database"), Self) || !TestTrue(TEXT("Saved"), Sandbox->SaveDirtyPackages()))
			{
				return;
			}
			const TArray<FConversationDatabaseLink> SelfOut = FSubsystem::GetLinkedDatabases(Self);
			const TArray<FConversationDatabaseLink> SelfIn = FSubsystem::GetLinkingDatabases(Self);
			if (TestEqual(TEXT("One self-link outbound"), SelfOut.Num(), 1))
			{
				TestEqual(TEXT("Self-link outbound names itself"), SelfOut[0].DatabasePath, VirtualPathOf(*Self));
			}
			if (TestEqual(TEXT("One self-link inbound"), SelfIn.Num(), 1))
			{
				TestEqual(TEXT("Self-link inbound names itself"), SelfIn[0].DatabasePath, VirtualPathOf(*Self));
			}

			// a transient database is not in the registry, so nothing links into it (its entry tag T3 is exited by no saved database),
			// while its own live exit tags still resolve
			UConversationDatabase* Transient = NewObject<UConversationDatabase>(GetTransientPackage());
			UConversationGraph* TransientGraph = AddGraph(*Transient);
			UConversationGraphNode* Entry = AddEntryPoint(*TransientGraph, Tag(2));
			UConversationGraphNode* LinkOut = AddTask(*TransientGraph, UConversationLinkNode::StaticClass(), 300, 0);
			Link(*Entry, *LinkOut);
			SetRemoteEntryTag(*CastChecked<UConversationLinkNode>(LinkOut->NodeInstance), Tag(1));
			Compile(*Transient);
			const TArray<FConversationDatabaseLink> TransientOut = FSubsystem::GetLinkedDatabases(Transient);
			if (TestEqual(TEXT("One transient outbound link"), TransientOut.Num(), 1))
			{
				TestEqual(TEXT("Transient outbound is live"), TransientOut[0].DatabasePath, VirtualPathOf(*B));
			}
			TestEqual(TEXT("Transient inbound is empty"), FSubsystem::GetLinkingDatabases(Transient).Num(), 0);

			ExpectRaise(TEXT("Null outbound"), TEXT("null"), []()
			{
				FSubsystem::GetLinkedDatabases(nullptr);
			});
			ExpectRaise(TEXT("Null inbound"), TEXT("null"), []()
			{
				FSubsystem::GetLinkingDatabases(nullptr);
			});
		});
	});

	Describe("Visibility", [this]()
	{
		It("drops hidden databases from every answer and refuses a hidden argument", [this]()
		{
			if (!MakeFixture())
			{
				return;
			}
			const TArray<FGameplayTag> Before = FSubsystem::GetCompiledEntryTags();
			TestTrue(TEXT("T1 compiled"), Before.Contains(Tag(0)));
			TestTrue(TEXT("T2 compiled"), Before.Contains(Tag(1)));
			TestTrue(TEXT("T3 compiled"), Before.Contains(Tag(2)));
			TestFalse(TEXT("T4 not compiled"), Before.Contains(Tag(3)));

			const UE::ConversationScriptingTest::FScopedFolderDenial DeniedFolder(IAssetTools::Get().GetFolderPermissionList()
				, Sandbox->Folder());
			TestEqual(TEXT("Hidden providers dropped"), FSubsystem::ResolveEntryTag(Tag(1)).Providers.Num(), 0);
			TestFalse(TEXT("Hidden tag gone from the compiled list"), FSubsystem::GetCompiledEntryTags().Contains(Tag(1)));
			ExpectRaise(TEXT("Hidden outbound argument"), TEXT("hidden"), [this]()
			{
				FSubsystem::GetLinkedDatabases(A);
			});
			ExpectRaise(TEXT("Hidden inbound argument"), TEXT("hidden"), [this]()
			{
				FSubsystem::GetLinkingDatabases(B);
			});
		});

		It("raises without a ConversationDatabase primary asset type", [this]()
		{
			if (!MakeFixture())
			{
				return;
			}
			// a project that declares the type loses it for the check and gets it back with the scan paths it had
			UAssetManager& AssetManager = UAssetManager::Get();
			const TOptional<FPrimaryAssetTypeInfo> ProjectType = bOwnsPrimaryAssetType ? TOptional<FPrimaryAssetTypeInfo>() : RegisteredTypeInfo;
			AssetManager.RemovePrimaryAssetType(DatabaseType());
			RegisteredTypeInfo.Reset();
			ExpectRaise(TEXT("No primary asset type"), TEXT("PrimaryAssetTypesToScan"), [this]()
			{
				FSubsystem::ResolveEntryTag(Tag(1));
			});
			ExpectRaise(TEXT("No primary asset type, links"), TEXT("PrimaryAssetTypesToScan"), [this]()
			{
				FSubsystem::GetLinkedDatabases(A);
			});
			ExpectRaise(TEXT("No primary asset type, inbound links"), TEXT("PrimaryAssetTypesToScan"), [this]()
			{
				FSubsystem::GetLinkingDatabases(B);
			});
			ExpectRaise(TEXT("No primary asset type, tags"), TEXT("PrimaryAssetTypesToScan"), []()
			{
				FSubsystem::GetCompiledEntryTags();
			});
			if (ProjectType.IsSet())
			{
				AssetManager.ScanPathsForPrimaryAssets(DatabaseType(), ProjectType->AssetScanPaths, &ProjectType.GetValue());
				FPrimaryAssetTypeInfo Restored;
				TestTrue(TEXT("The project's type is back"), AssetManager.GetPrimaryAssetTypeInfo(DatabaseType(), Restored));
			}
			RegisterPrimaryAssetType();
		});
	});

	Describe("DecisionTable", [this]()
	{
		It("maps every provider set to its resolution", [this]()
		{
			using namespace UE::ConversationGraph;
			const auto Resolve = [](std::initializer_list<FProvider> Rows) { return ComputeEntryTagResolution(TArray<FProvider>(Rows)); };
			TestTrue(TEXT("No rows"), Resolve({}) == EResolution::NoProvider);
			const FProvider Inactive = Row(/*bActive*/ false, /*bLoaded*/ true, /*bWithDestinations*/ true, /*bOutOfDate*/ false);
			const FProvider InactiveUnloaded = Row(/*bActive*/ false, /*bLoaded*/ false, /*bWithDestinations*/ false, /*bOutOfDate*/ false);
			const FProvider ActiveLinking = Row(/*bActive*/ true, /*bLoaded*/ true, /*bWithDestinations*/ true, /*bOutOfDate*/ false);
			const FProvider ActiveUnloaded = Row(/*bActive*/ true, /*bLoaded*/ false, /*bWithDestinations*/ false, /*bOutOfDate*/ false);
			const FProvider ActiveStaleEmpty = Row(/*bActive*/ true, /*bLoaded*/ true, /*bWithDestinations*/ false, /*bOutOfDate*/ true);
			const FProvider ActiveCurrentEmpty = Row(/*bActive*/ true, /*bLoaded*/ true, /*bWithDestinations*/ false, /*bOutOfDate*/ false);
			const FProvider ActiveStaleLinking = Row(/*bActive*/ true, /*bLoaded*/ true, /*bWithDestinations*/ true, /*bOutOfDate*/ true);
			TestTrue(TEXT("Inactive only"), Resolve({ Inactive }) == EResolution::NoActiveProvider);
			TestTrue(TEXT("Active, loaded, destinations"), Resolve({ ActiveLinking }) == EResolution::Resolves);
			TestTrue(TEXT("Active, not loaded"), Resolve({ ActiveUnloaded }) == EResolution::ProvidersNotLoaded);
			TestTrue(TEXT("Active, loaded, stale, empty"), Resolve({ ActiveStaleEmpty }) == EResolution::ProvidersCompiledOutOfDate);
			TestTrue(TEXT("Active, loaded, current, empty"), Resolve({ ActiveCurrentEmpty }) == EResolution::NoOutgoingLink);
			TestTrue(TEXT("Loaded-empty plus unloaded"), Resolve({ ActiveCurrentEmpty, ActiveUnloaded }) == EResolution::ProvidersNotLoaded);
			TestTrue(TEXT("Stale plus fresh-unloaded"), Resolve({ ActiveStaleEmpty, ActiveUnloaded }) == EResolution::ProvidersNotLoaded);
			TestTrue(TEXT("Active good plus inactive"), Resolve({ InactiveUnloaded, ActiveLinking }) == EResolution::Resolves);
			TestTrue(TEXT("Stale but linking still resolves"), Resolve({ ActiveStaleLinking }) == EResolution::Resolves);
		});
	});

	Describe("RegistryParity", [this]()
	{
		It("walks the compiled destinations as the runtime registry does", [this]()
		{
			if (!MakeFixture())
			{
				return;
			}
			UConversationRegistry* Registry = UConversationRegistry::GetFromWorld(GEditor->GetEditorWorldContext().World());
			if (!TestNotNull(TEXT("Editor world registry"), Registry))
			{
				return;
			}
			const FConversationEntryTagResolutionResult ResultB = FSubsystem::ResolveEntryTag(Tag(1));
			const FConversationEntryTagResolutionResult ResultC = FSubsystem::ResolveEntryTag(Tag(2));
			const FProvider* ProviderB = FindProvider(ResultB.Providers, *B);
			const FProvider* ProviderC = FindProvider(ResultC.Providers, *C);
			if (!TestNotNull(TEXT("B provides T2"), ProviderB) || !TestNotNull(TEXT("C provides T3"), ProviderC))
			{
				return;
			}
			TestEqual(TEXT("Tag with destinations"), ProviderB->DestinationGuids, Registry->GetOutputLinkGUIDs(B, Tag(1), FString()));
			TestEqual(TEXT("Destinations are B's task"), ProviderB->DestinationGuids, TArray<FGuid>({ TaskOfB }));
			TestEqual(TEXT("Tag without destinations"), ProviderC->DestinationGuids, Registry->GetOutputLinkGUIDs(C, Tag(2), FString()));
			const TArray<FGameplayTag> ExitTagsOfA = Registry->GetLinkedExitConversationEntryTags(A);
			TestTrue(TEXT("Exit tags of A name T2"), ExitTagsOfA.Contains(Tag(1)));
			// the saved ExitTags tag, parsed by the queries, names the same tag the compiled container holds
			const TArray<FConversationDatabaseLink> IntoB = FSubsystem::GetLinkingDatabases(B);
			if (TestEqual(TEXT("One link into B"), IntoB.Num(), 1))
			{
				TestTrue(TEXT("Parsed exit tag of A equals its compiled exit tag"), ExitTagsOfA.Contains(IntoB[0].EntryTag));
			}
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
