// Copyright Epic Games, Inc. All Rights Reserved.

#include "GraphDsl/GraphDslPropertyCodec.h"

#include "GraphDsl/DslAtomClassify.h"
#include "GraphDsl/DslForm.h"
#include "GraphDsl/DslFormArgs.h"
#include "GraphDsl/DslNumberText.h"
#include "GraphDsl/DslValueForms.h"

#include "Misc/StringOutputDevice.h"
#include "Templates/Function.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/Field.h"
#include "UObject/Package.h"
#include "UObject/StrProperty.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"

namespace UE::GraphDsl::Props
{
	using UE::GraphDsl::FDslForm;
	using UE::GraphDsl::EDslFormKind;

	namespace
	{
		// Vector-family structs have canonical tuple order; Rotator and Transform do not.
		bool GetVectorComponents(const UScriptStruct* Struct, TArray<FName>& OutComponents)
		{
			if (!Struct)
			{
				return false;
			}
			if (Struct == TBaseStructure<FVector>::Get())
			{
				OutComponents = {TEXT("X"), TEXT("Y"), TEXT("Z")};
				return true;
			}
			if (Struct == TBaseStructure<FVector2D>::Get())
			{
				OutComponents = {TEXT("X"), TEXT("Y")};
				return true;
			}
			if (Struct == TBaseStructure<FVector4>::Get())
			{
				OutComponents = {TEXT("X"), TEXT("Y"), TEXT("Z"), TEXT("W")};
				return true;
			}
			if (Struct == TBaseStructure<FQuat>::Get())
			{
				OutComponents = {TEXT("X"), TEXT("Y"), TEXT("Z"), TEXT("W")};
				return true;
			}
			return false;
		}

		bool WriteNumeric(const FNumericProperty* Numeric, void* ValuePtr, const FDslForm& Value, FString& OutError)
		{
			if (Numeric->IsFloatingPoint())
			{
				double D = 0.0;
				if (Value.Kind == EDslFormKind::Float) { D = Value.FloatValue; }
				else if (Value.Kind == EDslFormKind::Int) { D = static_cast<double>(Value.IntValue); }
				else { OutError = TEXT("expected a number"); return false; }
				Numeric->SetFloatingPointPropertyValue(ValuePtr, D);
				return true;
			}
			int64 I = 0;
			if (Value.Kind == EDslFormKind::Int) { I = Value.IntValue; }
			else if (Value.Kind == EDslFormKind::Float) { I = static_cast<int64>(Value.FloatValue); }
			else if (Value.Kind == EDslFormKind::Bool) { I = Value.bBoolValue ? 1 : 0; }
			else { OutError = TEXT("expected an integer"); return false; }
			// Range-check scratch storage because SetIntPropertyValue silently narrows out-of-range values.
			{
				void* Scratch = FMemory::Malloc(Numeric->GetSize(), Numeric->GetMinAlignment());
				Numeric->InitializeValue(Scratch);
				Numeric->SetIntPropertyValue(Scratch, I);
				const FString ReadBack = Numeric->GetNumericPropertyValueToString(Scratch);
				Numeric->DestroyValue(Scratch);
				FMemory::Free(Scratch);
				if (ReadBack != LexToString(I))
				{
					OutError = FString::Printf(TEXT("%lld is out of range for %s"), I, *Numeric->GetCPPType());
					return false;
				}
			}
			Numeric->SetIntPropertyValue(ValuePtr, I);
			return true;
		}

		FDslForm ReadNumeric(const FNumericProperty* Numeric, const void* ValuePtr)
		{
			if (CastField<FFloatProperty>(Numeric))
			{
				// Preserve the stored float32 value without exposing noise from promotion to double.
				return FDslForm::MakeFloat(CanonicalFloat(static_cast<float>(Numeric->GetFloatingPointPropertyValue(ValuePtr))));
			}
			if (Numeric->IsFloatingPoint())
			{
				return FDslForm::MakeFloat(Numeric->GetFloatingPointPropertyValue(ValuePtr));
			}
			return FDslForm::MakeInt(Numeric->GetSignedIntPropertyValue(ValuePtr));
		}

		// Accept short, qualified, and unnamed numeric enum values.
		bool ResolveEnumValue(const UEnum* Enum, const FDslForm& Value, int64& OutValue, FString& OutError)
		{
			// Numeric forms preserve unnamed underlying enum values.
			if (Value.Kind == EDslFormKind::Int)
			{
				OutValue = Value.IntValue;
				return true;
			}
			FString Text;
			if (!Forms::TryValueText(Value, Text))
			{
				OutError = TEXT("expected an enum entry name");
				return false;
			}
			if (Value.Kind == EDslFormKind::Symbol && Text.IsNumeric())
			{
				OutValue = FCString::Atoi64(*Text);
				return true;
			}
			int64 Found = Enum->GetValueByNameString(Text);
			if (Found == INDEX_NONE && !Text.Contains(TEXT("::")))
			{
				Found = Enum->GetValueByNameString(Enum->GenerateFullEnumName(*Text));
			}
			if (Found == INDEX_NONE)
			{
				OutError = FString::Printf(TEXT("'%s' is not a value of enum %s"), *Text, *Enum->GetName());
				return false;
			}
			OutValue = Found;
			return true;
		}

		FDslForm ReadEnumName(const UEnum* Enum, int64 EnumValue)
		{
			const int32 Index = Enum->GetIndexByValue(EnumValue);
			if (Index == INDEX_NONE)
			{
				// A value outside the enum has no entry name and carries its number instead.
				return FDslForm::MakeInt(EnumValue);
			}
			const FString Name = Enum->GetNameStringByIndex(Index);
			// Use a string literal when the enum name cannot be represented as a bare atom.
			return Atoms::IsSafeBareAtom(Name) ? FDslForm::MakeSymbol(Name) : FDslForm::MakeString(Name);
		}

		bool WriteObjectRef(const FObjectPropertyBase* ObjProp, void* ValuePtr, const FDslForm& Value, FString& OutError)
		{
			FString Text;
			if (!Forms::TryValueText(Value, Text))
			{
				OutError = TEXT("expected an object reference");
				return false;
			}
			FString Path;
			if (!Values::StripRefPrefix(Text, Path))
			{
				Path = Text; // a bare quoted path is accepted (the target type disambiguates)
			}
			if (Path.IsEmpty() || Path == TEXT("null") || Path == TEXT("None"))
			{
				ObjProp->SetObjectPropertyValue(ValuePtr, nullptr);
				return true;
			}

			if (const FClassProperty* ClassProp = CastField<FClassProperty>(ObjProp))
			{
				UClass* Resolved = FSoftClassPath(Path).ResolveClass();
				if (!Resolved) { Resolved = LoadClass<UObject>(nullptr, *Path); }
				if (!Resolved)
				{
					OutError = FString::Printf(TEXT("could not resolve class '%s'"), *Path);
					return false;
				}
				ClassProp->SetObjectPropertyValue(ValuePtr, Resolved);
				return true;
			}
			if (const FSoftClassProperty* SoftClassProp = CastField<FSoftClassProperty>(ObjProp))
			{
				SoftClassProp->SetPropertyValue(ValuePtr, FSoftObjectPtr(FSoftObjectPath(Path)));
				return true;
			}
			if (const FSoftObjectProperty* SoftObjProp = CastField<FSoftObjectProperty>(ObjProp))
			{
				SoftObjProp->SetPropertyValue(ValuePtr, FSoftObjectPtr(FSoftObjectPath(Path)));
				return true;
			}

			UObject* Resolved = StaticLoadObject(ObjProp->PropertyClass, nullptr, *Path);
			if (!Resolved)
			{
				OutError = FString::Printf(TEXT("could not load object '%s'"), *Path);
				return false;
			}
			ObjProp->SetObjectPropertyValue(ValuePtr, Resolved);
			return true;
		}

		FDslForm ReadObjectRef(const FObjectPropertyBase* ObjProp, const void* ValuePtr)
		{
			// Property type disambiguates bare paths; prefixed paths remain accepted on write.
			FString Path;
			if (const FSoftObjectProperty* SoftObjProp = CastField<FSoftObjectProperty>(ObjProp))
			{
				Path = SoftObjProp->GetPropertyValue(ValuePtr).ToSoftObjectPath().ToString();
			}
			else if (const FSoftClassProperty* SoftClassProp = CastField<FSoftClassProperty>(ObjProp))
			{
				Path = SoftClassProp->GetPropertyValue(ValuePtr).ToSoftObjectPath().ToString();
			}
			else if (const UObject* Referenced = ObjProp->GetObjectPropertyValue(ValuePtr))
			{
				Path = Referenced->GetPathName();
			}
			if (Path.IsEmpty())
			{
				return FDslForm::MakeSymbol(TEXT("null"));
			}
			// Use a string literal when the path cannot be represented as a bare atom.
			return Atoms::IsSafeBareAtom(Path) ? FDslForm::MakeSymbol(Path) : FDslForm::MakeString(Path);
		}

		// Instanced subobjects need an owner for their outer and matching class selector.
		bool WriteValueIntoProperty(UObject* Owner, FProperty* Property, void* ValuePtr, const FDslForm& Value, FString& OutError, const FDslPropertyCodecHooks* Hooks);
		EReadResult ReadValueFromProperty(const FProperty* Property, const void* ValuePtr, const void* DefaultValuePtr, FDslForm& OutForm, FString& OutError, const FDslPropertyCodecHooks* Hooks);

		bool WriteVectorTuple(const UScriptStruct* Struct, void* StructPtr, const TArray<FName>& Components, const FDslForm& Value, FString& OutError)
		{
			if (Value.Kind != EDslFormKind::List || Value.Items.Num() != Components.Num())
			{
				OutError = FString::Printf(TEXT("expected a %d-component tuple for %s"), Components.Num(), *Struct->GetName());
				return false;
			}
			for (int32 i = 0; i < Components.Num(); ++i)
			{
				FProperty* Comp = Struct->FindPropertyByName(Components[i]);
				const FNumericProperty* Numeric = CastField<FNumericProperty>(Comp);
				if (!Numeric)
				{
					OutError = FString::Printf(TEXT("%s has no numeric component %s"), *Struct->GetName(), *Components[i].ToString());
					return false;
				}
				if (!WriteNumeric(Numeric, Numeric->ContainerPtrToValuePtr<void>(StructPtr), Value.Items[i], OutError))
				{
					return false;
				}
			}
			return true;
		}

		/** Resolves a field by the authored name emitted to DSL. Native fields usually use their
		 * internal name, while user-defined and Verse types may expose a friendlier authored name. */
		FProperty* FindFieldByReadName(const UStruct* Struct, const FString& Name)
		{
			if (FProperty* ByName = Struct->FindPropertyByName(FName(*Name)))
			{
				return ByName;
			}
			for (TFieldIterator<FProperty> It(Struct); It; ++It)
			{
				if (It->GetAuthoredName() == Name)
				{
					return *It;
				}
			}
			return nullptr;
		}

		bool WriteGenericStruct(UObject* Owner, const UScriptStruct* Struct, void* StructPtr, const FDslForm& Value, FString& OutError, const FDslPropertyCodecHooks* Hooks)
		{
			if (Value.Kind != EDslFormKind::List)
			{
				return false;
			}
			// The caller commits this temporary value only after every field succeeds.
			TArray<TPair<FString, const FDslForm*>> Pairs;
			if (!Values::ParseStructPairs(Value, Pairs))
			{
				OutError = FString::Printf(TEXT("malformed (struct ...) for %s"), *Struct->GetName());
				return false;
			}
			// ClearScriptStruct restores constructor defaults such as identity Transform.
			Struct->ClearScriptStruct(StructPtr);
			for (const TPair<FString, const FDslForm*>& Pair : Pairs)
			{
				FProperty* Field = FindFieldByReadName(Struct, Pair.Key);
				if (!Field)
				{
					OutError = FString::Printf(TEXT("%s has no field '%s'"), *Struct->GetName(), *Pair.Key);
					return false;
				}
				if (!WriteValueIntoProperty(Owner, Field, Field->ContainerPtrToValuePtr<void>(StructPtr), *Pair.Value, OutError, Hooks))
				{
					return false;
				}
			}
			return true;
		}

		FDslForm ReadVectorTuple(const UScriptStruct* Struct, const void* StructPtr, const TArray<FName>& Components)
		{
			TArray<FDslForm> Items;
			for (const FName& Comp : Components)
			{
				const FNumericProperty* Numeric = CastField<FNumericProperty>(Struct->FindPropertyByName(Comp));
				Items.Add(Numeric ? ReadNumeric(Numeric, Numeric->ContainerPtrToValuePtr<void>(StructPtr)) : FDslForm::MakeInt(0));
			}
			return FDslForm::MakeList(MoveTemp(Items));
		}

		// Reject the whole struct when any field is unrepresentable.
		EReadResult ReadGenericStruct(const UScriptStruct* Struct, const void* StructPtr, FDslForm& OutForm, const FDslPropertyCodecHooks* Hooks)
		{
			// Compare fields against constructor defaults, not zeroed memory.
			FStructScratch DefaultStorage(*Struct);

			TArray<FDslForm> Items;
			Items.Add(FDslForm::MakeSymbol(TEXT("struct")));
			bool bUnsupported = false;
			for (TFieldIterator<FProperty> It(Struct); It; ++It)
			{
				FProperty* Field = *It;
				if (Field->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated))
				{
					// Skip transient display state that would churn the text.
					continue;
				}
				const void* FieldPtr = Field->ContainerPtrToValuePtr<void>(StructPtr);
				const void* DefaultFieldPtr = Field->ContainerPtrToValuePtr<void>(DefaultStorage.Get());
				FString Ignored;
				FDslForm FieldForm;
				const EReadResult Result = ReadValueFromProperty(Field, FieldPtr, DefaultFieldPtr, FieldForm, Ignored, Hooks);
				if (Result == EReadResult::AtDefault)
				{
					continue; // Omit fields that match their constructed defaults.
				}
				if (Result == EReadResult::Unsupported)
				{
					bUnsupported = true; // Reject the containing struct as well.
					break;
				}
				// Field names are external names and retain backtick delimiters.
				Items.Add(FDslForm::MakeExternalName(FString(TEXT(":")) + Field->GetAuthoredName()));
				Items.Add(MoveTemp(FieldForm));
			}
			if (bUnsupported)
			{
				return EReadResult::Unsupported;
			}
			OutForm = FDslForm::MakeList(MoveTemp(Items));
			return EReadResult::Value;
		}

		bool WriteStruct(UObject* Owner, const FStructProperty* StructProp, void* StructPtr, const FDslForm& Value, FString& OutError, const FDslPropertyCodecHooks* Hooks)
		{
			UScriptStruct* Struct = StructProp->Struct;

			// Try form-dependent representations before the standard struct mapping.
			if (Hooks && Hooks->TryWriteStruct)
			{
				const EDslHookVerdict Verdict = Hooks->TryWriteStruct(Struct, StructProp, StructPtr, Value, OutError);
				if (Verdict != EDslHookVerdict::NotHandled)
				{
					return Verdict == EDslHookVerdict::Handled;
				}
			}

			// A domain hook completely owns the form syntax of each struct type it claims.
			if (Hooks && Hooks->IsCustomStruct && Hooks->IsCustomStruct(Struct))
			{
				return Hooks->WriteCustomStruct(Struct, StructPtr, Value, OutError);
			}

			// Build in scratch so a failing field never leaves the live struct half-written.
			FScratchValue Scratch(StructProp);
			// Text import may set only the fields it mentions, so start from the live value.
			Scratch.CopyFrom(StructPtr);

			bool bWritten = false;
			// Explicit struct forms override positional vector syntax.
			if (Values::IsStructForm(Value))
			{
				bWritten = WriteGenericStruct(Owner, Struct, Scratch.Get(), Value, OutError, Hooks);
			}
			else
			{
				TArray<FName> Components;
				if (GetVectorComponents(Struct, Components) && Value.Kind == EDslFormKind::List)
				{
					bWritten = WriteVectorTuple(Struct, Scratch.Get(), Components, Value, OutError);
				}
				else
				{
					FString Text;
					if (Forms::TryValueText(Value, Text))
					{
						FStringOutputDevice Errors;
						bWritten = StructProp->ImportText_Direct(*Text, Scratch.Get(), nullptr, PPF_None, &Errors) != nullptr;
					}
					if (!bWritten)
					{
						OutError = FString::Printf(TEXT("cannot write value into struct %s"), *Struct->GetName());
					}
				}
			}
			if (bWritten)
			{
				Scratch.CommitTo(StructPtr);
			}
			return bWritten;
		}

		EReadResult ReadStruct(const FStructProperty* StructProp, const void* StructPtr, FDslForm& OutForm, const FDslPropertyCodecHooks* Hooks)
		{
			UScriptStruct* Struct = StructProp->Struct;
			// Try state-dependent representations before the standard struct mapping.
			if (Hooks && Hooks->TryReadStruct)
			{
				const EDslHookVerdict Verdict = Hooks->TryReadStruct(Struct, StructProp, StructPtr, OutForm);
				if (Verdict != EDslHookVerdict::NotHandled)
				{
					return Verdict == EDslHookVerdict::Handled ? EReadResult::Value : EReadResult::Unsupported;
				}
			}
			if (Hooks && Hooks->IsCustomStruct && Hooks->IsCustomStruct(Struct))
			{
				return Hooks->ReadCustomStruct(Struct, StructPtr, OutForm);
			}
			TArray<FName> Components;
			if (GetVectorComponents(Struct, Components))
			{
				OutForm = ReadVectorTuple(Struct, StructPtr, Components);
				return EReadResult::Value;
			}
			return ReadGenericStruct(Struct, StructPtr, OutForm, Hooks);
		}

		bool WriteArrayLike(UObject* Owner, FProperty* Property, void* ValuePtr, const FDslForm& Value, FString& OutError, const FDslPropertyCodecHooks* Hooks)
		{
			if (Value.Kind != EDslFormKind::Array)
			{
				OutError = TEXT("expected an [array] literal");
				return false;
			}
			if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Property))
			{
				// Build in scratch so a failing element leaves the live array untouched.
				FScratchValue Scratch(Property);
				FScriptArrayHelper Helper(ArrayProp, Scratch.Get());
				Helper.AddValues(Value.Items.Num());
				for (int32 i = 0; i < Value.Items.Num(); ++i)
				{
					if (!WriteValueIntoProperty(Owner, ArrayProp->Inner, Helper.GetElementPtr(i), Value.Items[i], OutError, Hooks))
					{
						return false;
					}
				}
				Scratch.CommitTo(ValuePtr);
				return true;
			}
			if (const FSetProperty* SetProp = CastField<FSetProperty>(Property))
			{
				// Scratch also discards the not-yet-rehashed state a failing element leaves behind.
				FScratchValue Scratch(Property);
				FScriptSetHelper Helper(SetProp, Scratch.Get());
				for (const FDslForm& Item : Value.Items)
				{
					const int32 Index = Helper.AddDefaultValue_Invalid_NeedsRehash();
					if (!WriteValueIntoProperty(Owner, SetProp->ElementProp, Helper.GetElementPtr(Index), Item, OutError, Hooks))
					{
						return false;
					}
					/** Rehash() rebuilds buckets but does not remove duplicate values. Reject duplicates
					 * before commit so later serialization cannot silently change the recorded value. */
					const void* NewElementPtr = Helper.GetElementPtr(Index);
					for (FScriptSetHelper::FIterator It = Helper.CreateIterator(); It; ++It)
					{
						const void* ElementPtr = Helper.GetElementPtr(It);
						if (ElementPtr != NewElementPtr && SetProp->ElementProp->Identical(ElementPtr, NewElementPtr, PPF_None))
						{
							OutError = FString::Printf(TEXT("[array] has a duplicate set element: %s"), *DescribeForm(Item));
							return false;
						}
					}
				}
				Helper.Rehash();
				Scratch.CommitTo(ValuePtr);
				return true;
			}
			OutError = TEXT("not a container property");
			return false;
		}

		// Any unrepresentable element rejects the whole container.
		EReadResult ReadArrayLike(const FProperty* Property, const void* ValuePtr, FDslForm& OutForm, const FDslPropertyCodecHooks* Hooks)
		{
			TArray<FDslForm> Items;
			if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Property))
			{
				FScriptArrayHelper Helper(ArrayProp, ValuePtr);
				for (int32 i = 0; i < Helper.Num(); ++i)
				{
					FString Ignored;
					FDslForm ElementForm;
					if (ReadValueFromProperty(ArrayProp->Inner, Helper.GetElementPtr(i), nullptr, ElementForm, Ignored, Hooks) == EReadResult::Unsupported)
					{
						return EReadResult::Unsupported;
					}
					Items.Add(MoveTemp(ElementForm));
				}
			}
			else if (const FSetProperty* SetProp = CastField<FSetProperty>(Property))
			{
				FScriptSetHelper Helper(SetProp, ValuePtr);
				for (FScriptSetHelper::FIterator It = Helper.CreateIterator(); It; ++It)
				{
					FString Ignored;
					FDslForm ElementForm;
					if (ReadValueFromProperty(SetProp->ElementProp, Helper.GetElementPtr(It), nullptr, ElementForm, Ignored, Hooks) == EReadResult::Unsupported)
					{
						return EReadResult::Unsupported;
					}
					Items.Add(MoveTemp(ElementForm));
				}
			}
			OutForm = FDslForm::MakeArray(MoveTemp(Items));
			return EReadResult::Value;
		}

		// Preserve map text order, reject duplicate keys, and leave the live map untouched on failure.
		bool WriteMap(UObject* Owner, const FMapProperty* MapProp, void* ValuePtr, const FDslForm& Value, FString& OutError, const FDslPropertyCodecHooks* Hooks)
		{
			const bool bMapForm = Value.Kind == EDslFormKind::List && Value.Items.Num() > 0
				&& Value.Items[0].Kind == EDslFormKind::Symbol
				// Value-form heads are case-sensitive.
				&& Value.Items[0].StringValue.Equals(TEXT("map"), ESearchCase::CaseSensitive);
			if (!bMapForm)
			{
				OutError = TEXT("expected a (map (Key Value) ...) form");
				return false;
			}
			// Build in scratch so any failing pair leaves the live map untouched.
			FScratchValue Scratch(MapProp);
			FScriptMapHelper Helper(MapProp, Scratch.Get());
			for (int32 i = 1; i < Value.Items.Num(); ++i)
			{
				const FDslForm& Pair = Value.Items[i];
				if (Pair.Kind != EDslFormKind::List || Pair.Items.Num() != 2)
				{
					OutError = FString::Printf(TEXT("(map ...) entries are (Key Value) pairs, got: %s"), *DescribeForm(Pair));
					return false;
				}
				const int32 Index = Helper.AddDefaultValue_Invalid_NeedsRehash();
				if (!WriteValueIntoProperty(Owner, MapProp->KeyProp, Helper.GetKeyPtr(Index), Pair.Items[0], OutError, Hooks)
					|| !WriteValueIntoProperty(Owner, MapProp->ValueProp, Helper.GetValuePtr(Index), Pair.Items[1], OutError, Hooks))
				{
					return false;
				}
				const void* NewKeyPtr = Helper.GetKeyPtr(Index);
				for (FScriptMapHelper::FIterator It = Helper.CreateIterator(); It; ++It)
				{
					const void* KeyPtr = Helper.GetKeyPtr(It);
					if (KeyPtr != NewKeyPtr && MapProp->KeyProp->Identical(KeyPtr, NewKeyPtr, PPF_None))
					{
						OutError = FString::Printf(TEXT("(map ...) has a duplicate key: %s"), *DescribeForm(Pair.Items[0]));
						return false;
					}
				}
			}
			Helper.Rehash();
			Scratch.CommitTo(ValuePtr);
			return true;
		}

		// Preserve iteration order and reject maps with any unrepresentable entry.
		EReadResult ReadMap(const FMapProperty* MapProp, const void* ValuePtr, FDslForm& OutForm, const FDslPropertyCodecHooks* Hooks)
		{
			FScriptMapHelper Helper(MapProp, const_cast<void*>(ValuePtr));
			TArray<FDslForm> Items;
			Items.Add(FDslForm::MakeSymbol(TEXT("map")));
			for (FScriptMapHelper::FIterator It = Helper.CreateIterator(); It; ++It)
			{
				FString Ignored;
				FDslForm KeyForm;
				FDslForm ValueForm;
				if (ReadValueFromProperty(MapProp->KeyProp, Helper.GetKeyPtr(It), nullptr, KeyForm, Ignored, Hooks) == EReadResult::Unsupported
					|| ReadValueFromProperty(MapProp->ValueProp, Helper.GetValuePtr(It), nullptr, ValueForm, Ignored, Hooks) == EReadResult::Unsupported)
				{
					return EReadResult::Unsupported;
				}
				Items.Add(FDslForm::MakeList({ MoveTemp(KeyForm), MoveTemp(ValueForm) }));
			}
			OutForm = FDslForm::MakeList(MoveTemp(Items));
			return EReadResult::Value;
		}

		bool IsInstancedSubobjectProperty(const FProperty* Property)
		{
			const FObjectProperty* ObjProp = CastField<FObjectProperty>(Property);
			return ObjProp && ObjProp->HasAnyPropertyFlags(CPF_PersistentInstance);
		}

		// Serialize only editable authored state, excluding advanced, read-only, and transient fields.
		TArray<FProperty*> EditableSubobjectProperties(const UClass* Class)
		{
			TArray<FProperty*> Properties;
			for (TFieldIterator<FProperty> It(Class, EFieldIteratorFlags::IncludeSuper, EFieldIteratorFlags::ExcludeDeprecated); It; ++It)
			{
				FProperty* Property = *It;
				if (Property && Property->HasAnyPropertyFlags(CPF_Edit)
					&& !Property->HasAnyPropertyFlags(CPF_AdvancedDisplay | CPF_EditConst | CPF_Transient))
				{
					Properties.Add(Property);
				}
			}
			return Properties;
		}

		// A class selector is paired by matching its MetaClass to an instanced property's class.
		bool PairsAnInstancedProperty(const UClass* OwnerClass, const FClassProperty* ClassProp)
		{
			for (TFieldIterator<FObjectProperty> It(OwnerClass); It; ++It)
			{
				if (It->HasAnyPropertyFlags(CPF_PersistentInstance) && It->PropertyClass == ClassProp->MetaClass)
				{
					return true;
				}
			}
			return false;
		}

		// Compare editable content because recreated instances can have different object names.
		bool InstancedSubobjectsIdentical(const FObjectProperty* ObjProp, const void* A, const void* B)
		{
			const UObject* ObjectA = ObjProp->GetObjectPropertyValue(A);
			const UObject* ObjectB = ObjProp->GetObjectPropertyValue(B);
			if (ObjectA == ObjectB)
			{
				return true;
			}
			if (!ObjectA || !ObjectB || ObjectA->GetClass() != ObjectB->GetClass())
			{
				return false;
			}
			for (const FProperty* Field : EditableSubobjectProperties(ObjectA->GetClass()))
			{
				// Apply the same name-independent comparison to nested instances.
				if (IsInstancedSubobjectProperty(Field))
				{
					if (!InstancedSubobjectsIdentical(CastField<FObjectProperty>(Field),
						Field->ContainerPtrToValuePtr<void>(ObjectA), Field->ContainerPtrToValuePtr<void>(ObjectB)))
					{
						return false;
					}
				}
				else if (!Field->Identical_InContainer(ObjectA, ObjectB, 0, PPF_DeepCompareInstances))
				{
					return false;
				}
			}
			return true;
		}

		// Omit default fields, but reject the whole subobject if any authored field is unrepresentable.
		EReadResult ReadInstancedSubobject(const FObjectProperty* ObjProp, const void* ValuePtr, FDslForm& OutForm, FString& OutError, const FDslPropertyCodecHooks* Hooks)
		{
			const UObject* Instance = ObjProp->GetObjectPropertyValue(ValuePtr);
			if (!Instance)
			{
				OutForm = FDslForm::MakeSymbol(TEXT("null"));
				return EReadResult::Value;
			}
			const UClass* InstanceClass = Instance->GetClass();
			const UObject* ClassDefault = InstanceClass->GetDefaultObject();

			TArray<TPair<FString, FDslForm>> Values;
			for (const FProperty* Field : EditableSubobjectProperties(InstanceClass))
			{
				FDslForm FieldForm;
				FString FieldError;
				const void* FieldPtr = Field->ContainerPtrToValuePtr<void>(Instance);
				const void* FieldDefaultPtr = Field->ContainerPtrToValuePtr<void>(ClassDefault);
				const EReadResult Result = ReadValueFromProperty(Field, FieldPtr, FieldDefaultPtr, FieldForm, FieldError, Hooks);
				if (Result == EReadResult::AtDefault)
				{
					continue;
				}
				if (Result == EReadResult::Unsupported)
				{
					OutError = FString::Printf(TEXT("%s.%s: %s"), *InstanceClass->GetName(), *Field->GetAuthoredName(),
						FieldError.IsEmpty() ? TEXT("unsupported property kind") : *FieldError);
					return EReadResult::Unsupported;
				}
				Values.Add(TPair<FString, FDslForm>(Field->GetAuthoredName(), MoveTemp(FieldForm)));
			}
			Values.Sort([](const TPair<FString, FDslForm>& A, const TPair<FString, FDslForm>& B)
			{
				return A.Key < B.Key;
			});

			TArray<FDslForm> Items;
			Items.Add(FDslForm::MakeSymbol(FString::Printf(TEXT("%s%s"), UE::GraphDsl::Values::ClassPrefix, *InstanceClass->GetPathName())));
			for (TPair<FString, FDslForm>& Value : Values)
			{
				// Field names are external names and retain backtick delimiters.
				Items.Add(FDslForm::MakeExternalName(FString::Printf(TEXT(":%s"), *Value.Key)));
				Items.Add(MoveTemp(Value.Value));
			}
			OutForm = FDslForm::MakeList(MoveTemp(Items));
			return EReadResult::Value;
		}

		// Populate a detached instance and install it only on success; failure leaves the live one.
		bool WriteDetachedInstance(UObject* Owner, const FObjectProperty* ObjProp, void* ValuePtr, UClass* NewClass,
			TFunctionRef<bool(UObject*)> PopulateFields, TFunctionRef<void(UObject*)> DiscardInstance)
		{
			UObject* Fresh = NewObject<UObject>(Owner, NewClass, NAME_None, Owner->GetMaskedFlags(RF_PropagateToSubObjects));
			Fresh->Modify();
			if (!PopulateFields(Fresh))
			{
				DiscardInstance(Fresh);
				return false;
			}
			if (UObject* Old = ObjProp->GetObjectPropertyValue(ValuePtr))
			{
				DiscardInstance(Old);
			}
			ObjProp->SetObjectPropertyValue(ValuePtr, Fresh);
			return true;
		}

		/**
		 * A paired class selector may recreate the instance in its change callback. Class changes use
		 * that instance when available; otherwise a detached instance is installed only after success.
		 * Same-class writes skip the callback and start from class defaults so omitted fields remain at
		 * the defaults used by the reader.
		 */
		bool WriteInstancedSubobject(UObject* Owner, const FObjectProperty* ObjProp, void* ValuePtr, const FDslForm& Value, FString& OutError, const FDslPropertyCodecHooks* Hooks)
		{
			if (!Owner)
			{
				OutError = FString::Printf(TEXT("instanced subobject '%s' cannot be written without an owning object"), *ObjProp->GetName());
				return false;
			}

			// Nested instanced subobjects do not use their outer owner's class-selector pairing.
			FClassProperty* TypeProp = nullptr;
			const UClass* PropertyOwnerClass = ObjProp->GetOwner<UClass>();
			if (PropertyOwnerClass && Owner->GetClass()->IsChildOf(PropertyOwnerClass))
			{
				for (TFieldIterator<FClassProperty> It(Owner->GetClass()); It; ++It)
				{
					if (It->MetaClass == ObjProp->PropertyClass)
					{
						TypeProp = *It;
						break;
					}
				}
			}

			/**
			 * Clearing also clears the matching selector. A CPF_NoClear selector must remain populated
			 * because its editor customization dereferences the selected class.
			 */
			FString NullText;
			if (Forms::TryValueText(Value, NullText) && (NullText == TEXT("null") || NullText == TEXT("None")))
			{
				if (TypeProp && TypeProp->HasAnyPropertyFlags(CPF_NoClear))
				{
					OutError = FString::Printf(TEXT("'%s' cannot be cleared: its paired selector '%s' is NoClear"),
						*ObjProp->GetName(), *TypeProp->GetName());
					return false;
				}
				Owner->Modify();
				if (UObject* Old = ObjProp->GetObjectPropertyValue(ValuePtr))
				{
					Old->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
					Old->MarkAsGarbage();
				}
				ObjProp->SetObjectPropertyValue(ValuePtr, nullptr);
				if (TypeProp)
				{
					TypeProp->SetPropertyValue_InContainer(Owner, nullptr);
				}
				return true;
			}

			if (Value.Kind != EDslFormKind::List || Value.Items.Num() == 0)
			{
				OutError = FString::Printf(TEXT("expected (class:/path ...) or null for instanced subobject '%s'"), *ObjProp->GetName());
				return false;
			}
			FString Head;
			if (!Forms::TryValueText(Value.Items[0], Head) || !Head.StartsWith(Values::ClassPrefix, ESearchCase::CaseSensitive))
			{
				OutError = FString::Printf(TEXT("expected a class:/path head for instanced subobject '%s'"), *ObjProp->GetName());
				return false;
			}
			const FString ClassPath = Head.RightChop(FCString::Strlen(Values::ClassPrefix));
			UClass* NewClass = FSoftClassPath(ClassPath).ResolveClass();
			if (!NewClass)
			{
				NewClass = LoadClass<UObject>(nullptr, *ClassPath);
			}
			if (!NewClass || !NewClass->IsChildOf(ObjProp->PropertyClass))
			{
				OutError = FString::Printf(TEXT("'%s' is not a valid %s subclass"), *ClassPath, *ObjProp->PropertyClass->GetName());
				return false;
			}
			if (NewClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
			{
				// NewObject cannot safely instantiate abstract or obsolete classes.
				OutError = FString::Printf(TEXT("'%s' is abstract or deprecated and cannot be instantiated"), *ClassPath);
				return false;
			}

			// Validate the field list before any mutation so shape errors never touch the asset.
			struct FFieldWrite
			{
				FString Name;
				FProperty* Field;
				const FDslForm* Value;
			};
			TArray<FFieldWrite> FieldWrites;
			for (int32 i = 1; i < Value.Items.Num(); i += 2)
			{
				const FDslForm& KeyForm = Value.Items[i];
				if (!KeyForm.IsKeyword() || i + 1 >= Value.Items.Num())
				{
					OutError = FString::Printf(TEXT("malformed (class: ...) form for '%s'"), *ObjProp->GetName());
					return false;
				}
				const FString FieldName = KeyForm.KeywordBody();
				FProperty* Field = FindFieldByReadName(NewClass, FieldName);
				if (!Field)
				{
					OutError = FString::Printf(TEXT("%s has no property '%s'"), *NewClass->GetName(), *FieldName);
					return false;
				}
				FieldWrites.Add({FieldName, Field, &Value.Items[i + 1]});
			}

			// Nested replacements use the target instance as their owner.
			auto PopulateFields = [&FieldWrites, NewClass, &OutError, Hooks](UObject* Target) -> bool
			{
				for (const FFieldWrite& Write : FieldWrites)
				{
					if (!WriteValueIntoProperty(Target, Write.Field, Write.Field->ContainerPtrToValuePtr<void>(Target), *Write.Value, OutError, Hooks))
					{
						OutError = FString::Printf(TEXT("%s.%s: %s"), *NewClass->GetName(), *Write.Name, *OutError);
						return false;
					}
				}
				return true;
			};
			auto DiscardInstance = [](UObject* Instance)
			{
				Instance->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
				Instance->MarkAsGarbage();
			};

			Owner->Modify();
			if (TypeProp)
			{
				UObject* PreviousClass = TypeProp->GetPropertyValue_InContainer(Owner);
				UObject* Existing = ObjProp->GetObjectPropertyValue(ValuePtr);
				if (PreviousClass == NewClass && Existing && Existing->GetClass() == NewClass)
				{
					/** A same-class write uses a detached class-default instance. Calling the selector
					 * callback could introduce owner-specific values that the reader treats as non-default. */
					const EObjectFlags TemplateFlags = Existing->GetMaskedFlags(RF_ArchetypeObject);
					if (!WriteDetachedInstance(Owner, ObjProp, ValuePtr, NewClass, PopulateFields, DiscardInstance))
					{
						return false;
					}
					if (UObject* Installed = ObjProp->GetObjectPropertyValue(ValuePtr))
					{
						// Factory-built instances may be archetypes; the flag is not a field.
						Installed->SetFlags(TemplateFlags);
					}
					// Owners refresh caches on property events; notify without the selector fire.
					FPropertyChangedEvent InstanceEvent(const_cast<FObjectProperty*>(ObjProp), EPropertyChangeType::ValueSet);
					Owner->PostEditChangeProperty(InstanceEvent);
					return true;
				}
				TypeProp->SetPropertyValue_InContainer(Owner, NewClass);
				FPropertyChangedEvent ChangeEvent(TypeProp, EPropertyChangeType::ValueSet);
				Owner->PostEditChangeProperty(ChangeEvent);
				UObject* Instance = ObjProp->GetObjectPropertyValue(ValuePtr);
				if (Instance && Instance->GetClass() == NewClass)
				{
					/**
					 * The callback installed the live instance before its field values were written. A
					 * failed field therefore replaces it with a default instance of the requested class
					 * and notifies the owner to refresh any derived state.
					 */
					Instance->Modify();
					if (!PopulateFields(Instance))
					{
						DiscardInstance(Instance);
						ObjProp->SetObjectPropertyValue(ValuePtr,
							NewObject<UObject>(Owner, NewClass, NAME_None, Owner->GetMaskedFlags(RF_PropagateToSubObjects)));
						FPropertyChangedEvent InstanceEvent(const_cast<FObjectProperty*>(ObjProp), EPropertyChangeType::ValueSet);
						Owner->PostEditChangeProperty(InstanceEvent);
						return false;
					}
					return true;
				}
				/**
				 * The callback did not create the requested instance, so build a detached one. If a
				 * field fails, restore the selector to keep it consistent with the existing instance.
				 */
				if (!WriteDetachedInstance(Owner, ObjProp, ValuePtr, NewClass, PopulateFields, DiscardInstance))
				{
					TypeProp->SetPropertyValue_InContainer(Owner, PreviousClass);
					FPropertyChangedEvent RestoreEvent(TypeProp, EPropertyChangeType::ValueSet);
					Owner->PostEditChangeProperty(RestoreEvent);
					return false;
				}
				return true;
			}
			return WriteDetachedInstance(Owner, ObjProp, ValuePtr, NewClass, PopulateFields, DiscardInstance);
		}

		// Writes exactly one element's value; ArrayDim iteration is the caller's concern.
		bool WriteScalarValue(UObject* Owner, FProperty* Property, void* ValuePtr, const FDslForm& Value, FString& OutError, const FDslPropertyCodecHooks* Hooks)
		{
			if (const FBoolProperty* BoolProp = CastField<FBoolProperty>(Property))
			{
				if (Value.Kind != EDslFormKind::Bool)
				{
					OutError = TEXT("expected a boolean");
					return false;
				}
				BoolProp->SetPropertyValue(ValuePtr, Value.bBoolValue);
				return true;
			}
			if (const FEnumProperty* EnumProp = CastField<FEnumProperty>(Property))
			{
				int64 EnumValue = 0;
				if (!ResolveEnumValue(EnumProp->GetEnum(), Value, EnumValue, OutError))
				{
					return false;
				}
				EnumProp->GetUnderlyingProperty()->SetIntPropertyValue(ValuePtr, EnumValue);
				return true;
			}
			if (const FByteProperty* ByteProp = CastField<FByteProperty>(Property))
			{
				if (ByteProp->Enum)
				{
					int64 EnumValue = 0;
					if (!ResolveEnumValue(ByteProp->Enum, Value, EnumValue, OutError))
					{
						return false;
					}
					ByteProp->SetIntPropertyValue(ValuePtr, EnumValue);
					return true;
				}
				return WriteNumeric(ByteProp, ValuePtr, Value, OutError);
			}
			if (const FNumericProperty* Numeric = CastField<FNumericProperty>(Property))
			{
				return WriteNumeric(Numeric, ValuePtr, Value, OutError);
			}
			if (const FStrProperty* StrProp = CastField<FStrProperty>(Property))
			{
				FString Text;
				if (!Forms::TryValueText(Value, Text)) { OutError = TEXT("expected a string"); return false; }
				StrProp->SetPropertyValue(ValuePtr, Text);
				return true;
			}
			if (const FNameProperty* NameProp = CastField<FNameProperty>(Property))
			{
				FString Text;
				if (!Forms::TryValueText(Value, Text)) { OutError = TEXT("expected a name"); return false; }
				NameProp->SetPropertyValue(ValuePtr, FName(*Text));
				return true;
			}
			if (const FTextProperty* TextProp = CastField<FTextProperty>(Property))
			{
				FString Text;
				if (!Forms::TryValueText(Value, Text)) { OutError = TEXT("expected text"); return false; }
				TextProp->SetPropertyValue(ValuePtr, FText::FromString(Text));
				return true;
			}
			if (const FStructProperty* StructProp = CastField<FStructProperty>(Property))
			{
				return WriteStruct(Owner, StructProp, ValuePtr, Value, OutError, Hooks);
			}
			if (IsInstancedSubobjectProperty(Property))
			{
				return WriteInstancedSubobject(Owner, CastField<FObjectProperty>(Property), ValuePtr, Value, OutError, Hooks);
			}
			if (const FObjectPropertyBase* ObjProp = CastField<FObjectPropertyBase>(Property))
			{
				/**
				 * Notify matching class-selector changes so the owner can recreate its instance. Do not
				 * notify an unchanged selector because its callback may erase fields already written.
				 */
				const FClassProperty* ClassProp = CastField<FClassProperty>(Property);
				UObject* PreviousClass = ClassProp ? ObjProp->GetObjectPropertyValue(ValuePtr) : nullptr;
				if (!WriteObjectRef(ObjProp, ValuePtr, Value, OutError))
				{
					return false;
				}
				if (ClassProp && Owner
					&& ClassProp->GetOwner<UClass>() && Owner->GetClass()->IsChildOf(ClassProp->GetOwner<UClass>())
					&& ObjProp->GetObjectPropertyValue(ValuePtr) != PreviousClass
					&& PairsAnInstancedProperty(Owner->GetClass(), ClassProp))
				{
					FPropertyChangedEvent ChangeEvent(Property, EPropertyChangeType::ValueSet);
					Owner->PostEditChangeProperty(ChangeEvent);
				}
				return true;
			}
			if (CastField<FArrayProperty>(Property) || CastField<FSetProperty>(Property))
			{
				return WriteArrayLike(Owner, Property, ValuePtr, Value, OutError, Hooks);
			}
			if (const FMapProperty* MapProp = CastField<FMapProperty>(Property))
			{
				return WriteMap(Owner, MapProp, ValuePtr, Value, OutError, Hooks);
			}

			// Retain UE text import as a fallback for uncommon property kinds.
			FString Text;
			if (Forms::TryValueText(Value, Text))
			{
				FStringOutputDevice Errors;
				if (Property->ImportText_Direct(*Text, ValuePtr, nullptr, PPF_None, &Errors))
				{
					return true;
				}
			}
			OutError = FString::Printf(TEXT("unsupported property kind for '%s'"), *Property->GetName());
			return false;
		}

		bool WriteValueIntoProperty(UObject* Owner, FProperty* Property, void* ValuePtr, const FDslForm& Value, FString& OutError, const FDslPropertyCodecHooks* Hooks)
		{
			/** A fixed-size C array is one [array] form with exactly ArrayDim elements. All elements
			 * are written to scratch before commit. Fixed arrays of instanced subobjects or structs with
			 * custom hooks require per-element hook semantics and are not supported by this path. */
			if (Property->ArrayDim > 1)
			{
				if (Value.Kind != EDslFormKind::Array || Value.Items.Num() != Property->ArrayDim)
				{
					OutError = FString::Printf(TEXT("expected an [array] literal with %d elements for '%s'"),
						Property->ArrayDim, *Property->GetName());
					return false;
				}
				FScratchValue Scratch(Property);
				/** This scratch represents the complete fixed array, unlike the per-element scratch used
				 * by nested struct and container writers. Seed and commit every element together. */
				Scratch.CopyAllFrom(ValuePtr);
				for (int32 Index = 0; Index < Property->ArrayDim; ++Index)
				{
					void* ElementPtr = static_cast<uint8*>(Scratch.Get()) + Index * Property->GetElementSize();
					if (!WriteScalarValue(Owner, Property, ElementPtr, Value.Items[Index], OutError, Hooks))
					{
						return false;
					}
				}
				Scratch.CommitAllTo(ValuePtr);
				return true;
			}
			return WriteScalarValue(Owner, Property, ValuePtr, Value, OutError, Hooks);
		}

		// Reads one element; ReadValueFromProperty handles fixed arrays and default comparison.
		EReadResult ReadScalarValue(const FProperty* Property, const void* ValuePtr, FDslForm& OutForm, FString& OutError, const FDslPropertyCodecHooks* Hooks)
		{
			if (IsInstancedSubobjectProperty(Property))
			{
				return ReadInstancedSubobject(CastField<FObjectProperty>(Property), ValuePtr, OutForm, OutError, Hooks);
			}

			if (const FBoolProperty* BoolProp = CastField<FBoolProperty>(Property))
			{
				OutForm = FDslForm::MakeBool(BoolProp->GetPropertyValue(ValuePtr));
				return EReadResult::Value;
			}
			if (const FEnumProperty* EnumProp = CastField<FEnumProperty>(Property))
			{
				const int64 EnumValue = EnumProp->GetUnderlyingProperty()->GetSignedIntPropertyValue(ValuePtr);
				OutForm = ReadEnumName(EnumProp->GetEnum(), EnumValue);
				return EReadResult::Value;
			}
			if (const FByteProperty* ByteProp = CastField<FByteProperty>(Property))
			{
				if (ByteProp->Enum)
				{
					OutForm = ReadEnumName(ByteProp->Enum, ByteProp->GetSignedIntPropertyValue(ValuePtr));
					return EReadResult::Value;
				}
				OutForm = ReadNumeric(ByteProp, ValuePtr);
				return EReadResult::Value;
			}
			if (const FNumericProperty* Numeric = CastField<FNumericProperty>(Property))
			{
				OutForm = ReadNumeric(Numeric, ValuePtr);
				return EReadResult::Value;
			}
			if (const FStrProperty* StrProp = CastField<FStrProperty>(Property))
			{
				OutForm = FDslForm::MakeString(StrProp->GetPropertyValue(ValuePtr));
				return EReadResult::Value;
			}
			if (const FNameProperty* NameProp = CastField<FNameProperty>(Property))
			{
				const FString Text = NameProp->GetPropertyValue(ValuePtr).ToString();
				// Use a string literal when the name cannot be represented as a bare atom.
				OutForm = Atoms::IsSafeBareAtom(Text) ? FDslForm::MakeSymbol(Text) : FDslForm::MakeString(Text);
				return EReadResult::Value;
			}
			if (const FTextProperty* TextProp = CastField<FTextProperty>(Property))
			{
				// Use source text so localized values do not read back in the editor's current language.
				OutForm = FDslForm::MakeString(TextProp->GetPropertyValue(ValuePtr).BuildSourceString());
				return EReadResult::Value;
			}
			if (const FStructProperty* StructProp = CastField<FStructProperty>(Property))
			{
				return ReadStruct(StructProp, ValuePtr, OutForm, Hooks);
			}
			if (const FObjectPropertyBase* ObjProp = CastField<FObjectPropertyBase>(Property))
			{
				OutForm = ReadObjectRef(ObjProp, ValuePtr);
				return EReadResult::Value;
			}
			if (CastField<FArrayProperty>(Property) || CastField<FSetProperty>(Property))
			{
				return ReadArrayLike(Property, ValuePtr, OutForm, Hooks);
			}
			if (const FMapProperty* MapProp = CastField<FMapProperty>(Property))
			{
				return ReadMap(MapProp, ValuePtr, OutForm, Hooks);
			}

			// Pair the fallback ImportText path with UE text export.
			FString Text;
			Property->ExportTextItem_Direct(Text, ValuePtr, nullptr, nullptr, PPF_None);
			OutForm = FDslForm::MakeString(Text);
			return EReadResult::Value;
		}

		EReadResult ReadValueFromProperty(const FProperty* Property, const void* ValuePtr, const void* DefaultValuePtr, FDslForm& OutForm, FString& OutError, const FDslPropertyCodecHooks* Hooks)
		{
			// The shared at-default decision, so write-side omission can never disagree.
			if (DefaultValuePtr && IsPropertyAtDefault(Property, ValuePtr, DefaultValuePtr, Hooks))
			{
				return EReadResult::AtDefault;
			}
			/** A static array reads as one [array] form with exactly ArrayDim elements (see
			 * WriteValueIntoProperty); element 0 alone would hide every other slot's value. */
			if (Property->ArrayDim > 1)
			{
				TArray<FDslForm> Items;
				for (int32 Index = 0; Index < Property->ArrayDim; ++Index)
				{
					const void* ElementPtr = static_cast<const uint8*>(ValuePtr) + Index * Property->GetElementSize();
					FDslForm ElementForm;
					if (ReadScalarValue(Property, ElementPtr, ElementForm, OutError, Hooks) == EReadResult::Unsupported)
					{
						return EReadResult::Unsupported;
					}
					Items.Add(MoveTemp(ElementForm));
				}
				OutForm = FDslForm::MakeArray(MoveTemp(Items));
				return EReadResult::Value;
			}
			return ReadScalarValue(Property, ValuePtr, OutForm, OutError, Hooks);
		}
	} // namespace

	bool WriteProperty(UObject* Object, FProperty* Property, const FDslForm& Value, FString& OutError, const FDslPropertyCodecHooks* Hooks)
	{
		if (!Object || !Property)
		{
			OutError = TEXT("null object or property");
			return false;
		}
		void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Object);
		return WriteValueIntoProperty(Object, Property, ValuePtr, Value, OutError, Hooks);
	}

	bool WritePropertyValue(FProperty* Property, void* ValuePtr, const FDslForm& Value, FString& OutError, const FDslPropertyCodecHooks* Hooks)
	{
		if (!Property || !ValuePtr)
		{
			OutError = TEXT("null property or value pointer");
			return false;
		}
		// Property-bag memory has no UObject owner, so it cannot contain writable instanced subobjects.
		return WriteValueIntoProperty(nullptr, Property, ValuePtr, Value, OutError, Hooks);
	}

	EReadResult ReadProperty(const UObject* Object, const FProperty* Property, const UObject* DefaultObject, FDslForm& OutForm, FString& OutError, const FDslPropertyCodecHooks* Hooks)
	{
		if (!Object || !Property)
		{
			OutError = TEXT("null object or property");
			return EReadResult::Unsupported;
		}
		const void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Object);
		const void* DefaultValuePtr = nullptr;
		const UClass* OwnerClass = Property->GetOwnerClass();
		if (DefaultObject && OwnerClass && DefaultObject->GetClass()->IsChildOf(OwnerClass))
		{
			DefaultValuePtr = Property->ContainerPtrToValuePtr<void>(DefaultObject);
		}
		return ReadValueFromProperty(Property, ValuePtr, DefaultValuePtr, OutForm, OutError, Hooks);
	}

	EReadResult ReadPropertyValue(const FProperty* Property, const void* ValuePtr, const void* DefaultValuePtr, FDslForm& OutForm, FString& OutError, const FDslPropertyCodecHooks* Hooks)
	{
		if (!Property || !ValuePtr)
		{
			OutError = TEXT("null property or value pointer");
			return EReadResult::Unsupported;
		}
		return ReadValueFromProperty(Property, ValuePtr, DefaultValuePtr, OutForm, OutError, Hooks);
	}

	bool IsPropertyAtDefault(const FProperty* Property, const void* ValuePtr, const void* DefaultValuePtr, const FDslPropertyCodecHooks* Hooks)
	{
		if (!Property || !ValuePtr || !DefaultValuePtr)
		{
			return false;
		}
		// Recreated instances carry different object names, so compare editable content.
		if (IsInstancedSubobjectProperty(Property))
		{
			return InstancedSubobjectsIdentical(CastField<FObjectProperty>(Property), ValuePtr, DefaultValuePtr);
		}
		/** Domains may define semantic equality for scalar struct properties. Static arrays keep the
		 * standard comparison because the hook receives only one element at a time. */
		if (Hooks != nullptr && Hooks->IsCustomStructAtDefault && Property->ArrayDim == 1)
		{
			if (const FStructProperty* StructProp = CastField<FStructProperty>(Property))
			{
				const TOptional<bool> Verdict = Hooks->IsCustomStructAtDefault(StructProp->Struct, ValuePtr, DefaultValuePtr);
				if (Verdict.IsSet())
				{
					return Verdict.GetValue();
				}
			}
		}
		/** FProperty::Identical compares one element; a static array (ArrayDim > 1) is only at
		 * default when every element is, and the loop must run even when the property-bag or
		 * instanced/custom-hook branches above never fired for it. */
		if (Property->ArrayDim > 1)
		{
			for (int32 Index = 0; Index < Property->ArrayDim; ++Index)
			{
				const void* ElementValuePtr = static_cast<const uint8*>(ValuePtr) + Index * Property->GetElementSize();
				const void* ElementDefaultPtr = static_cast<const uint8*>(DefaultValuePtr) + Index * Property->GetElementSize();
				if (!Property->Identical(ElementValuePtr, ElementDefaultPtr, PPF_None))
				{
					return false;
				}
			}
			return true;
		}
		return Property->Identical(ValuePtr, DefaultValuePtr, PPF_None);
	}
} // namespace UE::GraphDsl::Props
