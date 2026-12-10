// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/Framework/TypedElementColumnUtils.h"

#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

namespace UE::Editor::DataStorage::ColumnUtils
{
	namespace Private
	{
		static const FName NAME_DynamicTemplateMetadata("EditorDataStorage_DynamicColumnTemplate");

#if WITH_METADATA
		static const FName NAME_ToolTipMetadata("Tooltip");
#endif
	}
	
	void SetColumnValue(void* ColumnData, const UScriptStruct* ColumnType, FName ArgumentName, const FString& ArgumentValue)
	{
		FProperty* Property = ColumnType->FindPropertyByName(ArgumentName);
		if (!Property)
		{
			Property = ColumnType->CustomFindProperty(ArgumentName);
		}
		if (Property)
		{
			Property->ImportText_Direct(*ArgumentValue, Property->ContainerPtrToValuePtr<uint8>(ColumnData, 0), nullptr, 0);
		}
	}

	void SetColumnValues(void* ColumnData, const UScriptStruct* ColumnType, TConstArrayView<Argument> Arguments)
	{
		for (const Argument& Arg : Arguments)
		{
			SetColumnValue(ColumnData, ColumnType, Arg.Name, Arg.Value);
		}
	}

	bool IsDynamicTemplate(const UScriptStruct* InColumn)
	{
#if WITH_METADATA
		return InColumn != nullptr && InColumn->HasMetaData(Private::NAME_DynamicTemplateMetadata);
#else
		return false;
#endif
	}

	bool IsDerivedFromDynamicTemplate(const UScriptStruct* InColumn)
	{
		return InColumn != nullptr && InColumn->IsA<UTedsDynamicColumn>();
	}

	FName GetDynamicColumnIdentifier(const UScriptStruct* InColumn)
	{
		const UTedsDynamicColumn* DynamicColumn = Cast<const UTedsDynamicColumn>(InColumn);
		return DynamicColumn != nullptr ? DynamicColumn->GetIdentifier() : FName();
	}

	FText GetColumnDescription(const UScriptStruct* InColumn, EDescriptionLineBreaks LineBreaks)
	{
		FText Description;
#if WITH_METADATA
		// A column generated at runtime has no metadata of its own, and metadata isn't inherited, so the description has to
		// come from the template it was generated from. That template is its super struct.
		const UScriptStruct* DescribedColumn = InColumn;
		if (IsDerivedFromDynamicTemplate(DescribedColumn))
		{
			DescribedColumn = Cast<UScriptStruct>(DescribedColumn->GetSuperStruct());
		}

		// A field with no comment answers with a name derived from its type, so the absence has to be caught before asking.
		if (DescribedColumn != nullptr && DescribedColumn->HasMetaData(Private::NAME_ToolTipMetadata))
		{
			const FText FoundDescription = DescribedColumn->GetToolTipText();
			if (LineBreaks == EDescriptionLineBreaks::Preserve)
			{
				return FoundDescription;
			}
			else
			{
				TArray<FString> Lines;
				const FString RawDescription = FoundDescription.ToString();
				RawDescription.ParseIntoArrayLines(Lines, /*InCullEmpty*/ false);

				TStringBuilder<512> Collapsed;
				bool bParagraphBreakPending = false;
				for (const FString& Line : Lines)
				{
					const FStringView Trimmed = FStringView(Line).TrimStartAndEnd();
					if (Trimmed.IsEmpty())
					{
						bParagraphBreakPending = Collapsed.Len() > 0;
					}
					else
					{
						if (bParagraphBreakPending)
						{
							Collapsed << TEXT("\n\n");
							bParagraphBreakPending = false;
						}
						else if (Collapsed.Len() > 0)
						{
							Collapsed << TEXT(" ");
						}
						Collapsed << Trimmed;
					}
				}
				Description = FText::FromString(FString(Collapsed.ToView()));
			}
		}
#endif
		return Description;
	}

	void CopyConstructColumn(const UScriptStruct& ColumnType, void* Destination, void* Source)
	{
		// CopyScriptStruct copy-assigns anything that isn't plain-old-data, so the destination needs a live object first.
		if (!(ColumnType.StructFlags & STRUCT_IsPlainOldData))
		{
			ColumnType.InitializeStruct(Destination);
		}
		ColumnType.CopyScriptStruct(Destination, Source);
	}
} // namespace UE::Editor::DataStorage::ColumnUtils