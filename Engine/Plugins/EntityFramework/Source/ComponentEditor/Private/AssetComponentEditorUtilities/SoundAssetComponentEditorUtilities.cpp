// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	using FOnPresetBaseChosen = TFunction<void(const TSoftObjectPtr<UMetaSoundSource>&)>;

	// Turns a preset base's asset name into a friendly menu label: the configured asset name prefix is stripped and the rest is spaced into words (e.g. "MSS_PlayRandom_Oneshot" -> "Play Random Oneshot").
	FText MakePresetBaseLabel(const FAssetData& InPresetBase)
	{
		FString Name = InPresetBase.AssetName.ToString();
		Name.RemoveFromStart(GetDefault<USoundComponentEditorSettings>()->PresetAssetNamePrefix, ESearchCase::CaseSensitive);

		return FText::FromString(FName::NameToDisplayString(Name, /*bIsBool*/false));
	}

	// Runs the continuation once the menu has fully closed, so follow-up dialogs do not open under a live menu.
	FUIAction MakePresetBaseAction(const TSharedRef<FOnPresetBaseChosen>& InOnPresetBaseChosen, const FAssetData& InPresetBase)
	{
		return FUIAction(FExecuteAction::CreateLambda([InOnPresetBaseChosen, PresetBase = TSoftObjectPtr<UMetaSoundSource>(InPresetBase.ToSoftObjectPath())]()
		{
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([InOnPresetBaseChosen, PresetBase](float) -> bool
			{
				(*InOnPresetBaseChosen)(PresetBase);

				return false;
			}));
		}));
	}

	// One menu section per configured folder listing its preset base MetaSound Sources in name order; a disabled entry when no folder has any.
	void AddPresetBaseSections(FMenuBuilder& InMenuBuilder, const TSharedRef<FOnPresetBaseChosen>& InOnPresetBaseChosen)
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
					FText::Format(LOCTEXT("PresetBaseEntryToolTip", "Creates a MetaSound preset of '{0}' playing the chosen sound waves and adds it as a sound_component."), FText::FromString(PresetBase.GetObjectPathString())),
					FSlateIcon(),
					MakePresetBaseAction(InOnPresetBaseChosen, PresetBase));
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

	void OpenPresetBaseMenu(FOnPresetBaseChosen InOnPresetBaseChosen)
	{
		FSlateApplication& SlateApplication = FSlateApplication::Get();

		// The active top level window can still be the just-dismissed Add Component popup, so only a visible regular window is accepted as parent.
		const TSharedPtr<SWindow> ParentWindow = SlateApplication.FindBestParentWindowForDialogs(nullptr);
		if (!ParentWindow.IsValid())
		{
			// The flow that requested the menu was already accepted, so the user gets told why no menu appeared.
			UE::SceneGraphEditorUIUtil::ShowFailureNotification(LOCTEXT("NoWindowForPresetBaseMenu", "The sound preset menu could not be opened. Try again."));

			return;
		}

		// The continuation is shared by every menu entry's action instead of copied into each one.
		const TSharedRef<FOnPresetBaseChosen> SharedOnPresetBaseChosen = MakeShared<FOnPresetBaseChosen>(MoveTemp(InOnPresetBaseChosen));

		FMenuBuilder MenuBuilder(true /*bInShouldCloseWindowAfterMenuSelection*/, nullptr /*InCommandList*/);
		AddPresetBaseSections(MenuBuilder, SharedOnPresetBaseChosen);

		SlateApplication.PushMenu(ParentWindow.ToSharedRef(), FWidgetPath(), MenuBuilder.MakeWidget(), SlateApplication.GetCursorPos(), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
	}

	// Wraps the chosen sound waves into a preset of the chosen base and reports the created asset.
	void CreatePresetAndNotify(TConstArrayView<FAssetData> InAssets, const TSoftObjectPtr<UMetaSoundSource>& InPresetBase, const FString& InDefaultPackagePath, const FOnConverted& InOnConverted)
	{
		const TOptional<FAssetData> PresetAssetData = UE::SoundWavePresetUtils::CreateMetaSoundPresetFromSoundWaves(InAssets, InPresetBase, InDefaultPackagePath);

		if (PresetAssetData.IsSet())
		{
			InOnConverted(*PresetAssetData);
		}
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

void FSoundAssetComponentEditorUtilities::ConvertDroppedAssets(TConstArrayView<FAssetData> InAssets, const FString& InDefaultPackagePath, TFunction<void(const FAssetData&)> InOnConverted) const
{
	using namespace SoundAssetComponentEditorUtilitiesPrivate;

	// Deferred a tick so the preset base menu opens once the invoking drag and drop operation or menu has fully closed.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Assets = TArray<FAssetData>(InAssets), DefaultPackagePath = InDefaultPackagePath, OnConverted = MoveTemp(InOnConverted)](float) mutable -> bool
	{
		OpenPresetBaseMenu([Assets = MoveTemp(Assets), DefaultPackagePath = MoveTemp(DefaultPackagePath), OnConverted = MoveTemp(OnConverted)](const TSoftObjectPtr<UMetaSoundSource>& InPresetBase)
		{
			CreatePresetAndNotify(Assets, InPresetBase, DefaultPackagePath, OnConverted);
		});

		return false;
	}));
}

void FSoundAssetComponentEditorUtilities::ConvertPickedAssets(TFunction<TArray<FAssetData>()> InPickAssets, const FString& InDefaultPackagePath, TFunction<void(const FAssetData&)> InOnConverted) const
{
	using namespace SoundAssetComponentEditorUtilitiesPrivate;

	// The preset base is chosen before the waves so the menu opens at the click that started the flow; deferred a tick so the invoking menu has fully closed.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([PickAssets = MoveTemp(InPickAssets), DefaultPackagePath = InDefaultPackagePath, OnConverted = MoveTemp(InOnConverted)](float) mutable -> bool
	{
		OpenPresetBaseMenu([PickAssets = MoveTemp(PickAssets), DefaultPackagePath = MoveTemp(DefaultPackagePath), OnConverted = MoveTemp(OnConverted)](const TSoftObjectPtr<UMetaSoundSource>& InPresetBase)
		{
			const TArray<FAssetData> Assets = PickAssets();
			if (!Assets.IsEmpty())
			{
				CreatePresetAndNotify(Assets, InPresetBase, DefaultPackagePath, OnConverted);
			}
		});

		return false;
	}));
}

TArray<UClass*> FSoundAssetComponentEditorUtilities::GetConvertibleAssetClasses() const
{
	return { USoundWave::StaticClass() };
}

#undef LOCTEXT_NAMESPACE
