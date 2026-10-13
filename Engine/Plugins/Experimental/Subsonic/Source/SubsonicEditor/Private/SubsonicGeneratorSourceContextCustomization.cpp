// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicGeneratorSourceContextCustomization.h"

#include "Algo/AnyOf.h"
#include "AssetRegistry/AssetData.h"
#include "AudioParameter.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "IPropertyUtilities.h"
#include "Misc/Attribute.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "SGeneratorSourceParameterMenu.h"
#include "Sound/SoundWave.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicPlayActionEventViewCustomization.h"
#include "SubsonicSourceParameterRows.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "GeneratorSourceContextCustomization"


namespace UE::Subsonic::Editor
{
	namespace GeneratorSourceContextCustomizationPrivate
	{
		// Metadata on the owning property naming the one Sound class (a path) the store applies to, for an owner
		// that plays any other Sound with parameters of its own. The store shows only while the Sound is of it.
		const FName SourceParametersSoundClassName = "SourceParametersSoundClass";

		// Sound mode plays an exact SoundWave or a MetaSound, and the picker lists USoundWave and every subclass.
		bool ShouldFilterSoundAsset(const FAssetData& Asset)
		{
			return !PlayActionCardModel::IsPlayableSoundAsset(Asset);
		}
	} // namespace GeneratorSourceContextCustomizationPrivate

	TSharedRef<IPropertyTypeCustomization> FGeneratorSourceContextCustomization::MakeInstance()
	{
		return MakeShareable(new FGeneratorSourceContextCustomization());
	}

	void FGeneratorSourceContextCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils)
	{
		StructPropertyHandle = PropertyHandle;
		PropertyUtilitiesWeak = Utils.GetPropertyUtilities();

		const FStructProperty* StructProperty = CastField<FStructProperty>(PropertyHandle->GetProperty());
		bIsPlayContext = StructProperty && StructProperty->Struct == FGeneratorSourcePlayContext::StaticStruct();

		if (bIsPlayContext)
		{
			SoundHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FGeneratorSourcePlayContext, Sounds));
			SoundModeHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FGeneratorSourcePlayContext, SoundMode));
			SourceParametersHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FGeneratorSourcePlayContext, SourceParameters));
		}
		else
		{
			SoundHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FGeneratorSourceContext, Sound));
			SourceParametersHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FGeneratorSourceContext, SourceParameters));
		}

		if (SoundHandle.IsValid())
		{
			const FSimpleDelegate OnSoundChangedDelegate = FSimpleDelegate::CreateSP(this, &FGeneratorSourceContextCustomization::OnSoundChanged);
			SoundHandle->SetOnPropertyValueChanged(OnSoundChangedDelegate);
			SoundHandle->SetOnChildPropertyValueChanged(OnSoundChangedDelegate);
		}

		if (SoundModeHandle.IsValid())
		{
			SoundModeHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateSP(this, &FGeneratorSourceContextCustomization::OnSoundModeChanged));
		}

		HeaderRow.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		];
	}

	void FGeneratorSourceContextCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils)
	{
		using namespace SourceParameterRows;

		if (bIsPlayContext)
		{
			AddPlayContextRows(ChildBuilder, Utils);
		}
		else if (SoundHandle.IsValid())
		{
			// Sound picker: use the default property row for USoundWave asset selection.
			ChildBuilder.AddProperty(SoundHandle.ToSharedRef());
		}

		if (!SourceParametersHandle.IsValid() || !AreSourceParametersShown())
		{
			return;
		}

		// The bag details builder doubles as the "Set Parameter" collapsible header: its header row
		// hosts the combo button (grouped menu of candidate parameters not yet added; Default parameters
		// always shown, interface inputs only when the Sound exposes them) and its child rows are the
		// per-parameter rows below it.
		if (const TSharedPtr<IPropertyHandle> ParametersHandle = SourceParametersHandle->GetChildHandle(FGeneratorSourceParameterStore::GetParametersPropertyName()))
		{
			FRowCallbacks Callbacks;
			Callbacks.OnRemove = FOnRemoveSourceParameter::CreateSP(this, &FGeneratorSourceContextCustomization::OnRemoveParameter);
			Callbacks.IsResetVisible = FIsSourceParameterResetVisible::CreateSP(this, &FGeneratorSourceContextCustomization::IsResetToDefaultVisible);
			Callbacks.OnReset = FOnResetSourceParameter::CreateSP(this, &FGeneratorSourceContextCustomization::OnResetToDefault);

			FSourceParameterBagDetails::FConstructParams Params
			{
				.BagStructProperty = ParametersHandle,
				.SourceParametersHandle = SourceParametersHandle,
				.PropUtils = PropertyUtilitiesWeak.Pin(),
				.Callbacks = MoveTemp(Callbacks),
				.OnGetMenuContent = FOnGetContent::CreateSP(this, &FGeneratorSourceContextCustomization::BuildSetParameterMenu),
				.IsMenuEnabled = TAttribute<bool>::Create(TAttribute<bool>::FGetter::CreateSP(this, &FGeneratorSourceContextCustomization::CanSetParameter)),
				.HeaderFont = Utils.GetRegularFont(),
			};
			ChildBuilder.AddCustomBuilder(MakeShared<FSourceParameterBagDetails>(MoveTemp(Params)));
		}
	}

	void FGeneratorSourceContextCustomization::AddPlayContextRows(IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils)
	{
		using namespace GeneratorSourceContextCustomizationPrivate;

		// The mode's own settings, such as a selector's rule, show under it.
		if (SoundModeHandle.IsValid())
		{
			ChildBuilder.AddProperty(SoundModeHandle.ToSharedRef());
		}

		if (!SoundHandle.IsValid())
		{
			return;
		}

		// The rows follow the mode as it stood when they were built; OnSoundModeChanged rebuilds them.
		const TArray<FContextView> ContextViews = GetContextViews();
		const bool bIsSelector = !ContextViews.IsEmpty() && ContextViews[0].PlayContext && ContextViews[0].PlayContext->IsSoundMode<FGeneratorSourceSoundMode_Selector>();

		// The picker and the Waves array each fit one kind of mode, and either writes to every selected action, so with
		// Sound mode and a selector both selected only the mode row shows.
		const bool bModesDiffer = Algo::AnyOf(ContextViews, [bIsSelector](const FContextView& View)
		{
			return !View.PlayContext || View.PlayContext->IsSoundMode<FGeneratorSourceSoundMode_Selector>() != bIsSelector;
		});
		if (bModesDiffer)
		{
			return;
		}

		if (bIsSelector)
		{
			ChildBuilder.AddProperty(SoundHandle.ToSharedRef())
				.DisplayName(LOCTEXT("WavesRowName", "Waves"));
			return;
		}

		// One picker in place of the array, so Sound mode never holds a second entry. While the first entry exists it
		// is the row's property, which keeps the binding extension that lets a parameter drive the Sound.
		const TSharedPtr<IPropertyHandleArray> SoundsArray = SoundHandle->AsArray();
		uint32 NumSounds = 0;
		const TSharedPtr<IPropertyHandle> FirstSound = SoundsArray.IsValid() && SoundsArray->GetNumElements(NumSounds) == FPropertyAccess::Success && NumSounds > 0
			? SoundsArray->GetElement(0)
			: TSharedPtr<IPropertyHandle>();

		const FText SoundRowName = LOCTEXT("SoundRowName", "Sound");
		TSharedRef<SWidget> Picker = SNew(SObjectPropertyEntryBox)
			.AllowedClass(USoundWave::StaticClass())
			.AllowClear(true)
			.DisplayThumbnail(false)
			.ObjectPath_Lambda([this]()
			{
				const TArray<FContextView> Views = GetContextViews();
				return !Views.IsEmpty() && Views[0].Sound ? Views[0].Sound->GetPathName() : FString();
			})
			.OnObjectChanged(this, &FGeneratorSourceContextCustomization::OnSoundPicked)
			.OnShouldFilterAsset_Static(&ShouldFilterSoundAsset)
			.ThumbnailPool(Utils.GetThumbnailPool());

		FDetailWidgetRow& Row = FirstSound.IsValid()
			? ChildBuilder.AddProperty(FirstSound.ToSharedRef()).CustomWidget()
			: ChildBuilder.AddCustomRow(SoundRowName);
		Row.NameContent()
		[
			SNew(STextBlock)
			.Font(Utils.GetRegularFont())
			.Text(SoundRowName)
		]
		.ValueContent()
		.MinDesiredWidth(250.0f)
		[
			Picker
		];
	}

	TSharedRef<SWidget> FGeneratorSourceContextCustomization::BuildSetParameterMenu()
	{
		const TArray<FContextView> Views = GetContextViews();
		if (Views.IsEmpty())
		{
			return SNullWidget::NullWidget;
		}

		return SNew(SGeneratorSourceParameterMenu)
			.GroupedCandidates(SourceParameterRows::FilterHiddenParameters(StructPropertyHandle, Views[0].Store->GetAvailableParameters(Views[0].Sound)))
			.OnParameterSelected(SGeneratorSourceParameterMenu::FOnParameterSelected::CreateSP(
				this, &FGeneratorSourceContextCustomization::OnSetParameter));
	}

	bool FGeneratorSourceContextCustomization::CanSetParameter()
	{
		// This runs every frame as the combo button's enabled attribute.
		const TArray<FContextView> Views = GetContextViews();
		return !Views.IsEmpty() && !SourceParameterRows::FilterHiddenParameters(StructPropertyHandle, Views[0].Store->GetAvailableParameters(Views[0].Sound)).IsEmpty();
	}

	bool FGeneratorSourceContextCustomization::AreSourceParametersShown() const
	{
		const FString& SoundClassPath = StructPropertyHandle->GetMetaData(GeneratorSourceContextCustomizationPrivate::SourceParametersSoundClassName);
		if (SoundClassPath.IsEmpty())
		{
			return true;
		}

		const UClass* SoundClass = UClass::TryFindTypeSlow<UClass>(SoundClassPath);
		const TArray<FContextView> Views = GetContextViews();
		return SoundClass && !Views.IsEmpty() && Views[0].Sound && Views[0].Sound->IsA(SoundClass);
	}

	TArray<FGeneratorSourceContextCustomization::FContextView> FGeneratorSourceContextCustomization::GetContextViews() const
	{
		TArray<FContextView> Views;
		if (!HasValidContextHandle())
		{
			return Views;
		}

		TArray<void*> RawData;
		StructPropertyHandle->AccessRawData(RawData);
		for (void* RawPtr : RawData)
		{
			if (!RawPtr)
			{
				continue;
			}

			if (bIsPlayContext)
			{
				FGeneratorSourcePlayContext* PlayContext = static_cast<FGeneratorSourcePlayContext*>(RawPtr);
				Views.Add({ .Store = &PlayContext->SourceParameters, .Sound = PlayContext->GetSound(), .PlayContext = PlayContext });
			}
			else
			{
				FGeneratorSourceContext* Context = static_cast<FGeneratorSourceContext*>(RawPtr);
				Views.Add({ .Store = &Context->SourceParameters, .Sound = Context->Sound });
			}
		}

		return Views;
	}

	bool FGeneratorSourceContextCustomization::HasValidContextHandle() const
	{
		return StructPropertyHandle.IsValid() && StructPropertyHandle->IsValidHandle();
	}

	void FGeneratorSourceContextCustomization::OnSoundChanged()
	{
		if (!HasValidContextHandle())
		{
			return;
		}

		StructPropertyHandle->NotifyPreChange();

		bool bRebuilt = false;
		for (const FContextView& View : GetContextViews())
		{
			// As the owning action's OnPostLoad does: a MetaSound reports its graph's inputs only once initialized, and
			// pruning against a partial set would drop entries it still exposes.
			if (View.Sound)
			{
				View.Sound->InitResources();
			}
			bRebuilt |= View.Store->RemoveStaleParameters(View.Sound);
		}

		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);

		// With SourceParametersSoundClass, the new Sound may also show or hide the store, and Play Source's Sound picker
		// gains or loses the entry it edits.
		const bool bMayChangeRows = bIsPlayContext || !StructPropertyHandle->GetMetaData(GeneratorSourceContextCustomizationPrivate::SourceParametersSoundClassName).IsEmpty();
		if ((bRebuilt || bMayChangeRows) && PropertyUtilitiesWeak.IsValid())
		{
			PropertyUtilitiesWeak.Pin()->RequestForceRefresh();
		}
	}

	void FGeneratorSourceContextCustomization::OnSoundModeChanged()
	{
		if (!HasValidContextHandle())
		{
			return;
		}

		StructPropertyHandle->NotifyPreChange();
		for (const FContextView& View : GetContextViews())
		{
			if (View.PlayContext)
			{
				View.PlayContext->ConformSoundsToMode();
			}
		}
		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);

		OnSoundChanged();
	}

	void FGeneratorSourceContextCustomization::OnSoundPicked(const FAssetData& Asset)
	{
		const TSharedPtr<IPropertyHandleArray> SoundsArray = SoundHandle.IsValid() ? SoundHandle->AsArray() : nullptr;
		if (!SoundsArray.IsValid())
		{
			return;
		}

		FScopedTransaction Transaction(LOCTEXT("SetSoundTransaction", "Set Sound"));

		// A pick adds the entry while there is none. The picker's Clear empties the entry rather than removing it, so a
		// binding on it keeps an entry to drive.
		uint32 NumSounds = 0;
		if (SoundsArray->GetNumElements(NumSounds) == FPropertyAccess::Success && NumSounds == 0)
		{
			if (!Asset.IsValid())
			{
				return;
			}

			SoundsArray->AddItem();
		}

		if (const TSharedPtr<IPropertyHandle> FirstSound = SoundsArray->GetElement(0))
		{
			FirstSound->SetValue(Asset);
		}
	}

	void FGeneratorSourceContextCustomization::OnSetParameter(FName ParamName)
	{
		if (!HasValidContextHandle() || ParamName.IsNone())
		{
			return;
		}

		FScopedTransaction Transaction(LOCTEXT("SetParameterTransaction", "Set Parameter"));
		StructPropertyHandle->NotifyPreChange();

		bool bAdded = false;
		for (const FContextView& View : GetContextViews())
		{
			// Locate the candidate within this instance's available set (metadata + descriptor).
			const TMap<FName, TArray<FAvailableSourceParameter>> Available = View.Store->GetAvailableParameters(View.Sound);
			const FAvailableSourceParameter* Found = nullptr;
			for (const TPair<FName, TArray<FAvailableSourceParameter>>& Pair : Available)
			{
				for (const FAvailableSourceParameter& Entry : Pair.Value)
				{
					if (Entry.Info.ParameterName == ParamName)
					{
						Found = &Entry;
						break;
					}
				}
				if (Found)
				{
					break;
				}
			}
			if (!Found)
			{
				continue;
			}

			// Snapshot the default: prefer the resolved live default, fall back to the candidate's InitValue.
			FAudioParameter DefaultValue;
			if (!FGeneratorSourceParameterStore::ResolveDefaultValue(View.Sound, ParamName, DefaultValue))
			{
				DefaultValue = Found->InitValue;
			}

			bAdded |= View.Store->AddParameter(ParamName, Found->Info, Found->BagDesc, DefaultValue);
		}

		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		if (bAdded && PropertyUtilitiesWeak.IsValid())
		{
			PropertyUtilitiesWeak.Pin()->RequestForceRefresh();
		}
	}

	void FGeneratorSourceContextCustomization::OnRemoveParameter(FName SanitizedBagName)
	{
		if (!HasValidContextHandle() || SanitizedBagName.IsNone())
		{
			return;
		}

		FScopedTransaction Transaction(LOCTEXT("RemoveParameterTransaction", "Remove Parameter"));
		StructPropertyHandle->NotifyPreChange();

		bool bRemoved = false;
		for (const FContextView& View : GetContextViews())
		{
			bRemoved |= View.Store->RemoveParameter(SanitizedBagName);
		}

		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		if (bRemoved && PropertyUtilitiesWeak.IsValid())
		{
			PropertyUtilitiesWeak.Pin()->RequestForceRefresh();
		}
	}

	bool FGeneratorSourceContextCustomization::IsResetToDefaultVisible(FName SanitizedBagName)
	{
		using namespace SourceParameterRows;

		if (SanitizedBagName.IsNone())
		{
			return false;
		}

		for (const FContextView& View : GetContextViews())
		{
			// ResolveDefaultValue queries the Sound asset by its unsanitized parameter name;
			// look it up via the persisted entry instead of round-tripping the sanitized form.
			const FSourceParameterInfo* Info = View.Store->FindParameterInfo(SanitizedBagName);
			if (!Info)
			{
				continue;
			}

			FAudioParameter DefaultValue;
			if (!FGeneratorSourceParameterStore::ResolveDefaultValue(View.Sound, Info->ParameterName, DefaultValue))
			{
				continue;
			}

			if (IsBagValueDifferentFromDefault(View.Store->GetConstParameters(), SanitizedBagName, DefaultValue))
			{
				return true;
			}
		}
		return false;
	}

	void FGeneratorSourceContextCustomization::OnResetToDefault(FName SanitizedBagName)
	{
		using namespace SourceParameterRows;

		if (!HasValidContextHandle() || SanitizedBagName.IsNone())
		{
			return;
		}

		FScopedTransaction Transaction(LOCTEXT("ResetParameterTransaction", "Reset Parameter to Default"));
		StructPropertyHandle->NotifyPreChange();

		for (const FContextView& View : GetContextViews())
		{
			const FSourceParameterInfo* Info = View.Store->FindParameterInfo(SanitizedBagName);
			if (!Info)
			{
				continue;
			}

			FAudioParameter DefaultValue;
			if (!FGeneratorSourceParameterStore::ResolveDefaultValue(View.Sound, Info->ParameterName, DefaultValue))
			{
				continue;
			}

			ApplyDefaultToBag(View.Store->GetParameters(), SanitizedBagName, DefaultValue);
		}

		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
	}
} // namespace UE::Subsonic::Editor
#undef LOCTEXT_NAMESPACE
