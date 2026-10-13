// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicGeneratorSourceContextCustomization.h"

#include "AudioParameter.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IPropertyUtilities.h"
#include "Misc/Attribute.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "SGeneratorSourceParameterMenu.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicSourceParameterRows.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "Widgets/SNullWidget.h"

#define LOCTEXT_NAMESPACE "GeneratorSourceContextCustomization"


namespace UE::Subsonic::Editor
{
	namespace GeneratorSourceContextCustomizationPrivate
	{
		// Metadata on the owning property naming the one Sound class (a path) the store applies to, for an owner
		// that plays any other Sound with parameters of its own. The store shows only while the Sound is of it.
		const FName SourceParametersSoundClassName = "SourceParametersSoundClass";
	} // namespace GeneratorSourceContextCustomizationPrivate

	TSharedRef<IPropertyTypeCustomization> FGeneratorSourceContextCustomization::MakeInstance()
	{
		return MakeShareable(new FGeneratorSourceContextCustomization());
	}

	void FGeneratorSourceContextCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils)
	{
		StructPropertyHandle = PropertyHandle;
		PropertyUtilitiesWeak = Utils.GetPropertyUtilities();

		SoundHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FGeneratorSourceContext, Sound));
		SourceParametersHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FGeneratorSourceContext, SourceParameters));

		if (SoundHandle.IsValid())
		{
			SoundHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateSP(this, &FGeneratorSourceContextCustomization::OnSoundChanged));
		}

		HeaderRow.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		];
	}

	void FGeneratorSourceContextCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils)
	{
		using namespace SourceParameterRows;

		// Sound picker: use the default property row for USoundWave asset selection.
		if (SoundHandle.IsValid())
		{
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

	TSharedRef<SWidget> FGeneratorSourceContextCustomization::BuildSetParameterMenu()
	{
		if (!HasValidContextHandle())
		{
			return SNullWidget::NullWidget;
		}

		void* RawPtr = nullptr;
		if (StructPropertyHandle->GetValueData(RawPtr) != FPropertyAccess::Success || !RawPtr)
		{
			return SNullWidget::NullWidget;
		}

		const FGeneratorSourceContext* Context = static_cast<const FGeneratorSourceContext*>(RawPtr);

		return SNew(SGeneratorSourceParameterMenu)
			.GroupedCandidates(SourceParameterRows::FilterHiddenParameters(StructPropertyHandle, Context->GetAvailableParameters()))
			.OnParameterSelected(SGeneratorSourceParameterMenu::FOnParameterSelected::CreateSP(
				this, &FGeneratorSourceContextCustomization::OnSetParameter));
	}

	bool FGeneratorSourceContextCustomization::CanSetParameter()
	{
		// This runs every frame as the combo button's enabled attribute.
		if (!HasValidContextHandle())
		{
			return false;
		}

		void* RawPtr = nullptr;
		if (StructPropertyHandle->GetValueData(RawPtr) != FPropertyAccess::Success || !RawPtr)
		{
			return false;
		}

		const FGeneratorSourceContext* Context = static_cast<const FGeneratorSourceContext*>(RawPtr);
		return !SourceParameterRows::FilterHiddenParameters(StructPropertyHandle, Context->GetAvailableParameters()).IsEmpty();
	}

	bool FGeneratorSourceContextCustomization::AreSourceParametersShown() const
	{
		const FString& SoundClassPath = StructPropertyHandle->GetMetaData(GeneratorSourceContextCustomizationPrivate::SourceParametersSoundClassName);
		if (SoundClassPath.IsEmpty())
		{
			return true;
		}

		const UClass* SoundClass = UClass::TryFindTypeSlow<UClass>(SoundClassPath);
		UObject* Sound = nullptr;
		return SoundClass && SoundHandle.IsValid() && SoundHandle->GetValue(Sound) == FPropertyAccess::Success && Sound && Sound->IsA(SoundClass);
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

		TArray<void*> RawData;
		StructPropertyHandle->AccessRawData(RawData);
		bool bRebuilt = false;
		for (void* RawPtr : RawData)
		{
			if (FGeneratorSourceContext* Context = static_cast<FGeneratorSourceContext*>(RawPtr))
			{
				bRebuilt |= Context->RemoveStaleParameters();
			}
		}

		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);

		// With SourceParametersSoundClass, the new Sound may also show or hide the store.
		const bool bMayToggleStore = !StructPropertyHandle->GetMetaData(GeneratorSourceContextCustomizationPrivate::SourceParametersSoundClassName).IsEmpty();
		if ((bRebuilt || bMayToggleStore) && PropertyUtilitiesWeak.IsValid())
		{
			PropertyUtilitiesWeak.Pin()->RequestForceRefresh();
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

		TArray<void*> RawData;
		StructPropertyHandle->AccessRawData(RawData);
		bool bAdded = false;
		for (void* RawPtr : RawData)
		{
			FGeneratorSourceContext* Context = static_cast<FGeneratorSourceContext*>(RawPtr);
			if (!Context)
			{
				continue;
			}

			FGeneratorSourceParameterStore& Store = Context->SourceParameters;

			// Locate the candidate within this instance's available set (metadata + descriptor).
			const TMap<FName, TArray<FAvailableSourceParameter>> Available = Context->GetAvailableParameters();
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
			if (!Context->ResolveDefaultValue(ParamName, DefaultValue))
			{
				DefaultValue = Found->InitValue;
			}

			bAdded |= Store.AddParameter(ParamName, Found->Info, Found->BagDesc, DefaultValue);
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

		TArray<void*> RawData;
		StructPropertyHandle->AccessRawData(RawData);
		bool bRemoved = false;
		for (void* RawPtr : RawData)
		{
			FGeneratorSourceContext* Context = static_cast<FGeneratorSourceContext*>(RawPtr);
			if (!Context)
			{
				continue;
			}

			bRemoved |= Context->SourceParameters.RemoveParameter(SanitizedBagName);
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

		if (!HasValidContextHandle() || SanitizedBagName.IsNone())
		{
			return false;
		}

		TArray<void*> RawData;
		StructPropertyHandle->AccessRawData(RawData);
		for (void* RawPtr : RawData)
		{
			const FGeneratorSourceContext* Context = static_cast<const FGeneratorSourceContext*>(RawPtr);
			if (!Context)
			{
				continue;
			}

			// ResolveDefaultValue queries the Sound asset by its unsanitized parameter name;
			// look it up via the persisted entry instead of round-tripping the sanitized form.
			const FSourceParameterInfo* Info = Context->SourceParameters.FindParameterInfo(SanitizedBagName);
			if (!Info)
			{
				continue;
			}

			FAudioParameter DefaultValue;
			if (!Context->ResolveDefaultValue(Info->ParameterName, DefaultValue))
			{
				continue;
			}

			if (IsBagValueDifferentFromDefault(Context->SourceParameters.GetConstParameters(), SanitizedBagName, DefaultValue))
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

		TArray<void*> RawData;
		StructPropertyHandle->AccessRawData(RawData);
		for (void* RawPtr : RawData)
		{
			FGeneratorSourceContext* Context = static_cast<FGeneratorSourceContext*>(RawPtr);
			if (!Context)
			{
				continue;
			}

			const FSourceParameterInfo* Info = Context->SourceParameters.FindParameterInfo(SanitizedBagName);
			if (!Info)
			{
				continue;
			}

			FAudioParameter DefaultValue;
			if (!Context->ResolveDefaultValue(Info->ParameterName, DefaultValue))
			{
				continue;
			}

			ApplyDefaultToBag(Context->SourceParameters.GetParameters(), SanitizedBagName, DefaultValue);
		}

		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
	}
} // namespace UE::Subsonic::Editor
#undef LOCTEXT_NAMESPACE
