// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseFunctionProperty.h"

#if WITH_VERSE_BPVM
#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Class.h"
#include "UObject/GarbageCollectionSchema.h"
#include "UObject/UnrealType.h"
#include "UObject/UnrealTypePrivate.h"
#include "Serialization/ArchiveUObjectFromStructuredArchive.h"
#include "Hash/Blake3.h"

/**
	* Imports a single-cast delegate as "object.function", or "function" (self is object) from a text buffer
	*
	* @param	Delegate			The delegate to import data into
	* @param	SignatureFunction	The delegate property's signature function, used to validate parameters and such
	* @param	Buffer				The text buffer to import from
	* @param	Parent				The property object's parent object
	* @param	ErrorText			Output device for emitting errors and warnings
	*
	* @return	The adjusted text buffer pointer on success, or NULL on failure
	*/
const TCHAR* FVerseFunctionProperty::ImportValueFromText(FVerseFunction& Function, const UFunction* SignatureFunction, const TCHAR* Buffer, UObject* Parent, FOutputDevice* ErrorText)
{
	while (FChar::IsWhitespace(*Buffer))
	{
		Buffer++;
	}

	TCHAR ObjName[NAME_SIZE];
	TCHAR FuncName[NAME_SIZE];
	// Get object name
	int32 i;
	while (*Buffer == TEXT('('))
	{
		++Buffer;
	}
	for (i = 0; *Buffer && *Buffer != TCHAR('.') && *Buffer != TCHAR(')') && *Buffer != TCHAR(','); Buffer++)
	{
		ObjName[i++] = *Buffer;
	}
	ObjName[i] = TCHAR('\0');
	UClass* Cls = nullptr;
	UObject* Object = nullptr;
	// Get function name
	if (*Buffer == TCHAR('.'))
	{
		Buffer++;
		for (i = 0; *Buffer && *Buffer != TCHAR(')') && *Buffer != TCHAR(','); Buffer++)
		{
			FuncName[i++] = *Buffer;
		}
		FuncName[i] = TEXT('\0');
	}
	else
	{
		// if there's no dot, then a function name was specified without any object qualifier
		// if we're importing for a subobject, assume the parent object as the source
		// otherwise, assume Parent for the source
		// if neither are valid, then the importing fails
		if (Parent == nullptr)
		{
			FString DelegateString = Function.GetFunctionName().ToString();
			FString SignatureFunctionString = GetNameSafe(SignatureFunction);
			ErrorText->Logf(ELogVerbosity::Warning, TEXT("Cannot import unqualified delegate name; no object to search. Delegate=%s SignatureFunction=%s"),
				*DelegateString, *SignatureFunctionString);
			return nullptr;
		}
		// since we don't support nested components, we only need to check one level deep
		else if (!Parent->HasAnyFlags(RF_ClassDefaultObject) && Parent->GetOuter()->HasAnyFlags(RF_ClassDefaultObject))
		{
			Object = Parent->GetOuter();
			Cls = Parent->GetOuter()->GetClass();
		}
		else
		{
			Object = Parent;
			Cls = Parent->GetClass();
		}
		FCString::Strncpy(FuncName, ObjName, i + 1);
	}
	if (Cls == nullptr)
	{
		// Check outer chain before checking all packages
		UObject* OuterToCheck = Parent;
		while (Object == nullptr && OuterToCheck)
		{
			Object = StaticFindObject(UObject::StaticClass(), OuterToCheck, ObjName);
			OuterToCheck = OuterToCheck->GetOuter();
		}

		if (Object == nullptr)
		{
			Object = StaticFindFirstObject(UObject::StaticClass(), ObjName, EFindFirstObjectOptions::NativeFirst | EFindFirstObjectOptions::EnsureIfAmbiguous);
		}
		if (Object != nullptr)
		{
			Cls = Object->GetClass();
		}
	}
	UFunction* Func = FindUField<UFunction>(Cls, FuncName);
	// Check function params.
	if (Func != nullptr)
	{
		// Find the signature UFunction to check params
		if (SignatureFunction)
		{
			// check return type and params
			if (Func->NumParms == SignatureFunction->NumParms)
			{
				int32 Count = 0;
				for (TFieldIterator<FProperty> It1(Func), It2(SignatureFunction); Count < SignatureFunction->NumParms; ++It1, ++It2, ++Count)
				{
					if (It1->GetClass() != It2->GetClass() || (It1->PropertyFlags & CPF_OutParm) != (It2->PropertyFlags & CPF_OutParm))
					{
						ErrorText->Logf(ELogVerbosity::Warning, TEXT("Function %s does not match param types with delegate signature %s"), *Func->GetName(), *SignatureFunction->GetName());
						Func = nullptr;
						break;
					}
				}
			}
			else
			{
				ErrorText->Logf(ELogVerbosity::Warning, TEXT("Function %s does not match number of params with delegate signature %s"), *Func->GetName(), *SignatureFunction->GetName());
				Func = nullptr;
			}
		}
	}
	else
	{
		ErrorText->Logf(ELogVerbosity::Warning, TEXT("Unable to find function %s in object %s for delegate (found class: %s)"), FuncName, ObjName, *GetNameSafe(Cls));
	}

	//UE_LOGF(LogProperty, Log, "... importing delegate FunctionName:'%ls'(%ls)   Object:'%ls'(%ls)",Func != nullptr ? *Func->GetName() : TEXT("nullptr"), FuncName, Object != nullptr ? *Object->GetFullName() : TEXT("nullptr"), ObjName);

	if (Object && Func)
	{
		Function = FVerseFunction(Object, FuncName);
		return Buffer;
	}
	else
	{
		Function = FVerseFunction();
		return nullptr;
	}
}

void FVerseFunctionProperty::ExportValueToText(FString& OutputString, const FVerseFunction& Function, UObject* Parent)
{
	OutputString += FString::Printf(TEXT("%s.%s"),
		Function.GetUObject() != NULL ? *Function.GetUObject()->GetName() : TEXT("(null)"),
		*Function.GetFunctionName().ToString());
}

/*-----------------------------------------------------------------------------
	FVerseFunctionProperty (from FDelegateProperty).
-----------------------------------------------------------------------------*/
IMPLEMENT_FIELD(FVerseFunctionProperty)

FVerseFunctionProperty::FVerseFunctionProperty(FFieldVariant InOwner, const UECodeGen_Private::FGenericPropertyParams& Prop)
	: FVerseFunctionProperty_Super(InOwner, (const UECodeGen_Private::FPropertyParamsBaseWithOffset&)Prop)
{}

void FVerseFunctionProperty::PostDuplicate(const FField& InField)
{
	const FVerseFunctionProperty& Source = static_cast<const FVerseFunctionProperty&>(InField);
	SignatureFunction = Source.SignatureFunction;
	Super::PostDuplicate(InField);
}

void FVerseFunctionProperty::InstanceSubobjects(void* Data, void const* DefaultData, TNotNull<UObject*> InOwner, FObjectInstancingGraph* InstanceGraph)
{
	for (int32 i = 0; i < ArrayDim; i++)
	{
		FVerseFunction& DestDelegate = reinterpret_cast<FVerseFunction*>(Data)[i];
		DestDelegate.InstanceSubobjects(
			DefaultData ? &reinterpret_cast<FVerseFunction const*>(DefaultData)[i] : nullptr,
			InOwner,
			InstanceGraph);
	}
}

bool FVerseFunctionProperty::Identical(TNotNull<const void*> A, const void* B, uint32 PortFlags) const
{
	const FVerseFunction* DA = (const FVerseFunction*)NotNullGet(A);
	const FVerseFunction* DB = (const FVerseFunction*)B;

	if (!DB)
	{
		return DA->GetFunctionName() == NAME_None;
	}

	if (DA->GetUObject() != DB->GetUObject())
	{
		return false;
	}

	if (DA->GetFunctionName() != DB->GetFunctionName())
	{
		return false;
	}

	return true;
}


void FVerseFunctionProperty::SerializeItem(FStructuredArchive::FSlot Slot, TNotNull<void*> Value, void const* Defaults) const
{
	Slot << *GetPropertyValuePtr(Value);
}


bool FVerseFunctionProperty::NetSerializeItem(FArchive& Ar, UPackageMap* Map, TNotNull<void*> Data, TArray<uint8>* MetaData) const
{
	// Do not allow replication of delegates, as there is no way to make this secure (it allows the execution of any function in any object, on the remote client/server)
	return 1;
}


FString FVerseFunctionProperty::GetCPPType(FString* ExtendedTypeText/*=NULL*/, uint32 CPPExportFlags/*=0*/) const
{
	check(SignatureFunction);
	
	return FString(TEXT("FVerseFunction"));
}

void FVerseFunctionProperty::ExportText_Internal(FString& ValueStr, TNotNull<const void*> PropertyValueOrContainer, EPropertyPointerType PropertyPointerType, const void* DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const
{
	if (PropertyPointerType == EPropertyPointerType::Container && HasGetter())
	{
		FVerseFunction LocalScriptDelegate(EDefaultConstructVerseFunction::UnsafeDoNotUse);
		GetValue_InContainer(PropertyValueOrContainer, &LocalScriptDelegate);
		ExportValueToText(ValueStr, LocalScriptDelegate, Parent);
	}
	else
	{
		FVerseFunction* ScriptDelegate = (FVerseFunction*)PointerToValuePtr(PropertyValueOrContainer, PropertyPointerType);
		ExportValueToText(ValueStr, *ScriptDelegate, Parent);
	}
}


const TCHAR* FVerseFunctionProperty::ImportText_Internal(const TCHAR* Buffer, TNotNull<void*> ContainerOrPropertyPtr, EPropertyPointerType PropertyPointerType, UObject* Parent, int32 PortFlags, FOutputDevice* ErrorText) const
{
	checkf(SignatureFunction, TEXT("SignatureFunction should be set to validate the type of imported values"));

	const TCHAR* Result = nullptr;
	if (PropertyPointerType == EPropertyPointerType::Container && HasSetter())
	{
		FVerseFunction LocalScriptDelegate(EDefaultConstructVerseFunction::UnsafeDoNotUse);
		Result = ImportValueFromText(*(FVerseFunction*)&LocalScriptDelegate, SignatureFunction, Buffer, Parent, ErrorText);
		SetValue_InContainer(ContainerOrPropertyPtr, LocalScriptDelegate);
	}
	else
	{
		void* PropertyValue = PointerToValuePtr(ContainerOrPropertyPtr, PropertyPointerType);
		Result = ImportValueFromText(*(FVerseFunction*)PropertyValue, SignatureFunction, Buffer, Parent, ErrorText);
	}

	return Result;
}

void FVerseFunctionProperty::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);
	Ar << SignatureFunction;
}

void FVerseFunctionProperty::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(SignatureFunction);
	Super::AddReferencedObjects(Collector);
}

bool FVerseFunctionProperty::SameType(const FProperty* Other) const
{
	return Super::SameType(Other) && (SignatureFunction == ((FVerseFunctionProperty*)Other)->SignatureFunction);
}

EConvertFromTypeResult FVerseFunctionProperty::ConvertFromType(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot, uint8* Data, const UStruct* DefaultsStruct, const uint8* Defaults)
{
	if (Tag.Type == NAME_DelegateProperty)
	{
		FScriptDelegate InDelegate;
		// Fill InDelegate with the serialized data.
		Slot << InDelegate;

		check(Tag.ArrayIndex == 0);
		FVerseFunction* OutFunction = ContainerPtrToValuePtr<FVerseFunction>(Data);
		*OutFunction = FVerseFunction(InDelegate.GetUObject(), InDelegate.GetFunctionName());
		return EConvertFromTypeResult::Converted;
	}
	return EConvertFromTypeResult::UseSerializeItem;
}

#if WITH_EDITORONLY_DATA
void FVerseFunctionProperty::AppendSchemaHash(FBlake3& Builder, bool bSkipEditorOnly) const
{
	Super::AppendSchemaHash(Builder, bSkipEditorOnly);
	if (SignatureFunction)
	{
		// Hash the function's name instead of recursively hashing the function; the function's schema does not impact how we serialize our pointer to it
		FNameBuilder ObjectPath;
		SignatureFunction->GetPathName(nullptr, ObjectPath);
		Builder.Update(ObjectPath.GetData(), ObjectPath.Len() * sizeof(ObjectPath.GetData()[0]));
	}
}
#endif

bool FVerseFunctionProperty::ContainsObjectReference(TArray<const FStructProperty*>& EncounteredStructProps, EPropertyObjectReferenceType InReferenceType) const
{
	return true;
}

void FVerseFunctionProperty::EmitReferenceInfo(UE::GC::FSchemaBuilder& Schema, int32 BaseOffset, TArray<const FStructProperty*>& EncounteredStructProps, UE::GC::FPropertyStack& DebugPath)
{
	check(ArrayDim == 1);
	Schema.Add(UE::GC::DeclareMember(DebugPath, BaseOffset + GetOffset_ForGC() + offsetof(FVerseFunction, SelfObject), UE::GC::EMemberType::Reference));
}
#endif