// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialEdit/Customization/CharacterMaterialEditParameterDetails.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "DetailWidgetRow.h"
#include "Engine/Texture2D.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "MaterialEdit/Widgets/STextureSelectionComboBox.h"
#include "MaterialEdit/Widgets/SUVColorPicker.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditUVMappings.h"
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
	TArray<FMaterialParameterProperty>& OutLeaves, const TFunction<bool(FName)>& IsVisible, FName ParentPath)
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
		else if (!IsVisible || IsVisible(Path))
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

bool FCharacterMaterialEditParameterDetails::AddTypedTextureSelectionState(IDetailChildrenBuilder& ChildBuilder,
	IDetailGroup* ParentGroup, TSharedRef<IPropertyHandle> StateHandle, FName Path,
	const FMakePropertyReset& MakePropertyReset) const
{
	const FStructProperty* StateProperty = CastField<FStructProperty>(StateHandle->GetProperty());
	if (!StateProperty || StateProperty->Struct != FCharacterMaterialEditTextureSelectionState::StaticStruct())
	{
		return false;
	}

	const FCharacterMaterialEditTextureSelectionMapping* Mapping = Impl->FindTextureMapping(Path);
	if (!Mapping)
	{
		// Leave unmapped states on the ordinary path so Show Unmapped retains its warning and row.
		return false;
	}

	const TSharedPtr<IPropertyHandle> SelectionHandle = StateHandle->GetChildHandle(
		GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionState, Selection));
	const TSharedPtr<IPropertyHandle> AllowCustomTexturesHandle = StateHandle->GetChildHandle(
		GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionState, bAllowCustomTextures));
	const TSharedPtr<IPropertyHandle> UseCustomTexturesHandle = StateHandle->GetChildHandle(
		GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionState, bUseCustomTextures));
	const TSharedPtr<IPropertyHandle> CustomTexturesHandle = StateHandle->GetChildHandle(
		GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionState, CustomTextures));
	if (!SelectionHandle.IsValid() || !SelectionHandle->IsValidHandle()
		|| !AllowCustomTexturesHandle.IsValid() || !AllowCustomTexturesHandle->IsValidHandle()
		|| !UseCustomTexturesHandle.IsValid() || !UseCustomTexturesHandle->IsValidHandle())
	{
		return true;
	}

	const bool bStartExpanded = true;
	IDetailGroup& StateGroup = ParentGroup
		? ParentGroup->AddGroup(StateProperty->GetFName(), StateHandle->GetPropertyDisplayName(), bStartExpanded)
		: ChildBuilder.AddGroup(StateProperty->GetFName(), StateHandle->GetPropertyDisplayName(), bStartExpanded);
	const bool bShowStateChildren = false;
	IDetailPropertyRow& StateRow = StateGroup.HeaderProperty(StateHandle);
	if (MakePropertyReset)
	{
		StateRow.OverrideResetToDefault(MakePropertyReset(StateHandle));
	}
	StateRow.CustomWidget(bShowStateChildren)
		.NameContent()
		[
			StateHandle->CreatePropertyNameWidget()
		];

	IDetailPropertyRow& UseCustomTexturesRow = StateGroup.AddPropertyRow(UseCustomTexturesHandle.ToSharedRef());
	if (MakePropertyReset)
	{
		UseCustomTexturesRow.OverrideResetToDefault(MakePropertyReset(UseCustomTexturesHandle.ToSharedRef()));
	}
	UseCustomTexturesRow.Visibility(TAttribute<EVisibility>::CreateLambda([AllowCustomTexturesHandle]()
	{
		bool bAllowCustomTextures = false;
		return AllowCustomTexturesHandle->GetValue(bAllowCustomTextures) == FPropertyAccess::Success && bAllowCustomTextures
			? EVisibility::Visible
			: EVisibility::Collapsed;
	}));

	TArray<TStrongObjectPtr<UTexture2D>> Thumbnails;
	TArray<int32> Values;
	TArray<FText> Labels;
	Thumbnails.Reserve(Mapping->TextureSelections.Num());
	Values.Reserve(Mapping->TextureSelections.Num());
	Labels.Reserve(Mapping->TextureSelections.Num());
	for (const FCharacterMaterialTextureSelection& TextureSelection : Mapping->TextureSelections)
	{
		Thumbnails.Emplace(TextureSelection.Thumbnail.LoadSynchronous());
		Values.Add(TextureSelection.PropertyValue);
		Labels.Add(TextureSelection.Label.IsEmpty()
			? FText::Format(LOCTEXT("TexturePresetFallback", "Preset {0}"), FText::AsNumber(TextureSelection.PropertyValue))
			: TextureSelection.Label);
	}

	const FText PresetLabel = LOCTEXT("TexturePreset", "Texture Preset");
	IDetailPropertyRow& SelectionRow = StateGroup.AddPropertyRow(SelectionHandle.ToSharedRef());
	SelectionRow.DisplayName(PresetLabel);
	if (MakePropertyReset)
	{
		SelectionRow.OverrideResetToDefault(MakePropertyReset(SelectionHandle.ToSharedRef()));
	}
	const bool bHasPresets = !Mapping->TextureSelections.IsEmpty();
	SelectionRow.Visibility(TAttribute<EVisibility>::CreateLambda([AllowCustomTexturesHandle, UseCustomTexturesHandle, bHasPresets]()
	{
		if (!bHasPresets)
		{
			return EVisibility::Collapsed;
		}

		bool bAllowCustomTextures = false;
		bool bUseCustomTextures = false;
		const bool bIsCustomMode = AllowCustomTexturesHandle->GetValue(bAllowCustomTextures) == FPropertyAccess::Success && bAllowCustomTextures
			&& UseCustomTexturesHandle->GetValue(bUseCustomTextures) == FPropertyAccess::Success && bUseCustomTextures;
		return bIsCustomMode ? EVisibility::Collapsed : EVisibility::Visible;
	}));
	const bool bShowSelectionChildren = false;
	FDetailWidgetRow& SelectionWidgetRow = SelectionRow.CustomWidget(bShowSelectionChildren);
	SelectionWidgetRow.IsEnabled(TAttribute<bool>::CreateLambda([SelectionHandle]()
	{
		return SelectionHandle->IsValidHandle() && SelectionHandle->IsEditable();
	}));
	SelectionWidgetRow
	.NameContent()
	[
		SNew(STextBlock)
		.Text(PresetLabel)
		.Font(FAppStyle::Get().GetFontStyle(TEXT("PropertyWindow.NormalFont")))
	]
	.ValueContent()
	.MinDesiredWidth(125.0f)
	[
		SNew(STextureSelectionComboBox, Thumbnails, Labels)
		.SelectedIndex_Lambda([SelectionHandle, Values]()
		{
			int32 Value = 0;
			return SelectionHandle->GetValue(Value) == FPropertyAccess::Success ? Values.IndexOfByKey(Value) : INDEX_NONE;
		})
		.OnSelectionChanged_Lambda([SelectionHandle, Values](int32 Index)
		{
			if (Values.IsValidIndex(Index) && SelectionHandle->IsValidHandle() && SelectionHandle->IsEditable())
			{
				SelectionHandle->SetValue(Values[Index], EPropertyValueSetFlags::DefaultFlags);
			}
		})
	];

	if (CustomTexturesHandle.IsValid() && CustomTexturesHandle->IsValidHandle())
	{
		const TSharedPtr<IPropertyHandleArray> CustomTexturesArray = CustomTexturesHandle->AsArray();
		uint32 NumCustomTextures = 0;
		if (CustomTexturesArray.IsValid()
			&& CustomTexturesArray->GetNumElements(NumCustomTextures) == FPropertyAccess::Success)
		{
			for (uint32 Index = 0; Index < NumCustomTextures; ++Index)
			{
				const TSharedRef<IPropertyHandle> TextureHandle = CustomTexturesArray->GetElement(Index);
				const TSharedPtr<IPropertyHandle> TextureNameHandle = TextureHandle->GetChildHandle(
					GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditCustomTexture, TextureName));
				const TSharedPtr<IPropertyHandle> DefaultTextureHandle = TextureHandle->GetChildHandle(
					GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditCustomTexture, DefaultTexture));
				if (!DefaultTextureHandle.IsValid() || !DefaultTextureHandle->IsValidHandle())
				{
					continue;
				}

				FName TextureName = NAME_None;
				if (!TextureNameHandle.IsValid() || TextureNameHandle->GetValue(TextureName) != FPropertyAccess::Success || TextureName.IsNone())
				{
					TextureName = FName(*FString::Printf(TEXT("CustomTexture_%u"), Index + 1));
				}

				const FText TextureLabel = FText::FromName(TextureName);
				IDetailPropertyRow& TextureRow = StateGroup.AddPropertyRow(DefaultTextureHandle.ToSharedRef());
				if (MakePropertyReset)
				{
					TextureRow.OverrideResetToDefault(MakePropertyReset(DefaultTextureHandle.ToSharedRef()));
				}
				TextureRow.DisplayName(TextureLabel)
					.Visibility(TAttribute<EVisibility>::CreateLambda(
						[AllowCustomTexturesHandle, UseCustomTexturesHandle]()
					{
						bool bAllowCustomTextures = false;
						bool bUseCustomTextures = false;
						return AllowCustomTexturesHandle->GetValue(bAllowCustomTextures) == FPropertyAccess::Success && bAllowCustomTextures
							&& UseCustomTexturesHandle->GetValue(bUseCustomTextures) == FPropertyAccess::Success && bUseCustomTextures
							? EVisibility::Visible
							: EVisibility::Collapsed;
					}));
			}
		}
	}

	return true;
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
