// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicGeneratorSourceContextCustomization.h"

#include "Algo/AnyOf.h"
#include "AssetRegistry/AssetData.h"
#include "AudioParameter.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "InstancedStructDetails.h"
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
#include "SubsonicSoundContainer.h"
#include "SubsonicSourceParameterRows.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"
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

		// A selector picks only exact SoundWaves.
		bool ShouldFilterSelectorAsset(const FAssetData& Asset)
		{
			return !PlayActionCardModel::IsWaveAsset(Asset);
		}

		// The members of the UStruct the instanced struct at InstancedHandle holds: those named by FieldNames, in that
		// order, or every one while FieldNames is empty. None while it holds nothing. Rebuilds the handle's children over
		// the UStruct it holds now, as the Inspector does for an action (see SubsonicEventCollectionViews.cpp).
		TArray<TSharedRef<IPropertyHandle>> GetInstancedStructFields(const TSharedRef<IPropertyHandle>& InstancedHandle, TConstArrayView<FName> FieldNames = {})
		{
			InstancedHandle->RemoveChildren();
			const TArray<TSharedPtr<IPropertyHandle>> Members = InstancedHandle->AddChildStructure(MakeShared<FInstancedStructProvider>(InstancedHandle));

			TArray<TSharedRef<IPropertyHandle>> Fields;
			if (FieldNames.IsEmpty())
			{
				for (const TSharedPtr<IPropertyHandle>& Member : Members)
				{
					if (Member.IsValid())
					{
						Fields.Add(Member.ToSharedRef());
					}
				}
				return Fields;
			}

			for (const FName FieldName : FieldNames)
			{
				for (const TSharedPtr<IPropertyHandle>& Member : Members)
				{
					if (Member.IsValid() && Member->GetProperty() && Member->GetProperty()->GetFName() == FieldName)
					{
						Fields.Add(Member.ToSharedRef());
						break;
					}
				}
			}
			return Fields;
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
		ThumbnailPool = Utils.GetThumbnailPool();

		const FStructProperty* StructProperty = CastField<FStructProperty>(PropertyHandle->GetProperty());
		bIsPlayContext = StructProperty && StructProperty->Struct == FGeneratorSourcePlayContext::StaticStruct();

		const FSimpleDelegate OnSoundChangedDelegate = FSimpleDelegate::CreateSP(this, &FGeneratorSourceContextCustomization::OnSoundChanged);
		if (bIsPlayContext)
		{
			if (const TSharedPtr<IPropertyHandle> SoundsHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FGeneratorSourcePlayContext, Sounds)))
			{
				ContainerMetadataHandle = SoundsHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FSoundContainer, ContainerMetadata));
				LoadBehaviorHandle = SoundsHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FSoundContainer, LoadBehavior));
				SoundHandle = SoundsHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FSoundContainer, SoundData));
				SoundModeHandle = SoundsHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FSoundContainer, Mode));
			}
			SourceParametersHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FGeneratorSourcePlayContext, SourceParameters));

			// The entries' values are children of the array too, so only the array's own changes, a mode change and each
			// wave's (bound as its row is built) rebuild the rows.
			if (SoundHandle.IsValid())
			{
				SoundHandle->SetOnPropertyValueChanged(OnSoundChangedDelegate);
			}
			if (SoundModeHandle.IsValid())
			{
				SoundModeHandle->SetOnPropertyValueChanged(OnSoundChangedDelegate);
			}
		}
		else
		{
			SoundHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FGeneratorSourceContext, Sound));
			SourceParametersHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FGeneratorSourceContext, SourceParameters));
			if (SoundHandle.IsValid())
			{
				SoundHandle->SetOnPropertyValueChanged(OnSoundChangedDelegate);
				SoundHandle->SetOnChildPropertyValueChanged(OnSoundChangedDelegate);
			}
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

		if (LoadBehaviorHandle.IsValid())
		{
			ChildBuilder.AddProperty(LoadBehaviorHandle.ToSharedRef());
		}

		// The mode's own settings, such as a selector's rule, show under it.
		if (SoundModeHandle.IsValid())
		{
			ChildBuilder.AddProperty(SoundModeHandle.ToSharedRef());
		}

		if (!SoundHandle.IsValid())
		{
			return;
		}

		// The rows follow the mode as it stood when they were built; OnSoundChanged rebuilds them.
		const TArray<FContextView> ContextViews = GetContextViews();
		const bool bIsSelector = !ContextViews.IsEmpty() && ContextViews[0].PlayContext && ContextViews[0].PlayContext->IsSoundMode<FSoundContainerMode_Selector>();

		// The picker and the Waves array each fit one kind of mode, and either writes to every selected action, so with
		// Sound mode and a selector both selected only the container's settings show.
		const bool bModesDiffer = Algo::AnyOf(ContextViews, [bIsSelector](const FContextView& View)
		{
			return !View.PlayContext || View.PlayContext->IsSoundMode<FSoundContainerMode_Selector>() != bIsSelector;
		});
		if (bModesDiffer)
		{
			return;
		}

		if (bIsSelector)
		{
			// The values every wave plays with, then each wave with its own, which stack on them.
			if (ContainerMetadataHandle.IsValid())
			{
				for (const TSharedRef<IPropertyHandle>& Field : GetInstancedStructFields(ContainerMetadataHandle.ToSharedRef()))
				{
					ChildBuilder.AddProperty(Field);
				}
			}

			const TSharedRef<FDetailArrayBuilder> WavesBuilder = MakeShared<FDetailArrayBuilder>(SoundHandle.ToSharedRef());
			WavesBuilder->SetDisplayName(LOCTEXT("WavesRowName", "Waves"));
			WavesBuilder->OnGenerateArrayElementWidget(FOnGenerateArrayElementWidget::CreateSP(this, &FGeneratorSourceContextCustomization::OnGenerateWaveEntry));
			ChildBuilder.AddCustomBuilder(WavesBuilder);
			return;
		}

		// One picker in place of the array, so Sound mode never holds a second entry. While the first entry exists its
		// wave is the row's property, which keeps the binding extension that lets a parameter drive the Sound.
		const TSharedPtr<IPropertyHandleArray> SoundsArray = SoundHandle->AsArray();
		uint32 NumSounds = 0;
		const TSharedPtr<IPropertyHandle> FirstEntry = SoundsArray.IsValid() && SoundsArray->GetNumElements(NumSounds) == FPropertyAccess::Success && NumSounds > 0
			? SoundsArray->GetElement(0)
			: TSharedPtr<IPropertyHandle>();
		const TSharedPtr<IPropertyHandle> FirstWave = FirstEntry.IsValid() ? FirstEntry->GetChildHandle(GET_MEMBER_NAME_CHECKED(FSoundContainerEntry, SoundWave)) : nullptr;
		if (FirstWave.IsValid())
		{
			FirstWave->SetOnPropertyValueChanged(FSimpleDelegate::CreateSP(this, &FGeneratorSourceContextCustomization::OnSoundChanged));
		}

		const FText SoundRowName = LOCTEXT("SoundRowName", "Sound");
		TSharedRef<SWidget> Picker = SNew(SObjectPropertyEntryBox)
			.AllowedClass(USoundWave::StaticClass())
			.AllowClear(true)
			.DisplayThumbnail(false)
			.ObjectPath_Lambda([this]()
			{
				// The path rather than the loaded Sound, as this runs every frame.
				const TArray<FContextView> Views = GetContextViews(false /* bLoadSounds */);
				const FGeneratorSourcePlayContext* PlayContext = Views.IsEmpty() ? nullptr : Views[0].PlayContext;
				return PlayContext && !PlayContext->Sounds.SoundData.IsEmpty() ? PlayContext->Sounds.SoundData[0].SoundWave.ToSoftObjectPath().ToString() : FString();
			})
			.OnObjectChanged(this, &FGeneratorSourceContextCustomization::OnSoundPicked)
			.OnShouldFilterAsset_Static(&ShouldFilterSoundAsset)
			.ThumbnailPool(Utils.GetThumbnailPool());

		FDetailWidgetRow& Row = FirstWave.IsValid()
			? ChildBuilder.AddProperty(FirstWave.ToSharedRef()).CustomWidget()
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

		// Sound mode plays the shared level, pitch and filters, and its one entry's window, fades and release. The entry's
		// own level, pitch and filters stack only in a selector, so they stay out.
		const TAttribute<EVisibility> ValuesVisibility = TAttribute<EVisibility>::CreateSP(this, &FGeneratorSourceContextCustomization::GetSoundModeValuesVisibility);
		if (ContainerMetadataHandle.IsValid())
		{
			for (const TSharedRef<IPropertyHandle>& Field : GetInstancedStructFields(ContainerMetadataHandle.ToSharedRef()))
			{
				ChildBuilder.AddProperty(Field).Visibility(ValuesVisibility);
			}
		}

		const TSharedPtr<IPropertyHandle> FirstMetadata = FirstEntry.IsValid() ? FirstEntry->GetChildHandle(GET_MEMBER_NAME_CHECKED(FSoundContainerEntry, Metadata)) : nullptr;
		if (FirstMetadata.IsValid())
		{
			const FName EntryFieldNames[] =
			{
				GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackMetadata, StartTime),
				GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackMetadata, StopTime),
				GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackMetadata, AttackTime),
				GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackMetadata, DecayTime),
				GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackMetadata, ReleaseTime)
			};
			for (const TSharedRef<IPropertyHandle>& Field : GetInstancedStructFields(FirstMetadata.ToSharedRef(), EntryFieldNames))
			{
				ChildBuilder.AddProperty(Field).Visibility(ValuesVisibility);
			}
		}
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
		const TArray<FContextView> Views = GetContextViews(false /* bLoadSounds */);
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

	TArray<FGeneratorSourceContextCustomization::FContextView> FGeneratorSourceContextCustomization::GetContextViews(bool bLoadSounds) const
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
				const TArray<FSoundContainerEntry>& Entries = PlayContext->Sounds.SoundData;
				USoundWave* Sound = bLoadSounds
					? PlayContext->GetSound()
					: (PlayContext->IsSoundMode<FSoundContainerMode_Sound>() && !Entries.IsEmpty() ? Entries[0].SoundWave.Get() : nullptr);
				Views.Add({ .Store = &PlayContext->SourceParameters, .Sound = Sound, .PlayContext = PlayContext });
			}
			else
			{
				FGeneratorSourceContext* Context = static_cast<FGeneratorSourceContext*>(RawPtr);
				Views.Add({ .Store = &Context->SourceParameters, .Sound = Context->Sound });
			}
		}

		return Views;
	}

	EVisibility FGeneratorSourceContextCustomization::GetSoundModeValuesVisibility() const
	{
		const bool bAnyMetaSound = Algo::AnyOf(GetContextViews(false /* bLoadSounds */), [](const FContextView& View)
		{
			return View.Sound && PlayActionCardModel::ResolveSoundKind(View.Sound) != PlayActionCardModel::ESoundKind::Wave;
		});
		return bAnyMetaSound ? EVisibility::Collapsed : EVisibility::Visible;
	}

	bool FGeneratorSourceContextCustomization::HasValidContextHandle() const
	{
		return StructPropertyHandle.IsValid() && StructPropertyHandle->IsValidHandle();
	}

	void FGeneratorSourceContextCustomization::OnGenerateWaveEntry(TSharedRef<IPropertyHandle> EntryHandle, int32 Index, IDetailChildrenBuilder& ChildBuilder)
	{
		using namespace GeneratorSourceContextCustomizationPrivate;

		const TSharedPtr<IPropertyHandle> WaveHandle = EntryHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FSoundContainerEntry, SoundWave));
		if (!WaveHandle.IsValid())
		{
			ChildBuilder.AddProperty(EntryHandle);
			return;
		}

		WaveHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateSP(this, &FGeneratorSourceContextCustomization::OnSoundChanged));

		// The group's header is the wave's row, which keeps the binding extension that lets a parameter drive the wave. It
		// carries no insert, delete or duplicate button: bindings name entries by index, and only the card's Remove Wave
		// moves the bindings of the entries after one it removes.
		IDetailGroup& Group = ChildBuilder.AddGroup(FName(*FString::Printf(TEXT("Wave%d"), Index)), FText::Format(LOCTEXT("WaveEntryName", "Wave {0}"), Index));
		Group.HeaderProperty(WaveHandle.ToSharedRef())
			.CustomWidget()
			.NameContent()
			[
				EntryHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(250.0f)
			[
				SNew(SObjectPropertyEntryBox)
				.PropertyHandle(WaveHandle)
				.AllowedClass(USoundWave::StaticClass())
				.AllowClear(true)
				.DisplayThumbnail(false)
				.OnShouldFilterAsset_Static(&ShouldFilterSelectorAsset)
				.ThumbnailPool(ThumbnailPool)
			];

		// The entry's window, fades and release, and the level, pitch and filters that stack on the shared ones.
		if (const TSharedPtr<IPropertyHandle> MetadataHandle = EntryHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FSoundContainerEntry, Metadata)))
		{
			for (const TSharedRef<IPropertyHandle>& Field : GetInstancedStructFields(MetadataHandle.ToSharedRef()))
			{
				Group.AddPropertyRow(Field);
			}
		}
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
			// An entry added in the array has no values yet, and a selector keeps only the waves it picks.
			if (View.PlayContext)
			{
				View.PlayContext->ConformSoundsToMode();
			}

			// As the owning action's OnPostLoad does: a MetaSound reports its graph's inputs only once initialized, and
			// pruning against a partial set would drop entries it still exposes. Conforming keeps Sound mode's one Sound.
			if (View.Sound)
			{
				View.Sound->InitResources();
			}
			bRebuilt |= View.Store->RemoveStaleParameters(View.Sound);
		}

		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);

		// With SourceParametersSoundClass, the new Sound may also show or hide the store, and Play Source's rows follow its
		// mode and entries.
		const bool bMayChangeRows = bIsPlayContext || !StructPropertyHandle->GetMetaData(GeneratorSourceContextCustomizationPrivate::SourceParametersSoundClassName).IsEmpty();
		if ((bRebuilt || bMayChangeRows) && PropertyUtilitiesWeak.IsValid())
		{
			PropertyUtilitiesWeak.Pin()->RequestForceRefresh();
		}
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
		const bool bAddsEntry = SoundsArray->GetNumElements(NumSounds) == FPropertyAccess::Success && NumSounds == 0;
		if (bAddsEntry)
		{
			if (!Asset.IsValid())
			{
				return;
			}

			SoundsArray->AddItem();
		}

		const TSharedPtr<IPropertyHandle> FirstEntry = SoundsArray->GetElement(0);
		const TSharedPtr<IPropertyHandle> FirstWave = FirstEntry.IsValid() ? FirstEntry->GetChildHandle(GET_MEMBER_NAME_CHECKED(FSoundContainerEntry, SoundWave)) : nullptr;
		if (FirstWave.IsValid())
		{
			FirstWave->SetValue(Asset);
		}

		// An entry added here has no change delegate on its wave yet.
		if (bAddsEntry)
		{
			OnSoundChanged();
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

		// This runs every frame as the reset button's visibility.
		for (const FContextView& View : GetContextViews(false /* bLoadSounds */))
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
