// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/PCGPythonCodeGenerator.h"

#include "PCGContext.h"
#include "PCGData.h"
#include "PCGParamData.h"
#include "PCGPythonInteropEditorModule.h"
#include "Helpers/PCGPythonHelpers.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTraits.h"

#include "IPythonScriptPlugin.h"
#include "PythonScriptTypes.h"
#include "Dom/JsonObject.h"
#include "Misc/Base64.h"
#include "Misc/TVariant.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace PCGPythonCodeGenerator
{
	/** Names the generated script creates in whatever scope it lands in. CleanupGlobals removes exactly these. */
	static constexpr TCHAR NamespaceVariableName[] = TEXT("_pcg_ns");
	static constexpr TCHAR ResultVariableName[] = TEXT("_pcg_out_b64");
	static constexpr TCHAR ResultDictName[] = TEXT("_pcg_result");
	static constexpr TCHAR IndexVariableName[] = TEXT("_pcg_i");
	static constexpr TCHAR IdentifierVariableName[] = TEXT("_pcg_id");
	static constexpr TCHAR ErrorVariableName[] = TEXT("_pcg_err");
	static constexpr TCHAR ClassifyFunctionName[] = TEXT("_pcg_classify");
	static constexpr TCHAR Base64ModuleAlias[] = TEXT("_pcg_b64");
	static constexpr TCHAR MathModuleAlias[] = TEXT("_pcg_math");

	/** Names that only exist inside the generated function and lambda scopes. */
	static constexpr TCHAR ValueVariableName[] = TEXT("_pcg_val");
	static constexpr TCHAR NestedVariableName[] = TEXT("_pcg_nested");
	static constexpr TCHAR ItemVariableName[] = TEXT("_pcg_item");
	static constexpr TCHAR TransformVariableName[] = TEXT("_pcg_xform");
	static constexpr TCHAR StructVariableName[] = TEXT("_pcg_struct");

	/** Identifier prefix this generator reserves for itself. */
	static constexpr TCHAR ReservedPrefix[] = TEXT("_pcg");

	/** Filename shown in Python tracebacks for the user's script. */
	static constexpr TCHAR ScriptDisplayName[] = TEXT("<pcg_script>");

	static constexpr TCHAR PythonNone[] = TEXT("None");
	static constexpr TCHAR PythonTrue[] = TEXT("True");
	static constexpr TCHAR PythonFalse[] = TEXT("False");

	/** Keys of the dict the generated collector returns for each pin. The same strings are read back in C++. */
	static constexpr TCHAR TagKey[] = TEXT("k");
	static constexpr TCHAR ValueKey[] = TEXT("v");

	/** Type tags written by the generated collector. A struct tag is its Python class name, so warnings can show it as is. */
	static constexpr TCHAR TypeNone[] = TEXT("none");
	static constexpr TCHAR TypeObject[] = TEXT("obj");
	static constexpr TCHAR TypeBool[] = TEXT("bool");
	static constexpr TCHAR TypeInt[] = TEXT("int");
	static constexpr TCHAR TypeFloat[] = TEXT("float");
	static constexpr TCHAR TypeString[] = TEXT("str");
	static constexpr TCHAR TypeVector2[] = TEXT("unreal.Vector2D");
	static constexpr TCHAR TypeVector[] = TEXT("unreal.Vector");
	static constexpr TCHAR TypeVector4[] = TEXT("unreal.Vector4");
	static constexpr TCHAR TypeRotator[] = TEXT("unreal.Rotator");
	static constexpr TCHAR TypeQuaternion[] = TEXT("unreal.Quat");
	static constexpr TCHAR TypeTransform[] = TEXT("unreal.Transform");
	static constexpr TCHAR TypeList[] = TEXT("list");
	static constexpr TCHAR TypeUnsupported[] = TEXT("bad");

	static constexpr int32 ScriptBuilderInlineSize = 4096;

	/** Entries an output attribute holds before its values spill to the heap. */
	static constexpr int32 AttributeValueInlineCount = 16;

	/** Longest representation the collector reports back for a value it cannot carry. */
	static constexpr int32 UnsupportedRepresentationLimit = 120;

	/** Longest slice of an unreadable payload that a warning quotes. */
	static constexpr int32 PayloadPreviewLimit = 200;

	/** Largest integer magnitude a double holds without rounding. */
	static constexpr int64 MaxExactDoubleInteger = 1LL << 53;

	/** Python keywords, soft keywords, and the names the generated script relies on. */
	static const TSet<FString> ReservedIdentifiers = {
		TEXT("False"), TEXT("None"), TEXT("True"), TEXT("and"), TEXT("as"), TEXT("assert"), TEXT("async"),
		TEXT("await"), TEXT("break"), TEXT("class"), TEXT("continue"), TEXT("def"), TEXT("del"), TEXT("elif"),
		TEXT("else"), TEXT("except"), TEXT("finally"), TEXT("for"), TEXT("from"), TEXT("global"), TEXT("if"),
		TEXT("import"), TEXT("in"), TEXT("is"), TEXT("lambda"), TEXT("nonlocal"), TEXT("not"), TEXT("or"),
		TEXT("pass"), TEXT("raise"), TEXT("return"), TEXT("try"), TEXT("while"), TEXT("with"), TEXT("yield"),
		TEXT("case"), TEXT("match"), TEXT("type"), TEXT("unreal"), TEXT("__builtins__"), TEXT("__debug__"), TEXT("__file__"), TEXT("__name__")
	};

	/** One Python value after it crossed back into C++. */
	using FDecodedValue = TVariant<bool, int64, double, FString, FVector2D, FVector, FVector4, FRotator, FQuat, FTransform>;

	struct FDecodedItem
	{
		/** The tag the collector gave the value. */
		FString PythonType;

		/** The metadata type of the value as the script produced it. */
		EPCGMetadataTypes ValueType = EPCGMetadataTypes::Unknown;

		FDecodedValue Value;
	};

	FPythonCommandEx MakeEvaluateCommand(FString Expression)
	{
		FPythonCommandEx Command;
		Command.Command = MoveTemp(Expression);
		Command.ExecutionMode = EPythonCommandExecutionMode::EvaluateStatement;
		return Command;
	}

	FPythonCommandEx MakeExecuteCommand(FString Script)
	{
		FPythonCommandEx Command;
		Command.Command = MoveTemp(Script);
		Command.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;
		return Command;
	}

	/** Emits Python that decodes the value from base64. ExecPythonCommandEx reroutes any command containing .py to RunFile, so user text must not appear in the source. */
	static FString MakeBase64DecodeExpression(const FString& InValue)
	{
		return FString::Printf(TEXT("%s.b64decode(\"%s\").decode(\"utf-8\")"), Base64ModuleAlias, *FBase64::Encode(InValue));
	}

	/**
	 * Builds a struct with its default constructor and assigns each field. The keyword constructors of Rotator and Quat round every argument to a float.
	 * A rotator with roll 1, pitch 2 and yaw 3 produces:
	 *   (lambda _pcg_struct: (setattr(_pcg_struct, "roll", 1.0), setattr(_pcg_struct, "pitch", 2.0), setattr(_pcg_struct, "yaw", 3.0), _pcg_struct)[-1])(unreal.Rotator())
	 */
	static FString MakeAssignedLiteral(const TCHAR* PythonType, const std::initializer_list<TPair<const TCHAR*, double>> Fields)
	{
		TStringBuilder<ScriptBuilderInlineSize> Builder;
		Builder.Appendf(TEXT("(lambda %s: ("), StructVariableName);
		for (const TPair<const TCHAR*, double>& Field : Fields)
		{
			Builder.Appendf(TEXT("setattr(%s, \"%s\", %s), "), StructVariableName, Field.Key, *FPCGPythonCodeGenerator::MakeLiteral(Field.Value));
		}

		Builder.Appendf(TEXT("%s)[-1])(%s())"), StructVariableName, PythonType);
		return FString(Builder);
	}

	/** Removes the outer quote pair from a Python representation. Returns false if it is None or empty. */
	static bool StripPythonRepresentation(const FString& Representation, FString& OutClean)
	{
		if (Representation.IsEmpty() || Representation == PythonNone)
		{
			return false;
		}

		if (Representation.Len() >= 2
			&& ((Representation.StartsWith(TEXT("'")) && Representation.EndsWith(TEXT("'")))
				|| (Representation.StartsWith(TEXT("\"")) && Representation.EndsWith(TEXT("\"")))))
		{
			OutClean = Representation.Mid(1, Representation.Len() - 2);
		}
		else
		{
			OutClean = Representation;
		}

		return true;
	}

	static FString MakeComponentListExpression(const std::initializer_list<const TCHAR*> MemberPaths)
	{
		TStringBuilder<ScriptBuilderInlineSize> Builder;
		Builder.AppendChar(TEXT('['));

		bool bIsFirst = true;
		for (const TCHAR* MemberPath : MemberPaths)
		{
			Builder.Appendf(TEXT("%srepr(%s.%s)"), bIsFirst ? TEXT("") : TEXT(", "), ValueVariableName, MemberPath);
			bIsFirst = false;
		}

		Builder.AppendChar(TEXT(']'));
		return FString(Builder);
	}

	static void AppendClassifierBranch(FStringBuilderBase& Builder, FStringBuilderBase& Condition, const TCHAR* PythonType, const FString& ValueExpression)
	{
		Builder.Appendf(TEXT("    if %s:\n"), *Condition);
		Builder.Appendf(TEXT("        return {\"%s\": \"%s\", \"%s\": %s}\n"), TagKey, PythonType, ValueKey, *ValueExpression);
	}

	static void AppendIsInstanceCondition(FStringBuilderBase& Condition, const TCHAR* PythonType)
	{
		Condition.Appendf(TEXT("isinstance(%s, %s)"), ValueVariableName, PythonType);
	}

	static void AppendIsInstanceBranch(FStringBuilderBase& Builder, const TCHAR* PythonType, const TCHAR* Tag, const FString& ValueExpression)
	{
		TStringBuilder<128> Condition;
		AppendIsInstanceCondition(Condition, PythonType);
		AppendClassifierBranch(Builder, Condition, Tag, ValueExpression);
	}

	/** Emits the generated function that turns any Python value into a tagged dict the C++ side can decode. */
	static void AppendClassifier(FStringBuilderBase& Builder)
	{
		Builder.Appendf(TEXT("def %s(%s, %s=False):\n"), ClassifyFunctionName, ValueVariableName, NestedVariableName);
		Builder.Appendf(TEXT("    if %s is None:\n"), ValueVariableName);
		Builder.Appendf(TEXT("        return {\"%s\": \"%s\"}\n"), TagKey, TypeNone);
		AppendIsInstanceBranch(Builder, TEXT("unreal.Object"), TypeObject, FString::Printf(TEXT("%s.get_path_name()"), ValueVariableName));

		// bool must precede int because Python's bool derives from int.
		AppendIsInstanceBranch(Builder, TypeBool, TypeBool, ValueVariableName);

		// Numbers cross as strings so neither large integers nor doubles lose precision through JSON. The int and float calls reduce subclasses to plain numbers.
		AppendIsInstanceBranch(Builder, TypeInt, TypeInt, FString::Printf(TEXT("repr(int(%s))"), ValueVariableName));

		TStringBuilder<128> FloatCondition;
		AppendIsInstanceCondition(FloatCondition, TypeFloat);
		FloatCondition.Appendf(TEXT(" and %s.isfinite(%s)"), MathModuleAlias, ValueVariableName);
		AppendClassifierBranch(Builder, FloatCondition, TypeFloat, FString::Printf(TEXT("repr(float(%s))"), ValueVariableName));
		AppendIsInstanceBranch(Builder, TypeString, TypeString, ValueVariableName);

		AppendIsInstanceBranch(Builder, TypeVector2, TypeVector2, MakeComponentListExpression({TEXT("x"), TEXT("y")}));
		AppendIsInstanceBranch(Builder, TypeVector, TypeVector, MakeComponentListExpression({TEXT("x"), TEXT("y"), TEXT("z")}));
		AppendIsInstanceBranch(Builder, TypeVector4, TypeVector4, MakeComponentListExpression({TEXT("x"), TEXT("y"), TEXT("z"), TEXT("w")}));
		AppendIsInstanceBranch(Builder, TypeRotator, TypeRotator, MakeComponentListExpression({TEXT("roll"), TEXT("pitch"), TEXT("yaw")}));
		AppendIsInstanceBranch(Builder, TypeQuaternion, TypeQuaternion, MakeComponentListExpression({TEXT("x"), TEXT("y"), TEXT("z"), TEXT("w")}));
		AppendIsInstanceBranch(
			Builder,
			TypeTransform,
			TypeTransform,
			MakeComponentListExpression({
				TEXT("translation.x"),
				TEXT("translation.y"),
				TEXT("translation.z"),
				TEXT("rotation.x"),
				TEXT("rotation.y"),
				TEXT("rotation.z"),
				TEXT("rotation.w"),
				TEXT("scale3d.x"),
				TEXT("scale3d.y"),
				TEXT("scale3d.z")
			}));

		// A list becomes one attribute set entry per item. A list inside a list is not carried.
		TStringBuilder<128> ListCondition;
		AppendIsInstanceCondition(ListCondition, TEXT("(list, tuple)"));
		ListCondition.Appendf(TEXT(" and not %s"), NestedVariableName);
		AppendClassifierBranch(
			Builder,
			ListCondition,
			TypeList,
			FString::Printf(TEXT("[%s(%s, True) for %s in %s]"), ClassifyFunctionName, ItemVariableName, ItemVariableName, ValueVariableName));

		Builder.Appendf(TEXT("    return {\"%s\": \"%s\", \"%s\": repr(%s)[:%d]}\n"), TagKey, TypeUnsupported, ValueKey, ValueVariableName, UnsupportedRepresentationLimit);
	}

	/** Reads the components array of a struct entry. Returns false if it is missing, has the wrong length, or holds a number that is not finite. */
	static bool ReadComponents(const FJsonObject& Entry, const TArrayView<double> OutComponents)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Entry.TryGetArrayField(ValueKey, Values) || !Values || Values->Num() != OutComponents.Num())
		{
			return false;
		}

		for (int32 Index = 0; Index < OutComponents.Num(); ++Index)
		{
			FString Text;
			if (!(*Values)[Index].IsValid() || !(*Values)[Index]->TryGetString(Text))
			{
				return false;
			}

			LexFromString(OutComponents[Index], *Text);
			if (!FMath::IsFinite(OutComponents[Index]))
			{
				return false;
			}
		}

		return true;
	}

	/** Decodes a struct entry. Returns false if the tag is not a struct tag or the components are unusable. */
	static bool DecodeStruct(const FJsonObject& Entry, const FString& PythonType, FDecodedItem& OutItem)
	{
		double Components[10] = {};

		if (PythonType == TypeVector2 && ReadComponents(Entry, TArrayView<double>(Components, 2)))
		{
			OutItem.ValueType = EPCGMetadataTypes::Vector2;
			OutItem.Value.Emplace<FVector2D>(Components[0], Components[1]);
			return true;
		}

		if (PythonType == TypeVector && ReadComponents(Entry, TArrayView<double>(Components, 3)))
		{
			OutItem.ValueType = EPCGMetadataTypes::Vector;
			OutItem.Value.Emplace<FVector>(Components[0], Components[1], Components[2]);
			return true;
		}

		if (PythonType == TypeVector4 && ReadComponents(Entry, TArrayView<double>(Components, 4)))
		{
			OutItem.ValueType = EPCGMetadataTypes::Vector4;
			OutItem.Value.Emplace<FVector4>(Components[0], Components[1], Components[2], Components[3]);
			return true;
		}

		// The collector reports a rotator as roll, pitch, yaw. The FRotator constructor takes pitch, yaw, roll.
		if (PythonType == TypeRotator && ReadComponents(Entry, TArrayView<double>(Components, 3)))
		{
			OutItem.ValueType = EPCGMetadataTypes::Rotator;
			OutItem.Value.Emplace<FRotator>(Components[1], Components[2], Components[0]);
			return true;
		}

		if (PythonType == TypeQuaternion && ReadComponents(Entry, TArrayView<double>(Components, 4)))
		{
			OutItem.ValueType = EPCGMetadataTypes::Quaternion;
			OutItem.Value.Emplace<FQuat>(Components[0], Components[1], Components[2], Components[3]);
			return true;
		}

		if (PythonType == TypeTransform && ReadComponents(Entry, TArrayView<double>(Components, 10)))
		{
			OutItem.ValueType = EPCGMetadataTypes::Transform;
			OutItem.Value.Emplace<FTransform>(
				FQuat(Components[3], Components[4], Components[5], Components[6]),
				FVector(Components[0], Components[1], Components[2]),
				FVector(Components[7], Components[8], Components[9]));
			return true;
		}

		return false;
	}

	/** Decodes one classified, non list value. Returns false and sets OutProblem if the entry is malformed or cannot be carried. */
	static bool DecodeItem(const FJsonObject& Entry, const FString& PythonType, FDecodedItem& OutItem, FString& OutProblem)
	{
		OutItem.PythonType = PythonType;

		if (PythonType == TypeBool)
		{
			bool Value = false;
			Entry.TryGetBoolField(ValueKey, Value);
			OutItem.ValueType = EPCGMetadataTypes::Boolean;
			OutItem.Value.Emplace<bool>(Value);
			return true;
		}

		if (PythonType == TypeInt || PythonType == TypeFloat || PythonType == TypeString)
		{
			FString Text;
			Entry.TryGetStringField(ValueKey, Text);

			if (PythonType == TypeInt)
			{
				// Python integers have no width limit, so confirm the value survived the trip into int64.
				int64 Value = 0;
				LexFromString(Value, *Text);
				if (LexToString(Value) != Text)
				{
					OutProblem = FString::Printf(TEXT("holds the integer %s, which does not fit in a PCG int64 attribute"), *Text);
					return false;
				}

				OutItem.ValueType = EPCGMetadataTypes::Integer64;
				OutItem.Value.Emplace<int64>(Value);
			}
			else if (PythonType == TypeFloat)
			{
				double Value = 0.0;
				LexFromString(Value, *Text);
				OutItem.ValueType = EPCGMetadataTypes::Double;
				OutItem.Value.Emplace<double>(Value);
			}
			else
			{
				OutItem.ValueType = EPCGMetadataTypes::String;
				OutItem.Value.Emplace<FString>(MoveTemp(Text));
			}

			return true;
		}

		if (DecodeStruct(Entry, PythonType, OutItem))
		{
			return true;
		}

		OutProblem = FString::Printf(TEXT("reported a malformed or non finite %s value"), *PythonType);
		return false;
	}

	/** Converts a decoded value to the pin's value type. A Python int fills an int32 or double pin when it is exact, and a str fills a name pin. Nothing else converts. */
	template <typename ValueType>
	static bool ConvertExactly(const FDecodedValue& InValue, ValueType& OutValue)
	{
		if constexpr (std::is_same_v<ValueType, FName>)
		{
			if (InValue.IsType<FString>() && InValue.Get<FString>().Len() < NAME_SIZE)
			{
				OutValue = FName(*InValue.Get<FString>());
				return true;
			}
		}
		else if constexpr (std::is_same_v<ValueType, int32>)
		{
			if (InValue.IsType<int64>())
			{
				const int64 Value = InValue.Get<int64>();
				if (Value >= MIN_int32 && Value <= MAX_int32)
				{
					OutValue = static_cast<int32>(Value);
					return true;
				}
			}
		}
		else if constexpr (std::is_same_v<ValueType, double>)
		{
			if (InValue.IsType<double>())
			{
				OutValue = InValue.Get<double>();
				return true;
			}

			if (InValue.IsType<int64>())
			{
				const int64 Value = InValue.Get<int64>();
				if (Value >= -MaxExactDoubleInteger && Value <= MaxExactDoubleInteger)
				{
					OutValue = static_cast<double>(Value);
					return true;
				}
			}
		}
		else if (InValue.IsType<ValueType>())
		{
			OutValue = InValue.Get<ValueType>();
			return true;
		}

		return false;
	}

	/** Returns the value type of the items as the script produced them. A list that mixes ints and floats is a Double list. */
	static EPCGMetadataTypes InferValueType(const TArray<FDecodedItem>& Items)
	{
		EPCGMetadataTypes Result = Items[0].ValueType;
		for (const FDecodedItem& Item : Items)
		{
			if (Result == EPCGMetadataTypes::Integer64 && Item.ValueType == EPCGMetadataTypes::Double)
			{
				Result = EPCGMetadataTypes::Double;
			}
		}

		return Result;
	}

	/**
	 * Creates an attribute holding one entry per item. Every item must convert to ValueType.
	 * Returns false and sets OutProblem if one does not.
	 */
	template <typename ValueType>
	static bool CreateAttribute(UPCGMetadata* Metadata, const FName Label, const TArray<FDecodedItem>& Items, FString& OutProblem)
	{
		if (Items.IsEmpty())
		{
			OutProblem = TEXT("holds no values");
			return false;
		}

		TArray<ValueType, TInlineAllocator<AttributeValueInlineCount>> Values;
		Values.Reserve(Items.Num());

		for (const FDecodedItem& Item : Items)
		{
			ValueType Value{};
			if (!ConvertExactly<ValueType>(Item.Value, Value))
			{
				if constexpr (std::is_same_v<ValueType, int32> || std::is_same_v<ValueType, double>)
				{
					if (Item.Value.IsType<int64>())
					{
						OutProblem = FString::Printf(TEXT("holds the integer %s, which this pin type cannot hold exactly"), *LexToString(Item.Value.Get<int64>()));
						return false;
					}
				}

				if constexpr (std::is_same_v<ValueType, FName>)
				{
					if (Item.Value.IsType<FString>())
					{
						OutProblem = FString::Printf(TEXT("holds a string of %d characters, which is too long for a Name"), Item.Value.Get<FString>().Len());
						return false;
					}
				}

				OutProblem = FString::Printf(TEXT("holds a Python %s"), *Item.PythonType);
				return false;
			}

			Values.Add(MoveTemp(Value));
		}

		FPCGMetadataAttribute<ValueType>* Attribute = Metadata->CreateAttribute<ValueType>(
			Label,
			Values[0],
			PCG::Private::MetadataTraits<ValueType>::CanInterpolate,
			/*bOverrideParent=*/false);
		if (!Attribute)
		{
			OutProblem = TEXT("could not create the attribute");
			return false;
		}

		for (const ValueType& Value : Values)
		{
			Attribute->SetValue(Metadata->AddEntry(), Value);
		}

		return true;
	}

	static bool CreateAttributeOfType(const EPCGMetadataTypes Type, UPCGMetadata* Metadata, const FName Label, const TArray<FDecodedItem>& Items, FString& OutProblem)
	{
		if (!FPCGPythonCodeGenerator::IsSupportedMetadataType(Type))
		{
			OutProblem = TEXT("has a type Python cannot fill");
			return false;
		}

		return PCGMetadataAttribute::CallbackWithRightType(static_cast<uint16>(Type), [Metadata, Label, &Items, &OutProblem]<typename ValueType>(ValueType) -> bool
		{
			// The supported check above rejects these types, and a decoded value cannot hold them.
			if constexpr (std::is_same_v<ValueType, float> || std::is_same_v<ValueType, FSoftObjectPath> || std::is_same_v<ValueType, FSoftClassPath>)
			{
				return false;
			}
			else
			{
				return CreateAttribute<ValueType>(Metadata, Label, Items, OutProblem);
			}
		});
	}

	static FString GetPinTypeName(const FPCGPythonCodeGenerator::FOutputPin& Pin)
	{
		return Pin.Type.GetSubtypeTooltip().ToString();
	}

	/** Decodes the value or list of values of an entry. Returns false and sets OutProblem to the end of a warning sentence if it cannot. */
	static bool DecodeEntry(const FJsonObject& Entry, const FString& PythonType, TArray<FDecodedItem>& OutItems, FString& OutProblem)
	{
		if (PythonType != TypeList)
		{
			return DecodeItem(Entry, PythonType, OutItems.AddDefaulted_GetRef(), OutProblem);
		}

		const TArray<TSharedPtr<FJsonValue>>* ListValues = nullptr;
		if (!Entry.TryGetArrayField(ValueKey, ListValues) || !ListValues || ListValues->IsEmpty())
		{
			OutProblem = TEXT("was assigned an empty list");
			return false;
		}

		for (const TSharedPtr<FJsonValue>& ListValue : *ListValues)
		{
			const TSharedPtr<FJsonObject>* ItemObject = nullptr;
			FString ItemType;
			const bool bHasType = ListValue.IsValid() && ListValue->TryGetObject(ItemObject) && ItemObject && (*ItemObject)->TryGetStringField(TagKey, ItemType);
			if (!bHasType || ItemType == TypeNone || ItemType == TypeObject || ItemType == TypeUnsupported)
			{
				OutProblem = TEXT("holds a list item that is not a bool, int, float, str, or struct value");
				return false;
			}

			FDecodedItem Item;
			if (!DecodeItem(**ItemObject, ItemType, Item, OutProblem))
			{
				return false;
			}

			OutItems.Add(MoveTemp(Item));
		}

		return true;
	}

	/** Moves the data object an output pin holds into the output. Returns false and sets OutProblem to a full warning if the pin cannot take it. */
	static bool EmitData(const FPCGPythonCodeGenerator::FOutputPin& Pin, const FJsonObject& Entry, FPCGContext* Context, FString& OutProblem)
	{
		const FString LabelString = Pin.Label.ToString();

		FString PathName;
		Entry.TryGetStringField(ValueKey, PathName);
		if (PathName.IsEmpty())
		{
			OutProblem = FString::Printf(TEXT("Output pin '%s' reported an object with no path."), *LabelString);
			return false;
		}

		UPCGData* Data = Cast<UPCGData>(StaticFindObject(UPCGData::StaticClass(), nullptr, *PathName));
		if (!IsValid(Data))
		{
			OutProblem = FString::Printf(TEXT("Output pin '%s' must be assigned a PCG data object. Could not resolve '%s'."), *LabelString, *PathName);
			return false;
		}

		const FPCGDataTypeIdentifier DataType(Data->GetDataTypeId());
		if (!DataType.IsChildOf(Pin.Type))
		{
			OutProblem = FString::Printf(
				TEXT("Output pin '%s' is typed %s but the script assigned %s data."),
				*LabelString,
				*GetPinTypeName(Pin),
				*DataType.ToDisplayText().ToString());
			return false;
		}

		FPCGTaggedData& TaggedData = Context->OutputData.TaggedData.Emplace_GetRef();
		TaggedData.Data = Data;
		TaggedData.Pin = Pin.Label;
		return true;
	}

	/** Writes the value or list an output pin holds into the output as an attribute set. Returns false and sets OutProblem to a full warning if it cannot. */
	static bool EmitAttributeSet(const FPCGPythonCodeGenerator::FOutputPin& Pin, const FJsonObject& Entry, const FString& PythonType, FPCGContext* Context, FString& OutProblem)
	{
		const FString LabelString = Pin.Label.ToString();

		const FPCGDataTypeIdentifier AttributeSetType = FPCGDataTypeInfoParam::AsId();
		if (!AttributeSetType.IsChildOf(Pin.Type))
		{
			OutProblem = FString::Printf(TEXT("Output pin '%s' is typed %s but the script assigned a Python %s value."), *LabelString, *GetPinTypeName(Pin), *PythonType);
			return false;
		}

		if (!FPCGMetadataAttributeBase::IsValidName(Pin.Label))
		{
			OutProblem = FString::Printf(TEXT("Output pin '%s' has a label that is not a valid attribute name. Rename the pin."), *LabelString);
			return false;
		}

		TArray<FDecodedItem> Items;
		FString Problem;
		if (!DecodeEntry(Entry, PythonType, Items, Problem))
		{
			OutProblem = FString::Printf(TEXT("Output pin '%s' %s."), *LabelString, *Problem);
			return false;
		}

		// A pin with a value type fixes the type of every entry. A pin without one takes the type of the values.
		const EPCGMetadataTypes DeclaredType = static_cast<EPCGMetadataTypes>(Pin.Type.CustomSubtype);
		const bool bHasDeclaredType = FPCGDataTypeInfoParam::HasValidSubtype(Pin.Type) && FPCGPythonCodeGenerator::IsSupportedMetadataType(DeclaredType);
		const EPCGMetadataTypes PinValueType = bHasDeclaredType ? DeclaredType : InferValueType(Items);

		UPCGParamData* ParamData = FPCGContext::NewObject_AnyThread<UPCGParamData>(Context);
		UPCGMetadata* Metadata = ParamData->MutableMetadata();
		check(Metadata);

		if (!CreateAttributeOfType(PinValueType, Metadata, Pin.Label, Items, Problem))
		{
			const FString PinValueTypeName = PCG::Private::GetTypeNameText(static_cast<uint16>(PinValueType)).ToString();
			OutProblem = FString::Printf(TEXT("Output pin '%s' is typed %s but %s."), *LabelString, *PinValueTypeName, *Problem);
			return false;
		}

		FPCGTaggedData& TaggedData = Context->OutputData.TaggedData.Emplace_GetRef();
		TaggedData.Data = ParamData;
		TaggedData.Pin = Pin.Label;
		return true;
	}

	/** Reads what the script left for one output pin and writes it into the output. Returns false and sets OutProblem to a full warning if it cannot. */
	static bool EmitPin(const FPCGPythonCodeGenerator::FOutputPin& Pin, const int32 Index, const FJsonObject& Root, FPCGContext* Context, FString& OutProblem)
	{
		const FString LabelString = Pin.Label.ToString();

		const TSharedPtr<FJsonObject>* Entry = nullptr;
		if (!Root.TryGetObjectField(FString::FromInt(Index), Entry) || !Entry || !Entry->IsValid())
		{
			OutProblem = FString::Printf(TEXT("Python did not report a value for output pin '%s'."), *LabelString);
			return false;
		}

		FString PythonType;
		if (!(*Entry)->TryGetStringField(TagKey, PythonType))
		{
			OutProblem = FString::Printf(TEXT("Malformed result for output pin '%s'."), *LabelString);
			return false;
		}

		if (PythonType == TypeNone)
		{
			OutProblem = FString::Printf(TEXT("Output pin '%s' was never assigned a value."), *LabelString);
			return false;
		}

		if (PythonType == TypeUnsupported)
		{
			FString Representation;
			(*Entry)->TryGetStringField(ValueKey, Representation);
			OutProblem = FString::Printf(
				TEXT("Output pin '%s' holds a value Python cannot hand back: %s. Supported are bool, int, finite float, str, unreal math structs, lists of those, and PCG data."),
				*LabelString,
				*Representation);
			return false;
		}

		if (PythonType == TypeObject)
		{
			return EmitData(Pin, **Entry, Context, OutProblem);
		}

		return EmitAttributeSet(Pin, **Entry, PythonType, Context, OutProblem);
	}
}

FPCGPythonCodeGenerator::FPCGPythonCodeGenerator(IPythonScriptPlugin& InPythonPlugin)
	: PythonPlugin(InPythonPlugin)
{}

FPCGPythonCodeGenerator::FExecutionResult FPCGPythonCodeGenerator::Execute(
	FPCGContext* Context,
	const FString& UserScript,
	const FString& ScriptFilePath,
	const TConstArrayView<FInputPin> InputPins,
	const TConstArrayView<FOutputPin> OutputPins,
	const bool bLogScript)
{
	check(Context);

	FExecutionResult Result;

	if (UserScript.IsEmpty())
	{
		return Result;
	}

	FString FullScript = BuildScript(InputPins, UserScript, ScriptFilePath, OutputPins);
	if (bLogScript)
	{
		UE_LOGF(LogPCGPython, Log, "PCG Python generated script:\n%ls", *FullScript);
	}

	FPythonCommandEx ExecuteCommand = PCGPythonCodeGenerator::MakeExecuteCommand(MoveTemp(FullScript));
	if (!PythonPlugin.ExecPythonCommandEx(ExecuteCommand))
	{
		Result.Status = EExecutionStatus::ExecutionFailed;
		Result.FullTraceback = ExecuteCommand.CommandResult;
		Result.ErrorSummary = PCG::Python::Helpers::ExtractErrorSummary(ExecuteCommand.CommandResult);

		CleanupGlobals();
		return Result;
	}

	ExtractOutputs(OutputPins, Context, Result);
	CleanupGlobals();

	return Result;
}

FString FPCGPythonCodeGenerator::BuildScript(
	const TConstArrayView<FInputPin> InputPins,
	const FString& UserScript,
	const FString& ScriptFilePath,
	const TConstArrayView<FOutputPin> OutputPins) const
{
	using namespace PCGPythonCodeGenerator;

	TStringBuilder<ScriptBuilderInlineSize> Builder;

	Builder.Appendf(TEXT("import base64 as %s\n"), Base64ModuleAlias);
	Builder.Appendf(TEXT("import math as %s\n"), MathModuleAlias);

	// Without __name__ a script that guards its entry point with __name__ == "__main__" would find "builtins" and never run it.
	Builder.Appendf(TEXT("%s = {\"__builtins__\": __builtins__, \"__name__\": \"__main__\", \"unreal\": unreal}\n"), NamespaceVariableName);

	if (!ScriptFilePath.IsEmpty())
	{
		Builder.Appendf(TEXT("%s[\"__file__\"] = %s\n"), NamespaceVariableName, *MakeBase64DecodeExpression(ScriptFilePath));
	}

	// Outputs are declared before inputs so a pin label shared across directions starts from the input value.
	for (const FOutputPin& Pin : OutputPins)
	{
		Builder.Appendf(TEXT("%s[\"%s\"] = %s\n"), NamespaceVariableName, *ToPythonIdentifier(Pin.Label.ToString()), PythonNone);
	}

	for (const FInputPin& Pin : InputPins)
	{
		const FString Identifier = ToPythonIdentifier(Pin.Label.ToString());
		if (Pin.IsDataPin())
		{
			Builder.Appendf(TEXT("%s[\"%s\"] = unreal.find_object(None, %s)\n"), NamespaceVariableName, *Identifier, *MakeBase64DecodeExpression(Pin.ObjectPath));
		}
		else
		{
			Builder.Appendf(TEXT("%s[\"%s\"] = %s\n"), NamespaceVariableName, *Identifier, *Pin.PythonLiteral);
		}
	}

	// Compiling under a fixed display name keeps traceback line numbers aligned with the user's own script.
	Builder.Appendf(TEXT("exec(compile(%s, \"%s\", \"exec\"), %s)\n"), *MakeBase64DecodeExpression(UserScript), ScriptDisplayName, NamespaceVariableName);

	if (OutputPins.IsEmpty())
	{
		return FString(Builder);
	}

	AppendClassifier(Builder);

	// The collector keys results by pin index so no pin label has to be matched back on the C++ side.
	Builder.Appendf(TEXT("%s = {}\n"), ResultDictName);
	Builder.Appendf(TEXT("for %s, %s in enumerate(["), IndexVariableName, IdentifierVariableName);
	for (int32 Index = 0; Index < OutputPins.Num(); ++Index)
	{
		Builder.Appendf(TEXT("%s\"%s\""), (Index > 0 ? TEXT(", ") : TEXT("")), *ToPythonIdentifier(OutputPins[Index].Label.ToString()));
	}

	Builder.Append(TEXT("]):\n"));

	// A value that cannot be read, such as one whose repr raises, loses only its own pin.
	Builder.Append(TEXT("    try:\n"));
	Builder.Appendf(TEXT("        %s[str(%s)] = %s(%s.get(%s))\n"), ResultDictName, IndexVariableName, ClassifyFunctionName, NamespaceVariableName, IdentifierVariableName);
	Builder.Appendf(TEXT("    except Exception as %s:\n"), ErrorVariableName);
	Builder.Appendf(
		TEXT("        %s[str(%s)] = {\"%s\": \"%s\", \"%s\": type(%s).__name__}\n"),
		ResultDictName,
		IndexVariableName,
		TagKey,
		TypeUnsupported,
		ValueKey,
		ErrorVariableName);

	// The payload returns as base64 so the value never meets Python's repr escaping on the way out.
	Builder.Appendf(TEXT("%s = %s.b64encode(__import__(\"json\").dumps(%s).encode(\"utf-8\")).decode(\"ascii\")\n"), ResultVariableName, Base64ModuleAlias, ResultDictName);

	return FString(Builder);
}

void FPCGPythonCodeGenerator::ExtractOutputs(const TConstArrayView<FOutputPin> OutputPins, FPCGContext* Context, FExecutionResult& OutResult)
{
	using namespace PCGPythonCodeGenerator;

	if (OutputPins.IsEmpty())
	{
		return;
	}

	FPythonCommandEx EvaluateCommand = MakeEvaluateCommand(ResultVariableName);
	if (!PythonPlugin.ExecPythonCommandEx(EvaluateCommand))
	{
		OutResult.Warnings.Add({TEXT("Failed to read the output payload back from Python.")});
		return;
	}

	FString EncodedPayload;
	if (!StripPythonRepresentation(EvaluateCommand.CommandResult, EncodedPayload))
	{
		OutResult.Warnings.Add({TEXT("Python returned an empty output payload.")});
		return;
	}

	FString Payload;
	if (!FBase64::Decode(EncodedPayload, Payload))
	{
		OutResult.Warnings.Add({TEXT("Could not decode the Python output payload.")});
		return;
	}

	TSharedPtr<FJsonObject> RootObject;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Payload);
	if (!FJsonSerializer::Deserialize(Reader, RootObject) || !RootObject.IsValid())
	{
		OutResult.Warnings.Add({FString::Printf(TEXT("Could not parse the Python output payload: %s"), *Payload.Left(PayloadPreviewLimit))});
		return;
	}

	for (int32 Index = 0; Index < OutputPins.Num(); ++Index)
	{
		FString Problem;
		if (!EmitPin(OutputPins[Index], Index, *RootObject, Context, Problem))
		{
			OutResult.Warnings.Add({MoveTemp(Problem)});
		}
	}
}

void FPCGPythonCodeGenerator::CleanupGlobals()
{
	using namespace PCGPythonCodeGenerator;

	// Only names this generator created are removed, so nothing from the user's script or the console scope is touched.
	const TCHAR* GeneratedNames[] = {
		NamespaceVariableName, ResultVariableName, ResultDictName, IndexVariableName,
		IdentifierVariableName, ClassifyFunctionName, Base64ModuleAlias, MathModuleAlias
	};

	TStringBuilder<ScriptBuilderInlineSize> Builder;
	for (const TCHAR* Name : GeneratedNames)
	{
		Builder.Appendf(TEXT("globals().pop(\"%s\", None)\n"), Name);
	}

	FPythonCommandEx CleanupCommand = MakeExecuteCommand(FString(Builder));
	PythonPlugin.ExecPythonCommandEx(CleanupCommand);
}

FString FPCGPythonCodeGenerator::ToPythonIdentifier(const FString& InLabel)
{
	using namespace PCGPythonCodeGenerator;

	FString Result;
	Result.Reserve(InLabel.Len() + 1);

	for (const TCHAR Character : InLabel)
	{
		Result.AppendChar(FChar::IsAlnum(Character) ? Character : TEXT('_'));
	}

	if (Result.IsEmpty())
	{
		return TEXT("_pin");
	}

	// A leading digit, a reserved word, and this generator's own prefix all need the same escape hatch.
	if (FChar::IsDigit(Result[0]) || ReservedIdentifiers.Contains(Result) || Result.StartsWith(ReservedPrefix))
	{
		Result.InsertAt(0, TEXT('_'));
	}

	return Result;
}

bool FPCGPythonCodeGenerator::IsSupportedMetadataType(const EPCGMetadataTypes Type)
{
	switch (Type)
	{
		case EPCGMetadataTypes::Boolean:
		case EPCGMetadataTypes::Integer32:
		case EPCGMetadataTypes::Integer64:
		case EPCGMetadataTypes::Double:
		case EPCGMetadataTypes::String:
		case EPCGMetadataTypes::Name:
		case EPCGMetadataTypes::Vector2:
		case EPCGMetadataTypes::Vector:
		case EPCGMetadataTypes::Vector4:
		case EPCGMetadataTypes::Rotator:
		case EPCGMetadataTypes::Quaternion:
		case EPCGMetadataTypes::Transform:
			return true;
		default:
			return false;
	}
}

FString FPCGPythonCodeGenerator::MakeLiteral(const double Value)
{
	if (FMath::IsNaN(Value))
	{
		return TEXT("float(\"nan\")");
	}

	if (!FMath::IsFinite(Value))
	{
		return Value > 0.0 ? TEXT("float(\"inf\")") : TEXT("float(\"-inf\")");
	}

	// %.17g reproduces every double exactly, which %f and SanitizeFloat do not.
	FString Literal = FString::Printf(TEXT("%.17g"), Value);

	// A whole number prints without a decimal point, and Python would read it as an int.
	if (!Literal.Contains(TEXT(".")) && !Literal.Contains(TEXT("e")))
	{
		Literal += TEXT(".0");
	}

	return Literal;
}

FString FPCGPythonCodeGenerator::MakeLiteral(const int64 Value)
{
	return LexToString(Value);
}

FString FPCGPythonCodeGenerator::MakeLiteral(const bool Value)
{
	return Value ? PCGPythonCodeGenerator::PythonTrue : PCGPythonCodeGenerator::PythonFalse;
}

FString FPCGPythonCodeGenerator::MakeLiteral(const FString& Value)
{
	// The value crosses as base64 so no quote, backslash, or newline in it can break the generated source.
	return PCGPythonCodeGenerator::MakeBase64DecodeExpression(Value);
}

FString FPCGPythonCodeGenerator::MakeLiteral(const FVector2D& Value)
{
	return FString::Printf(TEXT("unreal.Vector2D(x=%s, y=%s)"), *MakeLiteral(Value.X), *MakeLiteral(Value.Y));
}

FString FPCGPythonCodeGenerator::MakeLiteral(const FVector& Value)
{
	return FString::Printf(TEXT("unreal.Vector(x=%s, y=%s, z=%s)"), *MakeLiteral(Value.X), *MakeLiteral(Value.Y), *MakeLiteral(Value.Z));
}

FString FPCGPythonCodeGenerator::MakeLiteral(const FVector4& Value)
{
	return FString::Printf(TEXT("unreal.Vector4(x=%s, y=%s, z=%s, w=%s)"), *MakeLiteral(Value.X), *MakeLiteral(Value.Y), *MakeLiteral(Value.Z), *MakeLiteral(Value.W));
}

FString FPCGPythonCodeGenerator::MakeLiteral(const FRotator& Value)
{
	using namespace PCGPythonCodeGenerator;
	return MakeAssignedLiteral(TypeRotator, {{TEXT("roll"), Value.Roll}, {TEXT("pitch"), Value.Pitch}, {TEXT("yaw"), Value.Yaw}});
}

FString FPCGPythonCodeGenerator::MakeLiteral(const FQuat& Value)
{
	using namespace PCGPythonCodeGenerator;
	return MakeAssignedLiteral(TypeQuaternion, {{TEXT("x"), Value.X}, {TEXT("y"), Value.Y}, {TEXT("z"), Value.Z}, {TEXT("w"), Value.W}});
}

FString FPCGPythonCodeGenerator::MakeLiteral(const FTransform& Value)
{
	using namespace PCGPythonCodeGenerator;

	const FString Rotation = MakeLiteral(Value.GetRotation());
	const FString Translation = MakeLiteral(Value.GetTranslation());
	const FString Scale = MakeLiteral(Value.GetScale3D());

	// The unreal.Transform constructor takes a Rotator, so the quaternion is set afterward to cross unchanged.
	return FString::Printf(
		TEXT("(lambda %s: (setattr(%s, \"rotation\", %s), %s)[1])(unreal.Transform(location=%s, scale=%s))"),
		TransformVariableName,
		TransformVariableName,
		*Rotation,
		TransformVariableName,
		*Translation,
		*Scale);
}
