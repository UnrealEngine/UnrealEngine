// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Viewport/Customization/CharacterEditViewportProfileCustomization.h"

#include "Algo/Count.h"
#include "CoreGlobals.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "IPropertyUtilities.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "ShowFlags.h"
#include "Styling/AppStyle.h"
#include "Tools/Viewport/CharacterViewportProfileConfig.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "CharacterEditViewportProfileCustomization"

namespace UE::Character::Private
{
	struct FViewportShowFlag
	{
		FString Name;
		FText DisplayName;
		EShowFlagGroup Group;
		bool bDefaultOverrideEnabled = false;
	};

	struct FViewportShowFlagCollector
	{
		TArray<FViewportShowFlag> Flags;
		FEngineShowFlags Baseline = FEngineShowFlags(ESFIM_Editor);

		bool OnEngineShowFlag(uint32 Index, const FString& Name)
		{
			const EShowFlagGroup Group = FEngineShowFlags::FindShowFlagGroup(*Name);
			// These flags are managed internally, not exposed by the editor's Show menu.
			if (Group != SFG_Hidden && Group != SFG_Transient)
			{
				FText DisplayName;
				FEngineShowFlags::FindShowFlagDisplayName(Name, DisplayName);
				if (DisplayName.IsEmpty())
				{
					DisplayName = FText::FromString(Name);
				}
				const int32 FlagIndex = FEngineShowFlags::FindIndexByName(*Name);
				if (FlagIndex != INDEX_NONE)
				{
					Flags.Add({ Name, DisplayName, Group, Baseline.GetSingleFlag(FlagIndex) });
				}
			}
			return true;
		}

		bool OnCustomShowFlag(uint32 Index, const FString& Name)
		{
			return OnEngineShowFlag(Index, Name);
		}
	};

	static FText GetGroupText(EShowFlagGroup Group)
	{
		switch (Group)
		{
			case SFG_Normal:
				return LOCTEXT("General", "General");
			case SFG_Advanced:
				return LOCTEXT("Advanced", "Advanced");
			case SFG_PostProcess:
				return LOCTEXT("PostProcessing", "Post Processing");
			case SFG_Developer:
				return LOCTEXT("Developer", "Developer");
			case SFG_Visualize:
				return LOCTEXT("Visualize", "Visualize");
			case SFG_LightTypes:
				return LOCTEXT("LightTypes", "Light Types");
			case SFG_LightingComponents:
				return LOCTEXT("LightingComponents", "Lighting Components");
			case SFG_LightingFeatures:
				return LOCTEXT("LightingFeatures", "Lighting Features");
			case SFG_Lumen:
				return LOCTEXT("Lumen", "Lumen");
			case SFG_MegaLights:
				return LOCTEXT("MegaLights", "MegaLights");
			case SFG_Nanite:
				return LOCTEXT("Nanite", "Nanite");
			case SFG_CollisionModes:
				return LOCTEXT("Collision", "Collision");
			default:
				return LOCTEXT("Other", "Other");
		}
	}

	static TOptional<bool> GetArrayOverride(const TArray<FEngineShowFlagsSetting>& Settings, const FString& Name)
	{
		// Application is ordered: the last entry wins if an existing asset contains duplicates.
		for (int32 Index = Settings.Num() - 1; Index >= 0; --Index)
		{
			if (Settings[Index].ShowFlagName == Name)
			{
				return Settings[Index].Enabled;
			}
		}
		return TOptional<bool>();
	}

	struct FViewportShowFlagStateCache
	{
		// Property edits and undo can happen outside this widget; rebuild their state at least once per frame.
		uint64 FrameNumber = MAX_uint64;
		TArray<bool> bValidObjects;
		TMap<FString, TArray<TOptional<bool>>> OverridesByFlag;

		void Invalidate()
		{
			FrameNumber = MAX_uint64;
		}

		void Update(const TSharedRef<IPropertyHandle>& SettingsHandle)
		{
			if (FrameNumber == GFrameCounter)
			{
				return;
			}

			FrameNumber = GFrameCounter;
			bValidObjects.Reset();
			OverridesByFlag.Reset();

			TArray<const void*> RawData;
			SettingsHandle->AccessRawData(RawData);
			bValidObjects.Init(false, RawData.Num());
			for (int32 ObjectIndex = 0; ObjectIndex < RawData.Num(); ++ObjectIndex)
			{
				const void* Data = RawData[ObjectIndex];
				if (!Data)
				{
					continue;
				}
				bValidObjects[ObjectIndex] = true;

				const TArray<FEngineShowFlagsSetting>& Settings = *static_cast<const TArray<FEngineShowFlagsSetting>*>(Data);
				for (const FEngineShowFlagsSetting& Setting : Settings)
				{
					TArray<TOptional<bool>>& ObjectOverrides = OverridesByFlag.FindOrAdd(Setting.ShowFlagName);
					if (ObjectOverrides.IsEmpty())
					{
						ObjectOverrides.SetNum(RawData.Num());
					}
					// Preserve the serialized behavior: the last duplicate entry wins.
					ObjectOverrides[ObjectIndex] = Setting.Enabled;
				}
			}
		}

		TOptional<bool> GetOverride(const FString& FlagName, int32 ObjectIndex) const
		{
			const TArray<TOptional<bool>>* ObjectOverrides = OverridesByFlag.Find(FlagName);
			return ObjectOverrides && ObjectOverrides->IsValidIndex(ObjectIndex)
				? (*ObjectOverrides)[ObjectIndex]
				: TOptional<bool>();
		}
	};

	static ECheckBoxState GetFlagCheckState(const TSharedRef<IPropertyHandle>& SettingsHandle,
		const TSharedRef<FViewportShowFlagStateCache>& StateCache, const FViewportShowFlag& Flag, bool bReadOverride)
	{
		StateCache->Update(SettingsHandle);
		TOptional<bool> Result;
		for (int32 ObjectIndex = 0; ObjectIndex < StateCache->bValidObjects.Num(); ++ObjectIndex)
		{
			if (!StateCache->bValidObjects[ObjectIndex])
			{
				return ECheckBoxState::Undetermined;
			}
			const TOptional<bool> Override = StateCache->GetOverride(Flag.Name, ObjectIndex);
			if (!bReadOverride && !Override.IsSet())
			{
				return ECheckBoxState::Undetermined;
			}
			const bool bCurrent = bReadOverride ? Override.IsSet() : Override.GetValue();
			if (Result.IsSet() && Result.GetValue() != bCurrent)
			{
				return ECheckBoxState::Undetermined;
			}
			Result = bCurrent;
		}
		if (!Result.IsSet())
		{
			return ECheckBoxState::Undetermined;
		}
		return Result.GetValue() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	static void SetOverride(const TSharedRef<IPropertyHandle>& SettingsHandle, const FViewportShowFlag& Flag,
		bool bOverride, TOptional<bool> EnabledValue, const TSharedPtr<IPropertyUtilities>& PropertyUtilities,
		const TSharedRef<FViewportShowFlagStateCache>& StateCache)
	{
		if (!SettingsHandle->IsEditable())
		{
			return;
		}

		TArray<void*> RawData;
		SettingsHandle->AccessRawData(RawData);
		TArray<TOptional<bool>> NewOverrides;
		bool bNeedsChange = false;
		for (const void* Data : RawData)
		{
			// Unequal parent-array lengths can leave a selected profile missing on some objects.
			if (!Data)
			{
				return;
			}
			const TArray<FEngineShowFlagsSetting>& Settings = *static_cast<const TArray<FEngineShowFlagsSetting>*>(Data);
			const TOptional<bool> Current = GetArrayOverride(Settings, Flag.Name);
			// Value edits require all profiles to be overridden; a stale widget must not add an override.
			if (EnabledValue.IsSet() && !Current.IsSet())
			{
				return;
			}
			TOptional<bool> NewOverride;
			if (bOverride)
			{
				// Enabling a mixed selection preserves existing overrides and seeds only missing entries.
				NewOverride = EnabledValue.Get(Current.Get(Flag.bDefaultOverrideEnabled));
			}
			NewOverrides.Add(NewOverride);
			const int32 Matches = Algo::CountIf(Settings, [&Flag](const FEngineShowFlagsSetting& Setting)
			{
				return Setting.ShowFlagName == Flag.Name;
			});
			bNeedsChange |= Current != NewOverride || Matches > 1;
		}
		if (!bNeedsChange)
		{
			return;
		}

		FScopedTransaction Transaction(LOCTEXT("SetShowFlagOverride", "Set Viewport Profile Show Flag"));
		TArray<UObject*> OuterObjects;
		SettingsHandle->GetOuterObjects(OuterObjects);
		for (UObject* Object : OuterObjects)
		{
			if (Object)
			{
				Object->Modify();
			}
		}
		SettingsHandle->NotifyPreChange();
		RawData.Reset();
		SettingsHandle->AccessRawData(RawData);
		uint32 ChangeType = 0;
		for (int32 Index = 0; Index < RawData.Num(); ++Index)
		{
			if (!RawData[Index] || !NewOverrides.IsValidIndex(Index))
			{
				continue;
			}

			TArray<FEngineShowFlagsSetting>& Settings = *static_cast<TArray<FEngineShowFlagsSetting>*>(RawData[Index]);
			bool bKeptEntry = false;
			for (int32 SettingIndex = Settings.Num() - 1; SettingIndex >= 0; --SettingIndex)
			{
				FEngineShowFlagsSetting& Setting = Settings[SettingIndex];
				if (Setting.ShowFlagName != Flag.Name)
				{
					continue;
				}

				if (NewOverrides[Index].IsSet() && !bKeptEntry)
				{
					bKeptEntry = true;
					if (Setting.Enabled != NewOverrides[Index].GetValue())
					{
						Setting.Enabled = NewOverrides[Index].GetValue();
						ChangeType |= EPropertyChangeType::ValueSet;
					}
				}
				else
				{
					Settings.RemoveAt(SettingIndex);
					ChangeType |= EPropertyChangeType::ArrayRemove;
				}
			}

			if (NewOverrides[Index].IsSet() && !bKeptEntry)
			{
				FEngineShowFlagsSetting& Setting = Settings.AddDefaulted_GetRef();
				Setting.ShowFlagName = Flag.Name;
				Setting.Enabled = NewOverrides[Index].GetValue();
				ChangeType |= EPropertyChangeType::ArrayAdd;
			}
		}
		StateCache->Invalidate();
		SettingsHandle->NotifyPostChange(ChangeType);
		SettingsHandle->NotifyFinishedChangingProperties();
		if (PropertyUtilities)
		{
			// Adding/removing overrides changes the array's property nodes.
			PropertyUtilities->RequestRefresh();
		}
	}

	static bool MatchesFilter(const TSharedRef<IPropertyHandle>& SettingsHandle,
		const TSharedRef<FViewportShowFlagStateCache>& StateCache, const FViewportShowFlag& Flag,
		const FString& Search, bool bShowOverriddenOnly)
	{
		if (!Search.IsEmpty() && !Flag.Name.Contains(Search) && !Flag.DisplayName.ToString().Contains(Search))
		{
			return false;
		}
		if (!bShowOverriddenOnly)
		{
			return true;
		}

		StateCache->Update(SettingsHandle);
		for (int32 ObjectIndex = 0; ObjectIndex < StateCache->bValidObjects.Num(); ++ObjectIndex)
		{
			if (StateCache->bValidObjects[ObjectIndex] && StateCache->GetOverride(Flag.Name, ObjectIndex).IsSet())
			{
				return true;
			}
		}
		return false;
	}

	static TSharedRef<SWidget> MakeShowFlagsWidget(const TSharedRef<IPropertyHandle>& SettingsHandle,
		const TSharedPtr<IPropertyUtilities>& PropertyUtilities)
	{
		FViewportShowFlagCollector Collector;
		FEngineShowFlags::IterateAllFlags(Collector);
		Collector.Flags.Sort([](const FViewportShowFlag& Left, const FViewportShowFlag& Right)
		{
			if (Left.Group != Right.Group)
			{
				return Left.Group < Right.Group;
			}
			return Left.DisplayName.ToString() < Right.DisplayName.ToString();
		});

		const TSharedRef<FString> Search = MakeShared<FString>();
		const TSharedRef<bool> ShowOverriddenOnly = MakeShared<bool>(false);
		const TSharedRef<FViewportShowFlagStateCache> StateCache = MakeShared<FViewportShowFlagStateCache>();
		const TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
		for (int32 GroupIndex = 0; GroupIndex < SFG_Max; ++GroupIndex)
		{
			const EShowFlagGroup Group = static_cast<EShowFlagGroup>(GroupIndex);
			const TArray<FViewportShowFlag> GroupFlags = Collector.Flags.FilterByPredicate([Group](const FViewportShowFlag& Flag)
			{
				return Flag.Group == Group;
			});
			if (GroupFlags.IsEmpty())
			{
				continue;
			}
			Rows->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 6.0f)
			[
				SNew(STextBlock)
				.Text(GetGroupText(Group))
				.Font(FAppStyle::GetFontStyle("PropertyWindow.BoldFont"))
				.Visibility_Lambda([SettingsHandle, StateCache, GroupFlags, Search, ShowOverriddenOnly]()
				{
					return GroupFlags.ContainsByPredicate([&SettingsHandle, &StateCache, &Search, &ShowOverriddenOnly](const FViewportShowFlag& Flag)
					{
						return MatchesFilter(SettingsHandle, StateCache, Flag, *Search, *ShowOverriddenOnly);
					}) ? EVisibility::Visible : EVisibility::Collapsed;
				})
			];
			for (const FViewportShowFlag& Flag : GroupFlags)
			{
				Rows->AddSlot()
				.AutoHeight()
				.Padding(0.0f, 2.0f)
				[
					SNew(SHorizontalBox)
					.Visibility_Lambda([SettingsHandle, StateCache, Flag, Search, ShowOverriddenOnly]()
					{
						return MatchesFilter(SettingsHandle, StateCache, Flag, *Search, *ShowOverriddenOnly) ? EVisibility::Visible : EVisibility::Collapsed;
					})
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 6.0f, 0.0f)
					[
						SNew(SCheckBox)
						.IsEnabled_Lambda([SettingsHandle]()
						{
							return SettingsHandle->IsEditable();
						})
						.ToolTipText(LOCTEXT("OverrideTooltip", "Override this show flag. New overrides start from the engine editor default, which may differ from the consuming viewport."))
						.IsChecked_Lambda([SettingsHandle, StateCache, Flag]()
						{
							return GetFlagCheckState(SettingsHandle, StateCache, Flag, true);
						})
						.OnCheckStateChanged_Lambda([SettingsHandle, StateCache, Flag, PropertyUtilities](ECheckBoxState State)
						{
							if (State != ECheckBoxState::Undetermined)
							{
								SetOverride(SettingsHandle, Flag, State == ECheckBoxState::Checked, TOptional<bool>(), PropertyUtilities, StateCache);
							}
						})
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(Flag.DisplayName)
						.ToolTipText(FText::FromString(Flag.Name))
						.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SCheckBox)
						.IsEnabled_Lambda([SettingsHandle, StateCache, Flag]()
						{
							return SettingsHandle->IsEditable() && GetFlagCheckState(SettingsHandle, StateCache, Flag, true) == ECheckBoxState::Checked;
						})
						.ToolTipText(LOCTEXT("EnabledTooltip", "Explicit override value. Unset values are determined by the consuming viewport."))
						.IsChecked_Lambda([SettingsHandle, StateCache, Flag]()
						{
							return GetFlagCheckState(SettingsHandle, StateCache, Flag, false);
						})
						.OnCheckStateChanged_Lambda([SettingsHandle, StateCache, Flag, PropertyUtilities](ECheckBoxState State)
						{
							if (State != ECheckBoxState::Undetermined)
							{
								SetOverride(SettingsHandle, Flag, true, TOptional<bool>(State == ECheckBoxState::Checked), PropertyUtilities, StateCache);
							}
						})
					]
				];
			}
		}

		return SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(SSearchBox)
					.HintText(LOCTEXT("SearchShowFlags", "Search show flags"))
					.OnTextChanged_Lambda([Search](const FText& Text)
					{
						*Search = Text.ToString();
					})
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SCheckBox)
					.ToolTipText(LOCTEXT("OverriddenOnlyTooltip", "Show only flags overridden in at least one selected profile."))
					.IsChecked_Lambda([ShowOverriddenOnly]()
					{
						return *ShowOverriddenOnly ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([ShowOverriddenOnly](ECheckBoxState State)
					{
						*ShowOverriddenOnly = State == ECheckBoxState::Checked;
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("OverriddenOnly", "Overridden only"))
						.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 4.0f)
			[
				SNew(SBox)
				.MaxDesiredHeight(320.0f)
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()
					[
						Rows
					]
				]
			];
	}
}

TSharedRef<IPropertyTypeCustomization> FCharacterEditViewportProfileCustomization::MakeInstance()
{
	return MakeShared<FCharacterEditViewportProfileCustomization>();
}

void FCharacterEditViewportProfileCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle,
	FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	HeaderRow.NameContent()
	[
		StructPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		StructPropertyHandle->CreatePropertyValueWidget(false)
	];
}

void FCharacterEditViewportProfileCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle,
	IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	uint32 NumChildren = 0;
	StructPropertyHandle->GetNumChildren(NumChildren);
	for (uint32 Index = 0; Index < NumChildren; ++Index)
	{
		const TSharedPtr<IPropertyHandle> ChildHandle = StructPropertyHandle->GetChildHandle(Index);
		if (!ChildHandle.IsValid())
		{
			continue;
		}
		if (ChildHandle->GetProperty()->GetFName() != GET_MEMBER_NAME_CHECKED(FCharacterEditViewportProfile, ShowFlagSettings))
		{
			ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
			continue;
		}

		ChildBuilder.AddProperty(ChildHandle.ToSharedRef())
		.ShowPropertyButtons(false)
		.CustomWidget()
		.NameContent()
		[
			ChildHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MinDesiredWidth(350.0f)
		[
			UE::Character::Private::MakeShowFlagsWidget(ChildHandle.ToSharedRef(), CustomizationUtils.GetPropertyUtilities())
		];
	}
}

#undef LOCTEXT_NAMESPACE
