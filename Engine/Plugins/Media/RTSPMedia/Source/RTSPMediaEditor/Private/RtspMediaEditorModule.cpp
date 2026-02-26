// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetToolsModule.h"
#include "Interfaces/IPluginManager.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "RtspMediaSourceActions.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"

DEFINE_LOG_CATEGORY_STATIC(LogRtspMediaEditor, Log, All);

#define LOCTEXT_NAMESPACE "RtspMediaEditorModule"

class FRtspMediaEditorModule : public IModuleInterface
{
public:
	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	void RegisterAssetTools();
	void UnregisterAssetTools();

	void RegisterStyle();
	void UnregisterStyle();

	TArray<TSharedRef<IAssetTypeActions>> RegisteredAssetTypeActions;
	TUniquePtr<FSlateStyleSet> StyleInstance;
};

void FRtspMediaEditorModule::StartupModule()
{
	RegisterAssetTools();
	RegisterStyle();
}

void FRtspMediaEditorModule::ShutdownModule()
{
	UnregisterAssetTools();
	UnregisterStyle();
}

void FRtspMediaEditorModule::RegisterAssetTools()
{
	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	TSharedRef<IAssetTypeActions> Action = MakeShared<FRtspMediaSourceActions>();
	AssetTools.RegisterAssetTypeActions(Action);
	RegisteredAssetTypeActions.Add(Action);
}

void FRtspMediaEditorModule::UnregisterAssetTools()
{
	if (FAssetToolsModule* AssetToolsModule = FModuleManager::GetModulePtr<FAssetToolsModule>("AssetTools"))
	{
		IAssetTools& AssetTools = AssetToolsModule->Get();
		for (const TSharedRef<IAssetTypeActions>& Action : RegisteredAssetTypeActions)
		{
			AssetTools.UnregisterAssetTypeActions(Action);
		}
	}

	RegisteredAssetTypeActions.Reset();
}

void FRtspMediaEditorModule::RegisterStyle()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("RTSPMedia"));

	if (!Plugin.IsValid())
	{
		return;
	}

	const FString ContentDirectory = Plugin->GetContentDir();

	StyleInstance = MakeUnique<FSlateStyleSet>("RtspMediaStyle");
	StyleInstance->SetContentRoot(ContentDirectory / TEXT("Editor/Icons"));

	StyleInstance->Set(
		"ClassIcon.RtspMediaSource",
		new FSlateVectorImageBrush(StyleInstance->RootToContentDir(TEXT("RtspMediaSource_16"), TEXT(".svg")), CoreStyleConstants::Icon16x16)
	);

	StyleInstance->Set(
		"ClassThumbnail.RtspMediaSource", 
		new FSlateVectorImageBrush(StyleInstance->RootToContentDir(TEXT("RtspMediaSource_64"), TEXT(".svg")), CoreStyleConstants::Icon64x64)
	);

	FSlateStyleRegistry::RegisterSlateStyle(*StyleInstance);
}

void FRtspMediaEditorModule::UnregisterStyle()
{
	if (StyleInstance.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleInstance);
		StyleInstance.Reset();
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FRtspMediaEditorModule, RTSPMediaEditor)
