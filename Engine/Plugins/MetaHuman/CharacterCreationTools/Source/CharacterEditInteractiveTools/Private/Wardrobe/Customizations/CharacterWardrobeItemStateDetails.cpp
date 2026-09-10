// Copyright Epic Games, Inc. All Rights Reserved.

#include "Wardrobe/Customizations/CharacterWardrobeItemStateDetails.h"

#include "Wardrobe/CharacterWardrobeItemState.h"

#include "StructUtils/PropertyBag.h"

#include "MaterialEdit/Widgets/SUVColorPicker.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"

#include "Engine/Texture2D.h"
#include "Styling/AppStyle.h"
#include "Widgets/Text/STextBlock.h"

#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "CharacterWardrobeItemStateDetails"

namespace UE::CharacterEditPipelineTools::Private
{
	// Authored on the pipeline's material parameters, in FMetaHumanMaterialParameter::PropertyMetadata, and copied
	// onto the bag's property descriptors when the item is assembled. A parameter carrying all three is one channel
	// of a two-channel color pick rather than a value the user should type in.
	static const FName ColorPickerIdTag = TEXT("ColorPickerID");
	static const FName ColorPickerChannelTag = TEXT("ColorPickerChannel");
	static const FName ColorPickerTextureTag = TEXT("ColorPickerTexture");

	static const FString ColorPickerChannelU = TEXT("U");
	static const FString ColorPickerChannelV = TEXT("V");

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

bool FCharacterWardrobeParameterOverridesDetails::FPendingColorPicker::HasBothChannels() const
{
	return UHandle.IsValid() && VHandle.IsValid() && URow && VRow;
}

void FCharacterWardrobeParameterOverridesDetails::FPendingColorPicker::Reset()
{
	*this = FPendingColorPicker();
}

FCharacterWardrobeParameterOverridesDetails::FCharacterWardrobeParameterOverridesDetails(
	const TSharedPtr<IPropertyHandle> InBagProperty,
	const TSharedPtr<IPropertyUtilities>& InPropertyUtilities,
	UCharacterWardrobeItemState* InItemState)
	// The bag mirrors the parameters the pipeline assembled, so the schema is not the user's to edit.
	: FPropertyBagInstanceDataDetails(InBagProperty, InPropertyUtilities, /*bInFixedLayout*/ true)
	, ItemState(InItemState)
{
}

void FCharacterWardrobeParameterOverridesDetails::OnChildRowAdded(IDetailPropertyRow& InChildRow)
{
	const TSharedPtr<IPropertyHandle> RowHandle = InChildRow.GetPropertyHandle();
	if (!RowHandle.IsValid())
	{
		return;
	}

	// A channel of a color picker is presented by the pair's own row, which brings its own reset covering both
	// channels. Installing this one as well would leave the row with two overrides, which fails when the widget is
	// built, so claimed rows are left alone here.
	if (HandleColorPickerChannelRow(RowHandle, InChildRow))
	{
		return;
	}

	InChildRow.OverrideResetToDefault(
		FResetToDefaultOverride::Create(
			TAttribute<bool>::CreateStatic(&UE::CharacterEditPipelineTools::Private::CanResetToDefault, RowHandle, ItemState),
			FSimpleDelegate::CreateStatic(&UE::CharacterEditPipelineTools::Private::ResetToDefault, RowHandle, ItemState)));
}

bool FCharacterWardrobeParameterOverridesDetails::HandleColorPickerChannelRow(
	const TSharedPtr<IPropertyHandle>& InRowHandle,
	IDetailPropertyRow& InChildRow)
{
	using namespace UE::CharacterEditPipelineTools::Private;

	const FProperty* RowProperty = InRowHandle->GetProperty();
	if (!RowProperty
		|| !RowProperty->HasMetaData(ColorPickerIdTag)
		|| !RowProperty->HasMetaData(ColorPickerChannelTag)
		|| !RowProperty->HasMetaData(ColorPickerTextureTag))
	{
		return false;
	}

	// The picker deals in a pair of floats. Anything else keeps the row the generic layout gave it, rather than
	// being written through as a type it is not.
	if (!RowProperty->IsA<FFloatProperty>())
	{
		return false;
	}

	const FName ColorPickerId = *RowProperty->GetMetaData(ColorPickerIdTag);

	// Channels of a different picker mean the held one never completed. Drop it, or its stale channel would pair
	// with a channel of this one.
	if (!PendingColorPicker.Id.IsNone() && PendingColorPicker.Id != ColorPickerId)
	{
		PendingColorPicker.Reset();
	}

	const FString Channel = RowProperty->GetMetaData(ColorPickerChannelTag);
	if (Channel == ColorPickerChannelU)
	{
		PendingColorPicker.UHandle = InRowHandle;
		PendingColorPicker.URow = &InChildRow;
	}
	else if (Channel == ColorPickerChannelV)
	{
		PendingColorPicker.VHandle = InRowHandle;
		PendingColorPicker.VRow = &InChildRow;
	}
	else
	{
		// Tagged with a channel the picker has no axis for.
		return false;
	}

	PendingColorPicker.Id = ColorPickerId;

	if (PendingColorPicker.HasBothChannels())
	{
		// Failing to resolve the swatch leaves both rows as plain values, which is still editable.
		if (UTexture2D* ColorPickerTexture = LoadColorPickerTexture(RowProperty->GetMetaData(ColorPickerTextureTag)))
		{
			MakeUVColorPickerRow(ColorPickerTexture);
		}
		else
		{
			// The combined widget was never built, so give both channels the same authored-default reset
			// OnChildRowAdded installs for an ordinary row, rather than leaving them on the generic
			// property-bag reset.
			PendingColorPicker.URow->OverrideResetToDefault(
				FResetToDefaultOverride::Create(
					TAttribute<bool>::CreateStatic(&UE::CharacterEditPipelineTools::Private::CanResetToDefault, PendingColorPicker.UHandle, ItemState),
					FSimpleDelegate::CreateStatic(&UE::CharacterEditPipelineTools::Private::ResetToDefault, PendingColorPicker.UHandle, ItemState)));

			PendingColorPicker.VRow->OverrideResetToDefault(
				FResetToDefaultOverride::Create(
					TAttribute<bool>::CreateStatic(&UE::CharacterEditPipelineTools::Private::CanResetToDefault, PendingColorPicker.VHandle, ItemState),
					FSimpleDelegate::CreateStatic(&UE::CharacterEditPipelineTools::Private::ResetToDefault, PendingColorPicker.VHandle, ItemState)));
		}

		PendingColorPicker.Reset();
	}

	return true;
}

void FCharacterWardrobeParameterOverridesDetails::MakeUVColorPickerRow(UTexture2D* InColorPickerTexture)
{
	namespace Private = UE::CharacterEditPipelineTools::Private;

	const TSharedPtr<IPropertyHandle> UHandle = PendingColorPicker.UHandle;
	const TSharedPtr<IPropertyHandle> VHandle = PendingColorPicker.VHandle;

	// Both channels are driven from the U row, which is named for the picker as a whole rather than for its first
	// channel. Only the handles are captured: the bag's memory is reallocated whenever the tool regenerates the
	// parameters, and the picker's pop-up window outlives this row, so anything resolved from the bag now would be
	// read through a dangling pointer later.
	PendingColorPicker.URow->CustomWidget()
		.NameContent()
		[
			SNew(STextBlock)
			.Text(Private::MakeColorPickerDisplayText(PendingColorPicker.Id))
			.Font(FAppStyle::Get().GetFontStyle(TEXT("PropertyWindow.NormalFont")))
		]
		.ValueContent()
		.MaxDesiredWidth(160.f)
		[
			SNew(SUVColorPicker)
			.ULabelOverride(UHandle->GetPropertyDisplayName())
			.VLabelOverride(VHandle->GetPropertyDisplayName())
			.ColorPickerTexture(InColorPickerTexture)
			.UV(this, &FCharacterWardrobeParameterOverridesDetails::GetColorPickerUV, UHandle, VHandle)
			.OnUVChanged(this, &FCharacterWardrobeParameterOverridesDetails::OnColorPickerUVChanged, UHandle, VHandle, PendingColorPicker.Id)
		]
		// The pair reads as one value, so its reset offers itself while either channel differs from its default and
		// restores both. Only the U row needs it, the V row being hidden below.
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

	PendingColorPicker.VHandle->MarkHiddenByCustomization();
	PendingColorPicker.VRow->Visibility(EVisibility::Collapsed);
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
	ParametersCategory.AddCustomBuilder(
		MakeShared<FCharacterWardrobeParameterOverridesDetails>(
			BagHandle, InDetailLayout.GetPropertyUtilities(), ItemState));
}

#undef LOCTEXT_NAMESPACE
