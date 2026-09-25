// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabEditorModule.h"

#include "ThumbnailRendering/ThumbnailManager.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "EntityClassTypeActions.h"
#include "EntityPrefabThumbnailRenderer.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "IAssetTools.h"
#include "ISettingsModule.h"
#include "EntityPrefabEditorSettings.h"
#include "IVerseAccessSpecifierProvider.h"

#include "Containers/VersePath.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/PackageName.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "EntityPrefab"

class FEntityPrefabEditorModule : public IEntityPrefabEditorModule
{
public:
	FEntityPrefabEditorModule(): bThumbnailRendererRegistered(false)  {}

	void RegisterThumbnailRenderer();
	void UnregisterThumbnailRenderer();

protected:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	void OnPostEngineInit();
	void OnEnginePreExit();

	void OnInMemoryAssetCreated(UObject* Object);
	void OnAssetRenamed(const FAssetData& AssetData, const FString& OldObjectPath);
	void OnInMemoryAssetDeleted(UObject* Object);
	void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event);

	bool bThumbnailRendererRegistered;

	TSharedPtr<class IClassTypeActions> EntityClassTypeActions;

	FDelegateHandle OnInMemoryAssetCreatedHandle;
	FDelegateHandle OnAssetRenamedHandle;
	FDelegateHandle OnInMemoryAssetDeletedHandle;
	FDelegateHandle OnObjectPropertyChangedHandle;
};

namespace UE::EntityPrefabEditorModule::Local
{
	static bool bEnablePrefabThumbnails = true;

	// CVar to enable prefab thumbnail rendering
	static FAutoConsoleVariableRef CvarEnablePrefabThumbnails(
	TEXT("EntityPrefabEditor.EnablePrefabThumbnails"),
	bEnablePrefabThumbnails,
	TEXT("If true, enables thumbnail rendering for prefabs."),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* /*CVar*/)
	{
		if(FEntityPrefabEditorModule* PrefabEditorModule = FModuleManager::Get().GetModulePtr<FEntityPrefabEditorModule>(TEXT("EntityPrefabEditor")))
		{
			if (bEnablePrefabThumbnails)
			{
				PrefabEditorModule->RegisterThumbnailRenderer();
			}
			else
			{
				PrefabEditorModule->UnregisterThumbnailRenderer();
			}
		}
	}));

	// Mirrors the legacy path, where the generated code's access specifiers were derived from the
	// package's flags.
	UE::Editor::DataStorage::FVersePathClassRowParams MakeDerivedParamsForPrefab(const UEntityPrefab& Prefab)
	{
		using namespace UE::Editor::DataStorage;

		FVersePathClassRowParams Params;
		Params.ConstructorAccess = EVerseAccessLevel::Public;

		const UPackage* Package = Prefab.GetOutermost();
		const EAssetAccessSpecifier AccessSpecifier = Package
			? Package->GetAssetAccessSpecifier()
			: EAssetAccessSpecifier::Public;
		switch (AccessSpecifier)
		{
		case EAssetAccessSpecifier::EpicInternal:
			Params.ReadAccess = EVerseAccessLevel::EpicInternal;
			break;

		case EAssetAccessSpecifier::Private:
			{
				Params.ReadAccess = EVerseAccessLevel::Scoped;

				// The grant path is the class's own enclosing module, i.e. CreateVersePathClassRow's
				// NormalizedPath with its last segment stripped; ApplyAccessGrants resolves this to the
				// same row that EnsureAncestorChain wires up as the class row's VersePathChildOf parent.
				const UClass* Class = Prefab.GeneratedClass.Get();
				const UE::Core::FVersePath ClassVersePath = Class ? Class->GetVersePath() : UE::Core::FVersePath();
				if (ClassVersePath.IsValid())
				{
					const FString NormalizedClassPath = NormalizeVersePathForLookup(ClassVersePath.ToString());
					const int32 SeparatorIndex = FindLastVersePathSeparator(NormalizedClassPath);
					if (SeparatorIndex != INDEX_NONE)
					{
						Params.ReadGrantPaths.Add(NormalizedClassPath.Left(SeparatorIndex));
					}
				}
			}
			break;

		case EAssetAccessSpecifier::Public:
		default:
			Params.ReadAccess = EVerseAccessLevel::Public;
			break;
		}
		return Params;
	}

	UE::Editor::DataStorage::FVersePathClassRowParams MakeParamsForPrefab(const UEntityPrefab& Prefab)
	{
		using namespace UE::Editor::DataStorage;

		const FVerseAccessSpecifier& ReadAccess = Prefab.GetReadAccess();
		const FVerseAccessSpecifier& ConstructAccess = Prefab.GetConstructAccess();
		const TOptional<EVerseAccessLevel> ReadLevel = ReadAccess.GetAccess();
		const TOptional<EVerseAccessLevel> ConstructLevel = ConstructAccess.GetAccess();
		if (!ReadLevel.IsSet() && !ConstructLevel.IsSet())
		{
			return MakeDerivedParamsForPrefab(Prefab);
		}

		FVersePathClassRowParams Params;
		Params.bAuthored = true;
		Params.ReadAccess = ReadLevel.Get(Params.ReadAccess);
		Params.ConstructorAccess = ConstructLevel.Get(Params.ConstructorAccess);
		if (Params.ReadAccess == EVerseAccessLevel::Scoped)
		{
			Params.ReadGrantPaths = TArray<FString>(ReadAccess.GetAccessScopes());
		}
		if (Params.ConstructorAccess == EVerseAccessLevel::Scoped)
		{
			Params.ConstructGrantPaths = TArray<FString>(ConstructAccess.GetAccessScopes());
		}
		return Params;
	}
}

void FEntityPrefabEditorModule::StartupModule()
{
	FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FEntityPrefabEditorModule::OnPostEngineInit);
	FCoreDelegates::OnEnginePreExit.AddRaw(this, &FEntityPrefabEditorModule::OnEnginePreExit);

	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsModule->RegisterSettings("Editor", "Plugins", "Entity Prefab Editor",
			LOCTEXT("EntityPrefabEditorSettingsName", "Entity Prefab Editor"),
			LOCTEXT("EntityPrefabEditorSettingsDescription", "Configure Entity Prefab Editor."),
			GetMutableDefault<UEntityPrefabEditorSettings>()
		);
	}

	// Create a TEDS Verse path row per EntityPrefab otherwise Verse compilation is the only source of these rows
	// The use case is that when a new EntityPrefab asset is created, it exists in memory only it is saved, however...
	// the editor needs to be able to edit it and saving it requires the row to exist in order to serialize out edited information.
	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
	OnInMemoryAssetCreatedHandle = AssetRegistry.OnInMemoryAssetCreated().AddRaw(
		this, &FEntityPrefabEditorModule::OnInMemoryAssetCreated);
	OnAssetRenamedHandle = AssetRegistry.OnAssetRenamed().AddRaw(
		this, &FEntityPrefabEditorModule::OnAssetRenamed);
	OnInMemoryAssetDeletedHandle = AssetRegistry.OnInMemoryAssetDeleted().AddRaw(
		this, &FEntityPrefabEditorModule::OnInMemoryAssetDeleted);

	OnObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(
		this, &FEntityPrefabEditorModule::OnObjectPropertyChanged);

	// Lets any BPGC rooted at the native entity class route through UAssetDefinition_BlueprintGeneratedClass's GetClassTypeActions 
	// delegation, injecting entity/prefab specific logic without modifying default BPGCs
	EntityClassTypeActions = MakeShared<FEntityClassTypeActions>();
	IAssetTools::Get().RegisterClassTypeActions(EntityClassTypeActions.ToSharedRef());
}

void FEntityPrefabEditorModule::ShutdownModule()
{
	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsModule->UnregisterSettings("Editor", "Plugins", "Entity Prefab Editor");
	}

	if (EntityClassTypeActions && FModuleManager::Get().IsModuleLoaded("AssetTools"))
	{
		IAssetTools::Get().UnregisterClassTypeActions(EntityClassTypeActions.ToSharedRef());
		EntityClassTypeActions.Reset();
	}

	UnregisterThumbnailRenderer();
	FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);

	// Removed by handle so a hot reload can't leave a raw delegate into a destroyed module.
	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		AssetRegistry->OnInMemoryAssetCreated().Remove(OnInMemoryAssetCreatedHandle);
		AssetRegistry->OnAssetRenamed().Remove(OnAssetRenamedHandle);
		AssetRegistry->OnInMemoryAssetDeleted().Remove(OnInMemoryAssetDeletedHandle);
	}
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(OnObjectPropertyChangedHandle);
}

void FEntityPrefabEditorModule::OnPostEngineInit()
{
	if(UE::EntityPrefabEditorModule::Local::bEnablePrefabThumbnails)
	{
		RegisterThumbnailRenderer();
	}
}

void FEntityPrefabEditorModule::OnEnginePreExit()
{
	// Unregister/destroy existing thumbnail renderer while it's still safe to do before all subsystems are valid
	UnregisterThumbnailRenderer();
}

void FEntityPrefabEditorModule::OnInMemoryAssetCreated(UObject* Object)
{
	using namespace UE::Editor::DataStorage;

	UEntityPrefab* Prefab = Cast<UEntityPrefab>(Object);
	if (!Prefab || !Prefab->GeneratedClass)
	{
		return;
	}

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!Storage)
	{
		return;
	}

	const FVersePathClassRowParams Params = UE::EntityPrefabEditorModule::Local::MakeParamsForPrefab(*Prefab);
	CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get(), Params);
}

void FEntityPrefabEditorModule::OnAssetRenamed(const FAssetData& AssetData, const FString& OldObjectPath)
{
	using namespace UE::Editor::DataStorage;

	UEntityPrefab* Prefab = Cast<UEntityPrefab>(AssetData.FastGetAsset());
	if (!Prefab || !Prefab->GeneratedClass)
	{
		return;
	}

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!Storage)
	{
		return;
	}

	// The prefab already has its new name by this point so we can't ask the VersePath from the class.
	// We can derive it from the given OldObjectPath though.
	const FSoftObjectPath OldAssetPath(OldObjectPath);
	const UE::Core::FVersePath OldClassVersePath = FPackageName::GetVersePath(
		FTopLevelAssetPath(OldAssetPath.GetLongPackageFName(), OldAssetPath.GetAssetFName()));
	const FString OldVersePath = OldClassVersePath.IsValid()
		? NormalizeVersePathForLookup(OldClassVersePath.ToString())
		: FString();
	const FVersePathClassRowParams Params = UE::EntityPrefabEditorModule::Local::MakeParamsForPrefab(*Prefab);

	const RowHandle OldRow = OldVersePath.IsEmpty()
		? InvalidRowHandle
		: Storage->LookupMappedRow(VersePathMappingDomain, FMapKeyView(OldVersePath));
	if (OldRow != InvalidRowHandle && Storage->IsRowAvailable(OldRow))
	{
		RenameVersePathClassRow(*Storage, OldVersePath, *Prefab->GeneratedClass.Get());
	}
	else if (Params.bAuthored)
	{
		// Create a row for an authored asset that has none; an unauthored prefab is left alone.
		CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get(), Params);
	}
}

void FEntityPrefabEditorModule::OnInMemoryAssetDeleted(UObject* Object)
{
	using namespace UE::Editor::DataStorage;

	// Do not read GeneratedClass: ForceDeleteObjects clears it before broadcasting this delegate.
	UEntityPrefab* Prefab = Cast<UEntityPrefab>(Object);
	if (!Prefab)
	{
		return;
	}

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!Storage)
	{
		return;
	}

	// The asset's own Verse path matches the generated class's row key, because
	// UBlueprintGeneratedClass::GetVersePath strips "_C" down to the asset name.
	const FString VersePath = NormalizeVersePathForLookup(Prefab->GetVersePath().ToString());
	if (!VersePath.IsEmpty())
	{
		RemoveVersePathClassRow(*Storage, VersePath);
	}
}

void FEntityPrefabEditorModule::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	using namespace UE::Editor::DataStorage;

	if (UEntityPrefab* ChangedPrefab = Cast<UEntityPrefab>(Object))
	{
		// An Asset State change (SetAssetAccessSpecifier) is announced only by a bare PostEditChange,
		// so an unauthored row derived from the package flag is re-derived here.
		if (Event.Property || !ChangedPrefab->GeneratedClass)
		{
			return;
		}

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!Storage)
		{
			return;
		}

		const UE::Core::FVersePath ClassVersePath = ChangedPrefab->GeneratedClass->GetVersePath();
		if (!ClassVersePath.IsValid())
		{
			return;
		}
		const FString ClassPath = NormalizeVersePathForLookup(ClassVersePath.ToString());
		const RowHandle ClassRow = Storage->LookupMappedRow(VersePathMappingDomain, FMapKeyView(ClassPath));

		// An authored row keeps the user's explicit choice over the package flag.
		if (ClassRow == InvalidRowHandle
			|| !Storage->IsRowAvailable(ClassRow)
			|| Storage->HasColumns<FVersePathAccessAuthoredTag>(ClassRow))
		{
			return;
		}

		const FVersePathClassRowParams Params = UE::EntityPrefabEditorModule::Local::MakeParamsForPrefab(*ChangedPrefab);
		CreateVersePathClassRow(*Storage, *ChangedPrefab->GeneratedClass.Get(), Params);
		return;
	}

	// A null property is the undo/redo path; the sync is idempotent, so resync on it too.
	const FName PropertyName = Event.Property ? Event.Property->GetFName() : NAME_None;
	if (PropertyName != NAME_None
		&& PropertyName != UBaseEntity::GetComponentsPropertyFName()
		&& PropertyName != UBaseEntity::GetOwnedEntitiesPropertyFName())
	{
		return;
	}

	// Member rows mirror the root CDO's direct arrays only, so only the CDO itself matters.
	if (!Object || !Object->HasAnyFlags(RF_ClassDefaultObject) || !Object->IsA<verse::entity>())
	{
		return;
	}
	UEntityPrefab* Prefab = Cast<UEntityPrefab>(Object->GetClass()->ClassGeneratedBy);
	if (!Prefab || !Prefab->GeneratedClass)
	{
		return;
	}

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!Storage)
	{
		return;
	}
	SyncVersePathClassMemberRows(*Storage, *Prefab->GeneratedClass.Get());
}

void FEntityPrefabEditorModule::RegisterThumbnailRenderer()
{
	if (FApp::CanEverRender() && !bThumbnailRendererRegistered)
	{
		UThumbnailManager::Get().RegisterCustomRenderer(verse::entity::StaticClass(), UEntityPrefabThumbnailRenderer::StaticClass());
		bThumbnailRendererRegistered = true;
	}
}

void FEntityPrefabEditorModule::UnregisterThumbnailRenderer()
{
	if (bThumbnailRendererRegistered)
	{
		UThumbnailManager::Get().UnregisterCustomRenderer(verse::entity::StaticClass());
		bThumbnailRendererRegistered = false;
		// Trigger GC to make sure thumbnail renderer is destroyed here enough(before it's collected somewhere too late where World/Level it's referencing are already gone)
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}
}

IMPLEMENT_MODULE(FEntityPrefabEditorModule, EntityPrefabEditor)

#undef LOCTEXT_NAMESPACE
