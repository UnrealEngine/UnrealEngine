// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Layouts/SoundControlBusMixLayout.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "SoundControlBusMix.h"
#include "Styling/StyleColors.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SoundControlBusMixLayout"

namespace AudioModulationEditor
{
	namespace SoundControlBusMixLayoutPrivate
	{
		// Per mix, the number of live customizations, one per details panel showing it.
		TMap<TWeakObjectPtr<USoundControlBusMix>, int32> DisplayCounts;

#if ENABLE_AUDIO_DEBUG
		using FMixes = TArray<TWeakObjectPtr<USoundControlBusMix>>;

		// False if no mix is still valid
		bool AllValidMixesMatch(const FMixes& InMixes, TFunctionRef<bool(const USoundControlBusMix&)> InPredicate)
		{
			bool bAnyMix = false;
			for (const TWeakObjectPtr<USoundControlBusMix>& WeakMix : InMixes)
			{
				const USoundControlBusMix* const Mix = WeakMix.Get();
				if (!Mix)
				{
					continue;
				}

				if (!InPredicate(*Mix))
				{
					return false;
				}
				bAnyMix = true;
			}

			return bAnyMix;
		}

		// Solo & mute only apply until mixes stop, so are still available while they release after being deactivated
		bool CanAllSetSoloMute(const FMixes& InMixes)
		{
			return AllValidMixesMatch(InMixes, [](const USoundControlBusMix& InMix) { return InMix.CanSetDebugSoloMute(); });
		}

		bool AreAllSoloed(const FMixes& InMixes)
		{
			return AllValidMixesMatch(InMixes, [](const USoundControlBusMix& InMix) { return InMix.IsDebugSoloed(); });
		}

		bool AreAllMuted(const FMixes& InMixes)
		{
			return AllValidMixesMatch(InMixes, [](const USoundControlBusMix& InMix) { return InMix.IsDebugMuted(); });
		}

		bool AreAllExplicitlyMuted(const FMixes& InMixes)
		{
			return AllValidMixesMatch(InMixes, [](const USoundControlBusMix& InMix) { return InMix.IsDebugExplicitlyMuted(); });
		}

		// Matches Audio Insights' implied (rather than explicit) mute/solo opacity
		constexpr float ImpliedMuteSoloAlpha = 0.6f;

		// A toggle that sets the state on all the mixes unless they all have it already, tinted by the given color function
		TSharedRef<SWidget> MakeToggleButton(
			const FMixes& InMixes,
			const FText& InLabel,
			const FText& InToolTip,
			TFunction<FSlateColor(const FMixes&)> InGetColor,
			bool (*InAreAllActive)(const FMixes&),
			void (USoundControlBusMix::*InSetter)(bool))
		{
			return SNew(SButton)
				.IsEnabled_Lambda([InMixes]()
				{
					return CanAllSetSoloMute(InMixes);
				})
				.ToolTipText_Lambda([InMixes, InToolTip]()
				{
					return CanAllSetSoloMute(InMixes) ? InToolTip : LOCTEXT("SoloMuteInactiveToolTip", "Activate this mix to solo or mute it.");
				})
				.ButtonColorAndOpacity_Lambda([InMixes, GetColor = MoveTemp(InGetColor)]()
				{
					return GetColor(InMixes);
				})
				.OnClicked_Lambda([InMixes, InAreAllActive, InSetter]()
				{
					const bool bActive = InAreAllActive(InMixes);
					for (const TWeakObjectPtr<USoundControlBusMix>& WeakMix : InMixes)
					{
						if (USoundControlBusMix* const Mix = WeakMix.Get())
						{
							(Mix->*InSetter)(!bActive);
						}
					}
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(InLabel)
				];
		}
#endif // ENABLE_AUDIO_DEBUG
	} // namespace SoundControlBusMixLayoutPrivate
} // namespace AudioModulationEditor

FSoundControlBusMixLayoutCustomization::~FSoundControlBusMixLayoutCustomization()
{
	using namespace AudioModulationEditor::SoundControlBusMixLayoutPrivate;

	for (const TWeakObjectPtr<USoundControlBusMix>& WeakMix : CustomizedMixes)
	{
		int32* const DisplayCount = DisplayCounts.Find(WeakMix);
		if (!ensure(DisplayCount))
		{
			continue;
		}

		--(*DisplayCount);
		if (*DisplayCount == 0)
		{
			DisplayCounts.Remove(WeakMix);

			// UObjects can already be torn down when a cached details view is released at module shutdown.
			if (!UObjectInitialized())
			{
				continue;
			}

			if (USoundControlBusMix* const Mix = WeakMix.Get())
			{
				Mix->DeactivateIfActivatedInEditor();
			}
		}
	}
}

void FSoundControlBusMixLayoutCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	using namespace AudioModulationEditor::SoundControlBusMixLayoutPrivate;

	CustomizedMixes = DetailBuilder.GetObjectsOfTypeBeingCustomized<USoundControlBusMix>();
	for (const TWeakObjectPtr<USoundControlBusMix>& WeakMix : CustomizedMixes)
	{
		++DisplayCounts.FindOrAdd(WeakMix);
	}

#if ENABLE_AUDIO_DEBUG
	const FText SoloMuteRowFilter = LOCTEXT("SoloMuteRowFilter", "Solo Mute");
	DetailBuilder.EditCategory("Mix").AddCustomRow(SoloMuteRowFilter)
	.WholeRowContent()
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 4.0f, 2.0f)
		[
			MakeToggleButton(
				CustomizedMixes,
				LOCTEXT("SoloMix", "Solo Mix"),
				LOCTEXT("SoloMixToolTip", "Solos this mix in all active worlds, muting every other mix (debug only, the mixes are unchanged).\nSolo ends once this mix stops (after it's deactivated and released)."),
				[](const FMixes& InMixes)
				{
					return AreAllSoloed(InMixes) ? FStyleColors::AccentYellow : FSlateColor(FLinearColor::White);
				},
				&AreAllSoloed,
				&USoundControlBusMix::SetDebugSoloed)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f)
		[
			MakeToggleButton(
				CustomizedMixes,
				LOCTEXT("MuteMix", "Mute Mix"),
				LOCTEXT("MuteMixToolTip", "Mutes this mix in all active worlds (debug only, the mix is unchanged).\nMute ends once this mix stops (after it's deactivated and released)."),
				[](const FMixes& InMixes)
				{
					// As in Audio Insights' Signal Flow graph: muted (explicitly or by another mix's solo) is solid, and an explicit mute ignored due to a solo is dimmed
					if (AreAllMuted(InMixes))
					{
						return FStyleColors::AccentBlue;
					}

					if (AreAllExplicitlyMuted(InMixes))
					{
						return FSlateColor(FStyleColors::AccentBlue.GetSpecifiedColor().CopyWithNewOpacity(ImpliedMuteSoloAlpha));
					}

					return FSlateColor(FLinearColor::White);
				},
				&AreAllExplicitlyMuted,
				&USoundControlBusMix::SetDebugMuted)
		]
	];
#endif // ENABLE_AUDIO_DEBUG
}

#undef LOCTEXT_NAMESPACE // SoundControlBusMixLayout
