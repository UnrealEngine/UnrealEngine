// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialEdit/Customization/CharacterMaterialEditParameterDetails.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "DetailWidgetRow.h"
#include "Engine/Texture2D.h"
#include "IDetailPropertyRow.h"
#include "MaterialEdit/Widgets/STextureSelectionComboBox.h"
#include "MaterialEdit/Widgets/SUVColorPicker.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditUVMappings.h"
#include "UObject/EnumProperty.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "CharacterMaterialEditParameterDetails"

namespace
{
	float ClampToPropertyRange(const TSharedPtr<IPropertyHandle>& Handle, float Value)
	{
		float MinValue = 0.0f;
		float MaxValue = 1.0f;
		if (const FProperty* Property = Handle->GetProperty())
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
		return FMath::Clamp(Value, MinValue, MaxValue);
	}
}

struct FCharacterMaterialEditParameterDetails::FImpl
{
	struct FUVMapping
	{
		FName UPath;
		FName VPath;
		FText Label;
		TSoftObjectPtr<UTexture2D> Texture;
	};

	struct FPair
	{
		FMaterialParameterProperty U;
		FMaterialParameterProperty V;
		FText Label;
		TStrongObjectPtr<UTexture2D> Texture;
		bool bAmbiguous = false;
	};

	TArray<FUVMapping> UVMappings;
	TArray<FCharacterMaterialEditTextureSelectionMapping> TextureMappings;
	TMap<int32, FPair> Pairs;
	TSet<FName> MergedPaths;

	int32 FindUVMapping(FName Path) const
	{
		return UVMappings.IndexOfByPredicate([Path](const FUVMapping& Mapping)
		{
			return Mapping.UPath == Path || Mapping.VPath == Path;
		});
	}

	const FCharacterMaterialEditTextureSelectionMapping* FindTextureMapping(FName Path) const
	{
		return TextureMappings.FindByPredicate([Path](const FCharacterMaterialEditTextureSelectionMapping& Mapping)
		{
			return Mapping.PropertyName == Path;
		});
	}
};

FCharacterMaterialEditParameterDetails::FCharacterMaterialEditParameterDetails()
	: Impl(MakePimpl<FImpl>())
{
}

FCharacterMaterialEditParameterDetails::~FCharacterMaterialEditParameterDetails() = default;

void FCharacterMaterialEditParameterDetails::Reset()
{
	Impl->UVMappings.Reset();
	Impl->TextureMappings.Reset();
	Impl->Pairs.Reset();
	Impl->MergedPaths.Reset();
}

bool FCharacterMaterialEditParameterDetails::IsGroupingProperty(const FProperty* Property)
{
	const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
	return StructProperty && StructProperty->ArrayDim == 1 && !UCharacterMaterialEditConfig::IsLeafValueStruct(StructProperty->Struct);
}

FName FCharacterMaterialEditParameterDetails::MakePath(FName ParentPath, const FProperty* Property)
{
	return ParentPath.IsNone() ? Property->GetFName() : FName(*(ParentPath.ToString() + TEXT(".") + Property->GetName()));
}

void FCharacterMaterialEditParameterDetails::CollectVisibleParameterProperties(const TArray<TSharedPtr<IPropertyHandle>>& Properties,
	TArray<FMaterialParameterProperty>& OutLeaves, TFunctionRef<bool(FName)> IsVisible, FName ParentPath)
{
	for (const TSharedPtr<IPropertyHandle>& Handle : Properties)
	{
		const FProperty* Property = Handle.IsValid() && Handle->IsValidHandle() ? Handle->GetProperty() : nullptr;
		if (!Property)
		{
			continue;
		}
		const FName Path = MakePath(ParentPath, Property);
		if (IsGroupingProperty(Property))
		{
			uint32 NumChildren = 0;
			Handle->GetNumChildren(NumChildren);
			TArray<TSharedPtr<IPropertyHandle>> Children;
			Children.Reserve(NumChildren);
			for (uint32 Index = 0; Index < NumChildren; ++Index)
			{
				Children.Add(Handle->GetChildHandle(Index));
			}
			CollectVisibleParameterProperties(Children, OutLeaves, IsVisible, Path);
		}
		else if (IsVisible(Path))
		{
			OutLeaves.Add({Path, Handle});
		}
	}
}

void FCharacterMaterialEditParameterDetails::Prepare(const UCharacterMaterialEditConfig* Config, const TArray<FMaterialParameterProperty>& VisibleLeaves)
{
	Reset();
	FImpl& Data = *Impl;
	if (IsValid(Config))
	{
		for (const UCharacterMaterialEditMapping* Mapping : Config->Mappings)
		{
			if (!IsValid(Mapping))
			{
				continue;
			}
			if (const UCharacterMaterialEditUVMappings* UVGroup = Cast<UCharacterMaterialEditUVMappings>(Mapping))
			{
				for (const FCharacterMaterialEditUVMapping& Entry : UVGroup->Mappings)
				{
					Data.UVMappings.Add({Entry.PropertyU, Entry.PropertyV, Entry.Label, Entry.ColorPickerTexture});
				}
			}
			else if (const UCharacterMaterialEditTextureSelectionMappings* TextureGroup = Cast<UCharacterMaterialEditTextureSelectionMappings>(Mapping))
			{
				Data.TextureMappings.Append(TextureGroup->Mappings);
			}
		}
	}
	for (const FMaterialParameterProperty& Leaf : VisibleLeaves)
	{
		// A texture mapping claims its row even if it cannot construct a widget.
		if (Data.FindTextureMapping(Leaf.Path))
		{
			continue;
		}
		const int32 Index = Data.FindUVMapping(Leaf.Path);
		if (Index == INDEX_NONE)
		{
			continue;
		}
		FImpl::FPair& Pair = Data.Pairs.FindOrAdd(Index);
		FMaterialParameterProperty& Channel = Data.UVMappings[Index].UPath == Leaf.Path ? Pair.U : Pair.V;
		Pair.bAmbiguous |= Channel.Handle.IsValid();
		Channel = Leaf;
	}
	for (auto It = Data.Pairs.CreateIterator(); It; ++It)
	{
		FImpl::FPair& Pair = It.Value();
		const FProperty* U = Pair.U.Handle.IsValid() && Pair.U.Handle->IsValidHandle() ? Pair.U.Handle->GetProperty() : nullptr;
		const FProperty* V = Pair.V.Handle.IsValid() && Pair.V.Handle->IsValidHandle() ? Pair.V.Handle->GetProperty() : nullptr;
		if (!Pair.bAmbiguous && U && V && Pair.U.Handle != Pair.V.Handle && U->ArrayDim == 1 && V->ArrayDim == 1
			&& U->SameType(V) && (U->IsA<FFloatProperty>() || U->IsA<FDoubleProperty>()))
		{
			const FImpl::FUVMapping& Mapping = Data.UVMappings[It.Key()];
			Pair.Texture.Reset(Mapping.Texture.LoadSynchronous());
			Pair.Label = Mapping.Label.IsEmpty() ? Pair.U.Handle->GetPropertyDisplayName() : Mapping.Label;
		}
		if (!Pair.Texture.IsValid())
		{
			It.RemoveCurrent();
			continue;
		}
		Data.MergedPaths.Add(Pair.V.Path);
	}
}

bool FCharacterMaterialEditParameterDetails::IsMerged(FName Path) const
{
	return Impl->MergedPaths.Contains(Path);
}

FName FCharacterMaterialEditParameterDetails::GetPairedPath(FName Path) const
{
	const FImpl::FPair* Pair = Impl->Pairs.Find(Impl->FindUVMapping(Path));
	return Pair && Pair->U.Path == Path ? Pair->V.Path : NAME_None;
}

float FCharacterMaterialEditParameterDetails::ReadScalar(const TSharedPtr<IPropertyHandle>& Handle)
{
	if (!Handle.IsValid() || !Handle->IsValidHandle())
	{
		return 0.0f;
	}
	float Value = 0.0f;
	if (Handle->GetValue(Value) == FPropertyAccess::Success)
	{
		return Value;
	}
	double DoubleValue = 0.0;
	return Handle->GetValue(DoubleValue) == FPropertyAccess::Success ? static_cast<float>(DoubleValue) : 0.0f;
}

void FCharacterMaterialEditParameterDetails::WriteScalar(const TSharedPtr<IPropertyHandle>& Handle, float Value, bool bIsDragging)
{
	if (!Handle.IsValid() || !Handle->IsValidHandle())
	{
		return;
	}
	const EPropertyValueSetFlags::Type Flags = bIsDragging ? EPropertyValueSetFlags::InteractiveChange : EPropertyValueSetFlags::DefaultFlags;
	if (Handle->SetValue(Value, Flags) != FPropertyAccess::Success)
	{
		Handle->SetValue(static_cast<double>(Value), Flags);
	}
}

bool FCharacterMaterialEditParameterDetails::CustomizeRow(IDetailPropertyRow& Row, FName Path,
	const FMakeUVReset& MakeUVReset, bool bClampUVToUIRange) const
{
	const TSharedPtr<IPropertyHandle> Handle = Row.GetPropertyHandle();
	const FProperty* Property = Handle.IsValid() && Handle->IsValidHandle() ? Handle->GetProperty() : nullptr;
	if (!Property || Property->ArrayDim != 1)
	{
		return false;
	}
	if (const FCharacterMaterialEditTextureSelectionMapping* Mapping = Impl->FindTextureMapping(Path))
	{
		if (Mapping->TextureSelections.IsEmpty())
		{
			return false;
		}
		const UEnum* SelectionEnum = nullptr;
		if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
		{
			const FNumericProperty* Underlying = EnumProperty->GetUnderlyingProperty();
			if (!Underlying || Underlying->GetElementSize() != sizeof(uint8))
			{
				return false;
			}
			SelectionEnum = EnumProperty->GetEnum();
		}
		else if (const FByteProperty* ByteProperty = CastField<FByteProperty>(Property))
		{
			SelectionEnum = ByteProperty->Enum;
		}
		else
		{
			return false;
		}
		TArray<TStrongObjectPtr<UTexture2D>> Thumbnails;
		TArray<uint8> Values;
		TArray<FText> Labels;
		for (const FCharacterMaterialTextureSelection& Selection : Mapping->TextureSelections)
		{
			Thumbnails.Emplace(Selection.Thumbnail.LoadSynchronous());
			Values.Add(Selection.PropertyValue);
			Labels.Add(!Selection.Label.IsEmpty() ? Selection.Label : SelectionEnum
				? SelectionEnum->GetDisplayNameTextByValue(Selection.PropertyValue) : FText::GetEmpty());
		}
		Row.CustomWidget()
			.NameContent()
			[
				Handle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(64.0f)
			[
				SNew(STextureSelectionComboBox, Thumbnails, Labels)
				.SelectedIndex_Lambda([Handle, Values]()
				{
					uint8 Value = 0;
					return Handle->IsValidHandle() && Handle->GetValue(Value) == FPropertyAccess::Success ? Values.IndexOfByKey(Value) : INDEX_NONE;
				})
				.OnSelectionChanged_Lambda([Handle, Values](int32 Index)
				{
					if (Values.IsValidIndex(Index) && Handle->IsValidHandle())
					{
						ensure(Handle->SetValue(Values[Index], EPropertyValueSetFlags::DefaultFlags) == FPropertyAccess::Success);
					}
				})
			];
		return true;
	}
	const FImpl::FPair* Pair = Impl->Pairs.Find(Impl->FindUVMapping(Path));
	if (!Pair || Pair->U.Path != Path)
	{
		return false;
	}
	const FMaterialParameterProperty U = Pair->U;
	const FMaterialParameterProperty V = Pair->V;
	const FText Label = Pair->Label;
	const FResetToDefaultOverride UVReset = MakeUVReset ? MakeUVReset(U, V) : FResetToDefaultOverride::Create(
		FIsResetToDefaultVisible::CreateLambda([U, V](TSharedPtr<IPropertyHandle>)
		{
			return U.Handle->DiffersFromDefault() || V.Handle->DiffersFromDefault();
		}),
		FResetToDefaultHandler::CreateLambda([U, V](TSharedPtr<IPropertyHandle>)
		{
			U.Handle->ResetToDefault();
			V.Handle->ResetToDefault();
		}));
	Row.CustomWidget()
		.OverrideResetToDefault(UVReset)
		.NameContent()
		[
			SNew(STextBlock)
			.Text(Label)
			.Font(FAppStyle::Get().GetFontStyle(TEXT("PropertyWindow.NormalFont")))
		]
		.ValueContent()
		.MinDesiredWidth(125.0f)
		.MaxDesiredWidth(160.0f)
		[
			SNew(SUVColorPicker)
			.ColorPickerTexture(Pair->Texture.Get())
			.ColorPickerLabel(Label)
			.ULabelOverride(U.Handle->GetPropertyDisplayName())
			.VLabelOverride(V.Handle->GetPropertyDisplayName())
			.UV_Lambda([U, V]()
			{
				return FVector2f(ReadScalar(U.Handle), ReadScalar(V.Handle));
			})
			.OnUVChanged_Lambda([U, V, Label, bClampUVToUIRange](const FVector2f& UV, bool bIsDragging)
			{
				if (U.Handle->IsValidHandle() && V.Handle->IsValidHandle())
				{
					// Enclose both writes so a discrete UV edit is a single undo step.
					const FScopedTransaction Transaction(FText::Format(LOCTEXT("EditUVParameter", "Edit {0}"), Label));
					const float UValue = bClampUVToUIRange ? ClampToPropertyRange(U.Handle, UV.X) : UV.X;
					const float VValue = bClampUVToUIRange ? ClampToPropertyRange(V.Handle, UV.Y) : UV.Y;
					WriteScalar(U.Handle, UValue, bIsDragging);
					WriteScalar(V.Handle, VValue, bIsDragging);
				}
			})
		];
	return true;
}

#undef LOCTEXT_NAMESPACE
