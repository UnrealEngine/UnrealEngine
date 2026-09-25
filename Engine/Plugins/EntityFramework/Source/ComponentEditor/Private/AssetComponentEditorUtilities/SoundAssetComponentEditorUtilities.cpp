// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetComponentEditorUtilities/SoundAssetComponentEditorUtilities.h"

#include "Algo/AllOf.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Ticker.h"
#include "Framework/Application/MenuStack.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "MetasoundSource.h"
#include "Misc/Paths.h"
#include "SceneGraphEditorUIUtil.h"
#include "Sound/SoundComponentEditorSettings.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWavePresetUtils.h"
#include "SoundComponent.h"
#include "Textures/SlateIcon.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "SoundAssetComponentEditorUtilities"

namespace SoundAssetComponentEditorUtilitiesPrivate
{
	using FOnConverted = TFunction<void(const FAssetData&)>;

	// Turns a preset base's asset name into a friendly menu label: the configured asset name prefix is stripped and the rest is spaced into words (e.g. "MSS_PlayRandom_Oneshot" -> "Play Random Oneshot").
	FText MakePresetBaseLabel(const FAssetData& InPresetBase)
	{
		FString Name = InPresetBase.AssetName.ToString();
		Name.RemoveFromStart(GetDefault<USoundComponentEditorSettings>()->PresetAssetNamePrefix, ESearchCase::CaseSensitive);

		return FText::FromString(FName::NameToDisplayString(Name, /*bIsBool*/false));
	}

	// Creates the preset once the menu has fully closed, so the save dialog does not open under a live menu.
	FUIAction MakePresetBaseAction(const TSharedRef<TArray<FAssetData>>& InAssets, const TSharedRef<FOnConverted>& InOnConverted, const FAssetData& InPresetBase)
	{
		return FUIAction(FExecuteAction::CreateLambda([InAssets, InOnConverted, PresetBase = TSoftObjectPtr<UMetaSoundSource>(InPresetBase.ToSoftObjectPath())]()
		{
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([InAssets, InOnConverted, PresetBase](float) -> bool
			{
				const TOptional<FAssetData> PresetAssetData = UE::SoundWavePresetUtils::CreateMetaSoundPresetFromSoundWaves(*InAssets, PresetBase);

				if (PresetAssetData.IsSet())
				{
					(*InOnConverted)(*PresetAssetData);
				}

				return false;
			}));
		}));
	}

	// One menu section per configured folder listing its preset base MetaSound Sources in name order; a disabled entry when no folder has any.
	void AddPresetBaseSections(FMenuBuilder& InMenuBuilder, const TSharedRef<TArray<FAssetData>>& InAssets, const TSharedRef<FOnConverted>& InOnConverted)
	{
		bool bAnyPresetBaseAdded = false;

		for (const FPresetBaseFolder& PresetBaseFolder : GetDefault<USoundComponentEditorSettings>()->PresetBaseFolders)
		{
			if (PresetBaseFolder.Path.Path.IsEmpty())
			{
				continue;
			}

			FARFilter Filter;
			Filter.ClassPaths.Add(UMetaSoundSource::StaticClass()->GetClassPathName());
			Filter.PackagePaths.Add(*PresetBaseFolder.Path.Path);
			Filter.bRecursivePaths = true;

			TArray<FAssetData> PresetBases;
			IAssetRegistry::GetChecked().GetAssets(Filter, PresetBases);

			if (PresetBases.IsEmpty())
			{
				continue;
			}

			PresetBases.Sort([](const FAssetData& InA, const FAssetData& InB) { return InA.AssetName.LexicalLess(InB.AssetName); });

			const FString SectionHeading = !PresetBaseFolder.Label.IsEmpty() ? PresetBaseFolder.Label : FPaths::GetPathLeaf(PresetBaseFolder.Path.Path);

			InMenuBuilder.BeginSection(NAME_None, FText::FromString(SectionHeading));

			for (const FAssetData& PresetBase : PresetBases)
			{
				InMenuBuilder.AddMenuEntry(
					MakePresetBaseLabel(PresetBase),
					FText::Format(LOCTEXT("PresetBaseEntryToolTip", "Creates a MetaSound preset of '{0}' playing the dropped sound waves and adds it as a sound_component."), FText::FromString(PresetBase.GetObjectPathString())),
					FSlateIcon(),
					MakePresetBaseAction(InAssets, InOnConverted, PresetBase));
			}

			InMenuBuilder.EndSection();

			bAnyPresetBaseAdded = true;
		}

		if (!bAnyPresetBaseAdded)
		{
			InMenuBuilder.AddMenuEntry(
				LOCTEXT("NoPresetBases", "No preset base MetaSounds found"),
				LOCTEXT("NoPresetBasesToolTip", "Add MetaSound Sources to a folder listed in Project Settings > Plugins > Sound Component Editor."),
				FSlateIcon(),
				FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
		}
	}

	void OpenPresetBaseMenu(TArray<FAssetData> InAssets, FOnConverted InOnConverted)
	{
		FSlateApplication& SlateApplication = FSlateApplication::Get();

		const TSharedPtr<SWindow> ParentWindow = SlateApplication.GetActiveTopLevelWindow();
		if (!ParentWindow.IsValid())
		{
			// The drop was already accepted, so the user gets told why no menu appeared.
			UE::SceneGraphEditorUIUtil::ShowFailureNotification(LOCTEXT("NoWindowForPresetBaseMenu", "The sound preset menu could not be opened. Drop the sound waves again."));

			return;
		}

		// The dropped assets and callback are shared by every menu entry's action instead of copied into each one.
		const TSharedRef<TArray<FAssetData>> SharedAssets = MakeShared<TArray<FAssetData>>(MoveTemp(InAssets));
		const TSharedRef<FOnConverted> SharedOnConverted  = MakeShared<FOnConverted>(MoveTemp(InOnConverted));

		FMenuBuilder MenuBuilder(true /*bInShouldCloseWindowAfterMenuSelection*/, nullptr /*InCommandList*/);
		AddPresetBaseSections(MenuBuilder, SharedAssets, SharedOnConverted);

		SlateApplication.PushMenu(ParentWindow.ToSharedRef(), FWidgetPath(), MenuBuilder.MakeWidget(), SlateApplication.GetCursorPos(), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
	}
}

FTopLevelAssetPath FSoundAssetComponentEditorUtilities::GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent) const
{
	const verse::sound_component* SoundComponent = Cast<verse::sound_component>(InComponent);

	return SoundComponent != nullptr ? SoundComponent->GetSoundAssetPath() : FTopLevelAssetPath();
}

bool FSoundAssetComponentEditorUtilities::CanConvertDroppedAssets(TConstArrayView<FAssetData> InAssets) const
{
	// Only plain imported sound waves qualify: USoundWave subclasses such as source buses and procedural waves carry no wave file for the preset's WaveAsset input.
	const FTopLevelAssetPath SoundWaveClassPath = USoundWave::StaticClass()->GetClassPathName();

	return !InAssets.IsEmpty() && Algo::AllOf(InAssets, [&SoundWaveClassPath](const FAssetData& InAsset) { return InAsset.AssetClassPath == SoundWaveClassPath; });
}

void FSoundAssetComponentEditorUtilities::ConvertDroppedAssets(TConstArrayView<FAssetData> InAssets, TFunction<void(const FAssetData&)> InOnConverted) const
{
	using namespace SoundAssetComponentEditorUtilitiesPrivate;

	// Deferred a tick so the preset base menu opens once the drag and drop operation has fully ended.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Assets = TArray<FAssetData>(InAssets), OnConverted = MoveTemp(InOnConverted)](float) mutable -> bool
	{
		OpenPresetBaseMenu(MoveTemp(Assets), MoveTemp(OnConverted));

		return false;
	}));
}

#undef LOCTEXT_NAMESPACE
