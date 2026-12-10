// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsNavigationContextModule.h"

#include "Modules/ModuleManager.h"

#include "DataStorage/Features.h"
#include "TedsNavigationContextMenus.h"
#include "TedsNavigationContextMenusPrivate.h"
#include "TedsNavigationContextStyle.h"
#include "TedsNavigationMappedTargetProvider.h"
#include "TedsTypeInfo/Public/Elements/Columns/TedsTypeInfoColumns.h"
#include "ToolMenus.h"

namespace UE::Editor::DataStorage::NavigationContext
{
	void FTedsNavigationContextModule::StartupModule()
	{
		FModuleManager::Get().LoadModule(TEXT("TypedElementFramework"));

		FTedsNavigationContextStyle::Initialize();

		RegisterTargetProvider(MakeMappedPathTargetProvider<FDataStorageTypeInfoVersePathColumn>(TEXT("Verse"),
			[](const FDataStorageTypeInfoVersePathColumn& Column)
			{
				return Column.VersePath.ToString();
			}));

		RegisterTargetProvider(MakeMappedPathTargetProvider<FDataStorageTypeInfoObjectPathColumn>(TEXT("Object"),
			[](const FDataStorageTypeInfoObjectPathColumn& Column)
			{
				return Column.ObjectPath;
			}));

		UToolMenus::RegisterStartupCallback(
			FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FTedsNavigationContextModule::RegisterMenus));
	}

	void FTedsNavigationContextModule::ShutdownModule()
	{
		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);
		// Unregistering the owner only strips the entries. The menu itself has to go too, or registering it again on the
		// next startup would find it already there and leave it empty.
		if (UToolMenus* ToolMenus = UToolMenus::TryGet())
		{
			ToolMenus->RemoveMenu(UTedsNavigationBreadcrumbMenuContext::GetDefaultMenuName());
		}

		TargetProviders.Empty();

		FTedsNavigationContextStyle::Shutdown();

		IModuleInterface::ShutdownModule();
	}

	void FTedsNavigationContextModule::RegisterMenus()
	{
		FToolMenuOwnerScoped OwnerScoped(this);
		RegisterBreadcrumbContextMenu();
	}

	FTedsNavigationContextModule* FTedsNavigationContextModule::Get()
	{
		return FModuleManager::Get().LoadModulePtr<FTedsNavigationContextModule>(TEXT("TedsNavigationContext"));
	}

	FTedsNavigationContextModule& FTedsNavigationContextModule::GetChecked()
	{
		return FModuleManager::Get().LoadModuleChecked<FTedsNavigationContextModule>(TEXT("TedsNavigationContext"));
	}

	void FTedsNavigationContextModule::RegisterTargetProvider(TSharedRef<ITargetProvider> Provider)
	{
		TargetProviders.AddUnique(MoveTemp(Provider));
	}

	void FTedsNavigationContextModule::UnregisterTargetProvider(const TSharedRef<ITargetProvider>& Provider)
	{
		TargetProviders.Remove(Provider);
	}

	RowHandle FTedsNavigationContextModule::ResolveTargetPath(ICoreProvider* DataStorage, const FPathInfo& Info) const
	{
		for (const TSharedRef<ITargetProvider>& Provider : TargetProviders)
		{
			const RowHandle Result = Provider->ResolvePath(Info);
			if (DataStorage->IsRowAvailable(Result))
			{
				return Result;
			}
		}
		return InvalidRowHandle;
	}
} // namespace UE::Editor::DataStorage::NavigationContext

IMPLEMENT_MODULE(UE::Editor::DataStorage::NavigationContext::FTedsNavigationContextModule, TedsNavigationContext);
