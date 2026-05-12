// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicGeneratorSourceContextCustomization.h"

#include "AudioParameter.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "IPropertyTypeCustomization.h"
#include "IPropertyUtilities.h"
#include "Input/Reply.h"
#include "Misc/Attribute.h"
#include "PropertyBagDetails.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "SGeneratorSourceParameterMenu.h"
#include "Styling/AppStyle.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "UObject/NameTypes.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "GeneratorSourceContextCustomization"


namespace UE::Subsonic::Editor
{
	namespace GeneratorSourceContextPrivate
	{
		// Default group name used for sort ordering and menu pinning. Spelled identically to the engine
		// constants in SubsonicGeneratorSourceParameterStore.cpp.
		static const FLazyName DefaultGroupName("Default");

		// Writes DefaultValue into OutBag using the setter that matches the bag descriptor's
		// type. Bag descriptors are stored under SanitizePropertyName(ParamName) (interface
		// inputs like "MIDI.NoteNumber" become "MIDI_NoteNumber"), so the setters must look
		// up by the sanitized name; the descriptor's ValueType (rather than DefaultValue's
		// ParamType) is the source of truth -- see FindDescBySanitizedName for rationale.
		void ApplyDefaultToBag(FInstancedPropertyBag& OutBag, const FAudioParameter& DefaultValue)
		{
			const FName SanitizedName = FInstancedPropertyBag::SanitizePropertyName(DefaultValue.ParamName);

			if (const UPropertyBag* Struct = OutBag.GetPropertyBagStruct())
			{
				if (const FPropertyBagPropertyDesc* Desc = Struct->FindPropertyDescByName(SanitizedName))
				{
					switch (Desc->ValueType)
					{
						case EPropertyBagPropertyType::Float:
							OutBag.SetValueFloat(SanitizedName, DefaultValue.FloatParam);
							break;
						case EPropertyBagPropertyType::Int32:
							OutBag.SetValueInt32(SanitizedName, DefaultValue.IntParam);
							break;
						case EPropertyBagPropertyType::Bool:
							OutBag.SetValueBool(SanitizedName, DefaultValue.BoolParam);
							break;
						case EPropertyBagPropertyType::String:
							OutBag.SetValueString(SanitizedName, DefaultValue.StringParam);
							break;
						case EPropertyBagPropertyType::Object:
							OutBag.SetValueObject(SanitizedName, DefaultValue.ObjectParam);
							break;
						default:
							break;
					}
				}
			}
		}

		// Returns true when Bag's current value for ParamName differs from the supplied default.
		// Drives the reset-to-default arrow visibility. Switches on the bag descriptor's
		// ValueType -- see FindDescBySanitizedName for why ParamType is not used.
		bool IsBagValueDifferentFromDefault(const FInstancedPropertyBag& Bag, FName ParamName, const FAudioParameter& DefaultValue)
		{
			const FName SanitizedName = FInstancedPropertyBag::SanitizePropertyName(ParamName);
			if (const UPropertyBag* Struct = Bag.GetPropertyBagStruct())
			{
				if (const FPropertyBagPropertyDesc* Desc = Struct->FindPropertyDescByName(SanitizedName))
				{
					switch (Desc->ValueType)
					{
						case EPropertyBagPropertyType::Float:
						{
							TValueOrError<float, EPropertyBagResult> Current = Bag.GetValueFloat(SanitizedName);
							return !Current.IsValid() || !FMath::IsNearlyEqual(Current.GetValue(), DefaultValue.FloatParam);
						}
						case EPropertyBagPropertyType::Int32:
						{
							TValueOrError<int32, EPropertyBagResult> Current = Bag.GetValueInt32(SanitizedName);
							return !Current.IsValid() || Current.GetValue() != DefaultValue.IntParam;
						}
						case EPropertyBagPropertyType::Bool:
						{
							TValueOrError<bool, EPropertyBagResult> Current = Bag.GetValueBool(SanitizedName);
							return !Current.IsValid() || Current.GetValue() != DefaultValue.BoolParam;
						}
						case EPropertyBagPropertyType::String:
						{
							TValueOrError<FString, EPropertyBagResult> Current = Bag.GetValueString(SanitizedName);
							return !Current.IsValid() || Current.GetValue() != DefaultValue.StringParam;
						}
						case EPropertyBagPropertyType::Object:
						{
							TValueOrError<UObject*, EPropertyBagResult> Current = Bag.GetValueObject(SanitizedName);
							return !Current.IsValid() || Current.GetValue() != DefaultValue.ObjectParam;
						}
						default:
							return false;
					}
				}
			}

			return false;
		}

		// Node builder for the FGeneratorSourceParameterStore::Parameters bag. Doubles as the
		// "Set Parameter" collapsible header: GenerateHeaderRowContent emits the label + combo
		// button, and AddChildRows lays out the per-parameter rows under it (flat for parameters
		// with no namespace, nested expandable groups for namespaced parameters). The bag's
		// FInstancedPropertyBag child handles are materialized by FPropertyBagInstanceDataDetails
		// and routed through AddChildRows so display name/tool icons can override (ex. delete, reset-to-default)
		class FSourceParameterBagDetails : public FPropertyBagInstanceDataDetails
		{
		public:
			// Aggregate of every per-instance dependency the bag-details builder needs.
			// Mirrors the parent class's FConstructParams pattern so the call site can use
			// designated-initializer syntax.
			struct FConstructParams
			{
				TSharedPtr<IPropertyHandle> BagStructProperty;
				TSharedPtr<IPropertyHandle> SourceParametersHandle;
				TSharedPtr<IPropertyUtilities> PropUtils;
				TWeakPtr<FGeneratorSourceContextCustomization> CustomizationWeak;
				FOnGetContent OnGetMenuContent;
				TAttribute<bool> IsMenuEnabled;
				FSlateFontInfo HeaderFont;
			};

			explicit FSourceParameterBagDetails(FConstructParams InParams)
				: FPropertyBagInstanceDataDetails(InParams.BagStructProperty, InParams.PropUtils, /*bInFixedLayout=*/true, /*bInAllowContainers=*/true)
				, SourceParametersHandleWeak(MoveTemp(InParams.SourceParametersHandle))
				, CustomizationWeak(MoveTemp(InParams.CustomizationWeak))
				, OnGetMenuContent(MoveTemp(InParams.OnGetMenuContent))
				, IsMenuEnabled(MoveTemp(InParams.IsMenuEnabled))
				, HeaderFont(MoveTemp(InParams.HeaderFont))
			{
			}

			virtual void GenerateHeaderRowContent(FDetailWidgetRow& NodeRow) override
			{
				NodeRow
					.FilterString(LOCTEXT("ParametersFilterText", "Parameters"))
					.NameContent()
					[
						SNew(STextBlock)
						.Font(HeaderFont)
						.Text(LOCTEXT("ParametersLabel", "Parameters"))
						.ToolTipText(LOCTEXT("ParametersTooltip", "Parameter values to set associated with the parent source's sound."))
					]
					.ValueContent()
					[
						SNew(SComboButton)
						.OnGetMenuContent(OnGetMenuContent)
						.IsEnabled(IsMenuEnabled)
						.ButtonContent()
						[
							SNew(STextBlock)
							.Font(HeaderFont)
							.Text(LOCTEXT("SetParameterButtonText", "Set Parameter..."))
							.ToolTipText(LOCTEXT("SetParametersTooltip", "Add a parameter to set associated with the source's sound."))
						]
					];
			}

			virtual void AddChildRows(IDetailChildrenBuilder& ChildBuilder, const TArray<TSharedPtr<IPropertyHandle>>& ChildProperties) override
			{
				const TSharedPtr<IPropertyHandle> SourceParametersHandle = SourceParametersHandleWeak.Pin();
				const TSharedPtr<FGeneratorSourceContextCustomization> Customization = CustomizationWeak.Pin();
				if (!SourceParametersHandle.IsValid() || !Customization.IsValid())
				{
					return;
				}

				void* StorePtr = nullptr;
				if (SourceParametersHandle->GetValueData(StorePtr) != FPropertyAccess::Success || !StorePtr)
				{
					return;
				}
				const FGeneratorSourceParameterStore* Store = static_cast<const FGeneratorSourceParameterStore*>(StorePtr);

				const TMap<FName, FSourceParameterInfo>& AllInfo = Store->GetAllParameterInfo();

				// AllInfo is keyed by the original (unsanitized) parameter name; child handles expose
				// the sanitized FProperty name. Build a lookup keyed on the sanitized name so we can
				// match each incoming handle back to its group metadata.
				struct FPerParamInfo
				{
					FName OriginalParamName;
					const FSourceParameterInfo* Info;
				};
				TMap<FName, FPerParamInfo> SanitizedToInfo;
				SanitizedToInfo.Reserve(AllInfo.Num());
				for (const TPair<FName, FSourceParameterInfo>& Pair : AllInfo)
				{
					const FName SanitizedName = FInstancedPropertyBag::SanitizePropertyName(Pair.Key);
					SanitizedToInfo.Add(SanitizedName, { Pair.Key, &Pair.Value });
				}

				// Group by group name (Default, Graph Inputs, interface name).
				TMap<FName, TArray<TSharedPtr<IPropertyHandle>>> Grouped;
				for (const TSharedPtr<IPropertyHandle>& ChildHandle : ChildProperties)
				{
					if (!ChildHandle.IsValid() || !ChildHandle->GetProperty())
					{
						continue;
					}

					if (const FPerParamInfo* Entry = SanitizedToInfo.Find(ChildHandle->GetProperty()->GetFName()))
					{
						Grouped.FindOrAdd(Entry->Info->InterfaceName).Add(ChildHandle);
					}
				}

				// Sort each group by SortOrderIndex.
				for (TPair<FName, TArray<TSharedPtr<IPropertyHandle>>>& GroupPair : Grouped)
				{
					GroupPair.Value.Sort([&SanitizedToInfo](const TSharedPtr<IPropertyHandle>& Left, const TSharedPtr<IPropertyHandle>& Right)
					{
						const FPerParamInfo* LeftEntry = SanitizedToInfo.Find(Left->GetProperty()->GetFName());
						const FPerParamInfo* RightEntry = SanitizedToInfo.Find(Right->GetProperty()->GetFName());
						return LeftEntry && RightEntry && LeftEntry->Info->SortOrderIndex < RightEntry->Info->SortOrderIndex;
					});
				}

				// Order group emission: Default first, then everything else lexically.
				TArray<FName> GroupOrder;
				Grouped.GetKeys(GroupOrder);
				GroupOrder.Sort([](const FName& Left, const FName& Right)
				{
					if (Left == DefaultGroupName && Right != DefaultGroupName)
					{
						return true;
					}
					if (Right == DefaultGroupName && Left != DefaultGroupName)
					{
						return false;
					}
					return Left.LexicalLess(Right);
				});

				// Configures one already-added row with the display name, tooltip, reset-to-default,
				// and trash-icon overrides. Shared by the flat-group and interface-group code paths.
				auto DecorateRow = [&Customization](IDetailPropertyRow& Row, const FPerParamInfo& Entry)
				{
					const FText DisplayName = Entry.Info->DisplayName.IsEmpty()
						? FText::FromName(Entry.OriginalParamName)
						: Entry.Info->DisplayName;
					const FName OriginalParamName = Entry.OriginalParamName;

					Row.DisplayName(DisplayName)
						.ToolTip(Entry.Info->Description);

					Row.OverrideResetToDefault(FResetToDefaultOverride::Create(
						FIsResetToDefaultVisible::CreateSP(
							Customization.ToSharedRef(),
							&FGeneratorSourceContextCustomization::IsResetToDefaultVisible,
							OriginalParamName),
						FResetToDefaultHandler::CreateSP(
							Customization.ToSharedRef(),
							&FGeneratorSourceContextCustomization::OnResetToDefault,
							OriginalParamName)));

					// Preserve the default name/value widgets and place the trash button directly
					// beside the value. The row's ExtensionContent slot is not rendered in every
					// container, so inlining the button in ValueContent guarantees it shows up.
					TSharedPtr<SWidget> NameWidget;
					TSharedPtr<SWidget> ValueWidget;
					Row.GetDefaultWidgets(NameWidget, ValueWidget);

					Row.CustomWidget(/*bShowChildren=*/true)
						.NameContent()
						[
							NameWidget.ToSharedRef()
						]
						.ValueContent()
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
								.FillWidth(1.0f)
								.VAlign(VAlign_Center)
								[
									ValueWidget.ToSharedRef()
								]
							+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
								[
									SNew(SButton)
									.ButtonStyle(FAppStyle::Get(), "SimpleButton")
									.ToolTipText(LOCTEXT("RemoveParamTooltip", "Remove this parameter"))
									.OnClicked(FOnClicked::CreateSP(
										Customization.ToSharedRef(),
										&FGeneratorSourceContextCustomization::OnRemoveParameterClicked,
										OriginalParamName))
									.ContentPadding(0.0f)
									[
										SNew(SImage)
										.Image(FAppStyle::GetBrush("Icons.Delete"))
										.ColorAndOpacity(FSlateColor::UseForeground())
									]
								]
						];
				};

				for (const FName& GroupName : GroupOrder)
				{
					TConstArrayView<TSharedPtr<IPropertyHandle>> Handles = Grouped[GroupName];

					if (GroupName == DefaultGroupName)
					{
						// Default and Graph Inputs render flat: rows attach directly to the root
						// children builder with no collapsible category header.
						for (const TSharedPtr<IPropertyHandle>& ParamHandle : Handles)
						{
							const FPerParamInfo* Entry = SanitizedToInfo.Find(ParamHandle->GetProperty()->GetFName());
							if (!Entry)
							{
								continue;
							}
							DecorateRow(ChildBuilder.AddProperty(ParamHandle.ToSharedRef()), *Entry);
						}
						continue;
					}

					// Interface groups keep their collapsible category header.
					constexpr bool bStartExpanded = true;
					IDetailGroup& InterfaceGroup = ChildBuilder.AddGroup(GroupName, FText::FromName(GroupName), bStartExpanded);
					InterfaceGroup.SetDisplayMode(EDetailGroupDisplayMode::Category);

					for (const TSharedPtr<IPropertyHandle>& ParamHandle : Handles)
					{
						const FPerParamInfo* Entry = SanitizedToInfo.Find(ParamHandle->GetProperty()->GetFName());
						if (!Entry)
						{
							continue;
						}
						DecorateRow(InterfaceGroup.AddPropertyRow(ParamHandle.ToSharedRef()), *Entry);
					}
				}
			}

		private:
			TWeakPtr<IPropertyHandle> SourceParametersHandleWeak;
			TWeakPtr<FGeneratorSourceContextCustomization> CustomizationWeak;
			FOnGetContent OnGetMenuContent;
			TAttribute<bool> IsMenuEnabled;
			FSlateFontInfo HeaderFont;
		};
	} // namespace GeneratorSourceContextPrivate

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
		using namespace GeneratorSourceContextPrivate;
		// Sound picker: use the default property row for USoundWave asset selection.
		if (SoundHandle.IsValid())
		{
			ChildBuilder.AddProperty(SoundHandle.ToSharedRef());
		}

		if (!SourceParametersHandle.IsValid())
		{
			return;
		}

		// The bag details builder doubles as the "Set Parameter" collapsible header: its header
		// row hosts the combo button (grouped menu of candidate parameters not yet added; Default
		// parameters always shown, interface inputs only when the Sound exposes them) and its
		// child rows are the per-parameter rows below it. Collapsing the header hides everything.
		if (const TSharedPtr<IPropertyHandle> ParametersHandle = SourceParametersHandle->GetChildHandle(FGeneratorSourceParameterStore::GetParametersPropertyName()))
		{
			FSourceParameterBagDetails::FConstructParams Params
			{
				.BagStructProperty = ParametersHandle,
				.SourceParametersHandle = SourceParametersHandle,
				.PropUtils = PropertyUtilitiesWeak.Pin(),
				.CustomizationWeak = StaticCastSharedRef<FGeneratorSourceContextCustomization>(AsShared()),
				.OnGetMenuContent = FOnGetContent::CreateSP(this, &FGeneratorSourceContextCustomization::BuildSetParameterMenu),
				.IsMenuEnabled = TAttribute<bool>::Create(TAttribute<bool>::FGetter::CreateSP(this, &FGeneratorSourceContextCustomization::CanSetParameter)),
				.HeaderFont = Utils.GetRegularFont(),
			};
			ChildBuilder.AddCustomBuilder(MakeShared<FSourceParameterBagDetails>(MoveTemp(Params)));
		}
	}

	TSharedRef<SWidget> FGeneratorSourceContextCustomization::BuildSetParameterMenu()
	{
		if (!StructPropertyHandle.IsValid())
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
			.GroupedCandidates(Context->GetAvailableParameters())
			.OnParameterSelected(SGeneratorSourceParameterMenu::FOnParameterSelected::CreateSP(
				this, &FGeneratorSourceContextCustomization::OnSetParameter));
	}

	bool FGeneratorSourceContextCustomization::CanSetParameter()
	{
		if (!StructPropertyHandle.IsValid())
		{
			return false;
		}

		void* RawPtr = nullptr;
		if (StructPropertyHandle->GetValueData(RawPtr) != FPropertyAccess::Success || !RawPtr)
		{
			return false;
		}

		const FGeneratorSourceContext* Context = static_cast<const FGeneratorSourceContext*>(RawPtr);
		return !Context->GetAvailableParameters().IsEmpty();
	}

	void FGeneratorSourceContextCustomization::OnSoundChanged()
	{
		if (!StructPropertyHandle.IsValid())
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
		if (bRebuilt && PropertyUtilitiesWeak.IsValid())
		{
			PropertyUtilitiesWeak.Pin()->RequestForceRefresh();
		}
	}

	void FGeneratorSourceContextCustomization::OnSetParameter(FName ParamName)
	{
		if (!StructPropertyHandle.IsValid() || ParamName.IsNone())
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
					if (Entry.ParamName == ParamName)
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

	FReply FGeneratorSourceContextCustomization::OnRemoveParameterClicked(FName ParamName)
	{
		if (!StructPropertyHandle.IsValid() || ParamName.IsNone())
		{
			return FReply::Handled();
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

			bRemoved |= Context->SourceParameters.RemoveParameter(ParamName);
		}

		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		if (bRemoved && PropertyUtilitiesWeak.IsValid())
		{
			PropertyUtilitiesWeak.Pin()->RequestForceRefresh();
		}
		return FReply::Handled();
	}

	bool FGeneratorSourceContextCustomization::IsResetToDefaultVisible(TSharedPtr<IPropertyHandle> /*PropertyHandle*/, FName ParamName)
	{
		using namespace GeneratorSourceContextPrivate;

		if (!StructPropertyHandle.IsValid() || ParamName.IsNone())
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

			FAudioParameter DefaultValue;
			if (!Context->ResolveDefaultValue(ParamName, DefaultValue))
			{
				continue;
			}

			if (IsBagValueDifferentFromDefault(Context->SourceParameters.GetConstParameters(), ParamName, DefaultValue))
			{
				return true;
			}
		}
		return false;
	}

	void FGeneratorSourceContextCustomization::OnResetToDefault(TSharedPtr<IPropertyHandle> /*PropertyHandle*/, FName ParamName)
	{
		using namespace GeneratorSourceContextPrivate;

		if (!StructPropertyHandle.IsValid() || ParamName.IsNone())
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

			FAudioParameter DefaultValue;
			if (!Context->ResolveDefaultValue(ParamName, DefaultValue))
			{
				continue;
			}

			ApplyDefaultToBag(Context->SourceParameters.GetParameters(), DefaultValue);
		}

		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
	}
} // namespace UE::Subsonic::Editor
#undef LOCTEXT_NAMESPACE
