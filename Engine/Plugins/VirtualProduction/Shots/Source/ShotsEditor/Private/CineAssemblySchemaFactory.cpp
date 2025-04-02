// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblySchemaFactory.h"

#include "AssetToolsModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IMainFrameModule.h"
#include "Modules/ModuleManager.h"
#include "UI/CineAssembly/SCineAssemblySchemaWindow.h"
#include "UObject/Package.h"

UCineAssemblySchemaFactory::UCineAssemblySchemaFactory()
{
	SupportedClass = UCineAssemblySchema::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;

	SchemaToConfigure = nullptr;
}

bool UCineAssemblySchemaFactory::CanCreateNew() const
{
	return true;
}

UObject* UCineAssemblySchemaFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	if (SchemaToConfigure)
	{
		// If the user configured a name for the schema, use that as the name for the new asset. Otherwise, use the input default name
		const FString NewSchemaName = SchemaToConfigure->SchemaName.IsEmpty() ? Name.ToString() : SchemaToConfigure->SchemaName;

		// Update the name, outer package, and flags of the configuration asset to no longer be transient
		SchemaToConfigure->Rename(*NewSchemaName, InParent);
		SchemaToConfigure->SetFlags(Flags);
		SchemaToConfigure->ClearFlags(RF_Transient);

		// Unregister the temporary default name that we registered earlier for this schema instance
		IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();
		AssetTools.UnregisterDefaultAssetNameForClass(UCineAssemblySchema::StaticClass());
	}

	return SchemaToConfigure;
}

bool UCineAssemblySchemaFactory::ConfigureProperties()
{
	// Create a new transient CineAssembly to configure in the UI.
	// If the configuration is successful, this will turn into the persistent object created by this factory.
	SchemaToConfigure = NewObject<UCineAssemblySchema>(GetTransientPackage(), NAME_None, RF_Transient);

	// Spawn a new window to configure the properties of the asset being created
	IMainFrameModule& MainFrame = FModuleManager::LoadModuleChecked<IMainFrameModule>("MainFrame");
	TSharedPtr<SWindow>	ParentWindow = MainFrame.GetParentWindow();

	TSharedRef<SCineAssemblySchemaWindow> CineAssemblySchemaWindow = SNew(SCineAssemblySchemaWindow, SchemaToConfigure, ESchemaConfigMode::CreateNew);
	FSlateApplication::Get().AddModalWindow(CineAssemblySchemaWindow, ParentWindow);

	if (CineAssemblySchemaWindow->ShouldCreateNewAsset() == false)
	{
		return false;
	}

	// One of the properties configured by the user in the schema window is the schema name.
	// We want the actual asset name to match the value of this property, and we don't want the user to have to retype it.
	// This workaround allows us to temporarily set a default name for the schema asset. 
	// After FactoryCreateNew() is finished, we will unregister this default name override. 
	if (!SchemaToConfigure->SchemaName.IsEmpty())
	{
		IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();
		AssetTools.RegisterDefaultAssetNameForClass(UCineAssemblySchema::StaticClass(), SchemaToConfigure->SchemaName);
	}

	return true;
}
