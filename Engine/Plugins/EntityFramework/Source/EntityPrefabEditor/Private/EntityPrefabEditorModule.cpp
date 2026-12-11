// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabEditorModule.h"

#include "ThumbnailRendering/ThumbnailManager.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "EntityClassTypeActions.h"
#include "EntityPrefabThumbnailRenderer.h"
#include "EntityPrefabToolkit.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "IAssetTools.h"
#include "ISettingsModule.h"
#include "ToolMenus.h"
#include "EntityPrefabEditorSettings.h"
#include "EntityPrefabVersePathRow.h"
#include "TedsVersePathAccess.h"
#include "TedsVersePathClassRow.h"
#include "TedsVersePathRegistry.h"

#include "Containers/VersePath.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "RenderingAvailable.h"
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
	void RegisterMenus();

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
	UE::RenderCore::FOnRenderingAvailableRegistration RenderingAvailableRegistration;
};

namespace UE::EntityPrefabEditorModule::Local
{
	static const FName PrefabPackageGuardOwner("EntityPrefabEditor");

	static FText DescribeOccupiedPrefabPackage(const FString& PackageName, const TArray<FString>& OtherPrefabObjects)
	{
		return FText::Format(
			LOCTEXT("PrefabPackageOccupied", "The package '{0}' already contains prefab object '{1}', so '{2}' cannot be created there without sharing its file. If that object belongs to a prefab deleted or renamed in this session, restart the editor; otherwise choose a different name."),
			FText::AsCultureInvariant(PackageName), FText::AsCultureInvariant(OtherPrefabObjects[0]), FText::AsCultureInvariant(FPackageName::GetShortName(PackageName)));
	}

	// Asset creation and duplication ask through IAssetTools::IsObjectPathAllowed with the destination package name, the scripting
	// libraries with the new asset's object path, so this also refuses a non-prefab asset into a package holding a foreign prefab;
	// accepted, since that would produce the same two-asset file
	static bool IsPrefabPackageAvailable(const FString& ObjectPath, FText* OutErrorMessage)
	{
		const FString PackageName = FPackageName::ObjectPathToPackageName(ObjectPath);
		const FString AssetName = ObjectPath.Len() > PackageName.Len() ? FPackageName::ObjectPathToObjectName(ObjectPath) : FPackageName::GetShortName(PackageName);
		const TArray<FString> OtherPrefabObjects = UEntityPrefab::FindOtherPrefabObjectsInPackage(FName(*PackageName), FName(*AssetName));
		if (OtherPrefabObjects.IsEmpty())
		{
			return true;
		}
		if (OutErrorMessage)
		{
			*OutErrorMessage = DescribeOccupiedPrefabPackage(PackageName, OtherPrefabObjects);
		}
		return false;
	}

	static bool OnAssetPreRename(TConstArrayView<FAssetRenameData> Assets, TArrayView<bool> /*NeedsRedirector*/)
	{
		for (const FAssetRenameData& RenameData : Assets)
		{
			const UEntityPrefab* Prefab = Cast<UEntityPrefab>(RenameData.Asset.Get());
			if (Prefab == nullptr)
			{
				continue;
			}
			const FString NewPackageName = RenameData.NewPackagePath / RenameData.NewName;
			const TArray<FString> OtherPrefabObjects = UEntityPrefab::FindOtherPrefabObjectsInPackage(FName(*NewPackageName), FName(*RenameData.NewName), Prefab);
			if (!OtherPrefabObjects.IsEmpty())
			{
				FMessageDialog::Open(EAppMsgType::Ok, DescribeOccupiedPrefabPackage(NewPackageName, OtherPrefabObjects));
				return false;
			}
		}
		return true;
	}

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
}

void FEntityPrefabEditorModule::StartupModule()
{
	FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FEntityPrefabEditorModule::OnPostEngineInit);
	FCoreDelegates::OnEnginePreExit.AddRaw(this, &FEntityPrefabEditorModule::OnEnginePreExit);
	RenderingAvailableRegistration.Bind(ERenderingAvailablePhase::Dependents, [this]() { OnPostEngineInit(); });

	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsModule->RegisterSettings("Editor", "ContentEditors", "EntityPrefabEditor",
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

	IAssetTools::Get().RegisterIsObjectPathAllowedDelegate(UE::EntityPrefabEditorModule::Local::PrefabPackageGuardOwner,
		FIsObjectPathAllowed::CreateStatic(&UE::EntityPrefabEditorModule::Local::IsPrefabPackageAvailable));
	IAssetTools::Get().RegisterOnAssetPreRenameDelegate(UE::EntityPrefabEditorModule::Local::PrefabPackageGuardOwner,
		FAssetPreRenameEvent::CreateStatic(&UE::EntityPrefabEditorModule::Local::OnAssetPreRename));

	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FEntityPrefabEditorModule::RegisterMenus));
}

void FEntityPrefabEditorModule::ShutdownModule()
{
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);

	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsModule->UnregisterSettings("Editor", "ContentEditors", "EntityPrefabEditor");
	}

	if (FModuleManager::Get().IsModuleLoaded("AssetTools"))
	{
		IAssetTools::Get().UnregisterIsObjectPathAllowedDelegate(UE::EntityPrefabEditorModule::Local::PrefabPackageGuardOwner);
		IAssetTools::Get().UnregisterOnAssetPreRenameDelegate(UE::EntityPrefabEditorModule::Local::PrefabPackageGuardOwner);
		if (EntityClassTypeActions)
		{
			IAssetTools::Get().UnregisterClassTypeActions(EntityClassTypeActions.ToSharedRef());
			EntityClassTypeActions.Reset();
		}
	}

	UnregisterThumbnailRenderer();
	FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);
	RenderingAvailableRegistration.Reset();

	// Removed by handle so a hot reload can't leave a raw delegate into a destroyed module.
	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		AssetRegistry->OnInMemoryAssetCreated().Remove(OnInMemoryAssetCreatedHandle);
		AssetRegistry->OnAssetRenamed().Remove(OnAssetRenamedHandle);
		AssetRegistry->OnInMemoryAssetDeleted().Remove(OnInMemoryAssetDeletedHandle);
	}
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(OnObjectPropertyChangedHandle);
}

void FEntityPrefabEditorModule::RegisterMenus()
{
	FToolMenuOwnerScoped OwnerScoped(this);
	FEntityPrefabToolkit::RegisterToolsMenu();
}

void FEntityPrefabEditorModule::OnPostEngineInit()
{
	// StaticClass falls back to UObject while the Verse class is unbound, which would register the renderer for every class.
	if (UE::EntityPrefabEditorModule::Local::bEnablePrefabThumbnails && verse::entity::StaticClass() != UObject::StaticClass())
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

	const FVersePathClassRowParams Params = UE::EntityPrefabEditor::MakeParamsForPrefab(*Prefab);
	UE::EntityPrefabEditor::LogVersePathClassRowFailure(CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get(), Params), *Prefab);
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
		? OldClassVersePath.ToString()
		: FString();
	const FVersePathClassRowParams Params = UE::EntityPrefabEditor::MakeParamsForPrefab(*Prefab);

	const RowHandle OldRow = ResolveVersePathRow(*Storage, OldVersePath).GetValueOr(FTedsRowHandle{});
	if (OldRow != InvalidRowHandle)
	{
		UE::EntityPrefabEditor::LogVersePathClassRowFailure(RenameVersePathClassRow(*Storage, OldVersePath, *Prefab->GeneratedClass.Get()), *Prefab);
	}
	else if (Params.bAuthored)
	{
		// Create a row for an authored asset that has none; an unauthored prefab is left alone.
		UE::EntityPrefabEditor::LogVersePathClassRowFailure(CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get(), Params), *Prefab);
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
	const FString VersePath = Prefab->GetVersePath().ToString();
	if (!VersePath.IsEmpty())
	{
		UE::EntityPrefabEditor::LogVersePathClassRowFailure(RemoveVersePathClassRow(*Storage, VersePath), *Prefab);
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

		const RowHandle ClassRow = ResolveClassVersePathRow(*Storage, *ChangedPrefab->GeneratedClass.Get()).GetValueOr(FTedsRowHandle{});

		// An authored row keeps the user's explicit choice over the package flag.
		if (ClassRow == InvalidRowHandle || IsVersePathAccessAuthored(*Storage, ClassRow).GetValueOr(false))
		{
			return;
		}

		const FVersePathClassRowParams Params = UE::EntityPrefabEditor::MakeParamsForPrefab(*ChangedPrefab);
		UE::EntityPrefabEditor::LogVersePathClassRowFailure(
			CreateVersePathClassRow(*Storage, *ChangedPrefab->GeneratedClass.Get(), Params), *ChangedPrefab);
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
	UE::EntityPrefabEditor::LogVersePathClassRowFailure(SyncVersePathClassMemberRows(*Storage, *Prefab->GeneratedClass.Get()), *Prefab);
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
