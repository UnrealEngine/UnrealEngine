// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TextureSynthesis/SCharacterTextureSynthesisInputs.h"

#include "CharacterEditToolsLog.h"
#include "DetailWidgetRow.h"
#include "Engine/Texture2D.h"
#include "TextureSynthesis/CharacterTextureSynthesisInputsRows.h"
#include "TextureSynthesis/SCharacterTextureSynthesisTintSlider.h"
#include "ImageUtils.h"
#include "Framework/Commands/UIAction.h"
#include "Textures/SlateIcon.h"
#include "MaterialEdit/CharacterMaterialEditViewSettings.h"
#include "MaterialEdit/Widgets/SCharacterUVColorPicker.h"
#include "MaterialEdit/Widgets/UVColorSliceValueTypeInterface.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "TextureModel.h"
#include "TextureSynthesisModel.h"
#include "UObject/Class.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCharacterTextureSynthesisInputs"

namespace UE::CharacterTextureSynthesisInputs::Private
{
	using UE::TextureSynthesis::EColorPicker;

	/** The size of the slice images the swatches show; the swatch stretches them. */
	constexpr int32 PickerSliceSize = 256;

	int32 PickerIndex(EColorPicker InPicker)
	{
		return InPicker == EColorPicker::SkinTone ? 0 : 1;
	}

	FColor& GetColor(FStylizedTextureSynthesisInputs& InInputs, EColorPicker InPicker)
	{
		return InPicker == EColorPicker::SkinTone ? InInputs.SkinColor : InInputs.LipColor;
	}

	FColor GetColor(const FStylizedTextureSynthesisInputs& InInputs, EColorPicker InPicker)
	{
		return InPicker == EColorPicker::SkinTone ? InInputs.SkinColor : InInputs.LipColor;
	}

	/** Whether two colors are the same in R, G and B; the inputs ignore alpha. */
	bool IsSameColor(const FColor& InA, const FColor& InB)
	{
		return InA.R == InB.R && InA.G == InB.G && InA.B == InB.B;
	}

	int32 GetMiddleSlice(const UE::TextureSynthesis::IStylizedTextureSynthesisModel& InModel)
	{
		return FMath::Max(InModel.GetNumPickerSlices() - 1, 0) / 2;
	}

	/** The color InModel's picker shows at InUV of one slice, as the swatch draws it (the picker color is encoded sRGB). */
	FLinearColor GetModelPickerColor(const UE::TextureSynthesis::IStylizedTextureSynthesisModel& InModel, EColorPicker InPicker, int32 InSlice, const FVector2f& InUV)
	{
		FColor Color = FColor::Black;
		FString Error;
		return InModel.GetPickerColor(InPicker, InSlice, InUV.X, InUV.Y, Color, Error) ? FLinearColor(Color) : FLinearColor::Black;
	}
}

FCharacterTextureSynthesisPickerPositions::FPosition FCharacterTextureSynthesisPickerPositions::Resolve(
	const UE::TextureSynthesis::IStylizedTextureSynthesisModel& InModel, EColorPicker InPicker, const FColor& InColor)
{
	using namespace UE::CharacterTextureSynthesisInputs::Private;

	TOptional<FEntry>& Entry = Entries[PickerIndex(InPicker)];
	if (Entry.IsSet() && Entry->Model == &InModel && IsSameColor(Entry->Color, InColor))
	{
		return Entry->Position;
	}

	FPosition Position;
	UE::TextureSynthesis::FPickerPosition Found;
	FString Error;
	if (InModel.GetPickerPosition(InPicker, FColor(InColor.R, InColor.G, InColor.B, 255), Found, Error))
	{
		Position.Slice = Found.SliceIndex;
		Position.UV = FVector2f(static_cast<float>(Found.X), static_cast<float>(Found.Y));
	}
	else
	{
		UE_LOGF(LogCharacterEditTools, Verbose, "Texture synthesis: no picker position for %ls: %ls", *InColor.ToHex(), *Error);
		Position.Slice = GetMiddleSlice(InModel);
	}
	Entry = FEntry{ &InModel, InColor, Position };
	return Position;
}

void FCharacterTextureSynthesisPickerPositions::Remember(const UE::TextureSynthesis::IStylizedTextureSynthesisModel& InModel, EColorPicker InPicker,
	const FColor& InColor, const FPosition& InPosition)
{
	Entries[UE::CharacterTextureSynthesisInputs::Private::PickerIndex(InPicker)] = FEntry{ &InModel, InColor, InPosition };
}

SCharacterTextureSynthesisInputs::SCharacterTextureSynthesisInputs() = default;

SCharacterTextureSynthesisInputs::~SCharacterTextureSynthesisInputs() = default;

void SCharacterTextureSynthesisInputs::Construct(const FArguments& InArgs)
{
	InputsHandle = InArgs._InputsHandle;
	Context = InArgs._Context;
	Row = InArgs._Row;
	Positions = InArgs._Positions ? InArgs._Positions : MakeShared<FCharacterTextureSynthesisPickerPositions>();
	PickerDisplay = InArgs._PickerDisplay;
	bShowPickerValue = InArgs._bShowPickerValue;
	bShowPickerUVSliders = InArgs._bShowPickerUVSliders;

	PlaceholderBrush = *FAppStyle::Get().GetBrush("WhiteBrush");
	PlaceholderBrush.TintColor = FLinearColor(0.08f, 0.08f, 0.08f);
	for (FSliceCache& Cache : SliceCaches)
	{
		Cache.Brush.DrawAs = ESlateBrushDrawType::Image;
	}

	TSharedRef<SWidget> Content = SNullWidget::NullWidget;
	switch (Row)
	{
	case ECharacterTextureSynthesisInputsRow::SkinTone:
		Content = MakePicker(EColorPicker::SkinTone);
		break;
	case ECharacterTextureSynthesisInputsRow::LipColor:
		Content = MakePicker(EColorPicker::LipColor);
		break;
	case ECharacterTextureSynthesisInputsRow::SkinTint:
		Content = MakeTintSlider(EColorPicker::SkinTone);
		break;
	case ECharacterTextureSynthesisInputsRow::LipTint:
		Content = MakeTintSlider(EColorPicker::LipColor);
		break;
	case ECharacterTextureSynthesisInputsRow::FaceTextureIndex:
		Content = MakeFaceTextureIndexEntry();
		break;
	}

	ChildSlot
	[
		Content
	];
}

void SCharacterTextureSynthesisInputs::AddRows(const FCharacterTextureSynthesisInputsRowArgs& InArgs)
{
	const ECharacterTextureSynthesisInputsRow Rows[] =
	{
		ECharacterTextureSynthesisInputsRow::SkinTint,
		ECharacterTextureSynthesisInputsRow::SkinTone,
		ECharacterTextureSynthesisInputsRow::LipTint,
		ECharacterTextureSynthesisInputsRow::LipColor,
		ECharacterTextureSynthesisInputsRow::FaceTextureIndex,
	};
	const TSharedRef<FCharacterTextureSynthesisPickerPositions> Positions = MakeShared<FCharacterTextureSynthesisPickerPositions>();
	for (const ECharacterTextureSynthesisInputsRow RowKind : Rows)
	{
		const FText Label = GetRowLabel(RowKind);
		const TSharedRef<SCharacterTextureSynthesisInputs> Widget = SNew(SCharacterTextureSynthesisInputs)
			.InputsHandle(InArgs.InputsHandle)
			.Context(InArgs.Context)
			.Row(RowKind)
			.Positions(Positions)
			.PickerDisplay(UCharacterMaterialEditViewSettings::MakeColorPickerDisplayAttribute())
			.bShowPickerValue(UCharacterMaterialEditViewSettings::MakeShowColorValuesAttribute())
			.bShowPickerUVSliders(UCharacterMaterialEditViewSettings::MakeShowUVSlidersAttribute());

		// Each row resets only the fields it edits.
		const TWeakPtr<SCharacterTextureSynthesisInputs> WeakWidget = Widget;
		FDetailWidgetRow& WidgetRow = InArgs.AddRow(Label);
		WidgetRow.OverrideResetToDefault(FResetToDefaultOverride::Create(
			FIsResetToDefaultVisible::CreateLambda([WeakWidget](TSharedPtr<IPropertyHandle>)
			{
				const TSharedPtr<SCharacterTextureSynthesisInputs> Pinned = WeakWidget.Pin();
				return Pinned && Pinned->IsModelReady() && Pinned->DiffersFromDefault();
			}),
			FResetToDefaultHandler::CreateLambda([WeakWidget](TSharedPtr<IPropertyHandle>)
			{
				if (const TSharedPtr<SCharacterTextureSynthesisInputs> Pinned = WeakWidget.Pin())
				{
					Pinned->ResetToDefault();
				}
			})));

		// A picker row's context menu also copies and pastes its color's value; the row's own Copy and Paste keep carrying
		// the whole inputs value.
		if (GetRowPicker(RowKind).IsSet())
		{
			WidgetRow
				.AddCustomContextMenuAction(FUIAction(FExecuteAction::CreateLambda([WeakWidget]()
					{
						const TSharedPtr<SCharacterTextureSynthesisInputs> Pinned = WeakWidget.Pin();
						if (Pinned && Pinned->GetColorPicker())
						{
							Pinned->GetColorPicker()->CopyColorValue();
						}
					})),
					LOCTEXT("CopyColorValue", "Copy Color Value"),
					FText::Format(LOCTEXT("CopyColorValueToolTip", "Copy the {0} color as hex sRGB (RRGGBBAA)."), Label),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"))
				.AddCustomContextMenuAction(FUIAction(
					FExecuteAction::CreateLambda([WeakWidget]()
					{
						const TSharedPtr<SCharacterTextureSynthesisInputs> Pinned = WeakWidget.Pin();
						if (Pinned && Pinned->GetColorPicker())
						{
							Pinned->GetColorPicker()->PasteColorValueFromClipboard();
						}
					}),
					FCanExecuteAction::CreateLambda([WeakWidget]()
					{
						const TSharedPtr<SCharacterTextureSynthesisInputs> Pinned = WeakWidget.Pin();
						return Pinned && Pinned->IsModelReady();
					})),
					LOCTEXT("PasteColorValue", "Paste Color Value"),
					FText::Format(LOCTEXT("PasteColorValueToolTip", "Set {0} to the nearest color the model's picker holds to the copied color (hex, R, G, B or a copied color property)."), Label),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Paste"));
		}

		// The value column as wide as the panel's UV color rows: a picker row sizes its color block itself, so that an
		// expanded picker or its values can take the column's width. The tint rows are wider, so a tint bar gives each
		// slice about two pixels.
		const bool bWideRow = RowKind == ECharacterTextureSynthesisInputsRow::SkinTint || RowKind == ECharacterTextureSynthesisInputsRow::LipTint;
		WidgetRow
			.NameContent()
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(FAppStyle::Get().GetFontStyle(TEXT("PropertyWindow.NormalFont")))
			]
			.ValueContent()
			.MinDesiredWidth(125.0f)
			.MaxDesiredWidth(GetRowPicker(RowKind).IsSet() ? TOptional<float>() : TOptional<float>(bWideRow ? 300.0f : 160.0f))
			[
				Widget
			];
	}
}

TOptional<UE::TextureSynthesis::EColorPicker> SCharacterTextureSynthesisInputs::GetRowPicker(ECharacterTextureSynthesisInputsRow InRow)
{
	switch (InRow)
	{
	case ECharacterTextureSynthesisInputsRow::SkinTone:
		return EColorPicker::SkinTone;
	case ECharacterTextureSynthesisInputsRow::LipColor:
		return EColorPicker::LipColor;
	default:
		return {};
	}
}

FText SCharacterTextureSynthesisInputs::GetRowLabel(ECharacterTextureSynthesisInputsRow InRow)
{
	switch (InRow)
	{
	case ECharacterTextureSynthesisInputsRow::SkinTone:
		return LOCTEXT("SkinTone", "Skin Tone");
	case ECharacterTextureSynthesisInputsRow::LipColor:
		return LOCTEXT("LipColor", "Lip Color");
	case ECharacterTextureSynthesisInputsRow::SkinTint:
		return LOCTEXT("SkinTint", "Skin Tint");
	case ECharacterTextureSynthesisInputsRow::LipTint:
		return LOCTEXT("LipTint", "Lip Tint");
	case ECharacterTextureSynthesisInputsRow::FaceTextureIndex:
	default:
		return LOCTEXT("FaceTextureIndex", "Face Texture Index");
	}
}

bool SCharacterTextureSynthesisInputs::GetValues(FStylizedTextureSynthesisInputs& OutValues) const
{
	void* Data = nullptr;
	const FStructProperty* Property = InputsHandle.IsValid() && InputsHandle->IsValidHandle() ? CastField<FStructProperty>(InputsHandle->GetProperty()) : nullptr;
	if (!Property || Property->Struct != FStylizedTextureSynthesisInputs::StaticStruct()
		|| InputsHandle->GetValueData(Data) != FPropertyAccess::Success || !Data)
	{
		return false;
	}
	OutValues = *static_cast<const FStylizedTextureSynthesisInputs*>(Data);
	return true;
}

const UE::TextureSynthesis::IStylizedTextureSynthesisModel* SCharacterTextureSynthesisInputs::GetStylizedModel(TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel>& OutModel) const
{
	OutModel = Context ? Context->GetReadyModel() : nullptr;
	return OutModel ? OutModel->GetExtension<UE::TextureSynthesis::IStylizedTextureSynthesisModel>() : nullptr;
}

bool SCharacterTextureSynthesisInputs::IsModelReady() const
{
	TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> Model;
	return GetStylizedModel(Model) != nullptr;
}

int32 SCharacterTextureSynthesisInputs::GetNumPickerSlices() const
{
	TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> Model;
	const UE::TextureSynthesis::IStylizedTextureSynthesisModel* Stylized = GetStylizedModel(Model);
	return Stylized ? FMath::Max(Stylized->GetNumPickerSlices(), 0) : 0;
}

FText SCharacterTextureSynthesisInputs::GetStatusText() const
{
	if (!Context)
	{
		return LOCTEXT("Unavailable", "Texture synthesis is not available for this character.");
	}
	const FText Status = Context->GetStatusText();
	if (Status.IsEmpty() && !IsModelReady())
	{
		return LOCTEXT("NoPickers", "The texture synthesis model offers no color pickers.");
	}
	return Status;
}

FLinearColor SCharacterTextureSynthesisInputs::GetPickerColor(EColorPicker InPicker) const
{
	FStylizedTextureSynthesisInputs Values;
	if (!GetValues(Values))
	{
		return FLinearColor::Black;
	}
	const FColor Color = UE::CharacterTextureSynthesisInputs::Private::GetColor(Values, InPicker);
	return FLinearColor(FColor(Color.R, Color.G, Color.B, 255));
}

TOptional<FCharacterTextureSynthesisPickerPositions::FPosition> SCharacterTextureSynthesisInputs::GetPickerPosition(EColorPicker InPicker) const
{
	TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> Model;
	const UE::TextureSynthesis::IStylizedTextureSynthesisModel* Stylized = GetStylizedModel(Model);
	FStylizedTextureSynthesisInputs Values;
	if (!Stylized || !GetValues(Values))
	{
		return {};
	}
	return Positions->Resolve(*Stylized, InPicker, UE::CharacterTextureSynthesisInputs::Private::GetColor(Values, InPicker));
}

int32 SCharacterTextureSynthesisInputs::GetMiddleSlice() const
{
	TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> Model;
	const UE::TextureSynthesis::IStylizedTextureSynthesisModel* Stylized = GetStylizedModel(Model);
	return Stylized ? UE::CharacterTextureSynthesisInputs::Private::GetMiddleSlice(*Stylized) : 0;
}

void SCharacterTextureSynthesisInputs::UpdateSliceCache() const
{
	const TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> Model = Context ? Context->GetReadyModel() : nullptr;
	const FString ModelVersion = Model ? Model->GetModelVersion() : FString();
	if (Model == CachedModel.Pin() && ModelVersion == CachedModelVersion)
	{
		return;
	}

	CachedModel = Model;
	CachedModelVersion = ModelVersion;
	for (FSliceCache& Cache : SliceCaches)
	{
		Cache.Textures.Reset();
		Cache.RecentSlices.Reset();
		Cache.Brush.SetResourceObject(nullptr);
	}
	for (FTintColorCache& Cache : TintColorCaches)
	{
		Cache = FTintColorCache();
	}
}

const TArray<FLinearColor>& SCharacterTextureSynthesisInputs::GetTintColors(EColorPicker InPicker) const
{
	using namespace UE::CharacterTextureSynthesisInputs::Private;

	static const TArray<FLinearColor> NoColors;
	UpdateSliceCache();
	TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> Model;
	const UE::TextureSynthesis::IStylizedTextureSynthesisModel* Stylized = GetStylizedModel(Model);
	const TOptional<FCharacterTextureSynthesisPickerPositions::FPosition> Position = GetPickerPosition(InPicker);
	if (!Stylized || Model != CachedModel.Pin() || !Position.IsSet())
	{
		return NoColors;
	}

	// TS has no color per tint: a slice is a level along the picker's third axis, and the color at a position depends on
	// the slice's in-gamut region. Each slice's color at the current position is what moving the tint there gives; the
	// model computes it on the CPU from the picker space, without texture synthesis.
	const FVector2f UV = Position->UV;
	const int32 NumSlices = FMath::Max(Stylized->GetNumPickerSlices(), 0);
	FTintColorCache& Cache = TintColorCaches[PickerIndex(InPicker)];
	if (Cache.UV != UV || Cache.Colors.Num() != NumSlices)
	{
		Cache.UV = UV;
		Cache.Colors.SetNumUninitialized(NumSlices);
		for (int32 Slice = 0; Slice < NumSlices; ++Slice)
		{
			Cache.Colors[Slice] = GetModelPickerColor(*Stylized, InPicker, Slice, UV);
		}
	}
	return Cache.Colors;
}

const FSlateBrush* SCharacterTextureSynthesisInputs::GetSwatchBrush(EColorPicker InPicker) const
{
	using namespace UE::CharacterTextureSynthesisInputs::Private;

	UpdateSliceCache();
	TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> Model;
	const UE::TextureSynthesis::IStylizedTextureSynthesisModel* Stylized = GetStylizedModel(Model);
	const TOptional<FCharacterTextureSynthesisPickerPositions::FPosition> Position = GetPickerPosition(InPicker);
	if (!Stylized || Model != CachedModel.Pin() || !Position.IsSet())
	{
		return &PlaceholderBrush;
	}

	const int32 Slice = Position->Slice;
	FSliceCache& Cache = SliceCaches[PickerIndex(InPicker)];
	TStrongObjectPtr<UTexture2D>* Texture = Cache.Textures.Find(Slice);
	if (!Texture)
	{
		// A slice that the model cannot make is cached as missing too, so it is not asked again every frame.
		FImage Image;
		FString Error;
		UTexture2D* NewTexture = nullptr;
		if (Stylized->GetPickerSlice(InPicker, Slice, PickerSliceSize, Image, Error))
		{
			NewTexture = FImageUtils::CreateTexture2DFromImage(Image);
		}
		else
		{
			UE_LOGF(LogCharacterEditTools, Verbose, "Texture synthesis: no picker slice %d: %ls", Slice, *Error);
		}
		Texture = &Cache.Textures.Add(Slice, TStrongObjectPtr<UTexture2D>(NewTexture));
	}
	Cache.RecentSlices.Remove(Slice);
	Cache.RecentSlices.Add(Slice);
	for (int32 Index = 0; Cache.RecentSlices.Num() > MaxCachedSlices && Index < Cache.RecentSlices.Num() - 1;)
	{
		const int32 Oldest = Cache.RecentSlices[Index];
		const TStrongObjectPtr<UTexture2D>* OldestTexture = Cache.Textures.Find(Oldest);
		if (OldestTexture && OldestTexture->IsValid() && Cache.Brush.GetResourceObject() == OldestTexture->Get())
		{
			++Index;
			continue;
		}
		Cache.Textures.Remove(Oldest);
		Cache.RecentSlices.RemoveAt(Index);
	}
	Texture = Cache.Textures.Find(Slice);

	if (!Texture->IsValid())
	{
		return &PlaceholderBrush;
	}

	// The swatch sizes itself as the panel's UV color rows do; the slice image is stretched to it.
	if (Cache.Brush.GetResourceObject() != Texture->Get())
	{
		Cache.Brush.SetResourceObject(Texture->Get());
	}
	return &Cache.Brush;
}

int32 SCharacterTextureSynthesisInputs::GetNumCachedSlices(EColorPicker InPicker) const
{
	return SliceCaches[UE::CharacterTextureSynthesisInputs::Private::PickerIndex(InPicker)].Textures.Num();
}

void SCharacterTextureSynthesisInputs::WriteValues(TFunctionRef<void(FStylizedTextureSynthesisInputs&)> InEdit, bool bInIsInteractive)
{
	FStylizedTextureSynthesisInputs Values;
	if (!InputsHandle.IsValid() || !InputsHandle->IsValidHandle() || !InputsHandle->IsEditable() || !GetValues(Values))
	{
		return;
	}

	// The struct is written as one value, so that a pick is one change for the material edit tool, and the release is
	// one commit.
	const FStylizedTextureSynthesisInputs ValuesBefore = Values;
	InEdit(Values);

	// The numeric entries report the value they show whenever it changes elsewhere (their text box raises OnTextChanged
	// for a new bound text), as an interactive change; one that changes nothing must not open a drag transaction that no
	// release would close.
	if (bInIsInteractive && FStylizedTextureSynthesisInputs::StaticStruct()->CompareScriptStruct(&ValuesBefore, &Values, PPF_None))
	{
		return;
	}

	// Every field is exported (the value is its own defaults): without defaults, fields that are zero (an index of 0) would
	// be left out, and importing the text would keep their previous values.
	FString Text;
	FStylizedTextureSynthesisInputs::StaticStruct()->ExportText(Text, &Values, /*Defaults*/ &Values, /*OwnerObject*/ nullptr, PPF_None, /*ExportRootScope*/ nullptr);

	// A drag previews (the tool's PreviewState) and its release commits (the tool's Commit). One transaction spans the
	// drag: it opens at the first interactive change, before the handle modifies the objects, so that undo restores the
	// inputs from before the drag, and the release closes it. A change that is not part of a drag is its own transaction.
	const FText Description = FText::Format(LOCTEXT("EditInputs", "Edit {0}"), InputsHandle->GetPropertyDisplayName());
	if (bInIsInteractive)
	{
		if (!DragTransaction)
		{
			DragTransaction = MakeUnique<FScopedTransaction>(Description);
		}
		InputsHandle->SetValueFromFormattedString(Text, EPropertyValueSetFlags::InteractiveChange);
	}
	else
	{
		TUniquePtr<FScopedTransaction> Transaction = MoveTemp(DragTransaction);
		if (!Transaction)
		{
			Transaction = MakeUnique<FScopedTransaction>(Description);
		}
		InputsHandle->SetValueFromFormattedString(Text, EPropertyValueSetFlags::DefaultFlags);
	}
}

void SCharacterTextureSynthesisInputs::WritePickerPosition(EColorPicker InPicker, const FCharacterTextureSynthesisPickerPositions::FPosition& InPosition,
	bool bInIsInteractive)
{
	TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> Model;
	const UE::TextureSynthesis::IStylizedTextureSynthesisModel* Stylized = GetStylizedModel(Model);
	if (!Stylized)
	{
		return;
	}

	FColor Color = FColor::Black;
	FString Error;
	if (!Stylized->GetPickerColor(InPicker, InPosition.Slice, InPosition.UV.X, InPosition.UV.Y, Color, Error))
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Texture synthesis: no picker color at slice %d (%.3f, %.3f): %ls", InPosition.Slice,
			InPosition.UV.X, InPosition.UV.Y, *Error);
		return;
	}

	Color.A = 255;
	Positions->Remember(*Stylized, InPicker, Color, InPosition);
	WriteValues([InPicker, Color](FStylizedTextureSynthesisInputs& InOutValues)
	{
		UE::CharacterTextureSynthesisInputs::Private::GetColor(InOutValues, InPicker) = Color;
	}, bInIsInteractive);
}

void SCharacterTextureSynthesisInputs::HandleUVChanged(EColorPicker InPicker, const FVector2f& InUV, bool bInIsDragging)
{
	TOptional<FCharacterTextureSynthesisPickerPositions::FPosition> Position = GetPickerPosition(InPicker);
	if (!Position.IsSet())
	{
		return;
	}

	Position->UV = FVector2f(FMath::Clamp(InUV.X, 0.0f, 1.0f), FMath::Clamp(InUV.Y, 0.0f, 1.0f));
	WritePickerPosition(InPicker, Position.GetValue(), bInIsDragging);
}

void SCharacterTextureSynthesisInputs::HandleSliceChanged(EColorPicker InPicker, int32 InSlice, bool bInIsInteractive)
{
	const int32 NumSlices = GetNumPickerSlices();
	TOptional<FCharacterTextureSynthesisPickerPositions::FPosition> Position = GetPickerPosition(InPicker);
	if (NumSlices <= 0 || !Position.IsSet())
	{
		return;
	}

	// U and V stay where they are: the tint moves the same position through the slices, each a swatch of its own.
	Position->Slice = FMath::Clamp(InSlice, 0, NumSlices - 1);
	WritePickerPosition(InPicker, Position.GetValue(), bInIsInteractive);
}

bool SCharacterTextureSynthesisInputs::DiffersFromDefault() const
{
	using namespace UE::CharacterTextureSynthesisInputs::Private;

	FStylizedTextureSynthesisInputs Values;
	if (!GetValues(Values))
	{
		return false;
	}

	switch (Row)
	{
	case ECharacterTextureSynthesisInputsRow::SkinTone:
	case ECharacterTextureSynthesisInputsRow::LipColor:
	{
		const EColorPicker Picker = Row == ECharacterTextureSynthesisInputsRow::SkinTone ? EColorPicker::SkinTone : EColorPicker::LipColor;
		TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> Model;
		const UE::TextureSynthesis::IStylizedTextureSynthesisModel* Stylized = GetStylizedModel(Model);
		const TOptional<FCharacterTextureSynthesisPickerPositions::FPosition> Position = GetPickerPosition(Picker);
		FColor Middle = FColor::Black;
		FString Error;
		return Stylized && Position.IsSet() && Stylized->GetPickerColor(Picker, Position->Slice, 0.5, 0.5, Middle, Error)
			&& !IsSameColor(GetColor(Values, Picker), Middle);
	}
	case ECharacterTextureSynthesisInputsRow::SkinTint:
	case ECharacterTextureSynthesisInputsRow::LipTint:
	{
		const EColorPicker Picker = Row == ECharacterTextureSynthesisInputsRow::SkinTint ? EColorPicker::SkinTone : EColorPicker::LipColor;
		const TOptional<FCharacterTextureSynthesisPickerPositions::FPosition> Position = GetPickerPosition(Picker);
		return Position.IsSet() && Position->Slice != GetMiddleSlice();
	}
	case ECharacterTextureSynthesisInputsRow::FaceTextureIndex:
	default:
		return Values.FaceTextureIndex != FStylizedTextureSynthesisInputs().FaceTextureIndex;
	}
}

void SCharacterTextureSynthesisInputs::ResetToDefault()
{
	switch (Row)
	{
	case ECharacterTextureSynthesisInputsRow::SkinTone:
	case ECharacterTextureSynthesisInputsRow::LipColor:
	{
		const EColorPicker Picker = Row == ECharacterTextureSynthesisInputsRow::SkinTone ? EColorPicker::SkinTone : EColorPicker::LipColor;
		TOptional<FCharacterTextureSynthesisPickerPositions::FPosition> Position = GetPickerPosition(Picker);
		if (Position.IsSet())
		{
			Position->UV = FVector2f(0.5f);
			WritePickerPosition(Picker, Position.GetValue(), /*bInIsInteractive*/ false);
		}
		break;
	}
	case ECharacterTextureSynthesisInputsRow::SkinTint:
	case ECharacterTextureSynthesisInputsRow::LipTint:
	{
		const EColorPicker Picker = Row == ECharacterTextureSynthesisInputsRow::SkinTint ? EColorPicker::SkinTone : EColorPicker::LipColor;
		TOptional<FCharacterTextureSynthesisPickerPositions::FPosition> Position = GetPickerPosition(Picker);
		if (Position.IsSet())
		{
			Position->Slice = GetMiddleSlice();
			WritePickerPosition(Picker, Position.GetValue(), /*bInIsInteractive*/ false);
		}
		break;
	}
	case ECharacterTextureSynthesisInputsRow::FaceTextureIndex:
	default:
		WriteValues([](FStylizedTextureSynthesisInputs& InOutValues)
		{
			InOutValues.FaceTextureIndex = FStylizedTextureSynthesisInputs().FaceTextureIndex;
		}, /*bInIsInteractive*/ false);
		break;
	}
}

int32 SCharacterTextureSynthesisInputs::GetNumFaceTextures() const
{
	// A face texture index is the stylized model's HF index: one face texture per model character.
	TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> Model;
	const UE::TextureSynthesis::IStylizedTextureSynthesisModel* Stylized = GetStylizedModel(Model);
	return Stylized ? FMath::Max(Stylized->GetNumCharacters(), 0) : 0;
}

FText SCharacterTextureSynthesisInputs::GetFaceTextureIndexToolTip() const
{
	TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> Model;
	const UE::TextureSynthesis::IStylizedTextureSynthesisModel* Stylized = GetStylizedModel(Model);
	FStylizedTextureSynthesisInputs Values;
	if (!Stylized || !GetValues(Values))
	{
		return GetStatusText();
	}

	// The model names its characters (chr_0001 for index 0), so a value can be matched with the model's data.
	return FText::Format(LOCTEXT("FaceTextureIndexToolTip", "Face texture {0} of {1} ({2})"),
		FText::AsNumber(Values.FaceTextureIndex), FText::AsNumber(Stylized->GetNumCharacters() - 1),
		FText::FromString(Stylized->GetCharacterName(Values.FaceTextureIndex)));
}

void SCharacterTextureSynthesisInputs::HandleFaceTextureIndexChanged(int32 InFaceTextureIndex, bool bInIsInteractive)
{
	const int32 NumFaceTextures = GetNumFaceTextures();
	if (NumFaceTextures <= 0)
	{
		return;
	}

	const int32 FaceTextureIndex = FMath::Clamp(InFaceTextureIndex, 0, NumFaceTextures - 1);
	WriteValues([FaceTextureIndex](FStylizedTextureSynthesisInputs& InOutValues)
	{
		InOutValues.FaceTextureIndex = FaceTextureIndex;
	}, bInIsInteractive);
}

bool SCharacterTextureSynthesisInputs::HandleColorValueEntered(EColorPicker InPicker, const FColor& InColor)
{
	TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> Model;
	const UE::TextureSynthesis::IStylizedTextureSynthesisModel* Stylized = GetStylizedModel(Model);
	const int32 NumSlices = GetNumPickerSlices();
	if (!Stylized || NumSlices <= 0)
	{
		return false;
	}

	UE::TextureSynthesis::FPickerPosition Found;
	FString Error;
	if (!Stylized->GetPickerPosition(InPicker, FColor(InColor.R, InColor.G, InColor.B, 255), Found, Error))
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Texture synthesis: no picker position for the color value %ls: %ls", *InColor.ToHex(), *Error);
		return false;
	}

	FCharacterTextureSynthesisPickerPositions::FPosition Position;
	Position.Slice = FMath::Clamp(Found.SliceIndex, 0, NumSlices - 1);
	Position.UV = FVector2f(FMath::Clamp(static_cast<float>(Found.X), 0.0f, 1.0f), FMath::Clamp(static_cast<float>(Found.Y), 0.0f, 1.0f));
	WritePickerPosition(InPicker, Position, /*bInIsInteractive*/ false);
	return true;
}

TSharedRef<SWidget> SCharacterTextureSynthesisInputs::MakePicker(EColorPicker InPicker)
{
	const FText Label = GetRowLabel(InPicker == EColorPicker::SkinTone ? ECharacterTextureSynthesisInputsRow::SkinTone : ECharacterTextureSynthesisInputsRow::LipColor);

	// As the panel's UV color rows: a color block of the current color, whose click opens the same picker window (the
	// default swatch size and U and V labels), or that swatch in place. The tint has a row of its own, so the picker has
	// no slice slider; the swatch shows the current tint's slice.
	return SNew(SBox)
		.IsEnabled(this, &SCharacterTextureSynthesisInputs::IsModelReady)
		.ToolTipText(this, &SCharacterTextureSynthesisInputs::GetStatusText)
		[
			SAssignNew(ColorPicker, SCharacterUVColorPicker)
			.Display(PickerDisplay)
			.bShowValue(bShowPickerValue)
			.bShowUVSliders(bShowPickerUVSliders)
			.ColorBlockMinWidth(125.0f)
			.ColorBlockMaxWidth(160.0f)
			.bVIsUp(true)
			.ColorPickerLabel(Label)
			// Bound weakly: the picker's window can outlive this widget until it closes.
			.UV(TAttribute<FVector2f>::CreateSPLambda(this, [this, InPicker]()
			{
				const TOptional<FCharacterTextureSynthesisPickerPositions::FPosition> Position = GetPickerPosition(InPicker);
				return Position.IsSet() ? Position->UV : FVector2f(0.5f);
			}))
			.SwatchImage(TAttribute<const FSlateBrush*>::CreateSPLambda(this, [this, InPicker]()
			{
				return GetSwatchBrush(InPicker);
			}))
			.OnSampleColor(FOnSampleUVColor::CreateSPLambda(this, [this, InPicker](const FVector2f&)
			{
				return GetPickerColor(InPicker);
			}))
			.OnUVChanged(FOnCharacterUVChanged::CreateSPLambda(this, [this, InPicker](const FVector2f& InUV, bool bInIsDragging)
			{
				HandleUVChanged(InPicker, InUV, bInIsDragging);
			}))
			.OnColorValueEntered(FOnUVColorValueEntered::CreateSPLambda(this, [this, InPicker](const FColor& InColor)
			{
				return HandleColorValueEntered(InPicker, InColor);
			}))
		];
}

TSharedRef<SWidget> SCharacterTextureSynthesisInputs::MakeTintSlider(EColorPicker InPicker)
{
	const TAttribute<int32> NumSlices = TAttribute<int32>::CreateSP(this, &SCharacterTextureSynthesisInputs::GetNumPickerSlices);
	const TAttribute<TOptional<int32>> MaxSlice = TAttribute<TOptional<int32>>::CreateSPLambda(this, [NumSlices]()
	{
		return TOptional<int32>(FMath::Max(NumSlices.Get() - 1, 0));
	});

	// The slider moves in whole slices and reads in the model's tint units, as the picker window's slice slider did.
	const TSharedRef<UE::CharacterEditToolsEditor::Private::FUVColorSliceValueTypeInterface> TintTypeInterface =
		MakeShared<UE::CharacterEditToolsEditor::Private::FUVColorSliceValueTypeInterface>(NumSlices,
			FOnGetUVColorSliceValue::CreateSPLambda(this, [this, InPicker](int32 InSlice)
			{
				TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> Model;
				const UE::TextureSynthesis::IStylizedTextureSynthesisModel* Stylized = GetStylizedModel(Model);
				return Stylized ? Stylized->GetPickerSliceTint(InPicker, InSlice) : static_cast<double>(InSlice);
			}));

	const auto GetSlice = [this, InPicker]()
	{
		const TOptional<FCharacterTextureSynthesisPickerPositions::FPosition> Position = GetPickerPosition(InPicker);
		return Position.IsSet() ? TOptional<int32>(Position->Slice) : TOptional<int32>();
	};

	// A bar of the slices' colors with a handle on the current slice, as a hue slider: a drag moves in whole slices and
	// previews (the color block and an open picker's swatch follow), the release commits once. Beside it, the slice's
	// tint value, which can be typed or spun as before.
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		.Padding(0.0f, 2.0f, 4.0f, 2.0f)
		[
			SAssignNew(TintSlider, SCharacterTextureSynthesisTintSlider)
			.IsEnabled(this, &SCharacterTextureSynthesisInputs::IsModelReady)
			.SliceColors(SCharacterTextureSynthesisTintSlider::FGetSliceColors::CreateSPLambda(this, [this, InPicker]()
			{
				return TConstArrayView<FLinearColor>(GetTintColors(InPicker));
			}))
			.Slice_Lambda(GetSlice)
			.ToolTipText_Lambda([this, GetSlice, TintTypeInterface]()
			{
				const TOptional<int32> Slice = GetSlice();
				const int32 NumModelSlices = GetNumPickerSlices();
				if (NumModelSlices <= 0 || !Slice.IsSet())
				{
					return GetStatusText();
				}
				return FText::Format(LOCTEXT("TintSliderToolTip", "Tint {0} (slice {1} of {2}). The bar shows each tint's color at the current position."),
					FText::FromString(TintTypeInterface->ToString(Slice.GetValue())), FText::AsNumber(Slice.GetValue()), FText::AsNumber(NumModelSlices - 1));
			})
			.OnSliceDragged_Lambda([this, InPicker](int32 InSlice)
			{
				HandleSliceChanged(InPicker, InSlice, /*bInIsInteractive*/ true);
			})
			.OnSliceCommitted_Lambda([this, InPicker](int32 InSlice)
			{
				HandleSliceChanged(InPicker, InSlice, /*bInIsInteractive*/ false);
			})
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(64.0f)
			[
				SAssignNew(TintEntry, SNumericEntryBox<int32>)
				.IsEnabled(this, &SCharacterTextureSynthesisInputs::IsModelReady)
				.ToolTipText(this, &SCharacterTextureSynthesisInputs::GetStatusText)
				.AllowSpin(true)
				.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
				.TypeInterface(TintTypeInterface)
				.MinValue(0)
				.MinSliderValue(0)
				.MaxValue(MaxSlice)
				.MaxSliderValue(MaxSlice)
				.PreventThrottling(true)
				.UndeterminedString(LOCTEXT("MultipleValues", "Multiple Values"))
				.Value_Lambda(GetSlice)
				// Spinning previews, as a drag on the bar does; the release or a typed value commits.
				.OnValueChanged_Lambda([this, InPicker](int32 InNewSlice)
				{
					HandleSliceChanged(InPicker, InNewSlice, /*bInIsInteractive*/ true);
				})
				.OnValueCommitted_Lambda([this, InPicker](int32 InNewSlice, ETextCommit::Type)
				{
					HandleSliceChanged(InPicker, InNewSlice, /*bInIsInteractive*/ false);
				})
			]
		];
}

TSharedRef<SWidget> SCharacterTextureSynthesisInputs::MakeFaceTextureIndexEntry()
{
	const TAttribute<TOptional<int32>> MaxIndex = TAttribute<TOptional<int32>>::CreateSPLambda(this, [this]()
	{
		return TOptional<int32>(FMath::Max(GetNumFaceTextures() - 1, 0));
	});

	return SAssignNew(FaceTextureIndexEntry, SNumericEntryBox<int32>)
		.IsEnabled(this, &SCharacterTextureSynthesisInputs::IsModelReady)
		.AllowSpin(true)
		.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
		.MinValue(0)
		.MinSliderValue(0)
		.MaxValue(MaxIndex)
		.MaxSliderValue(MaxIndex)
		.PreventThrottling(true)
		.UndeterminedString(LOCTEXT("MultipleValues", "Multiple Values"))
		.Value_Lambda([this]()
		{
			FStylizedTextureSynthesisInputs Values;
			return GetValues(Values) ? TOptional<int32>(Values.FaceTextureIndex) : TOptional<int32>();
		})
		.ToolTipText(this, &SCharacterTextureSynthesisInputs::GetFaceTextureIndexToolTip)
		// Spinning previews, as a picker drag does; the release or a typed value commits.
		.OnValueChanged_Lambda([this](int32 InNewValue)
		{
			HandleFaceTextureIndexChanged(InNewValue, /*bInIsInteractive*/ true);
		})
		.OnValueCommitted_Lambda([this](int32 InNewValue, ETextCommit::Type)
		{
			HandleFaceTextureIndexChanged(InNewValue, /*bInIsInteractive*/ false);
		});
}

#undef LOCTEXT_NAMESPACE
