// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaDataViewer/EntityMetaDataViewerDisplays.h"

#include "EntityClassMetaData.h"
#include "Read/EntityMetaDataInheritanceLevelsReport.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "Read/EntityMetaDataReaders.h"
#include "Algo/Sort.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UnrealType.h"

namespace UE::EntityMetaData
{

using Editor::Viewer::ExportDisplayValue;
using Editor::Viewer::FDisplayContext;
using Editor::Viewer::FDisplayLine;

	/** InPaths' texts, in text order, or "none". */
	static FString JoinPaths(TArray<FEntityMetaDataRecordPath> InPaths)
	{
		if (InPaths.IsEmpty())
		{
			return TEXT("none");
		}
		Algo::Sort(InPaths, &FEntityMetaDataRecordPath::LessByText);
		TArray<FString> Strings;
		for (const FEntityMetaDataRecordPath& Path : InPaths)
		{
			Strings.Add(Path.ToString());
		}
		return FString::Join(Strings, TEXT(", "));
	}

	static FString JoinNames(TArray<FName> InNames)
	{
		if (InNames.IsEmpty())
		{
			return TEXT("none");
		}
		InNames.Sort(FNameLexicalLess());
		TArray<FString> Strings;
		for (const FName Name : InNames)
		{
			Strings.Add(Name.ToString());
		}
		return FString::Join(Strings, TEXT(", "));
	}

	static const TCHAR* YesNo(bool bInValue)
	{
		return bInValue ? TEXT("Yes") : TEXT("No");
	}

	/** The class's asset name for the value, its full path for the tooltip. */
	static void AddClassLine(int32 InDepth, const FString& InLabel, const FTopLevelAssetPath& InClassPath, TArray<FDisplayLine>& OutLines)
	{
		OutLines.Add(
		{
			.Depth = InDepth,
			.Label = InLabel,
			.Value = InClassPath.IsNull() ? FString(TEXT("<unknown>")) : InClassPath.GetAssetName().ToString(),
			.Tooltip = InClassPath.ToString(),
		});
	}

	// Declared ahead of its definition: HoldsVerseFieldNames and StructHoldsVerseFieldNames call each other
	static bool StructHoldsVerseFieldNames(const UStruct& InStruct, TSet<const UStruct*>& InOutVisited);

	/**
	 * Whether a value of InProperty holds a field named after a Verse property at any depth: a struct with such a field, or a struct, array,
	 * set, map or option holding one. InOutVisited: the structs already entered (a struct may hold an array of itself).
	 */
	static bool HoldsVerseFieldNames(const FProperty& InProperty, TSet<const UStruct*>& InOutVisited)
	{
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(&InProperty))
		{
			return StructProperty->Struct != nullptr && StructHoldsVerseFieldNames(*StructProperty->Struct, InOutVisited);
		}
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(&InProperty))
		{
			return HoldsVerseFieldNames(*ArrayProperty->Inner, InOutVisited);
		}
		if (const FSetProperty* SetProperty = CastField<FSetProperty>(&InProperty))
		{
			return HoldsVerseFieldNames(*SetProperty->ElementProp, InOutVisited);
		}
		if (const FMapProperty* MapProperty = CastField<FMapProperty>(&InProperty))
		{
			return HoldsVerseFieldNames(*MapProperty->KeyProp, InOutVisited) || HoldsVerseFieldNames(*MapProperty->ValueProp, InOutVisited);
		}
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(&InProperty))
		{
			return HoldsVerseFieldNames(*OptionalProperty->GetValueProperty(), InOutVisited);
		}
		return false;
	}

	/** Whether a field of InStruct is named after a Verse property (a mangled name, which GetVerseNameOfRecordKey decodes), or holds one. */
	static bool StructHoldsVerseFieldNames(const UStruct& InStruct, TSet<const UStruct*>& InOutVisited)
	{
		bool bAlreadyVisited = false;
		InOutVisited.Add(&InStruct, &bAlreadyVisited);
		if (bAlreadyVisited)
		{
			return false;
		}
		for (TFieldIterator<FProperty> It(&InStruct); It; ++It)
		{
			if (Rules::GetVerseNameOfRecordKey(It->GetFName()) != It->GetFName() || HoldsVerseFieldNames(**It, InOutVisited))
			{
				return true;
			}
		}
		return false;
	}

	/** HoldsVerseFieldNames from InProperty, with no struct entered yet. */
	static bool PropertyHoldsVerseFieldNames(const FProperty& InProperty)
	{
		TSet<const UStruct*> Visited;
		return HoldsVerseFieldNames(InProperty, Visited);
	}

	/**
	 * One line per field of a payload value, labeled with the Verse name of the property it holds (GetVerseNameOfRecordKey).
	 *
	 * Results:
	 *   - a field holding a subobject (its subobject property path is in the composed header's SubObjects): the subobject's class as value,
	 *     and the subobject's own fields under it;
	 *   - every other field: its value as text.
	 */
	static void AddPayloadFields(int32 InDepth, const UStruct& InStruct, const void* InMemory, const FEntityMetaDataRecordPath& InPathPrefix, const FEntityMetaDataComponentHeader* InHeader, TArray<FDisplayLine>& OutLines)
	{
		for (TFieldIterator<FProperty> It(&InStruct); It; ++It)
		{
			// A generated field may be named after an array element's whole segment ("Details[D0]"): parsed into that segment
			const FEntityMetaDataRecordPath Path = InPathPrefix.Join(It->GetFName());
			const FString Label = Rules::GetVerseNameOfRecordKey(It->GetFName()).ToString();
			const FString Tooltip = FString::Printf(TEXT("Payload field %s"), *Path.ToString());

			const FStructProperty* StructProperty = CastField<FStructProperty>(*It);
			if (StructProperty != nullptr && StructProperty->Struct != nullptr && It->ArrayDim == 1 && InHeader != nullptr && InHeader->SubObjects.Contains(Path))
			{
				const FSoftClassPath* SubObjectClass = InHeader->FindSubObjectClassPath(Path);
				OutLines.Add(
				{
					.Depth = InDepth,
					.Label = Label,
					.Value = SubObjectClass != nullptr ? SubObjectClass->GetAssetName() : FString(TEXT("<subobject>")),
					.Tooltip = Tooltip,
				});
				AddPayloadFields(InDepth + 1, *StructProperty->Struct, StructProperty->ContainerPtrToValuePtr<void>(InMemory), Path, InHeader, OutLines);
				continue;
			}

			for (int32 Element = 0; Element < It->ArrayDim; ++Element)
			{
				FString Value = ExportDisplayValue(**It, It->ContainerPtrToValuePtr<void>(InMemory, Element));
				if (Value.IsEmpty())
				{
					// A value whose text is empty (an empty string or name)
					Value = TEXT("<empty>");
				}
				OutLines.Add(
				{
					.Depth = InDepth,
					.Label = It->ArrayDim > 1 ? FString::Printf(TEXT("%s[%d]"), *Label, Element) : Label,
					.Value = MoveTemp(Value),
					.Tooltip = Tooltip,
				});
			}
		}
	}

	/** A composed component: the component's class, then its values with every level folded, then the values that may differ from loading. */
	static void AddComponentLines(int32 InDepth, const FString& InLabel, const FEntityMetaDataComposedComponent& InComponent, TArray<FDisplayLine>& OutLines)
	{
		AddClassLine(InDepth, InLabel, InComponent.ClassPath, OutLines);
		const UScriptStruct* PayloadStruct = InComponent.Payload.GetScriptStruct();
		if (PayloadStruct == nullptr)
		{
			OutLines.Add(
			{
				.Depth = InDepth + 1,
				.Label = TEXT("Values"),
				.Value = TEXT("not read"),
				.Tooltip = TEXT("Its class has no defaults level, or compose could not resolve it at this level or at a parent level (its bytes could not be decoded, over class defaults or over the inherited component, or its class is not in memory): its values are unknown"),
			});
		}
		else
		{
			AddPayloadFields(InDepth + 1, *PayloadStruct, InComponent.Payload.GetMemory(), FEntityMetaDataRecordPath(), InComponent.Header.GetPtrOrNull(), OutLines);
		}
		if (!InComponent.StaleFields.IsEmpty())
		{
			OutLines.Add(
			{
				.Depth = InDepth + 1,
				.Label = TEXT("Stale fields"),
				.Value = JoinPaths(InComponent.StaleFields),
				.Tooltip = TEXT("Values a level saved while the record rules did not record them: they may differ from loading"),
			});
		}
	}

	static void DescribeComposedRecord(const FEntityMetaDataComposedRecord& InRecord, int32 InDepth, TArray<FDisplayLine>& OutLines)
	{
		OutLines.Add(
		{
			.Depth = InDepth,
			.Label = TEXT("Issues"),
			.Value = LexToString(InRecord.Issues),
			.Tooltip = TEXT("The entity issues compose decided at this level"),
		});
		OutLines.Add(
		{
			.Depth = InDepth,
			.Label = TEXT("Removed components"),
			.Value = JoinNames(InRecord.RemovedComponents),
			.Tooltip = TEXT("The inherited components this level deleted"),
		});
		for (const FEntityMetaDataUncomposedComponent& Uncomposed : InRecord.UncomposedComponents)
		{
			AddClassLine(InDepth, FString::Printf(TEXT("Unresolved %s"), *Uncomposed.Name.ToString()), Uncomposed.ClassPath, OutLines);
		}
		if (InRecord.bComponentListUnknown)
		{
			OutLines.Add(
			{
				.Depth = InDepth,
				.Label = TEXT("Component list unknown"),
				.Value = TEXT("true"),
				.Tooltip = TEXT("This level's or a parent level's component list could not be read: any component a level added may be missing"),
			});
		}

		OutLines.Add(
		{
			.Depth = InDepth,
			.Label = TEXT("Components"),
			.Value = FString::FromInt(InRecord.Components.Num()),
			.Tooltip = TEXT("Every level folded over class defaults: what loading builds"),
		});
		TArray<FName> Names;
		InRecord.Components.GetKeys(Names);
		Names.Sort(FNameLexicalLess());
		for (const FName Name : Names)
		{
			AddComponentLines(InDepth + 1, Name.ToString(), InRecord.Components.FindChecked(Name), OutLines);
		}

		TArray<FName> ShadowedNames;
		InRecord.ShadowedComponents.GetKeys(ShadowedNames);
		ShadowedNames.Sort(FNameLexicalLess());
		for (const FName Name : ShadowedNames)
		{
			AddComponentLines(InDepth + 1, FString::Printf(TEXT("%s (shadowed)"), *Name.ToString()), InRecord.ShadowedComponents.FindChecked(Name), OutLines);
		}
	}

	/**
	 * The saved record: its own fields, and the size of its components delta instead of the delta's bytes. What its level does to each
	 * component is shown by the grid (the levels report), level by level.
	 */
	static void DescribeSavedRecord(const FDisplayContext& InContext, TArray<FDisplayLine>& OutLines)
	{
		const FEntityMetaDataSavedRecord& Record = *static_cast<const FEntityMetaDataSavedRecord*>(InContext.Memory);
		AddClassLine(0, TEXT("Class"), Record.ClassPath, OutLines);
		OutLines.Add(
		{
			.Label = TEXT("Created at this level"),
			.Value = YesNo(Record.bCreatedAtThisLevel),
			.Tooltip = TEXT("Created at this level rather than inherited from a template child"),
		});
		OutLines.Add(
		{
			.Label = TEXT("Base"),
			.Value = Record.Base == EEntityMetaDataRecordBase::Prefab ? TEXT("Prefab") : TEXT("Class defaults"),
			.Tooltip = TEXT("Prefab: holds only what this level overrode on top of a prefab. Class defaults: holds everything relative to class defaults and assets"),
		});
		OutLines.Add(
		{
			.Label = TEXT("Not representable"),
			.Value = YesNo(Record.bNotRepresentable),
			.Tooltip = TEXT("Loading builds part of this level in a way the record does not represent"),
		});
		OutLines.Add(
		{
			.Label = TEXT("Removed entities"),
			.Value = JoinNames(Record.Decoded.RemovedEntities),
			.Tooltip = TEXT("The template child entities this level deleted"),
		});
		OutLines.Add(
		{
			.Label = TEXT("Components replacing inherited"),
			.Value = JoinNames(Record.Decoded.ComponentsReplacingInherited),
			.Tooltip = TEXT("Names under which this level put a component of another class in place of the inherited one"),
		});
		OutLines.Add(
		{
			.Label = TEXT("Components delta"),
			.Value = FString::Printf(TEXT("%d bytes, %d names, %d asset paths"), Record.ComponentsDelta.Bytes.Num(), Record.NameTable.Num(), Record.AssetPathTable.Num()),
			.Tooltip = TEXT("What each level does to each component: the grid"),
		});
	}

	static void DescribeComposed(const FDisplayContext& InContext, TArray<FDisplayLine>& OutLines)
	{
		DescribeComposedRecord(*static_cast<const FEntityMetaDataComposedRecord*>(InContext.Memory), 0, OutLines);
	}

	/** InValue as the engine writes it (ExportTextItem_Direct), quoted and escaped (PPF_Delimited) when bInDelimited is true. */
	static FString ExportWithEngine(const FProperty& InProperty, const void* InValue, bool bInDelimited)
	{
		FString Text;
		InProperty.ExportTextItem_Direct(Text, InValue, nullptr, nullptr, bInDelimited ? PPF_Delimited : PPF_None);
		return Text;
	}

	/** InParts joined with ',' in parentheses, as the engine writes a container or a struct: "(a,b)". */
	static FString Parenthesize(const TArray<FString>& InParts)
	{
		return TEXT("(") + FString::Join(InParts, TEXT(",")) + TEXT(")");
	}

	/**
	 * ExportDisplayValue, with bInDelimited for a value inside a container or a struct.
	 *
	 * When bInDelimited is true: a container element (an array, set or map element, and the value of an option holding one), or a struct member.
	 *
	 * Why: a string there is written quoted and escaped (PPF_Delimited), as the engine writes container elements and struct members.
	 *
	 * Example: ["a,b"] and ["a", "b"] differ, and so do (Name="a,b") and (Name="a",Other="b").
	 */
	static FString ExportDisplayValueImpl(const FProperty& InProperty, const void* InValue, bool bInDelimited)
	{
		if (!PropertyHoldsVerseFieldNames(InProperty))
		{
			return ExportWithEngine(InProperty, InValue, bInDelimited);
		}
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(&InProperty))
		{
			FScriptArrayHelper Helper(ArrayProperty, InValue);
			TArray<FString> Elements;
			for (int32 Index = 0; Index < Helper.Num(); ++Index)
			{
				Elements.Add(ExportDisplayValueImpl(*ArrayProperty->Inner, Helper.GetRawPtr(Index), /*bInDelimited*/ true));
			}
			return Parenthesize(Elements);
		}
		if (const FSetProperty* SetProperty = CastField<FSetProperty>(&InProperty))
		{
			FScriptSetHelper Helper(SetProperty, InValue);
			TArray<FString> Elements;
			for (FScriptSetHelper::FIterator It(Helper); It; ++It)
			{
				Elements.Add(ExportDisplayValueImpl(*SetProperty->ElementProp, Helper.GetElementPtr(It), /*bInDelimited*/ true));
			}
			return Parenthesize(Elements);
		}
		if (const FMapProperty* MapProperty = CastField<FMapProperty>(&InProperty))
		{
			FScriptMapHelper Helper(MapProperty, InValue);
			TArray<FString> Pairs;
			for (FScriptMapHelper::FIterator It(Helper); It; ++It)
			{
				Pairs.Add(TEXT("(") + ExportDisplayValueImpl(*MapProperty->KeyProp, Helper.GetKeyPtr(It), /*bInDelimited*/ true) + TEXT(", ") + ExportDisplayValueImpl(*MapProperty->ValueProp, Helper.GetValuePtr(It), /*bInDelimited*/ true) + TEXT(")"));
			}
			return Parenthesize(Pairs);
		}
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(&InProperty))
		{
			const void* SetValue = OptionalProperty->GetValuePointerForReadIfSet(InValue);
			if (SetValue == nullptr)
			{
				return ExportWithEngine(InProperty, InValue, bInDelimited);
			}
			// In parentheses, as the engine writes a set option: a set option holding an empty array is not the unset option's ()
			return TEXT("(") + ExportDisplayValueImpl(*OptionalProperty->GetValueProperty(), SetValue, bInDelimited) + TEXT(")");
		}
		const FStructProperty* StructProperty = CastFieldChecked<FStructProperty>(&InProperty);
		TArray<FString> Fields;
		for (TFieldIterator<FProperty> It(StructProperty->Struct); It; ++It)
		{
			const FString Name = Rules::GetVerseNameOfRecordKey(It->GetFName()).ToString();
			for (int32 Element = 0; Element < It->ArrayDim; ++Element)
			{
				const FString FieldName = It->ArrayDim > 1 ? FString::Printf(TEXT("%s[%d]"), *Name, Element) : Name;
				Fields.Add(FieldName + TEXT("=") + ExportDisplayValueImpl(**It, It->ContainerPtrToValuePtr<void>(InValue, Element), /*bInDelimited*/ true));
			}
		}
		return Parenthesize(Fields);
	}

	FString Editor::Viewer::ExportDisplayValue(const FProperty& InProperty, const void* InValue)
	{
		return ExportDisplayValueImpl(InProperty, InValue, /*bInDelimited*/ false);
	}

	Editor::Viewer::FViewerDisplays& Editor::Viewer::FViewerDisplays::Get()
	{
		static FViewerDisplays Displays;
		return Displays;
	}

	Editor::Viewer::FViewerDisplays::FViewerDisplays()
	{
		Register(FEntityMetaDataSavedRecord::StaticStruct(), &DescribeSavedRecord);
		Register(FEntityMetaDataComposedRecord::StaticStruct(), &DescribeComposed);
	}

	void Editor::Viewer::FViewerDisplays::Register(const UScriptStruct* InStruct, FDisplay InDisplay)
	{
		if (InStruct != nullptr && InDisplay)
		{
			Displays.Add(InStruct, MoveTemp(InDisplay));
		}
	}

	void Editor::Viewer::FViewerDisplays::Unregister(const UScriptStruct* InStruct)
	{
		Displays.Remove(InStruct);
	}

	const Editor::Viewer::FDisplay* Editor::Viewer::FViewerDisplays::Find(const UScriptStruct* InStruct) const
	{
		return Displays.Find(InStruct);
	}

	bool Editor::Viewer::FViewerDisplays::Describe(const FDisplayContext& InContext, TArray<FDisplayLine>& OutLines) const
	{
		const FDisplay* Display = Find(&InContext.Struct);
		if (Display == nullptr || InContext.Memory == nullptr)
		{
			return false;
		}
		(*Display)(InContext, OutLines);
		return true;
	}
}
