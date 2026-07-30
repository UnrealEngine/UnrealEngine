// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicSourceParameterRows.h"

#include "AssetRegistry/AssetData.h"
#include "AudioParameter.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IDetailPropertyExtensionHandler.h"
#include "IDetailPropertyRow.h"
#include "IDetailsView.h"
#include "IPropertyUtilities.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyHandle.h"
#include "StructUtils/PropertyBag.h"
#include "Styling/AppStyle.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicSourceParameterRows"

namespace UE::Subsonic::Editor::SourceParameterRows
{
	namespace RowsPrivate
	{
		// Default group name used for sort ordering and menu pinning. Spelled identically to the engine
		// constants in SubsonicGeneratorSourceParameterStore.cpp.
		static const FLazyName DefaultGroupName("Default");

		// Offers NodeRow to the property-extension handler installed on the details view that owns
		// LayoutBuilder, applying the same contract the details framework applies to property-node rows:
		// the handler decides whether RowHandle is extendable and, if so, extends the row. No-ops when the
		// handle is stale, when the view carries no handler, or when the handler declines.
		static void ExtendRowWithViewHandler(FDetailWidgetRow& NodeRow, const IDetailLayoutBuilder& LayoutBuilder, const TSharedRef<IPropertyHandle>& RowHandle)
		{
			if (!RowHandle->IsValidHandle())
			{
				return;
			}

			const TSharedPtr<const IDetailsView> DetailsView = LayoutBuilder.GetDetailsViewSharedPtr();
			if (!DetailsView.IsValid())
			{
				return;
			}

			const TSharedPtr<IDetailPropertyExtensionHandler> Handler = DetailsView->GetExtensionHandler();
			if (!Handler.IsValid())
			{
				return;
			}

			const UClass* OuterBaseClass = RowHandle->GetOuterBaseClass();
			if (Handler->IsPropertyExtendable(OuterBaseClass, *RowHandle))
			{
				Handler->ExtendWidgetRow(NodeRow, LayoutBuilder, OuterBaseClass, RowHandle);
			}
		}

		// Returns the referenced class of a single-object property handle, or nullptr when the handle is
		// not object-typed.
		static const UClass* GetSingleObjectClass(const TSharedPtr<IPropertyHandle>& Handle)
		{
			if (Handle.IsValid())
			{
				if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Handle->GetProperty()))
				{
					return ObjectProperty->PropertyClass;
				}
			}
			return nullptr;
		}

		// Returns the element class of an object-array property handle, or nullptr when the handle is not
		// an array of objects.
		static const UClass* GetArrayElementObjectClass(const TSharedPtr<IPropertyHandle>& Handle)
		{
			if (Handle.IsValid())
			{
				if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Handle->GetProperty()))
				{
					if (const FObjectPropertyBase* InnerObject = CastField<FObjectPropertyBase>(ArrayProperty->Inner))
					{
						return InnerObject->PropertyClass;
					}
				}
			}
			return nullptr;
		}

		// Builds an asset picker for an object parameter constrained to CompatibleClass. When bExactClass
		// is set (an explicit MetaSound type such as WaveAsset) subclasses are rejected and asset creation
		// is hidden, matching the MetaSound node editor's object-pin constraint.
		static TSharedRef<SWidget> MakeFilteredObjectPicker(TSharedRef<IPropertyHandle> ObjectHandle, const UClass* CompatibleClass, bool bExactClass)
		{
			const UClass* FilterClass = CompatibleClass ? CompatibleClass : UObject::StaticClass();
			return SNew(SObjectPropertyEntryBox)
				.PropertyHandle(ObjectHandle)
				.AllowedClass(FilterClass)
				.AllowClear(true)
				.AllowCreate(!bExactClass)
				.DisplayBrowse(true)
				.DisplayThumbnail(true)
				.DisplayUseSelected(true)
				.OnShouldFilterAsset(FOnShouldFilterAsset::CreateLambda([FilterClass, bExactClass](const FAssetData& AssetData)
				{
					// Returning true hides the asset from the picker.
					const UClass* AssetClass = AssetData.GetClass();
					if (AssetClass == nullptr)
					{
						return true;
					}
					return bExactClass ? (AssetClass != FilterClass) : !AssetClass->IsChildOf(FilterClass);
				}));
		}

		// Builds a reset-to-default override for a row that routes through the supplied callbacks, keyed
		// by the row's sanitized bag name.
		static FResetToDefaultOverride MakeResetOverride(const FRowCallbacks& Callbacks, FName SanitizedBagName)
		{
			return FResetToDefaultOverride::Create(
				FIsResetToDefaultVisible::CreateLambda([Callbacks, SanitizedBagName](TSharedPtr<IPropertyHandle>)
				{
					return Callbacks.IsResetVisible.IsBound() && Callbacks.IsResetVisible.Execute(SanitizedBagName);
				}),
				FResetToDefaultHandler::CreateLambda([Callbacks, SanitizedBagName](TSharedPtr<IPropertyHandle>)
				{
					Callbacks.OnReset.ExecuteIfBound(SanitizedBagName);
				}));
		}

		// Builds the per-row "Parameter options" dropdown whose sole entry removes the parameter.
		static TSharedRef<SWidget> MakeRemoveParameterMenu(FRowCallbacks Callbacks, FName SanitizedBagName)
		{
			FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection=*/true, nullptr);
			MenuBuilder.AddMenuEntry(
				LOCTEXT("RemoveParameterLabel", "Remove Parameter"),
				LOCTEXT("RemoveParameterTooltip", "Remove this parameter from the set"),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
				FUIAction(FExecuteAction::CreateLambda([Callbacks, SanitizedBagName]()
				{
					Callbacks.OnRemove.ExecuteIfBound(SanitizedBagName);
				})));
			return MenuBuilder.MakeWidget();
		}

		// Array builder for an object-array parameter. Replaces each element's default object picker with
		// a class-filtered one and surfaces the per-parameter options dropdown (Remove Parameter) next to
		// the array name, matching the single-parameter rows.
		class FSubsonicParameterArrayBuilder : public FDetailArrayBuilder
		{
		public:
			FSubsonicParameterArrayBuilder(
				TSharedRef<IPropertyHandle> InArrayHandle,
				const IDetailLayoutBuilder& InLayoutBuilder,
				const UClass* InElementClass,
				bool bInExactClass,
				FName InSanitizedBagName,
				FText InDisplayName,
				FText InTooltip,
				FRowCallbacks InCallbacks)
				: FDetailArrayBuilder(InArrayHandle, /*InGenerateHeader=*/true, /*InDisplayResetToDefault=*/false, /*InDisplayElementNum=*/true)
				, ArrayHandle(InArrayHandle)
				, LayoutBuilder(InLayoutBuilder)
				, ElementClass(InElementClass)
				, bExactClass(bInExactClass)
				, SanitizedBagName(InSanitizedBagName)
				, DisplayName(MoveTemp(InDisplayName))
				, Tooltip(MoveTemp(InTooltip))
				, Callbacks(MoveTemp(InCallbacks))
			{
				OnGenerateArrayElementWidget(FOnGenerateArrayElementWidget::CreateRaw(this, &FSubsonicParameterArrayBuilder::GenerateElementWidget));
			}

			virtual FName GetName() const override
			{
				return SanitizedBagName;
			}

			virtual void GenerateHeaderRowContent(FDetailWidgetRow& NodeRow) override
			{
				const FRowCallbacks RowCallbacks = Callbacks;
				const FName BagName = SanitizedBagName;

				NodeRow
					.FilterString(DisplayName)
					.NameContent()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
							.FillWidth(1.0f)
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Font(IDetailLayoutBuilder::GetDetailFont())
								.Text(DisplayName)
								.ToolTipText(Tooltip)
							]
						+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
							[
								SNew(SComboButton)
								.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
								.HasDownArrow(true)
								.ContentPadding(0.0f)
								.ToolTipText(LOCTEXT("ParameterOptionsTooltip", "Parameter options"))
								.OnGetMenuContent(FOnGetContent::CreateLambda([RowCallbacks, BagName]()
								{
									return MakeRemoveParameterMenu(RowCallbacks, BagName);
								}))
							]
					]
					.ValueContent()
					[
						ArrayHandle->CreatePropertyValueWidget()
					];

				NodeRow.OverrideResetToDefault(MakeResetOverride(Callbacks, SanitizedBagName));

				ExtendRowWithViewHandler(NodeRow, LayoutBuilder, ArrayHandle);
			}

			void GenerateElementWidget(TSharedRef<IPropertyHandle> ElementHandle, int32 ElementIndex, IDetailChildrenBuilder& ChildrenBuilder)
			{
				ChildrenBuilder.AddProperty(ElementHandle)
					.CustomWidget(/*bShowChildren=*/false)
					.NameContent()
					[
						ElementHandle->CreatePropertyNameWidget()
					]
					.ValueContent()
					[
						MakeFilteredObjectPicker(ElementHandle, ElementClass, bExactClass)
					];
			}

		private:
			TSharedRef<IPropertyHandle> ArrayHandle;

			// Read only while generating the header row, which the owning layout drives, so the reference
			// cannot outlive its referent.
			const IDetailLayoutBuilder& LayoutBuilder;

			const UClass* ElementClass;
			bool bExactClass;
			FName SanitizedBagName;
			FText DisplayName;
			FText Tooltip;
			FRowCallbacks Callbacks;
		};
	} // namespace RowsPrivate

	void ApplyDefaultToBag(FInstancedPropertyBag& OutBag, FName SanitizedBagName, const FAudioParameter& DefaultValue)
	{
		if (const UPropertyBag* Struct = OutBag.GetPropertyBagStruct())
		{
			if (const FPropertyBagPropertyDesc* Desc = Struct->FindPropertyDescByName(SanitizedBagName))
			{
				// A container descriptor carries its element type in ValueType, so the scalar setters below
				// reject it outright. FAudioParameter models no per-container default, so a container entry
				// has nothing to reset to.
				if (Desc->ContainerTypes.Num() > 0)
				{
					return;
				}

				switch (Desc->ValueType)
				{
					case EPropertyBagPropertyType::Float:
						OutBag.SetValueFloat(SanitizedBagName, DefaultValue.FloatParam);
						break;
					case EPropertyBagPropertyType::Int32:
						OutBag.SetValueInt32(SanitizedBagName, DefaultValue.IntParam);
						break;
					case EPropertyBagPropertyType::Bool:
						OutBag.SetValueBool(SanitizedBagName, DefaultValue.BoolParam);
						break;
					case EPropertyBagPropertyType::String:
						OutBag.SetValueString(SanitizedBagName, DefaultValue.StringParam);
						break;
					case EPropertyBagPropertyType::Object:
						OutBag.SetValueObject(SanitizedBagName, DefaultValue.ObjectParam);
						break;
					default:
						break;
				}
			}
		}
	}

	TMap<FName, TArray<FAvailableSourceParameter>> FilterHiddenParameters(const TSharedPtr<IPropertyHandle>& StructHandle, TMap<FName, TArray<FAvailableSourceParameter>> Available)
	{
		const TSet<FName> Hidden = GetHiddenParameterNames(StructHandle);
		if (Hidden.IsEmpty())
		{
			return Available;
		}

		for (TMap<FName, TArray<FAvailableSourceParameter>>::TIterator GroupIt = Available.CreateIterator(); GroupIt; ++GroupIt)
		{
			GroupIt->Value.RemoveAll([&Hidden](const FAvailableSourceParameter& Candidate)
			{
				return Hidden.Contains(Candidate.Info.ParameterName);
			});

			if (GroupIt->Value.IsEmpty())
			{
				GroupIt.RemoveCurrent();
			}
		}

		return Available;
	}

	TSet<FName> GetHiddenParameterNames(const TSharedPtr<IPropertyHandle>& StructHandle)
	{
		TSet<FName> Hidden;
		if (!StructHandle.IsValid())
		{
			return Hidden;
		}

		const FString HiddenMeta = StructHandle->GetMetaData(TEXT("HiddenSourceParameters"));
		if (HiddenMeta.IsEmpty())
		{
			return Hidden;
		}

		TArray<FString> HiddenNames;
		HiddenMeta.ParseIntoArray(HiddenNames, TEXT(","));

		Hidden.Reserve(HiddenNames.Num());
		for (const FString& HiddenName : HiddenNames)
		{
			Hidden.Add(FName(*HiddenName.TrimStartAndEnd()));
		}
		return Hidden;
	}

	bool IsBagValueDifferentFromDefault(const FInstancedPropertyBag& Bag, FName SanitizedBagName, const FAudioParameter& DefaultValue)
	{
		if (const UPropertyBag* Struct = Bag.GetPropertyBagStruct())
		{
			if (const FPropertyBagPropertyDesc* Desc = Struct->FindPropertyDescByName(SanitizedBagName))
			{
				// A container descriptor carries its element type in ValueType, so every scalar accessor
				// below returns TypeMismatch for one, which would read as "differs from default" and light
				// the reset arrow permanently. Report no difference: ApplyDefaultToBag has no container
				// default to write either, so the arrow would do nothing.
				if (Desc->ContainerTypes.Num() > 0)
				{
					return false;
				}

				switch (Desc->ValueType)
				{
					case EPropertyBagPropertyType::Float:
					{
						TValueOrError<float, EPropertyBagResult> Current = Bag.GetValueFloat(SanitizedBagName);
						return !Current.IsValid() || !FMath::IsNearlyEqual(Current.GetValue(), DefaultValue.FloatParam);
					}
					case EPropertyBagPropertyType::Int32:
					{
						TValueOrError<int32, EPropertyBagResult> Current = Bag.GetValueInt32(SanitizedBagName);
						return !Current.IsValid() || Current.GetValue() != DefaultValue.IntParam;
					}
					case EPropertyBagPropertyType::Bool:
					{
						TValueOrError<bool, EPropertyBagResult> Current = Bag.GetValueBool(SanitizedBagName);
						return !Current.IsValid() || Current.GetValue() != DefaultValue.BoolParam;
					}
					case EPropertyBagPropertyType::String:
					{
						TValueOrError<FString, EPropertyBagResult> Current = Bag.GetValueString(SanitizedBagName);
						return !Current.IsValid() || Current.GetValue() != DefaultValue.StringParam;
					}
					case EPropertyBagPropertyType::Object:
					{
						TValueOrError<UObject*, EPropertyBagResult> Current = Bag.GetValueObject(SanitizedBagName);
						return !Current.IsValid() || Current.GetValue() != DefaultValue.ObjectParam;
					}
					default:
						return false;
				}
			}
		}

		return false;
	}

	FSourceParameterBagDetails::FSourceParameterBagDetails(FConstructParams InParams)
		: FPropertyBagInstanceDataDetails(InParams.BagStructProperty, InParams.PropUtils, /*bInFixedLayout=*/true, /*bInAllowContainers=*/true)
		, SourceParametersHandleWeak(MoveTemp(InParams.SourceParametersHandle))
		, Callbacks(MoveTemp(InParams.Callbacks))
		, OnGetMenuContent(MoveTemp(InParams.OnGetMenuContent))
		, IsMenuEnabled(MoveTemp(InParams.IsMenuEnabled))
		, OnGetCustomMenuContent(MoveTemp(InParams.OnGetCustomMenuContent))
		, HeaderFont(MoveTemp(InParams.HeaderFont))
	{
	}

	void FSourceParameterBagDetails::GenerateHeaderRowContent(FDetailWidgetRow& NodeRow)
	{
		const FOnGetContent MenuContentGetter = OnGetMenuContent;
		const FOnGetContent CustomContentGetter = OnGetCustomMenuContent;
		const TAttribute<bool> MenuEnabled = IsMenuEnabled;

		FOnGetContent DropdownContent;
		TAttribute<bool> DropdownEnabled;
		if (CustomContentGetter.IsBound())
		{
			DropdownContent = FOnGetContent::CreateLambda([MenuContentGetter, CustomContentGetter, MenuEnabled]()
			{
				FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection=*/true, nullptr);

				const bool bHasBuiltIns = MenuContentGetter.IsBound()
					&& (!MenuEnabled.IsBound() || MenuEnabled.Get());
				if (bHasBuiltIns)
				{
					MenuBuilder.AddWidget(MenuContentGetter.Execute(), FText::GetEmpty(), /*bNoIndent=*/true);
					MenuBuilder.AddSeparator();
				}

				MenuBuilder.AddSubMenu(
					LOCTEXT("SetCustomParameterButtonText", "Set Custom..."),
					LOCTEXT("SetCustomParameterTooltip", "Add a parameter by name and type. The value is applied only when the sound playing on this source declares a parameter with that name."),
					FNewMenuDelegate::CreateLambda([CustomContentGetter](FMenuBuilder& SubMenuBuilder)
					{
						// Re-checked on open rather than relying on the bind-time check below: for a getter
						// bound to a shared object, IsBound also reports whether that object is still alive,
						// and Execute (unlike ExecuteIfBound) does not verify it in optimized builds.
						if (CustomContentGetter.IsBound())
						{
							SubMenuBuilder.AddWidget(CustomContentGetter.Execute(), FText::GetEmpty(), /*bNoIndent=*/true);
						}
					}));

				return MenuBuilder.MakeWidget();
			});

			// The custom flow is always available, so the dropdown never disables even once every
			// built-in candidate has been added.
			DropdownEnabled = TAttribute<bool>(true);
		}
		else
		{
			DropdownContent = MenuContentGetter;
			DropdownEnabled = MenuEnabled;
		}

		NodeRow
			.FilterString(LOCTEXT("ParametersFilterText", "Parameters"))
			.NameContent()
			[
				SNew(STextBlock)
				.Font(HeaderFont)
				.Text(LOCTEXT("ParametersLabel", "Parameters"))
				.ToolTipText(LOCTEXT("ParametersTooltip", "Parameter values applied to the sound playing on this source."))
			]
			.ValueContent()
			[
				SNew(SComboButton)
				.OnGetMenuContent(DropdownContent)
				.IsEnabled(DropdownEnabled)
				.ButtonContent()
				[
					SNew(STextBlock)
					.Font(HeaderFont)
					.Text(LOCTEXT("SetParameterButtonText", "Set Parameter..."))
					.ToolTipText(LOCTEXT("SetParametersTooltip", "Add a parameter to apply to the sound playing on this source."))
				]
			];
	}

	void FSourceParameterBagDetails::AddChildRows(IDetailChildrenBuilder& ChildBuilder, const TArray<TSharedPtr<IPropertyHandle>>& ChildProperties)
	{
		using namespace RowsPrivate;

		// IsValidHandle as well as IsValid: the store handle is cached by the owning customization and can
		// outlive its property node when the enclosing instanced-struct rebuilds its rows.
		const TSharedPtr<IPropertyHandle> SourceParametersHandle = SourceParametersHandleWeak.Pin();
		if (!SourceParametersHandle.IsValid() || !SourceParametersHandle->IsValidHandle())
		{
			return;
		}

		void* StorePtr = nullptr;
		if (SourceParametersHandle->GetValueData(StorePtr) != FPropertyAccess::Success || !StorePtr)
		{
			return;
		}
		const FGeneratorSourceParameterStore* Store = static_cast<const FGeneratorSourceParameterStore*>(StorePtr);

		// ParameterInfo is keyed by the bag's sanitized property name, which matches each child handle's
		// FProperty FName. No translation map needed.
		const TMap<FName, FSourceParameterInfo>& ParamInfo = Store->GetParameterInfo();

		// Display in parameter group (Default, namespace, interface name, etc.).
		TMap<FName, TArray<TSharedPtr<IPropertyHandle>>> Grouped;
		for (const TSharedPtr<IPropertyHandle>& ChildHandle : ChildProperties)
		{
			if (!ChildHandle.IsValid() || !ChildHandle->GetProperty())
			{
				continue;
			}

			if (const FSourceParameterInfo* Info = ParamInfo.Find(ChildHandle->GetProperty()->GetFName()))
			{
				Grouped.FindOrAdd(Info->ParameterGroup).Add(ChildHandle);
			}
		}

		// Sort each group by SortOrderIndex.
		for (TPair<FName, TArray<TSharedPtr<IPropertyHandle>>>& GroupPair : Grouped)
		{
			GroupPair.Value.Sort([&ParamInfo](const TSharedPtr<IPropertyHandle>& Left, const TSharedPtr<IPropertyHandle>& Right)
			{
				const FSourceParameterInfo* LeftInfo = ParamInfo.Find(Left->GetProperty()->GetFName());
				const FSourceParameterInfo* RightInfo = ParamInfo.Find(Right->GetProperty()->GetFName());
				return LeftInfo && RightInfo && LeftInfo->SortOrderIndex < RightInfo->SortOrderIndex;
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

		const FRowCallbacks RowCallbacks = Callbacks;

		// Layout owning these rows. A custom builder's header row carries no property node, so the details
		// framework never offers it to the view's property-extension handler; the array builders reach that
		// handler through this instead.
		const IDetailLayoutBuilder& LayoutBuilder = ChildBuilder.GetParentCategory().GetParentLayout();

		// Configures one already-added row with the display name, tooltip, reset-to-default, and options
		// dropdown. Shared by the flat-group and interface-group code paths. SanitizedBagName comes from
		// the child handle's FProperty FName and keys into ParameterInfo and the bag.
		auto DecorateRow = [&RowCallbacks](IDetailPropertyRow& Row, const TSharedPtr<IPropertyHandle>& ParamHandle, FName SanitizedBagName, const FSourceParameterInfo& Info)
		{
			const FText DisplayName = Info.DisplayName.IsEmpty()
				? FText::FromName(Info.ParameterName)
				: Info.DisplayName;

			Row.DisplayName(DisplayName)
				.ToolTip(Info.Description);

			Row.OverrideResetToDefault(MakeResetOverride(RowCallbacks, SanitizedBagName));

			// Keep the default value widget and place a per-parameter options dropdown beside the name
			// rather than a trash button beside the value: an array entry already carries its own
			// add / remove-element icons, so a second inline trash there is ambiguous.
			TSharedPtr<SWidget> NameWidget;
			TSharedPtr<SWidget> ValueWidget;
			Row.GetDefaultWidgets(NameWidget, ValueWidget);

			// For a single-object parameter, replace the default picker (which admits any subclass of the
			// element type) with a class-filtered one. Array parameters route through
			// FSubsonicParameterArrayBuilder instead and never reach this row.
			if (const UClass* ObjectClass = GetSingleObjectClass(ParamHandle))
			{
				ValueWidget = MakeFilteredObjectPicker(
					ParamHandle.ToSharedRef(),
					ObjectClass,
					FGeneratorSourceParameterStore::IsExplicitObjectDataType(Info.ObjectDataType));
			}

			const FName RowBagName = SanitizedBagName;
			Row.CustomWidget(/*bShowChildren=*/true)
				.NameContent()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						.VAlign(VAlign_Center)
						[
							NameWidget.ToSharedRef()
						]
					+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
						[
							SNew(SComboButton)
							.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
							.HasDownArrow(true)
							.ContentPadding(0.0f)
							.ToolTipText(LOCTEXT("ParameterOptionsTooltip", "Parameter options"))
							.OnGetMenuContent(FOnGetContent::CreateLambda([RowCallbacks, RowBagName]()
							{
								return MakeRemoveParameterMenu(RowCallbacks, RowBagName);
							}))
						]
				]
				.ValueContent()
				[
					ValueWidget.ToSharedRef()
				];
		};

		// Cache of accumulated-prefix path -> IDetailGroup* so sibling namespace segments share parents
		// (e.g. Damage.Sample and Damage.Vol both resolve "Damage" to the same node).
		TMap<FName, IDetailGroup*> GroupCache;

		auto GetOrCreateNestedGroup = [&ChildBuilder, &GroupCache](FName FullNamespace) -> IDetailGroup*
		{
			if (IDetailGroup** Existing = GroupCache.Find(FullNamespace))
			{
				return *Existing;
			}

			TArray<FString> Segments;
			FullNamespace.ToString().ParseIntoArray(Segments, TEXT("."), /*InCullEmpty=*/true);
			if (Segments.IsEmpty())
			{
				return nullptr;
			}

			constexpr bool bStartExpanded = true;
			IDetailGroup* Current = nullptr;
			FString Accum;
			for (int32 Index = 0; Index < Segments.Num(); ++Index)
			{
				if (Index > 0)
				{
					Accum.AppendChar(TEXT('.'));
				}
				Accum.Append(Segments[Index]);
				const FName PrefixName(*Accum);

				if (IDetailGroup** Found = GroupCache.Find(PrefixName))
				{
					Current = *Found;
					continue;
				}

				const FText SegmentDisplay = FText::FromString(Segments[Index]);
				IDetailGroup& NewGroup = (Current == nullptr)
					? ChildBuilder.AddGroup(PrefixName, SegmentDisplay, bStartExpanded)
					: Current->AddGroup(PrefixName, SegmentDisplay, bStartExpanded);
				NewGroup.SetDisplayMode(EDetailGroupDisplayMode::Category);
				Current = &NewGroup;
				GroupCache.Add(PrefixName, Current);
			}
			return Current;
		};

		for (const FName& GroupName : GroupOrder)
		{
			TConstArrayView<TSharedPtr<IPropertyHandle>> Handles = Grouped[GroupName];

			if (GroupName.IsNone() || GroupName == DefaultGroupName)
			{
				// Default and non-namespaced parameters render flat: rows attach directly to the root
				// children builder with no collapsible category header.
				for (const TSharedPtr<IPropertyHandle>& ParamHandle : Handles)
				{
					const FName SanitizedBagName = ParamHandle->GetProperty()->GetFName();
					const FSourceParameterInfo* Info = ParamInfo.Find(SanitizedBagName);
					if (!Info)
					{
						continue;
					}

					// Object arrays use a dedicated builder so each element picker can be class-filtered;
					// the default array UI admits any subclass of the element type.
					if (const UClass* ElementClass = GetArrayElementObjectClass(ParamHandle))
					{
						const FText ArrayDisplayName = Info->DisplayName.IsEmpty()
							? FText::FromName(Info->ParameterName)
							: Info->DisplayName;
						ChildBuilder.AddCustomBuilder(MakeShared<FSubsonicParameterArrayBuilder>(
							ParamHandle.ToSharedRef(),
							LayoutBuilder,
							ElementClass,
							FGeneratorSourceParameterStore::IsExplicitObjectDataType(Info->ObjectDataType),
							SanitizedBagName,
							ArrayDisplayName,
							Info->Description,
							RowCallbacks));
						continue;
					}

					DecorateRow(ChildBuilder.AddProperty(ParamHandle.ToSharedRef()), ParamHandle, SanitizedBagName, *Info);
				}
				continue;
			}

			// Namespaced groups split on '.' into a nested IDetailGroup chain so a parameter like
			// "Damage.Sample.Small" renders as Damage -> Sample -> Small rather than as a single flat
			// "Damage.Sample" expander. The group is created lazily so a namespace holding only object
			// arrays (which cannot live inside an IDetailGroup) does not emit an empty header.
			IDetailGroup* DeepestGroup = nullptr;
			for (const TSharedPtr<IPropertyHandle>& ParamHandle : Handles)
			{
				if (!ParamHandle.IsValid())
				{
					continue;
				}

				const FName SanitizedBagName = ParamHandle->GetProperty()->GetFName();
				const FSourceParameterInfo* Info = ParamInfo.Find(SanitizedBagName);
				if (Info == nullptr)
				{
					continue;
				}

				// Object arrays use the class-filtered builder so each element picker rejects incompatible
				// subclasses, matching the flat path. An IDetailGroup cannot host a custom builder (that
				// requires an IDetailChildrenBuilder), so a namespaced object array renders at the
				// parameter-list level rather than nested under its group.
				if (const UClass* ElementClass = GetArrayElementObjectClass(ParamHandle))
				{
					const FText ArrayDisplayName = Info->DisplayName.IsEmpty()
						? FText::FromName(Info->ParameterName)
						: Info->DisplayName;
					ChildBuilder.AddCustomBuilder(MakeShared<FSubsonicParameterArrayBuilder>(
						ParamHandle.ToSharedRef(),
						LayoutBuilder,
						ElementClass,
						FGeneratorSourceParameterStore::IsExplicitObjectDataType(Info->ObjectDataType),
						SanitizedBagName,
						ArrayDisplayName,
						Info->Description,
						RowCallbacks));
					continue;
				}

				if (DeepestGroup == nullptr)
				{
					DeepestGroup = GetOrCreateNestedGroup(GroupName);
					if (DeepestGroup == nullptr)
					{
						continue;
					}
				}

				DecorateRow(DeepestGroup->AddPropertyRow(ParamHandle.ToSharedRef()), ParamHandle, SanitizedBagName, *Info);
			}
		}
	}
} // namespace UE::Subsonic::Editor::SourceParameterRows

#undef LOCTEXT_NAMESPACE
