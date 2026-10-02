// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintDslShared.h"

#include "BlueprintActionDatabase.h"
#include "BlueprintTypePromotion.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "GraphDsl/DslAtomClassify.h"
#include "GraphDsl/DslFormArgs.h"
#include "GraphDsl/GraphDslPropertyCodec.h"
#include "Misc/DefaultValueHelper.h"
#include "Misc/StringOutputDevice.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"
#include "GraphDsl/DslNames.h"
#include "GraphDsl/DslNumberText.h"
#include "GraphDsl/DslOperatorTokens.h"
#include "GraphDsl/GraphDslSchemaForms.h"
#include "GraphDsl/DslValueForms.h"

namespace UE::GraphDsl::BlueprintDsl
{
	namespace
	{
		bool IsAsciiSpace(TCHAR C)
		{
			return C == TEXT(' ') || C == TEXT('\t') || C == TEXT('\n') || C == TEXT('\r')
				|| C == TEXT('\v') || C == TEXT('\f');
		}

		bool IsAsciiDigit(TCHAR C)
		{
			return C >= TEXT('0') && C <= TEXT('9');
		}

	}

	bool HasK2PinTextFormat(const UScriptStruct& Struct)
	{
		return &Struct == TBaseStructure<FVector>::Get() || &Struct == TVariantStructure<FVector3f>::Get()
			|| &Struct == TBaseStructure<FRotator>::Get() || &Struct == TBaseStructure<FTransform>::Get()
			|| &Struct == TBaseStructure<FLinearColor>::Get();
	}

	namespace
	{
		// The two directions of the formats HasK2PinTextFormat names; everything else is export text.
		bool PinTextToStruct(const UScriptStruct& Struct, const FString& Text, void* Memory)
		{
			if (&Struct == TBaseStructure<FVector>::Get())
			{
				return FDefaultValueHelper::ParseVector(Text, *static_cast<FVector*>(Memory));
			}
			if (&Struct == TVariantStructure<FVector3f>::Get())
			{
				return FDefaultValueHelper::ParseVector(Text, *static_cast<FVector3f*>(Memory));
			}
			if (&Struct == TBaseStructure<FRotator>::Get())
			{
				return FDefaultValueHelper::ParseRotator(Text, *static_cast<FRotator*>(Memory));
			}
			if (&Struct == TBaseStructure<FTransform>::Get())
			{
				return static_cast<FTransform*>(Memory)->InitFromString(Text);
			}
			if (&Struct == TBaseStructure<FLinearColor>::Get())
			{
				return static_cast<FLinearColor*>(Memory)->InitFromString(Text);
			}
			FStringOutputDevice Errors;
			return Struct.ImportText(*Text, Memory, nullptr, PPF_None, &Errors, Struct.GetName()) != nullptr
				&& Errors.IsEmpty();
		}

		FString StructToPinText(const UScriptStruct& Struct, const void* Memory)
		{
			auto Triple = [](double A, double B, double C)
			{
				return FString::Printf(TEXT("%s,%s,%s"), *CanonicalDoubleText(A), *CanonicalDoubleText(B), *CanonicalDoubleText(C));
			};
			if (&Struct == TBaseStructure<FVector>::Get())
			{
				const FVector& V = *static_cast<const FVector*>(Memory);
				return Triple(V.X, V.Y, V.Z);
			}
			if (&Struct == TVariantStructure<FVector3f>::Get())
			{
				const FVector3f& V = *static_cast<const FVector3f*>(Memory);
				return Triple(V.X, V.Y, V.Z);
			}
			if (&Struct == TBaseStructure<FRotator>::Get())
			{
				const FRotator& R = *static_cast<const FRotator*>(Memory);
				return Triple(R.Pitch, R.Yaw, R.Roll);
			}
			if (&Struct == TBaseStructure<FTransform>::Get())
			{
				return static_cast<const FTransform*>(Memory)->ToString();
			}
			if (&Struct == TBaseStructure<FLinearColor>::Get())
			{
				return static_cast<const FLinearColor*>(Memory)->ToString();
			}
			FString Text;
			Struct.ExportText(Text, Memory, nullptr, nullptr, PPF_None, nullptr);
			return Text;
		}
	}

	FDslForm PinDefaultForm(const FString& Value, const FString& TypeId, const FBpPinFacts& Facts, FString* OutError)
	{
		if (Facts.Struct && !Facts.IsContainer() && !Value.IsEmpty())
		{
			Props::FStructScratch Scratch(*Facts.Struct);
			FDslForm Form;
			if (!PinTextToStruct(*Facts.Struct, Value, Scratch.Get())
				|| Props::ReadStructValue(Facts.Struct, Scratch.Get(), Form) != Props::EReadResult::Value)
			{
				if (OutError)
				{
					*OutError = FString::Printf(TEXT("stored default \"%s\" is not a readable %s value"),
						*Value, *Facts.Struct->GetName());
				}
				return FDslForm::MakeSymbol(TEXT("_"));
			}
			return Form;
		}
		switch (Facts.Category)
		{
		case EBpPinCategory::Bool:
			return FDslForm::MakeBool(Names::EqualsNoCase(Value, TEXT("true")));
		case EBpPinCategory::String:
		case EBpPinCategory::Name:
		case EBpPinCategory::Text:
			return FDslForm::MakeString(Value);
		default:
			break;
		}
		/** A number spells in its pin's form, whatever text the engine stored: a real pin's default
		 *  is a Float, so "360" and an empty default read 360.0 and 0.0, and the write knows the
		 *  pin's width from the literal alone. An unset reference is null. */
		const bool bReal = Facts.Category == EBpPinCategory::Real;
		if (Value.IsEmpty())
		{
			return IsReferencePin(Facts) ? FDslForm::MakeSymbol(TEXT("null")) : bReal ? FDslForm::MakeFloat(0.0) : FDslForm::MakeInt(0);
		}
		// Use the parser's atom grammar so invalid bare numbers remain quoted strings.
		int64 Int = 0;
		double Float = 0.0;
		if (Atoms::ClassifyInt(Value, Int))
		{
			return bReal ? FDslForm::MakeFloat(static_cast<double>(Int)) : FDslForm::MakeInt(Int);
		}
		if (Atoms::ClassifyFloat(Value, Float))
		{
			return FDslForm::MakeFloat(Float);
		}
		return FDslForm::MakeString(Value);
	}

	FDslForm InvertExpr(const FDslForm& Expr)
	{
		if (Expr.Kind == EDslFormKind::List && Expr.Items.Num() == 2
			&& IsSymbolNamed(Expr.Items[0], TEXT("not")))
		{
			return Expr.Items[1];
		}
		return FDslForm::MakeList({ FDslForm::MakeSymbol(TEXT("not")), Expr });
	}

	FDslForm IncrementExpr(const FDslForm& Expr)
	{
		// Avoid overflowing while folding a literal increment.
		if (Expr.Kind == EDslFormKind::Int && Expr.IntValue < MAX_int64)
		{
			return FDslForm::MakeInt(Expr.IntValue + 1);
		}
		return FDslForm::MakeList({ FDslForm::MakeSymbol(TEXT("+")), Expr, FDslForm::MakeInt(1) });
	}

	FString SanitizePinName(const FString& Name, const TCHAR* Default)
	{
		// Non-ASCII UTF-16 code units become underscores.
		FString Result;
		Result.Reserve(Name.Len());
		for (const TCHAR C : Name)
		{
			const bool bAlnum = (C >= TEXT('A') && C <= TEXT('Z')) || (C >= TEXT('a') && C <= TEXT('z')) || IsAsciiDigit(C);
			Result.AppendChar(bAlnum ? C : TEXT('_'));
		}
		int32 Begin = 0;
		int32 End = Result.Len();
		while (Begin < End && Result[Begin] == TEXT('_'))
		{
			++Begin;
		}
		while (End > Begin && Result[End - 1] == TEXT('_'))
		{
			--End;
		}
		Result = Result.Mid(Begin, End - Begin).ToLower();
		return Result.IsEmpty() ? FString(Default) : Result;
	}

	TConstArrayView<FBpBinOpDesc> BinOpDescs()
	{
		/** Operator tokens and order come from the core table; this module maps only the binary
		 * tokens to Kismet node types. Unary `not` lowers separately. */
		static const TArray<FBpBinOpDesc> Descs = []
		{
			/** PromotionOp is the engine's type-promotion name. Boolean operators have fixed types
			 * and leave it empty. Modulo has no promotable node either: its overloads share the
			 * token, the first row is the generic type id, and BinOpTypeId picks a row from the
			 * operand categories. */
			static const FBpBinOpDesc Rows[] = {
				{ TEXT("+"), TEXT("Utilities|Operators|Add"), TEXT("Add") },
				{ TEXT("-"), TEXT("Utilities|Operators|Subtract"), TEXT("Subtract") },
				{ TEXT("*"), TEXT("Utilities|Operators|Multiply"), TEXT("Multiply") },
				{ TEXT("/"), TEXT("Utilities|Operators|Divide"), TEXT("Divide") },
				{ TEXT("mod"), TEXT("KismetMathLibrary.%(Integer)"), TEXT(""), EBpPinCategory::Int },
				{ TEXT("mod"), TEXT("KismetMathLibrary.%(integer64)"), TEXT(""), EBpPinCategory::Int64 },
				{ TEXT("mod"), TEXT("KismetMathLibrary.%(Byte)"), TEXT(""), EBpPinCategory::Byte },
				{ TEXT("mod"), TEXT("KismetMathLibrary.%(Float)"), TEXT(""), EBpPinCategory::Real },
				{ TEXT("xor"), TEXT("KismetMathLibrary.XORBoolean") },
				{ TEXT("=="), TEXT("Utilities|Operators|Equal(==)"), TEXT("EqualEqual") },
				{ TEXT("!="), TEXT("Utilities|Operators|NotEqual(!=)"), TEXT("NotEqual") },
				{ TEXT("<"), TEXT("Utilities|Operators|Less(<)"), TEXT("Less") },
				{ TEXT("<="), TEXT("Utilities|Operators|LessEqual(<=)"), TEXT("LessEqual") },
				{ TEXT(">"), TEXT("Utilities|Operators|Greater(>)"), TEXT("Greater") },
				{ TEXT(">="), TEXT("Utilities|Operators|GreaterEqual(>=)"), TEXT("GreaterEqual") },
				{ TEXT("and"), TEXT("KismetMathLibrary.ANDBoolean") },
				{ TEXT("or"), TEXT("KismetMathLibrary.ORBoolean") },
			};
			TArray<FBpBinOpDesc> Result;
			for (const FDslOperatorToken& Op : GetOperatorTokenTable())
			{
				if (!Op.IsBinary())
				{
					continue;
				}
				const int32 Before = Result.Num();
				for (const FBpBinOpDesc& Row : Rows)
				{
					if (FCString::Strcmp(Row.Op, Op.Token) == 0)
					{
						Result.Add(Row);
					}
				}
				checkf(Result.Num() > Before, TEXT("core operator token '%s' has no Kismet mapping"), Op.Token);
			}
			return Result;
		}();
		return Descs;
	}

	TConstArrayView<FBpComponentAttrDesc> ComponentAttrDescs()
	{
		// Order is the documented attribute order; every component lookup derives from this.
		static const FBpComponentAttrDesc Descs[] = {
			{ TEXT("x"), TEXT("KismetMathLibrary.BreakVector"), TEXT("X") },
			{ TEXT("y"), TEXT("KismetMathLibrary.BreakVector"), TEXT("Y") },
			{ TEXT("z"), TEXT("KismetMathLibrary.BreakVector"), TEXT("Z") },
			{ TEXT("pitch"), TEXT("KismetMathLibrary.BreakRotator"), TEXT("Pitch") },
			{ TEXT("yaw"), TEXT("KismetMathLibrary.BreakRotator"), TEXT("Yaw") },
			{ TEXT("roll"), TEXT("KismetMathLibrary.BreakRotator"), TEXT("Roll") },
			{ TEXT("location"), TEXT("KismetMathLibrary.BreakTransform"), TEXT("Location") },
			{ TEXT("rotation"), TEXT("KismetMathLibrary.BreakTransform"), TEXT("Rotation") },
			{ TEXT("scale"), TEXT("KismetMathLibrary.BreakTransform"), TEXT("Scale") },
		};
		return Descs;
	}

	namespace
	{
		// FDslName preserves case-sensitive table lookup.
		using UE::GraphDsl::FDslName;

		// Generic operator node type id -> DSL operator token.
		const TMap<FDslName, FString>& TypeIdToOpTable()
		{
			static const TMap<FDslName, FString> Table = []
			{
				TMap<FDslName, FString> Map;
				for (const FBpBinOpDesc& Desc : BinOpDescs())
				{
					Map.Add(FDslName(Desc.GenericTypeId), Desc.Op);
				}
				return Map;
			}();
			return Table;
		}

	}


	const FString* FindOpForTypeId(const FString& TypeId)
	{
		return TypeIdToOpTable().Find(FDslName(TypeId));
	}

	const FString* GenericTypeIdForOp(const FString& Op)
	{
		static const TMap<FDslName, FString> Table = []
		{
			TMap<FDslName, FString> Map;
			for (const FBpBinOpDesc& Desc : BinOpDescs())
			{
				// The first row of a token is its generic type id.
				Map.FindOrAdd(FDslName(Desc.Op), Desc.GenericTypeId);
			}
			return Map;
		}();
		return Table.Find(FDslName(Op));
	}

	bool IsComparisonOp(const FString& Op)
	{
		for (const FBpBinOpDesc& Desc : BinOpDescs())
		{
			if (Op.Equals(Desc.Op, ESearchCase::CaseSensitive))
			{
				return FTypePromotion::IsComparisonOpName(FName(Desc.PromotionOp));
			}
		}
		return false;
	}

	FString BinOpTypeId(const FString& Op, TConstArrayView<EBpPinCategory> Operands)
	{
		/** Overloads follow numeric promotion: a real operand wins, then int64, then byte unless
		 *  an int is present. An operand still wildcard counts as real, since a float modulo of
		 *  ints is exact while an int modulo of reals truncates. */
		auto Either = [Operands](EBpPinCategory Want) { return Operands.Contains(Want); };
		const EBpPinCategory Want = Either(EBpPinCategory::Real) || Either(EBpPinCategory::Wildcard) ? EBpPinCategory::Real
			: Either(EBpPinCategory::Int64) ? EBpPinCategory::Int64
			: Either(EBpPinCategory::Byte) && !Either(EBpPinCategory::Int) ? EBpPinCategory::Byte
			: EBpPinCategory::Int;
		const FBpBinOpDesc* Generic = nullptr;
		for (const FBpBinOpDesc& Desc : BinOpDescs())
		{
			if (!Op.Equals(Desc.Op, ESearchCase::CaseSensitive))
			{
				continue;
			}
			if (Desc.Overload == Want)
			{
				return Desc.GenericTypeId;
			}
			Generic = Generic ? Generic : &Desc;
		}
		return Generic ? FString(Generic->GenericTypeId) : FString();
	}

	bool IsSubtractTypeId(const FString& TypeId)
	{
		const FString* Op = FindOpForTypeId(TypeId);
		return Op && Op->Equals(TEXT("-"), ESearchCase::CaseSensitive);
	}

	bool IsMakeLiteralType(const FString& TypeId)
	{
		// Palette spellings: MakeLiteralDouble displays as Make Literal Float.
		static const TSet<FDslName> Set = {
			FDslName(TEXT("KismetSystemLibrary.MakeLiteralBool")),
			FDslName(TEXT("KismetSystemLibrary.MakeLiteralInt")),
			FDslName(TEXT("KismetSystemLibrary.MakeLiteralFloat")),
			FDslName(TEXT("KismetSystemLibrary.MakeLiteralString")),
		};
		return Set.Contains(FDslName(TypeId));
	}

	namespace
	{
		// Backing storage keeps the alias lookups pointer-stable.
		const FString GSwitchAliasStrings[][2] =
		{
			{ TEXT("int"), SwitchIntType },
			{ TEXT("string"), SwitchStringType },
			{ TEXT("name"), SwitchNameType },
		};

		/** The dialect's own token vocabulary: what the classifier, the lowering, and the fake
		 *  ops consume. The fake provider vouches only for these ids; the registry-derived
		 *  cache in the Kismet palette is what covers the full class-token surface. */
		constexpr const TCHAR* GFixedNodeTypeIds[] =
		{
			ReturnNodeType, RerouteNodeType, BranchType, SelectNodeType,
			SequenceType, MultiGateType, MakeArrayType, MakeSetType, MakeMapType,
			CreateDelegateType, SwitchIntType, SwitchStringType, SwitchNameType, SelfRefType,
		};
	}

	const FString* FindSwitchAlias(const FString& TypeId)
	{
		for (const auto& Row : GSwitchAliasStrings)
		{
			if (TypeId.Equals(Row[1], ESearchCase::CaseSensitive))
			{
				return &Row[0];
			}
		}
		return nullptr;
	}

	const FString* SwitchTypeIdForAlias(const FString& Alias)
	{
		for (const auto& Row : GSwitchAliasStrings)
		{
			if (Alias.Equals(Row[0], ESearchCase::CaseSensitive))
			{
				return &Row[1];
			}
		}
		return nullptr;
	}

	bool IsFixedNodeTypeId(const FString& TypeId)
	{
		for (const TCHAR* Token : GFixedNodeTypeIds)
		{
			if (TypeId.Equals(Token, ESearchCase::CaseSensitive))
			{
				return true;
			}
		}
		return false;
	}

	TConstArrayView<const TCHAR* const> FixedNodeTypeIds()
	{
		return GFixedNodeTypeIds;
	}

	FString NodeClassForFixedTypeId(const FString& TypeId)
	{
		return TEXT("K2Node_") + TypeId.Mid(1);
	}

	bool NodeClassVouchesForFixedTypeId(const FString& NodeClass, const FString& TypeId)
	{
		if (NodeClass.Equals(TEXT("EdGraphNode"), ESearchCase::CaseSensitive))
		{
			return IsFixedNodeTypeId(TypeId);
		}
		return NodeClass.Equals(NodeClassForFixedTypeId(TypeId), ESearchCase::CaseSensitive);
	}

	bool NodeIsFixedKind(const FBlueprintDslNodeInfo& Info, const TCHAR* Token)
	{
		return Info.TypeId.Equals(Token, ESearchCase::CaseSensitive)
			&& NodeClassVouchesForFixedTypeId(Info.NodeClass, Info.TypeId);
	}

	const FString* FindComponentAttr(const FString& TypeId, const FString& PinName)
	{
		using FCompKey = TPair<FDslName, FDslName>;
		static const TMap<FCompKey, FString> Table = []
		{
			TMap<FCompKey, FString> Map;
			for (const FBpComponentAttrDesc& Desc : ComponentAttrDescs())
			{
				Map.Add(FCompKey(FDslName(Desc.BreakTypeId), FDslName(Desc.PinName)), Desc.Attr);
			}
			return Map;
		}();
		return Table.Find(FCompKey(FDslName(TypeId), FDslName(PinName)));
	}

	bool IsComponentAttrName(const FString& Name)
	{
		// These dotted names are reserved for component access and cannot select call outputs.
		static const TSet<FDslName> Attrs = []
		{
			TSet<FDslName> Set;
			for (const FBpComponentAttrDesc& Desc : ComponentAttrDescs())
			{
				Set.Add(FDslName(Desc.Attr));
			}
			return Set;
		}();
		return Attrs.Contains(FDslName(Name));
	}

	bool IsExecPin(const FBlueprintDslPinInfo& Pin)
	{
		return Pin.TypeId.Equals(ExecType, ESearchCase::CaseSensitive);
	}

	bool NumericPathLess(const FString& A, const FString& B)
	{
		int32 IndexA = 0;
		int32 IndexB = 0;
		while (IndexA < A.Len() && IndexB < B.Len())
		{
			if (FChar::IsDigit(A[IndexA]) && FChar::IsDigit(B[IndexB]))
			{
				int32 EndA = IndexA;
				while (EndA < A.Len() && FChar::IsDigit(A[EndA])) { ++EndA; }
				int32 EndB = IndexB;
				while (EndB < B.Len() && FChar::IsDigit(B[EndB])) { ++EndB; }
				int32 SignificantA = IndexA;
				while (SignificantA < EndA - 1 && A[SignificantA] == TEXT('0')) { ++SignificantA; }
				int32 SignificantB = IndexB;
				while (SignificantB < EndB - 1 && B[SignificantB] == TEXT('0')) { ++SignificantB; }
				// More significant digits = larger value; equal counts compare digit by digit.
				if (EndA - SignificantA != EndB - SignificantB)
				{
					return EndA - SignificantA < EndB - SignificantB;
				}
				for (int32 Offset = 0; Offset < EndA - SignificantA; ++Offset)
				{
					if (A[SignificantA + Offset] != B[SignificantB + Offset])
					{
						return A[SignificantA + Offset] < B[SignificantB + Offset];
					}
				}
				// Equal values: fewer leading zeros first.
				if (EndA - IndexA != EndB - IndexB)
				{
					return EndA - IndexA < EndB - IndexB;
				}
				IndexA = EndA;
				IndexB = EndB;
				continue;
			}
			if (A[IndexA] != B[IndexB])
			{
				return A[IndexA] < B[IndexB];
			}
			++IndexA;
			++IndexB;
		}
		return A.Len() - IndexA < B.Len() - IndexB;
	}

	FString NodeSchemaText(const FBlueprintDslNodeInfo& Info)
	{
		auto RenderPins = [](const TArray<FBlueprintDslPinInfo>& Pins)
		{
			TArray<FDslForm> Decls;
			Decls.Reserve(Pins.Num());
			for (const FBlueprintDslPinInfo& Pin : Pins)
			{
				Decls.Add(Schema::MakeDecl(Pin.Name, Pin.TypeId));
			}
			return Decls;
		};
		// Blueprint node schemas are fully described by their live pins.
		return Schema::MakeNodeSchema(Info.TypeId,
			RenderPins(Info.InputPins), RenderPins(Info.OutputPins), {}, {}).SchemaDslText;
	}

	TArray<const FBlueprintDslPinInfo*> DataIns(const FBlueprintDslNodeInfo& Info)
	{
		TArray<const FBlueprintDslPinInfo*> Result;
		for (const FBlueprintDslPinInfo& Pin : Info.InputPins)
		{
			if (!IsExecPin(Pin))
			{
				Result.Add(&Pin);
			}
		}
		return Result;
	}

	TArray<const FBlueprintDslPinInfo*> DataOuts(const FBlueprintDslNodeInfo& Info)
	{
		TArray<const FBlueprintDslPinInfo*> Result;
		for (const FBlueprintDslPinInfo& Pin : Info.OutputPins)
		{
			if (!IsExecPin(Pin) && !Pin.Name.Equals(OutputDelegatePin, ESearchCase::CaseSensitive))
			{
				Result.Add(&Pin);
			}
		}
		return Result;
	}

	bool IsImplicitSelf(const FBlueprintDslPinInfo& Pin)
	{
		return Names::EqualsNoCase(Pin.Name, TEXT("self")) && Pin.ConnectedPins.IsEmpty() && Pin.Value.IsEmpty();
	}

	FString SelectCaseKey(const FString& OptionPinName, int32 OptionIndex, bool bBoolIndex)
	{
		if (bBoolIndex)
		{
			return OptionIndex == 0 ? TEXT("false") : TEXT("true");
		}
		FString Key = OptionPinName;
		Key.RemoveFromStart(TEXT("Option "), ESearchCase::CaseSensitive);
		return Key;
	}

	const FBlueprintDslPinInfo* SplitSelectPins(const TArray<const FBlueprintDslPinInfo*>& Ins, TArray<const FBlueprintDslPinInfo*>& OutValuePins)
	{
		const FBlueprintDslPinInfo* IndexPin = nullptr;
		OutValuePins.Reset();
		for (const FBlueprintDslPinInfo* Pin : Ins)
		{
			if (Pin->Name.Equals(TEXT("Index"), ESearchCase::CaseSensitive))
			{
				IndexPin = Pin;
			}
			else
			{
				OutValuePins.Add(Pin);
			}
		}
		return IndexPin;
	}

	bool IsEntryNode(const FBlueprintDslNodeInfo& Info)
	{
		if (Info.TypeId.Equals(ReturnNodeType, ESearchCase::CaseSensitive))
		{
			return false;
		}
		bool bHasExecOut = false;
		for (const FBlueprintDslPinInfo& Pin : Info.OutputPins)
		{
			bHasExecOut |= IsExecPin(Pin);
		}
		bool bHasExecIn = false;
		for (const FBlueprintDslPinInfo& Pin : Info.InputPins)
		{
			bHasExecIn |= IsExecPin(Pin);
		}
		return bHasExecOut && !bHasExecIn;
	}

	FString SignatureEventTypeId(const FString& Spelling, const FString& Name)
	{
		return FString::Printf(TEXT("%s%s|%s"), SignatureEventPrefix, *Spelling, *Name);
	}

	bool SplitSignatureEventId(const FString& TypeId, FString& OutSpelling, FString& OutName)
	{
		if (!TypeId.StartsWith(SignatureEventPrefix, ESearchCase::CaseSensitive))
		{
			return false;
		}
		const FString Rest = TypeId.Mid(FCString::Strlen(SignatureEventPrefix));
		int32 BarIndex = INDEX_NONE;
		// The borrowed reference holds no '|', so the first one separates it from the name.
		if (!Rest.FindChar(TEXT('|'), BarIndex))
		{
			return false;
		}
		OutSpelling = Rest.Left(BarIndex);
		OutName = Rest.Mid(BarIndex + 1);
		return !OutSpelling.IsEmpty() && !OutName.IsEmpty();
	}

	FString EntryLabelFor(const FString& TypeId)
	{
		FString SignatureSpelling, SignatureName;
		if (SplitSignatureEventId(TypeId, SignatureSpelling, SignatureName))
		{
			// The event's own name is the label; duplicate-label checks key on it.
			return SignatureName;
		}
		if (TypeId.StartsWith(EventPrefix, ESearchCase::CaseSensitive))
		{
			FString Label = TypeId.Mid(FCString::Strlen(EventPrefix));
			if (Label.StartsWith(CustomEventMarker, ESearchCase::CaseSensitive))
			{
				FString Name = Label.Mid(FCString::Strlen(CustomEventMarker));
				if (!NeedsCustomEventMarker(Name))
				{
					return Name;
				}
			}
			return Label;
		}
		int32 BarIndex = INDEX_NONE;
		if (TypeId.FindLastChar(TEXT('|'), BarIndex))
		{
			return TypeId.Mid(BarIndex + 1);
		}
		return TypeId;
	}

	bool NeedsCustomEventMarker(const FString& Name)
	{
		int32 Unused = INDEX_NONE;
		return Name.FindChar(TEXT('.'), Unused) || Name.FindChar(TEXT('|'), Unused)
			|| Name.FindChar(TEXT('/'), Unused)
			// Label matching is case-insensitive, so the touch id reserves every casing.
			|| Name.Equals(TEXT("InputTouch"), ESearchCase::IgnoreCase);
	}

	FString CustomEventFuncNameForLabel(const FString& Label)
	{
		return Label.StartsWith(CustomEventMarker, ESearchCase::CaseSensitive)
			? Label.Mid(FCString::Strlen(CustomEventMarker))
			: Label;
	}

	EBpAnchorKind AnchorKindOfClass(const FString& NodeClass)
	{
		if (NodeClass.Equals(TimelineClassName, ESearchCase::CaseSensitive))
		{
			return EBpAnchorKind::Timeline;
		}
		if (NodeClass.Equals(AddComponentClassName, ESearchCase::CaseSensitive))
		{
			return EBpAnchorKind::AddComponent;
		}
		return EBpAnchorKind::None;
	}

	EBpContainerKind MakeContainerKindOfClass(const FString& NodeClass)
	{
		if (NodeClass.Equals(MakeArrayClassName, ESearchCase::CaseSensitive))
		{
			return EBpContainerKind::Array;
		}
		if (NodeClass.Equals(MakeSetClassName, ESearchCase::CaseSensitive))
		{
			return EBpContainerKind::Set;
		}
		if (NodeClass.Equals(MakeMapClassName, ESearchCase::CaseSensitive))
		{
			return EBpContainerKind::Map;
		}
		return EBpContainerKind::None;
	}

	bool IsMapValuePinName(const FString& PinName)
	{
		return PinName.StartsWith(TEXT("Value "), ESearchCase::CaseSensitive);
	}

	const TCHAR* LiteralTerminalType(EDslFormKind Kind)
	{
		switch (Kind)
		{
		case EDslFormKind::Bool: return TEXT("Boolean");
		case EDslFormKind::Int: return TEXT("Integer");
		case EDslFormKind::Float: return TEXT("Float (double-precision)");
		case EDslFormKind::String: return TEXT("String");
		default: return nullptr;
		}
	}

	bool LiteralSpellsTerminalType(const FString& TypeText)
	{
		for (const EDslFormKind Kind : { EDslFormKind::Bool, EDslFormKind::Int, EDslFormKind::Float, EDslFormKind::String })
		{
			if (TypeText.Equals(LiteralTerminalType(Kind), ESearchCase::CaseSensitive))
			{
				return true;
			}
		}
		return false;
	}

	EBpAnchorKind ParseAnchorHead(const FString& TypeId, FString& OutName)
	{
		if (TypeId.StartsWith(TimelineAnchorPrefix, ESearchCase::CaseSensitive))
		{
			OutName = TypeId.Mid(FCString::Strlen(TimelineAnchorPrefix));
			return EBpAnchorKind::Timeline;
		}
		if (TypeId.StartsWith(AddComponentAnchorPrefix, ESearchCase::CaseSensitive))
		{
			OutName = TypeId.Mid(FCString::Strlen(AddComponentAnchorPrefix));
			return EBpAnchorKind::AddComponent;
		}
		return EBpAnchorKind::None;
	}

	FString AnchorHead(EBpAnchorKind Kind, const FString& Name)
	{
		switch (Kind)
		{
		case EBpAnchorKind::Timeline:
			return TimelineAnchorPrefix + Name;
		case EBpAnchorKind::AddComponent:
			return AddComponentAnchorPrefix + Name;
		default:
			return Name;
		}
	}

	FString AnchorNodeName(EBpAnchorKind Kind, const UEdGraphNode* Node)
	{
		if (!Node)
		{
			return FString();
		}
		if (Kind == EBpAnchorKind::Timeline)
		{
			// Reflection keeps this module independent of BlueprintGraph.
			if (const FNameProperty* Prop = CastField<FNameProperty>(
				Node->GetClass()->FindPropertyByName(TEXT("TimelineName"))))
			{
				const FName Value = Prop->GetPropertyValue_InContainer(Node);
				return Value.IsNone() ? FString() : Value.ToString();
			}
			return FString();
		}
		if (Kind == EBpAnchorKind::AddComponent)
		{
			// The operations interface omits hidden pins.
			for (const UEdGraphPin* Pin : Node->Pins)
			{
				if (Pin && Pin->Direction == EGPD_Input
					&& Pin->PinName.ToString().Equals(TemplateNamePinName, ESearchCase::CaseSensitive))
				{
					return Pin->DefaultValue;
				}
			}
			return FString();
		}
		return FString();
	}

	bool IsMemberReferenceId(const FString& TypeId)
	{
		int32 PipeIndex = INDEX_NONE;
		return !TypeId.FindChar(TEXT('|'), PipeIndex)
			&& TypeId.Contains(TEXT("."), ESearchCase::CaseSensitive)
			&& !TypeId.StartsWith(TEXT("."), ESearchCase::CaseSensitive);
	}

	bool SplitMemberReferenceId(const FString& TypeId, FString& OutOwner, FString& OutMember)
	{
		if (!IsMemberReferenceId(TypeId))
		{
			return false;
		}
		const int32 LastDot = TypeId.Find(TEXT("."), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		OutOwner = TypeId.Left(LastDot);
		OutMember = TypeId.Mid(LastDot + 1);
		return !OutOwner.IsEmpty() && !OutMember.IsEmpty();
	}

	FString MemberOwnerSpelling(const FString& ClassPath)
	{
		FString Package, Object;
		if (!ClassPath.Split(TEXT("."), &Package, &Object))
		{
			return FString();
		}
		if (Package.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive))
		{
			return Object;
		}
		/** An asset path. The class object usually repeats the asset name with a _C suffix, and
		 *  then the package path alone is the spelling; an asset named differently keeps its
		 *  object path (minus the suffix), which resolution recognizes by its inner '.'. */
		FString Asset = Object;
		Asset.RemoveFromEnd(TEXT("_C"), ESearchCase::CaseSensitive);
		int32 SlashIndex = INDEX_NONE;
		const FString ShortName = Package.FindLastChar(TEXT('/'), SlashIndex)
			? Package.Mid(SlashIndex + 1) : Package;
		return Asset == ShortName ? Package : Package + TEXT(".") + Asset;
	}

	namespace
	{
		// The nearest of the three kinds resolution looks a type spelling up under.
		const UClass* TypeSpellingKind(const UObject& Type)
		{
			if (Type.IsA<UClass>())
			{
				return UClass::StaticClass();
			}
			if (Type.IsA<UScriptStruct>())
			{
				return UScriptStruct::StaticClass();
			}
			return Type.IsA<UEnum>() ? UEnum::StaticClass() : nullptr;
		}

		TSet<FString> BuildDuplicatedNativeNames(const UClass& Kind)
		{
			TSet<FString> Seen;
			TSet<FString> Duplicated;
			TArray<UObject*> Objects;
			GetObjectsOfClass(const_cast<UClass*>(&Kind), Objects, /*bIncludeDerivedClasses*/ true);
			for (const UObject* Object : Objects)
			{
				// Same native test the spelling uses: native types live in /Script packages.
				if (!Object->GetOutermost()->GetName().StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive))
				{
					continue;
				}
				bool bAlreadySeen = false;
				Seen.Add(Object->GetName(), &bAlreadySeen);
				if (bAlreadySeen)
				{
					Duplicated.Add(Object->GetName());
				}
			}
			return Duplicated;
		}
	}

	const TSet<FString>& DuplicatedNativeNames(const UClass& Kind)
	{
		static TMap<const UClass*, TSet<FString>> Census;
		// Modules loading later add native types, so the census follows the module set.
		static bool bSubscribed = false;
		if (!bSubscribed)
		{
			bSubscribed = true;
			FModuleManager::Get().OnModulesChanged().AddSPLambda(EngineSubscriptionOwner(),
				[](FName, EModuleChangeReason) { Census.Reset(); });
		}
		if (const TSet<FString>* Built = Census.Find(&Kind))
		{
			return *Built;
		}
		return Census.Add(&Kind, BuildDuplicatedNativeNames(Kind));
	}

	const FEngineSubscriptionOwner* EngineSubscriptionOwner()
	{
		static const TSharedRef<FEngineSubscriptionOwner> Owner = MakeShared<FEngineSubscriptionOwner>();
		return &Owner.Get();
	}

	void RemoveEngineSubscriptions()
	{
		const FEngineSubscriptionOwner* Owner = EngineSubscriptionOwner();
		FModuleManager::Get().OnModulesChanged().RemoveAll(Owner);
		if (FBlueprintActionDatabase* Database = FBlueprintActionDatabase::TryGet())
		{
			Database->OnEntryUpdated().RemoveAll(Owner);
			Database->OnEntryRemoved().RemoveAll(Owner);
		}
	}

	FString TypeSpelling(const UObject& Type)
	{
		const FString Path = Type.GetPathName();
		if (Path.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive))
		{
			if (const UClass* Kind = TypeSpellingKind(Type))
			{
				if (DuplicatedNativeNames(*Kind).Contains(Type.GetName()))
				{
					return Path;
				}
			}
		}
		return MemberOwnerSpelling(Path);
	}

	namespace
	{
		/** One row per verb-spelled node class. Every verb lookup (class->verb, verb->kind,
		 *  kind->verb, class->kind) scans this table, so the AssignDelegate aliasing - it prints
		 *  "add" and lowers back as a plain AddDelegate - is one explicit row. */
		struct FBpVerbRow
		{
			const TCHAR* NodeClass;
			const TCHAR* Verb;
			EBpMemberOpKind Kind;
		};
		static const FBpVerbRow GVerbRows[] = {
			{ AddDelegateClassName, TEXT("add"), EBpMemberOpKind::AddDelegate },
			{ AssignDelegateClassName, TEXT("add"), EBpMemberOpKind::AddDelegate },
			{ RemoveDelegateClassName, TEXT("remove"), EBpMemberOpKind::RemoveDelegate },
			{ ClearDelegateClassName, TEXT("clear"), EBpMemberOpKind::ClearDelegate },
			{ VariableSetClassName, TEXT("set"), EBpMemberOpKind::Set },
			{ MessageClassName, TEXT("message"), EBpMemberOpKind::Message },
			{ MakeStructClassName, TEXT("make"), EBpMemberOpKind::MakeStruct },
			{ BreakStructClassName, TEXT("break"), EBpMemberOpKind::BreakStruct },
			{ SetFieldsInStructClassName, TEXT("setmembers"), EBpMemberOpKind::SetMembersInStruct },
			{ DynamicCastClassName, TEXT("cast"), EBpMemberOpKind::Cast },
			// The byte-to-enum cast shares the cast verb; the head's resolved kind picks the node.
			{ CastByteToEnumClassName, TEXT("cast"), EBpMemberOpKind::Cast },
			{ ClassDynamicCastClassName, TEXT("castclass"), EBpMemberOpKind::ClassCast },
			{ EnumLiteralClassName, TEXT("enumliteral"), EBpMemberOpKind::EnumLiteral },
			{ GetNumEnumEntriesClassName, TEXT("enumcount"), EBpMemberOpKind::EnumCount },
			{ ForEachElementInEnumClassName, TEXT("foreach"), EBpMemberOpKind::EnumForEach },
			{ GetClassDefaultsClassName, TEXT("defaults"), EBpMemberOpKind::ClassDefaults },
			/** The subsystem getters share one verb; the subsystem class's own base picks the
			 *  node class on lower. The player-controller form has an extra input, so it is
			 *  its own verb. */
			{ GetSubsystemClassName, TEXT("subsystem"), EBpMemberOpKind::Subsystem },
			{ GetEngineSubsystemClassName, TEXT("subsystem"), EBpMemberOpKind::Subsystem },
			{ GetEditorSubsystemClassName, TEXT("subsystem"), EBpMemberOpKind::Subsystem },
			{ GetSubsystemFromPCClassName, TEXT("pcsubsystem"), EBpMemberOpKind::SubsystemFromPC },
		};
	}

	const TCHAR* StatementVerbForNodeClass(const FString& NodeClass)
	{
		for (const FBpVerbRow& Row : GVerbRows)
		{
			if (NodeClass.Equals(Row.NodeClass, ESearchCase::CaseSensitive))
			{
				return Row.Verb;
			}
		}
		return nullptr;
	}

	const EBpMemberOpKind* MemberVerbKind(const FString& Head)
	{
		for (const FBpVerbRow& Row : GVerbRows)
		{
			if (Head.Equals(Row.Verb, ESearchCase::CaseSensitive))
			{
				return &Row.Kind;
			}
		}
		return nullptr;
	}

	const TCHAR* MemberOpVerb(EBpMemberOpKind Kind)
	{
		for (const FBpVerbRow& Row : GVerbRows)
		{
			if (Row.Kind == Kind)
			{
				return Row.Verb;
			}
		}
		return nullptr;
	}

	void ForEachMemberFunction(const UClass* Scope, TFunctionRef<void(UFunction&)> Visit)
	{
		for (TFieldIterator<UFunction> It(Scope); It; ++It)
		{
			Visit(**It);
		}
		for (const UClass* Chain = Scope; Chain; Chain = Chain->GetSuperClass())
		{
			for (const FImplementedInterface& Interface : Chain->Interfaces)
			{
				if (!Interface.Class)
				{
					continue;
				}
				for (TFieldIterator<UFunction> It(Interface.Class); It; ++It)
				{
					Visit(**It);
				}
			}
		}
	}

	TArray<int32> CommentBoxParents(TConstArrayView<UEdGraphNode*> Boxes,
		TConstArrayView<TSet<const UEdGraphNode*>> Registered, TConstArrayView<FIntRect> Rects)
	{
		TArray<int32> Parents;
		Parents.Init(INDEX_NONE, Boxes.Num());
		auto Area = [&Rects](int32 Index) { return int64(Rects[Index].Width()) * int64(Rects[Index].Height()); };
		for (int32 I = 0; I < Boxes.Num(); ++I)
		{
			for (int32 J = 0; J < Boxes.Num(); ++J)
			{
				if (J == I)
				{
					continue;
				}
				bool bEncloses;
				bool bCloser;
				if (!Registered[I].IsEmpty())
				{
					/** Identical sets stay siblings: a box wrapping only another box registers the
					 *  same nodes, and nothing says which is outer. */
					const int32 NumJ = Registered[J].Num();
					bEncloses = NumJ > Registered[I].Num() && Registered[I].Difference(Registered[J]).IsEmpty();
					const int32 Best = Parents[I];
					bCloser = Best == INDEX_NONE || NumJ < Registered[Best].Num()
						|| (NumJ == Registered[Best].Num()
							&& Boxes[J]->GetPathName().Compare(Boxes[Best]->GetPathName(), ESearchCase::CaseSensitive) < 0);
				}
				else
				{
					bEncloses = Area(J) > Area(I) && Rects[J].Min.X <= Rects[I].Min.X && Rects[J].Min.Y <= Rects[I].Min.Y
						&& Rects[J].Max.X >= Rects[I].Max.X && Rects[J].Max.Y >= Rects[I].Max.Y;
					bCloser = Parents[I] == INDEX_NONE || Area(J) < Area(Parents[I])
						|| (Area(J) == Area(Parents[I])
							&& Boxes[J]->GetPathName().Compare(Boxes[Parents[I]]->GetPathName(), ESearchCase::CaseSensitive) < 0);
				}
				if (bEncloses && bCloser)
				{
					Parents[I] = J;
				}
			}
		}
		return Parents;
	}

	EBpMemberOpKind MemberOpKindForNodeClass(const FString& NodeClass)
	{
		for (const FBpVerbRow& Row : GVerbRows)
		{
			if (NodeClass.Equals(Row.NodeClass, ESearchCase::CaseSensitive))
			{
				return Row.Kind;
			}
		}
		return EBpMemberOpKind::CallOrGet;
	}

	TSet<const UEdGraphNode*> UndirectedReachableNodes(const UEdGraphNode* Start,
		TFunctionRef<FBlueprintDslNodeInfo(const UEdGraphNode*)> InfoFor)
	{
		// A failed node read has no pins and naturally ends traversal.
		TSet<const UEdGraphNode*> Visited;
		TArray<const UEdGraphNode*> Stack;
		Stack.Add(Start);
		while (!Stack.IsEmpty())
		{
			const UEdGraphNode* Node = Stack.Pop();
			if (Visited.Contains(Node))
			{
				continue;
			}
			Visited.Add(Node);
			const FBlueprintDslNodeInfo Info = InfoFor(Node);
			auto VisitPins = [&Visited, &Stack](const TArray<FBlueprintDslPinInfo>& Pins)
			{
				for (const FBlueprintDslPinInfo& Pin : Pins)
				{
					for (const FBlueprintDslPinRef& Connected : Pin.ConnectedPins)
					{
						if (Connected.Node && !Visited.Contains(Connected.Node))
						{
							Stack.Add(Connected.Node);
						}
					}
				}
			};
			VisitPins(Info.InputPins);
			VisitPins(Info.OutputPins);
		}
		return Visited;
	}

	FString FormatLiteral(const FDslForm& Form)
	{
		FString Text;
		return Forms::TryValueText(Form, Text) ? Text : DescribeForm(Form);
	}

	TOptional<FString> ReferencePinText(const FBpPinFacts& Facts, const FString& Text, FString& OutError)
	{
		if (!IsReferencePin(Facts))
		{
			return {};
		}
		if (Text.Equals(TEXT("null"), ESearchCase::CaseSensitive))
		{
			return FString();
		}
		if (Text.IsEmpty())
		{
			OutError = TEXT("an unset reference is spelled null");
			return {};
		}
		FString Path;
		if (Values::StripRefPrefix(Text, Path))
		{
			return Path;
		}
		return {};
	}

	bool IsReferencePin(const FBpPinFacts& Facts)
	{
		return !Facts.IsContainer()
			&& (Facts.Category == EBpPinCategory::Object || Facts.Category == EBpPinCategory::Class
				|| Facts.Category == EBpPinCategory::SoftObject || Facts.Category == EBpPinCategory::SoftClass
				|| Facts.Category == EBpPinCategory::Interface);
	}

	bool IsPinValueForm(const FDslForm& Form)
	{
		return Values::IsTupleForm(Form) || Values::IsStructForm(Form);
	}

	bool IsStaleForm(const FDslForm& Form)
	{
		return IsListLike(Form) && !Form.Items.IsEmpty() && IsSymbolNamed(Form.Items[0], TEXT("stale"));
	}

	bool PinValueFormText(const FDslForm& Form, const FBpPinFacts& Facts, const FString& TypeId,
		FString& OutText, FString& OutError)
	{
		if (!Facts.Struct || Facts.IsContainer())
		{
			OutError = FString::Printf(TEXT("a value form initializes a struct pin; this pin is %s"), *TypeId);
			return false;
		}
		Props::FStructScratch Scratch(*Facts.Struct);
		if (!Props::WriteStructValue(Facts.Struct, Scratch.Get(), Form, OutError))
		{
			return false;
		}
		OutText = StructToPinText(*Facts.Struct, Scratch.Get());
		return true;
	}

	namespace Meta
	{
		TConstArrayView<FDslMetaKeywordDesc> Keywords()
		{
			static const FDslMetaKeywordDesc Table[] =
			{
				{ TEXT("event"),     EventToken,     EDslMetaValueShape::Name, /*bAdvisory*/ false, /*bServiceOwned*/ false, /*bRefuse*/ false, TEXT("an event name: the custom event a Create Event node binds") },
				{ TEXT("label"),     LabelToken,     EDslMetaValueShape::Name, /*bAdvisory*/ false, /*bServiceOwned*/ false, /*bRefuse*/ false, TEXT("a label name that (goto ...) forms target") },
				{ TEXT("type"),      TypeToken,      EDslMetaValueShape::Name, /*bAdvisory*/ false, /*bServiceOwned*/ false, /*bRefuse*/ false, TEXT("a pin type like \"Actor Object Reference\": the terminal (element) type a wildcard container node resolved to") },
				{ TEXT("valuetype"), ValueTypeToken, EDslMetaValueShape::Name, /*bAdvisory*/ false, /*bServiceOwned*/ false, /*bRefuse*/ false, TEXT("a pin type like \"Actor Object Reference\": the second terminal type of a two-terminal container, such as a map's value type") },
				{ TEXT("signature"), SignatureToken, EDslMetaValueShape::Name, /*bAdvisory*/ false, /*bServiceOwned*/ false, /*bRefuse*/ true,  TEXT("a function reference like `Owner.Member` whose parameters the entry borrows") },
				{ TEXT("via"),       ViaToken,       EDslMetaValueShape::Name, /*bAdvisory*/ false, /*bServiceOwned*/ false, /*bRefuse*/ true,  TEXT("the exec input pin the flow enters, when it is not the node's first one") },
			};
			return Table;
		}

		void AppendVia(TArray<FDslForm>& Items, const FString& PinName)
		{
			Items.Add(FDslForm::MakeSymbol(ViaToken));
			Items.Add(FDslForm::MakeExternalName(PinName));
		}

		void AppendEvent(TArray<FDslForm>& Items, const FString& EventName)
		{
			Items.Add(FDslForm::MakeSymbol(EventToken));
			Items.Add(FDslForm::MakeExternalName(EventName));
		}

		void AppendLabel(TArray<FDslForm>& Items, const FString& Label)
		{
			Items.Add(FDslForm::MakeSymbol(LabelToken));
			Items.Add(Values::LocalName(Label));
		}

		void AppendTerminalType(TArray<FDslForm>& Items, const FString& TypeText)
		{
			Items.Add(FDslForm::MakeSymbol(TypeToken));
			// Pin types are strings because their display names may contain spaces.
			Items.Add(FDslForm::MakeString(TypeText));
		}

		void AppendValueTerminalType(TArray<FDslForm>& Items, const FString& TypeText)
		{
			Items.Add(FDslForm::MakeSymbol(ValueTypeToken));
			Items.Add(FDslForm::MakeString(TypeText));
		}

		void AppendSignature(TArray<FDslForm>& Items, const FString& Spelling)
		{
			Items.Add(FDslForm::MakeSymbol(SignatureToken));
			Items.Add(FDslForm::MakeExternalName(Spelling));
		}
	}

	const TArray<FString>& SupportedMetaKeywords()
	{
		/** CreateCallNode consumes :!type and :!valuetype before the rest is applied. "signature"
		 *  is deliberately absent: this list doubles as the call-position capability list in
		 *  ApplyMetaArgs, and the key belongs to entry heads only (EntryMetaKeywords). */
		static const TArray<FString> Keywords = { TEXT("pos"), TEXT("pinned"), TEXT("event"),
			TEXT("label"), TEXT("via"), TEXT("type"), TEXT("valuetype") };
		return Keywords;
	}

	const TArray<FString>& EntryMetaKeywords()
	{
		static const TArray<FString> Keywords = { TEXT("signature") };
		return Keywords;
	}

	int32 FirstExecInputIndex(const FBlueprintDslNodeInfo& Info)
	{
		for (int32 Index = 0; Index < Info.InputPins.Num(); ++Index)
		{
			if (IsExecPin(Info.InputPins[Index]))
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	const TArray<FString>& CallMetaKeywords()
	{
		// Real node calls without the create-delegate op accept everything but :!event.
		static const TArray<FString> Keywords = { TEXT("pos"), TEXT("pinned"), TEXT("label"),
			TEXT("via"), TEXT("type"), TEXT("valuetype") };
		return Keywords;
	}

	const TArray<FString>& SugarMetaKeywords()
	{
		// Expression shorthand accepts only advisory metadata (:!pos, :!pinned).
		static const TArray<FString> Keywords = { TEXT("pos"), TEXT("pinned") };
		return Keywords;
	}
	TArray<UEdGraphNode*> NodesInBoxRect(const UEdGraphNode* Box, TArrayView<UEdGraphNode* const> Nodes,
		TFunctionRef<bool(const UEdGraphNode*)> IsCommentBox)
	{
		const int32 Left = Box->NodePosX;
		const int32 Top = Box->NodePosY;
		const int32 Right = Left + Box->NodeWidth;
		const int32 Bottom = Top + Box->NodeHeight;
		TArray<UEdGraphNode*> Members;
		for (UEdGraphNode* Node : Nodes)
		{
			if (IsCommentBox(Node))
			{
				continue;
			}
			if (Left <= Node->NodePosX && Node->NodePosX <= Right
				&& Top <= Node->NodePosY && Node->NodePosY <= Bottom)
			{
				Members.Add(Node);
			}
		}
		return Members;
	}

}
