// Copyright Epic Games, Inc. All Rights Reserved.

#include "Wardrobe/Customizations/CharacterWardrobeItemStateDetails.h"

#include "Wardrobe/CharacterWardrobeItemState.h"

#include "StructUtils/PropertyBag.h"

#include "MaterialEdit/Widgets/SUVColorPicker.h"
#include "MaterialEdit/Customization/CharacterMaterialEditHierarchyDetails.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "HierarchyEditor/PropertyBagHierarchyViewModel.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"

#include "Engine/Texture2D.h"
#include "Styling/AppStyle.h"
#include "Widgets/Text/STextBlock.h"

#include "Templates/Function.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "CharacterWardrobeItemStateDetails"

namespace UE::CharacterEditPipelineTools::Private
{
	// Bag descriptor metadata identifies the two scalar channels and swatch texture for a combined color picker.
	static const FName ColorPickerIdTag = TEXT("ColorPickerID");
	static const FName ColorPickerChannelTag = TEXT("ColorPickerChannel");
	static const FName ColorPickerTextureTag = TEXT("ColorPickerTexture");

	static const FString ColorPickerChannelU = TEXT("U");
	static const FString ColorPickerChannelV = TEXT("V");

	/** Inspect grouping structs by full source path without replacing their assembly-default reset rows. */
	static bool AllSourceLeavesMatch(const TSharedPtr<IPropertyHandle>& Handle, const FString& ParentPath,
		TFunctionRef<bool(FName)> Predicate)
	{
		const FProperty* Property = Handle.IsValid() && Handle->IsValidHandle() ? Handle->GetProperty() : nullptr;
		if (!Property)
		{
			return false;
		}
		const FString SourcePath = ParentPath.IsEmpty() ? Property->GetName() : ParentPath + TEXT(".") + Property->GetName();
		const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
		if (!StructProperty || UCharacterMaterialEditConfig::IsLeafValueStruct(StructProperty->Struct))
		{
			return Predicate(FName(*SourcePath));
		}

		uint32 NumChildren = 0;
		Handle->GetNumChildren(NumChildren);
		for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
		{
			if (!AllSourceLeavesMatch(Handle->GetChildHandle(ChildIndex), SourcePath, Predicate))
			{
				return false;
			}
		}
		return NumChildren > 0;
	}

	/**
	 * The name a picker presents itself under, as its row label and in the transaction its edits record. Ids are
	 * authored as single words, so they are spaced out the way property names are before being shown. A compound word
	 * that must survive intact is registered with FName::AddNameToDisplayStringExemption, as MetaHumanCore does for
	 * "MetaHuman" on startup.
	 */
	static FText MakeColorPickerDisplayText(FName InColorPickerId)
	{
		return FText::FromString(FName::NameToDisplayString(InColorPickerId.ToString(), /*bIsBool*/ false));
	}

	/** Resolves the swatch texture, whose metadata tag holds a package path rather than an object path. */
	static UTexture2D* LoadColorPickerTexture(const FString& InPackagePath)
	{
		const FString AssetName = FPackageName::GetLongPackageAssetName(InPackagePath);
		const FString ObjectPath = InPackagePath + TEXT(".") + AssetName;

		return LoadObject<UTexture2D>(nullptr, *ObjectPath);
	}

	/** Keeps a picked channel inside the range the parameter advertises, which the picker itself knows nothing of. */
	static float ClampToPropertyRange(const TSharedPtr<IPropertyHandle>& InHandle, float InValue)
	{
		float MinValue = 0.f;
		float MaxValue = 1.f;

		if (const FProperty* Property = InHandle->GetProperty())
		{
			if (Property->HasMetaData(TEXT("UIMin")))
			{
				MinValue = Property->GetFloatMetaData(TEXT("UIMin"));
			}

			if (Property->HasMetaData(TEXT("UIMax")))
			{
				MaxValue = Property->GetFloatMetaData(TEXT("UIMax"));
			}
		}

		return FMath::Clamp(InValue, MinValue, MaxValue);
	}

	/**
	 * Exports the item's assembly default for the row's property. Unset when the item has no default for that
	 * property, or one of a different type, in which case there is nothing meaningful to reset to.
	 */
	static TOptional<FString> GetDefaultValueAsString(
		const TSharedPtr<IPropertyHandle>& InRowHandle,
		const TWeakObjectPtr<UCharacterWardrobeItemState>& InItemState)
	{
		TOptional<FString> Value;

		const UCharacterWardrobeItemState* ItemState = InItemState.Get();
		if (!ItemState || !InRowHandle.IsValid())
		{
			return Value;
		}

		const FProperty* RowProperty = InRowHandle->GetProperty();
		if (!RowProperty)
		{
			return Value;
		}

		const FInstancedPropertyBag& DefaultValues = ItemState->DefaultValues;

		const FPropertyBagPropertyDesc* DefaultDesc = DefaultValues.FindPropertyDescByName(RowProperty->GetFName());
		if (!DefaultDesc || !DefaultDesc->CachedProperty
			|| !DefaultDesc->CachedProperty->SameType(RowProperty))
		{
			return Value;
		}

		const FProperty* DefaultProperty = DefaultDesc->CachedProperty;
		const void* DefaultValuePtr = DefaultProperty->ContainerPtrToValuePtr<void>(DefaultValues.GetValue().GetMemory());

		FString DefaultValue;
		DefaultProperty->ExportTextItem_Direct(DefaultValue, DefaultValuePtr, nullptr, nullptr, PPF_None);

		return DefaultValue;
	}

	/** Drives the row's reset affordance: shown only while the value differs from the item's assembly default. */
	static bool CanResetToDefault(
		TSharedPtr<IPropertyHandle> InRowHandle,
		TWeakObjectPtr<UCharacterWardrobeItemState> InItemState)
	{
		const TOptional<FString> DefaultValue = GetDefaultValueAsString(InRowHandle, InItemState);
		if (!DefaultValue.IsSet())
		{
			return false;
		}

		FString CurrentValue;
		if (InRowHandle->GetValueAsFormattedString(CurrentValue) != FPropertyAccess::Success)
		{
			return false;
		}

		return DefaultValue.GetValue() != CurrentValue;
	}

	/** Writes the item's assembly default back into the row. */
	static void ResetToDefault(
		TSharedPtr<IPropertyHandle> InRowHandle,
		TWeakObjectPtr<UCharacterWardrobeItemState> InItemState)
	{
		const TOptional<FString> DefaultValue = GetDefaultValueAsString(InRowHandle, InItemState);
		if (DefaultValue.IsSet())
		{
			// Writing through the handle puts this on the same path as a hand-edit, so the view's property-changed
			// handler commits it through the tool: the override survives, now holding the default value. Clearing
			// the override instead would be closer to the affordance's usual meaning, but the parameter would then
			// read as unset until the next assembly repopulated it.
			InRowHandle->SetValueFromFormattedString(DefaultValue.GetValue());
		}
	}
}

FCharacterWardrobeParameterOverridesDetails::FCharacterWardrobeParameterOverridesDetails(
	const TSharedPtr<IPropertyHandle> InBagProperty,
	const TSharedPtr<IPropertyUtilities>& InPropertyUtilities,
	UCharacterWardrobeItemState* InItemState)
	// The bag mirrors the parameters the pipeline assembled, so the schema is not the user's to edit.
	: FPropertyBagInstanceDataDetails(InBagProperty, InPropertyUtilities, /*bInFixedLayout*/ true)
	, ItemState(InItemState)
	, HierarchyDetails(MakeShared<FCharacterMaterialHierarchyDetails>())
{
}

const UCharacterMaterialEditConfig* FCharacterWardrobeParameterOverridesDetails::GetMappingConfig() const
{
	const UCharacterWardrobeItemState* State = ItemState.Get();
	return State ? State->MaterialEditConfig.Get() : nullptr;
}

const UPropertyBagHierarchyRoot* FCharacterWardrobeParameterOverridesDetails::GetHierarchyRoot() const
{
	const UCharacterMaterialEditConfig* Config = GetMappingConfig();
	return IsValid(Config) ? Cast<UPropertyBagHierarchyRoot>(Config->PropertyHierarchy) : nullptr;
}

uint32 FCharacterWardrobeParameterOverridesDetails::CalculateLayoutHash() const
{
	const UCharacterMaterialEditConfig* Config = GetMappingConfig();
	return HashCombineFast(GetTypeHash(Config), FCharacterMaterialHierarchyDetails::CalculateHierarchyHash(GetHierarchyRoot()));
}

TSharedRef<SWidget> FCharacterWardrobeParameterOverridesDetails::CreateViewOptionsWidget(TWeakPtr<IPropertyUtilities> PropertyUtilities)
{
	const TWeakPtr<FCharacterWardrobeParameterOverridesDetails> WeakThis = SharedThis(this);
	return HierarchyDetails->CreateViewOptionsWidget(
		[WeakThis]() -> const UPropertyBagHierarchyRoot*
		{
			const TSharedPtr<FCharacterWardrobeParameterOverridesDetails> Details = WeakThis.Pin();
			return Details ? Details->GetHierarchyRoot() : nullptr;
		},
		FSimpleDelegate::CreateSPLambda(this, [this]()
		{
			bLayoutRefreshRequested = true;
		}), PropertyUtilities);
}

void FCharacterWardrobeParameterOverridesDetails::Tick(float DeltaTime)
{
	FPropertyBagInstanceDataDetails::Tick(DeltaTime);
	const uint32 LayoutHash = CalculateLayoutHash();
	if (bLayoutRefreshRequested || LayoutHash != LastLayoutHash)
	{
		bLayoutRefreshRequested = false;
		LastLayoutHash = LayoutHash;
		OnRegenerateChildren.ExecuteIfBound();
	}
}

void FCharacterWardrobeParameterOverridesDetails::AddChildRows(
	IDetailChildrenBuilder& ChildBuilder, const TArray<TSharedPtr<IPropertyHandle>>& ChildProperties)
{
	LastLayoutHash = CalculateLayoutHash();
	bLayoutRefreshRequested = false;
	if (const UCharacterMaterialEditConfig* Config = GetMappingConfig(); IsValid(Config))
	{
		HierarchyDetails->UpdateMappingConfig(Config);
	}
	else
	{
		HierarchyDetails->ResetMappingConfig();
	}
	// Bag fields are runtime source paths; exclude hidden sources before pairing or group creation.
	TArray<TSharedPtr<IPropertyHandle>> FilteredProperties = ChildProperties;
	FilteredProperties.RemoveAll([this](const TSharedPtr<IPropertyHandle>& Handle)
	{
		return UE::CharacterEditPipelineTools::Private::AllSourceLeavesMatch(Handle, FString(), [this](FName SourcePath)
		{
			return !HierarchyDetails->ShouldShowProperty(SourcePath);
		});
	});
	const UPropertyBagHierarchyRoot* Root = GetHierarchyRoot();
	TArray<TSharedPtr<IPropertyHandle>> VisibleProperties;
	const bool bUsesHierarchy = HierarchyDetails->GetVisibleProperties(Root, FilteredProperties, VisibleProperties);
	if (!bUsesHierarchy)
	{
		VisibleProperties = FilteredProperties;
	}
	HierarchyDetails->UpdatePropertyCounts(ChildProperties, VisibleProperties, /*bFilterNestedProperties*/ false);
	PrepareColorPickerPairs(VisibleProperties);

	if (bUsesHierarchy)
	{
		HierarchyDetails->AddRows(ChildBuilder, Root, FilteredProperties,
			[this, &ChildBuilder](TSharedPtr<IPropertyHandle> Handle, IDetailGroup* Group)
			{
				AddChildRow(ChildBuilder, Handle, Group);
			},
			[this](TSharedPtr<IPropertyHandle> Handle)
			{
				return !MergedVHandles.Contains(Handle);
			});
	}
	else
	{
		VisibleProperties.RemoveAll([this](const TSharedPtr<IPropertyHandle>& Handle)
		{
			return !Handle.IsValid() || MergedVHandles.Contains(Handle);
		});
		// Match the fixed-layout bag's no-hierarchy fallback, after excluding merged channels.
		FInstancedStructDataDetails::AddChildRows(ChildBuilder, VisibleProperties);
	}

	ColorPickerPairs.Reset();
	MergedVHandles.Reset();
}

void FCharacterWardrobeParameterOverridesDetails::OnChildRowAdded(IDetailPropertyRow& InChildRow)
{
	const TSharedPtr<IPropertyHandle> RowHandle = InChildRow.GetPropertyHandle();
	if (!RowHandle.IsValid())
	{
		return;
	}

	const FProperty* Property = RowHandle->GetProperty();
	const FName PickerId = Property
		? FName(*Property->GetMetaData(UE::CharacterEditPipelineTools::Private::ColorPickerIdTag)) : NAME_None;
	if (const FColorPickerPair* Pair = ColorPickerPairs.Find(PickerId); Property && Pair && Pair->UHandle == RowHandle)
	{
		MakeUVColorPickerRow(InChildRow, PickerId, *Pair);
		HierarchyDetails->AddUnmappedWarning(InChildRow, Property->GetFName(), Pair->VHandle->GetProperty()->GetFName());
		return;
	}

	// Incomplete, filtered, ambiguous, or missing-texture pairs remain ordinary editable rows.
	// Preplanning ensures each emitted row receives exactly one reset override.
	InChildRow.OverrideResetToDefault(
		FResetToDefaultOverride::Create(
			TAttribute<bool>::CreateStatic(&UE::CharacterEditPipelineTools::Private::CanResetToDefault, RowHandle, ItemState),
			FSimpleDelegate::CreateStatic(&UE::CharacterEditPipelineTools::Private::ResetToDefault, RowHandle, ItemState)));
	// A grouping row remains intact if any descendant is mapped; nested reset semantics stay unchanged.
	if (Property && UE::CharacterEditPipelineTools::Private::AllSourceLeavesMatch(RowHandle, FString(), [this](FName SourcePath)
		{
			return HierarchyDetails->IsPropertyUnmapped(SourcePath);
		}))
	{
		HierarchyDetails->AddUnmappedWarning(InChildRow, Property->GetFName());
	}
}

void FCharacterWardrobeParameterOverridesDetails::PrepareColorPickerPairs(
	const TArray<TSharedPtr<IPropertyHandle>>& VisibleProperties)
{
	using namespace UE::CharacterEditPipelineTools::Private;

	ColorPickerPairs.Reset();
	MergedVHandles.Reset();
	for (const TSharedPtr<IPropertyHandle>& Handle : VisibleProperties)
	{
		const FProperty* Property = Handle.IsValid() ? Handle->GetProperty() : nullptr;
		if (!Property || !Property->IsA<FFloatProperty>()
			|| !Property->HasMetaData(ColorPickerIdTag)
			|| !Property->HasMetaData(ColorPickerChannelTag)
			|| !Property->HasMetaData(ColorPickerTextureTag))
		{
			continue;
		}

		const FName PickerId(*Property->GetMetaData(ColorPickerIdTag));
		const FString& Channel = Property->GetMetaData(ColorPickerChannelTag);
		if (PickerId.IsNone() || (Channel != ColorPickerChannelU && Channel != ColorPickerChannelV))
		{
			continue;
		}

		FColorPickerPair& Pair = ColorPickerPairs.FindOrAdd(PickerId);
		const FString& TexturePath = Property->GetMetaData(ColorPickerTextureTag);
		if ((Pair.UHandle.IsValid() || Pair.VHandle.IsValid()) && Pair.TexturePath != TexturePath)
		{
			Pair.bAmbiguous = true;
		}
		Pair.TexturePath = TexturePath;
		TSharedPtr<IPropertyHandle>& ChannelHandle = Channel == ColorPickerChannelU ? Pair.UHandle : Pair.VHandle;
		if (ChannelHandle.IsValid() && ChannelHandle != Handle)
		{
			Pair.bAmbiguous = true;
		}
		ChannelHandle = Handle;
	}

	for (auto PairIt = ColorPickerPairs.CreateIterator(); PairIt; ++PairIt)
	{
		FColorPickerPair& Pair = PairIt.Value();
		if (!Pair.bAmbiguous && Pair.UHandle.IsValid() && Pair.VHandle.IsValid())
		{
			Pair.Texture.Reset(LoadColorPickerTexture(Pair.TexturePath));
		}
		if (!Pair.Texture.IsValid())
		{
			PairIt.RemoveCurrent();
			continue;
		}
		MergedVHandles.Add(Pair.VHandle);
	}
}

void FCharacterWardrobeParameterOverridesDetails::MakeUVColorPickerRow(
	IDetailPropertyRow& InChildRow, FName InColorPickerId, const FColorPickerPair& Pair)
{
	namespace Private = UE::CharacterEditPipelineTools::Private;

	const TSharedPtr<IPropertyHandle> UHandle = Pair.UHandle;
	const TSharedPtr<IPropertyHandle> VHandle = Pair.VHandle;

	// Both channels are driven from the U row, which is named for the picker as a whole rather than for its first
	// channel. Only the handles are captured: the bag's memory is reallocated whenever the tool regenerates the
	// parameters, and the picker's pop-up window outlives this row, so anything resolved from the bag now would be
	// read through a dangling pointer later.
	InChildRow.CustomWidget()
		.NameContent()
		[
			SNew(STextBlock)
			.Text(Private::MakeColorPickerDisplayText(InColorPickerId))
			.Font(FAppStyle::Get().GetFontStyle(TEXT("PropertyWindow.NormalFont")))
		]
		.ValueContent()
		.MaxDesiredWidth(160.f)
		[
			SNew(SUVColorPicker)
			.ULabelOverride(UHandle->GetPropertyDisplayName())
			.VLabelOverride(VHandle->GetPropertyDisplayName())
			.ColorPickerTexture(Pair.Texture.Get())
			.UV(this, &FCharacterWardrobeParameterOverridesDetails::GetColorPickerUV, UHandle, VHandle)
			.OnUVChanged(this, &FCharacterWardrobeParameterOverridesDetails::OnColorPickerUVChanged, UHandle, VHandle, InColorPickerId)
		]
		// The pair reads as one value, so its reset offers itself while either channel differs from its default and
		// restores both. The merged V row was excluded before category groups were created.
		.OverrideResetToDefault(
			FResetToDefaultOverride::Create(
				TAttribute<bool>::CreateSPLambda(this, [UHandle, VHandle, WeakItemState = ItemState]()
					{
						return Private::CanResetToDefault(UHandle, WeakItemState)
							|| Private::CanResetToDefault(VHandle, WeakItemState);
					}),
				FSimpleDelegate::CreateSPLambda(this, [UHandle, VHandle, WeakItemState = ItemState]()
					{
						Private::ResetToDefault(UHandle, WeakItemState);
						Private::ResetToDefault(VHandle, WeakItemState);
					})));
}

FVector2f FCharacterWardrobeParameterOverridesDetails::GetColorPickerUV(
	TSharedPtr<IPropertyHandle> InUHandle,
	TSharedPtr<IPropertyHandle> InVHandle) const
{
	float UValue = 0.f;
	float VValue = 0.f;

	// Read back through the handles so the swatch follows edits made anywhere else, including an undo.
	if (InUHandle.IsValid() && InVHandle.IsValid())
	{
		InUHandle->GetValue(UValue);
		InVHandle->GetValue(VValue);
	}

	return FVector2f(UValue, VValue);
}

void FCharacterWardrobeParameterOverridesDetails::OnColorPickerUVChanged(
	const FVector2f& InUV,
	bool bInIsDragging,
	TSharedPtr<IPropertyHandle> InUHandle,
	TSharedPtr<IPropertyHandle> InVHandle,
	FName InColorPickerId)
{
	using namespace UE::CharacterEditPipelineTools::Private;

	// The pop-up window is not tied to the row that opened it, so the pick can outlive the panel it came from.
	if (!InUHandle.IsValid() || !InVHandle.IsValid())
	{
		return;
	}

	// Opened before the writes so that this is the outermost transaction of the pick
	const FScopedTransaction Transaction(
		FText::Format(LOCTEXT("EditColorPickerParameter", "Edit {0}"), MakeColorPickerDisplayText(InColorPickerId)));

	// An unfinished pick reports as an interactive change, which the view previews rather than commits. Writing the
	// channels one at a time is what makes each of them an override in its own right; nothing renders in between,
	// so the pair is never seen half-applied.
	const EPropertyValueSetFlags::Type SetFlags =
		bInIsDragging ? EPropertyValueSetFlags::InteractiveChange : EPropertyValueSetFlags::DefaultFlags;

	InUHandle->SetValue(ClampToPropertyRange(InUHandle, InUV.X), SetFlags);
	InVHandle->SetValue(ClampToPropertyRange(InVHandle, InUV.Y), SetFlags);
}

TSharedRef<IDetailCustomization> FCharacterWardrobeItemStateDetails::MakeInstance()
{
	return MakeShared<FCharacterWardrobeItemStateDetails>();
}

void FCharacterWardrobeItemStateDetails::CustomizeDetails(IDetailLayoutBuilder& InDetailLayout)
{
	TArray<TWeakObjectPtr<UObject>> CustomizedObjects;
	InDetailLayout.GetObjectsBeingCustomized(CustomizedObjects);
	if (CustomizedObjects.IsEmpty())
	{
		return;
	}

	UCharacterWardrobeItemState* ItemState = Cast<UCharacterWardrobeItemState>(CustomizedObjects[0].Get());
	if (!ItemState)
	{
		return;
	}

	const TSharedRef<IPropertyHandle> BagHandle =
		InDetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UCharacterWardrobeItemState, InstanceParameters));
	BagHandle->MarkHiddenByCustomization();

	IDetailCategoryBuilder& ParametersCategory = InDetailLayout.EditCategory(TEXT("Parameters"));
	const TSharedRef<FCharacterWardrobeParameterOverridesDetails> ParameterDetails =
		MakeShared<FCharacterWardrobeParameterOverridesDetails>(
			BagHandle, InDetailLayout.GetPropertyUtilities(), ItemState);
	ParametersCategory.HeaderContent(ParameterDetails->CreateViewOptionsWidget(InDetailLayout.GetPropertyUtilities()));
	ParametersCategory.AddCustomBuilder(ParameterDetails);
}

#undef LOCTEXT_NAMESPACE
