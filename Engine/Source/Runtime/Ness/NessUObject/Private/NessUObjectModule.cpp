// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBindInstancedStruct.h"
#include "NessFTextBindings.h"
#include "NessRoundtripTest.h"
#include "NessUObjectBindingsInternal.h"
#include "NessUObjectMetaBindingsInternal.h"
#include "NessVisualize.h"
#include "Ness/NessUObjectHooksInternal.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/IConsoleManager.h"
#include "Logging/StructuredLog.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Serialization/AsyncPackageLoader.h"
#include "StructUtils/InstancedStructContainer.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/UserDefinedStruct.h"
#include "Templates/SubclassOf.h"
#include "Templates/UniquePtr.h"
#include "UObject/AnsiStrProperty.h"
#include "UObject/Class.h"
#include "UObject/FieldPathProperty.h"
#include "UObject/Package.h"
#include "UObject/StrProperty.h"
#include "UObject/TextProperty.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/Utf8StrProperty.h"
#include "UObject/VerseClassProperty.h"
#include "UObject/VerseStringProperty.h"
#include "VerseVM/VBPVMDynamicProperty.h"
#include "VerseVM/VBPVMFunctionProperty.h"

DEFINE_LOG_CATEGORY(LogNessUObject);

namespace UE::Ness
{

void			SetEngineHooks(bool bLoad, bool bSave);
void			SetPropertyBindMode(EBindMode Mode);
EBatchType		GetBatchTypeFromCommandLine();
EBindMode		GetBindModeFromCommandLine();
bool			IsHookingEditor();
bool			IsNessCommandlineEnabled();
bool			IsRunningResaveCommandlet();
void			BindNewStructs(TConstArrayView<const UStruct*> NewStructs, TArray<const UStruct*>& OutBoundStructs);

////////////////////////////////////////////////////////////////////////////////////////////////

static void InitBatchedProperties()
{
	GUE.Defaults.BindZeroes(GUE.Structs.FieldPath, sizeof(FFieldPath), alignof(FFieldPath));
	GUE.Defaults.BindZeroes(GUE.Structs.Name, sizeof(FName), alignof(FName));
	GUE.Defaults.BindStatic(GUE.Structs.Text, &FText::GetEmpty());
	GUE.Defaults.BindZeroes(GUE.Structs.ClassPtr, sizeof(TSubclassOf<UClass>), alignof(TSubclassOf<UClass>));
	GUE.Defaults.BindZeroes(GUE.Structs.ObjectPtr, sizeof(FObjectPtr), alignof(FObjectPtr));
	GUE.Defaults.BindZeroes(GUE.Structs.WeakObjectPtr, sizeof(FWeakObjectPtr), alignof(FWeakObjectPtr));
	GUE.Defaults.BindZeroes(GUE.Structs.SoftObjectPtr, sizeof(FSoftObjectPtr), alignof(FSoftObjectPtr));
	GUE.Defaults.BindZeroes(GUE.Structs.LazyObjectPtr, sizeof(FLazyObjectPtr), alignof(FLazyObjectPtr));
}

////////////////////////////////////////////////////////////////////////////////////////////////

static void PatchUeLoadSaveSettings()
{
	// Ness currently needs to adjust some operational settings of the
	// engine, which we do here implicitly.

	if (IsHookingEditor() || IsNessCommandlineEnabled())
	{
		FAsyncLoadingThreadSettings::Get().bAsyncLoadingThreadEnabled = false;

		// While there is a CVar, GConfig is also used to set the CVar's storage
		// and thus overrides. So we adjust config without leaving it dirty
		if (FConfigFile* EngineConfig = GConfig->FindConfigFile(GEngineIni))
		{
			bool bWasDirty = EngineConfig->Dirty;
			EngineConfig->SetBool(
				TEXT("/Script/Engine.EditorStreamingSettings"),
				TEXT("s.AllowMultithreadedLoading"),
				false);
			EngineConfig->Dirty = bWasDirty;
		}
	}

	if (IsNessCommandlineEnabled())
	{
		if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("save.PackageOffsetTableEnabled")); Var != nullptr)
		{
			Var->Set(true);
		}
	}
}

class FNessBindingCapture
{
public:
							FNessBindingCapture();
							~FNessBindingCapture();

	void					SchemaBindPendingDataDefinedTypes(bool bBindDefaults);
	void					DispatchDefaultBinds();
	void					OnTypeRegistered(const UField* Field);
	void					OnTypeUnregistered(const UField* Field);

private:
	void					OnNewEnums(TConstArrayView<const UEnum*> NewEnums);
	void					OnNewStructs(TConstArrayView<const UStruct*> NewStruct);
	void					OnNewCompiledInTypes();
	
	FDelegateHandle			PostCDODelegateHandle;
	TSet<TWeakObjectPtr<const UField>>	PendingDataDefinedTypes;
	TArray<const UStruct*>	PendingDefaultBinds;
	TSet<FName>				CompletedCompiledInPackages;
};

FNessBindingCapture::FNessBindingCapture()
{
	auto CompiledInThunk = [this] (FName, ECompiledInUObjectsRegisteredStatus Status)
	{
		if (Status == ECompiledInUObjectsRegisteredStatus::PreCDO)	return OnNewCompiledInTypes();
		if (Status == ECompiledInUObjectsRegisteredStatus::PostCDO)	return DispatchDefaultBinds();
	};
	PostCDODelegateHandle = FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate.AddLambda(CompiledInThunk);

	UE_LOGFMT(LogNessUObject, Display, "Automatic schema binding registration enabled");
}

FNessBindingCapture::~FNessBindingCapture()
{
	FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate.Remove(PostCDODelegateHandle);
}

void FNessBindingCapture::OnTypeRegistered(const UField* Field)
{
	// todo: thread-safety
	check(IsInGameThread());
	check(Field);
	check(Field->HasAnyCastFlags(CASTCLASS_UClass | CASTCLASS_UScriptStruct | CASTCLASS_UEnum | CASTCLASS_UFunction));
	
	if (!Field->IsNative())
	{
		PendingDataDefinedTypes.Add(Field);
	}
}

void FNessBindingCapture::OnTypeUnregistered(const UField* Field)
{
	// todo: thread-safety
	check(IsInGameThread());

	// The layout is going away, so anything queued for it is stale. 
	// todo: we probably want to drop actual bindings at some point.
	PendingDataDefinedTypes.Remove(Field);
}

void FNessBindingCapture::SchemaBindPendingDataDefinedTypes(bool bBindDefaults)
{
	// todo: thread-safety
	check(IsInGameThread());

	if (PendingDataDefinedTypes.IsEmpty())
	{
		return;
	}
	TSet<TWeakObjectPtr<const UField>> Pendings = MoveTemp(PendingDataDefinedTypes);

	TRACE_CPUPROFILER_EVENT_SCOPE(SchemaBindPendingDataDefinedTypes);

	const EInternalObjectFlags InternalExclusionFlags = GetObjectIteratorDefaultInternalExclusionFlags(EInternalObjectFlags::None);

	TArray<const UEnum*> NewEnums;
	TArray<const UStruct*> NewStructs;

	for (const TWeakObjectPtr<const UField>& WeakField : Pendings)
	{
		const UField* Field = WeakField.Get();
		if (!Field)
		{
			continue;
		}

		if (const UEnum* Enum = Cast<UEnum>(Field))
		{
			NewEnums.Add(Enum);
			continue;
		}

		const UStruct* Struct = CastChecked<UStruct>(Field);
		// Queued once the type is ready, so it should never be in a state the object iterators exclude.
		checkf(!Struct->HasAnyInternalFlags(InternalExclusionFlags), TEXT("%s's layout was reported ready but it is excluded"), *Struct->GetPathName());
		
		NewStructs.Add(Struct);
	}

	OnNewEnums(NewEnums);
	OnNewStructs(NewStructs);

	if (bBindDefaults)
	{
		DispatchDefaultBinds();
	}
}

void FNessBindingCapture::OnNewEnums(TConstArrayView<const UEnum*> NewEnums)
{
	for (const UEnum* Enum : NewEnums)
	{
		DeclareEnum(GUE.Names.IndexEnum(IndexType(Enum)), Enum);
	}
}

void FNessBindingCapture::OnNewStructs(TConstArrayView<const UStruct*> NewStructs)
{
	BindNewStructs(NewStructs, PendingDefaultBinds);
}

void FNessBindingCapture::OnNewCompiledInTypes()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(OnNewCompiledInTypes);

	TArray<const UEnum*> NewEnums;
	TArray<const UStruct*> NewStructs;
	EInternalObjectFlags InternalExclusionFlags = GetObjectIteratorDefaultInternalExclusionFlags(EInternalObjectFlags::None);

	ForEachObjectOfClass(UPackage::StaticClass(), [&](UObject* Pkg)
	{
		UPackage* Package = static_cast<UPackage*>(Pkg);
		if (!Package->HasAnyPackageFlags(PKG_CompiledIn))
		{
			return;
		}
		if (CompletedCompiledInPackages.Contains(Package->GetFName()))
		{
			return;
		}

		bool bAllStructsReady = true;
		ForEachObjectWithPackage(Package, [InternalExclusionFlags, &NewEnums, &NewStructs, &bAllStructsReady](UObject* Obj)
		{
			// A compiled-in package also holds the types the Verse build generates into it, which are
			// reported by the type hook instead. Only the types the C++ module registered belong here.
			if (!Obj->IsNative())
			{
				return true;
			}

			if (UEnum* Enum = Cast<UEnum>(Obj))
			{
				NewEnums.Add(Enum);
			}
			else if (UStruct* Struct = Cast<UStruct>(Obj))
			{
				if (Struct->HasAnyInternalFlags(InternalExclusionFlags))
				{
					bAllStructsReady = false;
				}
				else
				{
					NewStructs.Add(Struct);
				}
			}
			return true;
		}, EGetObjectsFlags::None, RF_ClassDefaultObject);

		if (bAllStructsReady)
		{
			CompletedCompiledInPackages.Add(Package->GetFName());
		}
	});

	OnNewEnums(NewEnums);
	OnNewStructs(NewStructs);
}

void FNessBindingCapture::DispatchDefaultBinds()
{
	TArray<const UStruct*> DefaultBinds = MoveTemp(PendingDefaultBinds);
	for (const UStruct* Struct : DefaultBinds)
	{
		FType Type = IndexType(Struct);
		FBindId Id = GUE.Names.IndexBindId(Type);
		BindStructDefaults(Id, Struct);
	}
}



struct FNessBindingScope
	: public FNessBindingCapture
{
	// Default properties
	const FIntProperty DefaultProperty{FFieldVariant{}, FName{}};			// FProperty is abstract in client config
	const FBoolProperty DefaultBoolProperty{FFieldVariant{}, FName{}};
	const FByteProperty DefaultByteProperty{FFieldVariant{}, FName{}};
	const FStructProperty DefaultStructProperty{FFieldVariant{}, FName{}};
	const FClassProperty DefaultClassProperty{FFieldVariant{}, FName{}};
	const FObjectProperty DefaultObjectProperty{FFieldVariant{}, FName{}};	// FObjectPropertyBase is abstract in client config
	const FSoftClassProperty DefaultSoftClassProperty{FFieldVariant{}, FName{}};
	const FVerseStringProperty DefaultVerseStringProperty{FFieldVariant{}, FName{}};
	const FVerseFunctionProperty DefaultVerseFunctionProperty{FFieldVariant{}, FName{}};
	const FVerseClassProperty DefaultVerseClassProperty{FFieldVariant{}, FName{}};

	FNessBindingScope()
	: FNessBindingCapture()
	{
		GUE.Defaults.BindZeroes<FMulticastScriptDelegate>(InlineMulticast.BindId);

		// Base properties; with unique schemas for saving/loading
		GUE.Defaults.BindStatic(GUE.Properties.Property, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.BoolProperty, &DefaultBoolProperty);
		GUE.Defaults.BindStatic(GUE.Properties.ByteProperty, &DefaultByteProperty);
		GUE.Defaults.BindStatic(GUE.Properties.StructProperty, &DefaultStructProperty);
		GUE.Defaults.BindStatic(GUE.Properties.ClassProperty, &DefaultClassProperty);
		GUE.Defaults.BindStatic(GUE.Properties.ObjectPropertyBase, &DefaultObjectProperty);
		GUE.Defaults.BindStatic(GUE.Properties.InterfaceProperty, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.SoftClassProperty, &DefaultSoftClassProperty);
		GUE.Defaults.BindStatic(GUE.Properties.DelegateProperty, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.MulticastDelegateProperty, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.FieldPathProperty, &DefaultProperty);

		// MulticastDelegate properties; re-using FMulticastDelegatePropertyBinding with unique bind ids
		GUE.Defaults.BindStatic(GUE.Properties.MulticastInlineDelegateProperty, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.MulticastSparseDelegateProperty, &DefaultProperty);

		// Numeric properties
		GUE.Defaults.BindStatic(GUE.Properties.Int8Property, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.IntProperty, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.FloatProperty, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.UInt64Property, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.UInt32Property, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.UInt16Property, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.Int64Property, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.Int16Property, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.DoubleProperty, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.NumericProperty, &DefaultProperty);

		// Misc properties; re-using FPropertyBinding with unique bind ids
		GUE.Defaults.BindStatic(GUE.Properties.NameProperty, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.StrProperty, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.TextProperty, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.Utf8StrProperty, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.AnsiStrProperty, &DefaultProperty);

		// Object reference properties; re-using FObjectPropertyBaseBinding with unique bind ids
		GUE.Defaults.BindStatic(GUE.Properties.ObjectProperty, &DefaultObjectProperty);
		GUE.Defaults.BindStatic(GUE.Properties.WeakObjectProperty, &DefaultObjectProperty);
		GUE.Defaults.BindStatic(GUE.Properties.LazyObjectProperty, &DefaultObjectProperty);
		GUE.Defaults.BindStatic(GUE.Properties.SoftObjectProperty, &DefaultObjectProperty);

		// Verse properties
		GUE.Defaults.BindStatic(GUE.Properties.VerseStringProperty, &DefaultVerseStringProperty);
		GUE.Defaults.BindStatic(GUE.Properties.VerseFunctionProperty, &DefaultVerseFunctionProperty);
		GUE.Defaults.BindStatic(GUE.Properties.VerseDynamicProperty, &DefaultProperty);
		GUE.Defaults.BindStatic(GUE.Properties.VerseClassProperty, &DefaultVerseClassProperty);
		GUE.Defaults.BindStatic(GUE.Properties.ReferenceProperty, &DefaultProperty);
	}

	~FNessBindingScope()
	{
		GUE.Defaults.Drop(InlineMulticast.BindId);

		// Base properties; with unique schemas for saving/loading
		GUE.Defaults.Drop(GUE.Properties.Property);
		GUE.Defaults.Drop(GUE.Properties.BoolProperty);
		GUE.Defaults.Drop(GUE.Properties.ByteProperty);
		GUE.Defaults.Drop(GUE.Properties.StructProperty);
		GUE.Defaults.Drop(GUE.Properties.ClassProperty);
		GUE.Defaults.Drop(GUE.Properties.ObjectPropertyBase);
		GUE.Defaults.Drop(GUE.Properties.InterfaceProperty);
		GUE.Defaults.Drop(GUE.Properties.SoftClassProperty);
		GUE.Defaults.Drop(GUE.Properties.DelegateProperty);
		GUE.Defaults.Drop(GUE.Properties.MulticastDelegateProperty);
		GUE.Defaults.Drop(GUE.Properties.FieldPathProperty);

		// MulticastDelegate properties; re-using FMulticastDelegatePropertyBinding with unique bind ids
		GUE.Defaults.Drop(GUE.Properties.MulticastInlineDelegateProperty);
		GUE.Defaults.Drop(GUE.Properties.MulticastSparseDelegateProperty);

		// Numeric properties
		GUE.Defaults.Drop(GUE.Properties.Int8Property);
		GUE.Defaults.Drop(GUE.Properties.IntProperty);
		GUE.Defaults.Drop(GUE.Properties.FloatProperty);
		GUE.Defaults.Drop(GUE.Properties.UInt64Property);
		GUE.Defaults.Drop(GUE.Properties.UInt32Property);
		GUE.Defaults.Drop(GUE.Properties.UInt16Property);
		GUE.Defaults.Drop(GUE.Properties.Int64Property);
		GUE.Defaults.Drop(GUE.Properties.Int16Property);
		GUE.Defaults.Drop(GUE.Properties.DoubleProperty);
		GUE.Defaults.Drop(GUE.Properties.NumericProperty);

		// Misc properties; re-using FPropertyBinding with unique bind ids
		GUE.Defaults.Drop(GUE.Properties.NameProperty);
		GUE.Defaults.Drop(GUE.Properties.StrProperty);
		GUE.Defaults.Drop(GUE.Properties.TextProperty);
		GUE.Defaults.Drop(GUE.Properties.Utf8StrProperty);
		GUE.Defaults.Drop(GUE.Properties.AnsiStrProperty);

		// Object reference properties; re-using FObjectPropertyBaseBinding with unique bind ids
		GUE.Defaults.Drop(GUE.Properties.ObjectProperty);
		GUE.Defaults.Drop(GUE.Properties.WeakObjectProperty);
		GUE.Defaults.Drop(GUE.Properties.LazyObjectProperty);
		GUE.Defaults.Drop(GUE.Properties.SoftObjectProperty);

		// Verse properties
		GUE.Defaults.Drop(GUE.Properties.VerseStringProperty);
		GUE.Defaults.Drop(GUE.Properties.VerseFunctionProperty);
		GUE.Defaults.Drop(GUE.Properties.VerseDynamicProperty);
		GUE.Defaults.Drop(GUE.Properties.VerseClassProperty);
		GUE.Defaults.Drop(GUE.Properties.ReferenceProperty);
	}

	TScopedStructBinding<FTransform, FDefaultRuntime> Transform;
	TScopedStructBinding<FGuid, FDefaultRuntime> Guid;
	TScopedStructBinding<FColor, FDefaultRuntime> Color;
	TScopedStructBinding<FLinearColor, FDefaultRuntime> LinearColor;
	TScopedStructBinding<FFieldPath, FDefaultRuntime> FieldPath{GUE.Structs.FieldPath};
	TScopedStructBinding<FScriptDelegate, FDefaultRuntime> Delegate{GUE.Structs.Delegate};
	TScopedStructBinding<FInstancedStruct, FDefaultRuntime> InstancedStruct{GUE.Structs.InstancedStruct};
	TScopedStructBinding<FInstancedStructContainer, FDefaultRuntime> InstancedStructContainer{GUE.Structs.InstancedStructContainer};
	TScopedStructBinding<FInstancedStructContainerItem, FDefaultRuntime, FInstancedStructContainerItemBinding> InstancedStructContainerItem{GUE.Structs.InstancedStructContainerItem};
	TScopedStructBinding<FStructChildProperty, FDefaultRuntime, FStructChildPropertyBinding> StructChildProperty;
	TScopedStructBinding<FPropertyBagContainerTypes, FDefaultRuntime> PropertyBagContainerTypes{GUE.Structs.PropertyBagContainerTypes};
	TScopedStructBinding<FPropertyBagMeta, FDefaultRuntime> PropertyBagMeta{GUE.Structs.PropertyBagMeta};
	// MulticastDelegate declaration is shared with MulticastSparseDelegate
	TScopedStructBinding<FMulticastScriptDelegate, FDefaultRuntime> InlineMulticast{FSplitStructId{GUE.Structs.MulticastInlineDelegate, GUE.Structs.MulticastDelegate}};

	// FText: a top-level binding at GUE.Structs.Text saving one dynamic-struct payload, dispatched to one of the per-kind bindings below.
	TScopedEnumDeclaration<ERoundingMode, EEnumMode::Flat, FDefaultRuntime> RoundingMode;
	TScopedStructBinding<FNumberFormattingOptions, FDefaultRuntime> NumberFormattingOptions;
	TScopedStructBinding<FText, FDefaultRuntime> Text{GUE.Structs.Text};
	TScopedStructBinding<FTextId, FDefaultRuntime> TextId;
	TScopedStructBinding<FTextFormat, FDefaultRuntime> TextFormat;
	TScopedStructBinding<FFormatArgumentValue, FDefaultRuntime> FormatArgumentValue;
	TScopedStructBinding<FTextNamedFormatBinding::FTextArgumentPair, FDefaultRuntime, TPairBinding<FString, FFormatArgumentValue>> TextArgumentPair;
	TScopedStructBinding<FText, FDefaultRuntime, FTextInvariantBinding> TextInvariant;
	TScopedStructBinding<FText, FDefaultRuntime, FTextLocalizedBinding> TextLocalized;
	TScopedStructBinding<FText, FDefaultRuntime, FTextStringTableBinding> TextStringTable;
	TScopedStructBinding<FText, FDefaultRuntime, FTextNamedFormatBinding> TextNamedFormat;
	TScopedStructBinding<FText, FDefaultRuntime, FTextOrderedFormatBinding> TextOrderedFormat;
	TScopedStructBinding<FText, FDefaultRuntime, FTextAsNumberBinding> TextAsNumber;
	TScopedStructBinding<FText, FDefaultRuntime, FTextAsPercentBinding> TextAsPercent;
	TScopedStructBinding<FText, FDefaultRuntime, FTextAsCurrencyBinding> TextAsCurrency;
	TScopedStructBinding<FText, FDefaultRuntime, FTextAsDateBinding> TextAsDate;
	TScopedStructBinding<FText, FDefaultRuntime, FTextAsTimeBinding> TextAsTime;
	TScopedStructBinding<FText, FDefaultRuntime, FTextAsDateTimeBinding> TextAsDateTime;
	TScopedStructBinding<FText, FDefaultRuntime, FTextTransformBinding> TextTransform;

	TScopedEnumDeclaration<EClassFlags, EEnumMode::Flag, FDefaultRuntime> ClassFlags;
	TScopedEnumDeclaration<EFunctionFlags, EEnumMode::Flag, FDefaultRuntime> FunctionFlags;
	TScopedEnumDeclaration<EStructFlags, EEnumMode::Flag, FDefaultRuntime> StructFlags;
	TScopedEnumDeclaration<EPropertyFlags, EEnumMode::Flag, FDefaultRuntime> PropertyFlags;
	TScopedEnumDeclaration<UEnum::ECppForm, EEnumMode::Flat, FDefaultRuntime> EnumCppForms;
	TScopedEnumDeclaration<UEnum::EUnderlyingType, EEnumMode::Flat, FDefaultRuntime> EnumUnderlyingTypes;

	TScopedStructBinding<UStruct, FDefaultRuntime> Struct{GUE.Structs.Struct};
	TScopedStructBinding<UClass, FDefaultRuntime> Class{GUE.Structs.Class};
	TScopedStructBinding<UFunction, FDefaultRuntime> Function{GUE.Structs.Function};
	TScopedStructBinding<UScriptStruct, FDefaultRuntime> ScriptStruct{GUE.Structs.ScriptStruct};
	TScopedStructBinding<UEnum, FDefaultRuntime> Enum{GUE.Structs.Enum};
	TScopedStructBinding<UUserDefinedStruct, FDefaultRuntime, FUserDefinedStructDefaultInstanceBinding> UserDefinedStructDefaultInstance{GUE.Structs.UserDefinedStructDefaultInstance};
	TScopedStructBinding<UClass, FDefaultRuntime, FClassDefaultInstanceBinding> ClassDefaultInstance{GUE.Structs.ClassDefaultInstance};
	TScopedStructBinding<FImplementedInterface, FDefaultRuntime> ImplementedInterface;
	TScopedStructBinding<TPair<FName, FString>, FDefaultRuntime> NameStringPair;
	TScopedStructBinding<TPair<FName, int64>, FDefaultRuntime> NameInt64Pair;
	TScopedStructBinding<TPair<FName, FText>, FDefaultRuntime> NameTextPair;

	// Base properties; with unique schemas for saving/loading
	TScopedStructBinding<FProperty, FDefaultRuntime, FPropertyBinding> Property{GUE.Properties.Property};
	TScopedStructBinding<FBoolProperty, FDefaultRuntime, FBoolPropertyBinding> BoolProperty{GUE.Properties.BoolProperty};
	TScopedStructBinding<FByteProperty, FDefaultRuntime, FBytePropertyBinding> ByteProperty{GUE.Properties.ByteProperty};
	TScopedStructBinding<FStructProperty, FDefaultRuntime, FStructPropertyBinding> StructProperty{GUE.Properties.StructProperty};
	TScopedStructBinding<FClassProperty, FDefaultRuntime, FClassPropertyBinding> ClassProperty{GUE.Properties.ClassProperty};
	TScopedStructBinding<FObjectPropertyBase, FDefaultRuntime, FObjectPropertyBaseBinding> ObjectPropertyBase{GUE.Properties.ObjectPropertyBase};
	TScopedStructBinding<FInterfaceProperty, FDefaultRuntime, FInterfacePropertyBinding> InterfaceProperty{ GUE.Properties.InterfaceProperty };
	TScopedStructBinding<FSoftClassProperty, FDefaultRuntime, FSoftClassPropertyBinding> SoftClassProperty{GUE.Properties.SoftClassProperty};
	TScopedStructBinding<FDelegateProperty, FDefaultRuntime, FDelegatePropertyBinding> DelegateProperty{GUE.Properties.DelegateProperty};
	TScopedStructBinding<FMulticastDelegateProperty, FDefaultRuntime, FMulticastDelegatePropertyBinding> MulticastDelegateProperty{GUE.Properties.MulticastDelegateProperty};
	TScopedStructBinding<FFieldPathProperty, FDefaultRuntime, FFieldPathPropertyBinding> FieldPathProperty{GUE.Properties.FieldPathProperty};

	// MulticastDelegate properties; re-using FMulticastDelegatePropertyBinding with unique bind ids
	TScopedStructBinding<FMulticastInlineDelegateProperty, FDefaultRuntime, FMulticastDelegatePropertyBinding> MulticastInlineDelegateProperty{GUE.Properties.MulticastInlineDelegateProperty};
	TScopedStructBinding<FMulticastSparseDelegateProperty, FDefaultRuntime, FMulticastDelegatePropertyBinding> MulticastSparseDelegateProperty{GUE.Properties.MulticastSparseDelegateProperty};

	// Numeric properties; re-using FPropertyBinding with unique bind ids
	TScopedStructBinding<FInt8Property, FDefaultRuntime, FPropertyBinding> Int8Property{GUE.Properties.Int8Property};
	TScopedStructBinding<FIntProperty, FDefaultRuntime, FPropertyBinding> IntProperty{GUE.Properties.IntProperty};
	TScopedStructBinding<FFloatProperty, FDefaultRuntime, FPropertyBinding> FloatProperty{GUE.Properties.FloatProperty};
	TScopedStructBinding<FUInt64Property, FDefaultRuntime, FPropertyBinding> UInt64Property{GUE.Properties.UInt64Property};
	TScopedStructBinding<FUInt32Property, FDefaultRuntime, FPropertyBinding> UInt32Property{GUE.Properties.UInt32Property};
	TScopedStructBinding<FUInt16Property, FDefaultRuntime, FPropertyBinding> UInt16Property{GUE.Properties.UInt16Property};
	TScopedStructBinding<FInt64Property, FDefaultRuntime, FPropertyBinding> Int64Property{GUE.Properties.Int64Property};
	TScopedStructBinding<FInt16Property, FDefaultRuntime, FPropertyBinding> Int16Property{GUE.Properties.Int16Property};
	TScopedStructBinding<FDoubleProperty, FDefaultRuntime, FPropertyBinding> DoubleProperty{GUE.Properties.DoubleProperty};

	// Misc properties; re-using FPropertyBinding with unique bind ids
	TScopedStructBinding<FNameProperty, FDefaultRuntime, FPropertyBinding> NameProperty{GUE.Properties.NameProperty};
	TScopedStructBinding<FStrProperty, FDefaultRuntime, FPropertyBinding> StrProperty{GUE.Properties.StrProperty};
	TScopedStructBinding<FTextProperty, FDefaultRuntime, FPropertyBinding> TextProperty{GUE.Properties.TextProperty};
	TScopedStructBinding<FUtf8StrProperty, FDefaultRuntime, FPropertyBinding> Utf8StrProperty{GUE.Properties.Utf8StrProperty};
	TScopedStructBinding<FAnsiStrProperty, FDefaultRuntime, FPropertyBinding> AnsiStrProperty{GUE.Properties.AnsiStrProperty};

	// Object reference properties; re-using FObjectPropertyBaseBinding with unique bind ids
	TScopedStructBinding<FObjectProperty, FDefaultRuntime, FObjectPropertyBaseBinding> ObjectProperty{GUE.Properties.ObjectProperty};
	TScopedStructBinding<FWeakObjectProperty, FDefaultRuntime, FObjectPropertyBaseBinding> WeakObjectProperty{GUE.Properties.WeakObjectProperty};
	TScopedStructBinding<FLazyObjectProperty, FDefaultRuntime, FObjectPropertyBaseBinding> LazyObjectProperty{GUE.Properties.LazyObjectProperty};
	TScopedStructBinding<FSoftObjectProperty, FDefaultRuntime, FObjectPropertyBaseBinding> SoftObjectProperty{GUE.Properties.SoftObjectProperty};

	// Verse properties; FReferenceProperty (in Solaris) and FVerseDynamicProperty (in CoreUObject) add no serialized members to FProperty
	TScopedStructBinding<FVerseStringProperty, FDefaultRuntime, FVerseStringPropertyBinding> VerseStringProperty{GUE.Properties.VerseStringProperty};
	TScopedStructBinding<FVerseFunctionProperty, FDefaultRuntime, FVerseFunctionPropertyBinding> VerseFunctionProperty{GUE.Properties.VerseFunctionProperty};
	TScopedStructBinding<FVerseDynamicProperty, FDefaultRuntime, FPropertyBinding> VerseDynamicProperty{GUE.Properties.VerseDynamicProperty};
	TScopedStructBinding<FVerseClassProperty, FDefaultRuntime, FVerseClassPropertyBinding> VerseClassProperty{GUE.Properties.VerseClassProperty};
	TScopedStructBinding<FProperty, FDefaultRuntime, FPropertyBinding> ReferenceProperty{GUE.Properties.ReferenceProperty};
};

static TUniquePtr<FNessBindingScope> BindingScopePtr = nullptr;
static TUniquePtr<DbgVis::FIdScope> DebugIdScopePtr = nullptr;

void DispatchDefaultBinds()
{
	if (BindingScopePtr)
	{
		BindingScopePtr->DispatchDefaultBinds();
	}
}

void SchemaBindPendingDataDefinedTypes(bool bBindDefaults)
{
	if (BindingScopePtr)
	{
		BindingScopePtr->SchemaBindPendingDataDefinedTypes(bBindDefaults);
	}
}

void NotifyTypeRegistered(const UField* Field)
{
	if (BindingScopePtr)
	{
		BindingScopePtr->OnTypeRegistered(Field);
	}
}

void NotifyTypeUnregistered(const UField* Field)
{
	if (BindingScopePtr)
	{
		BindingScopePtr->OnTypeUnregistered(Field);
	}
}

} // namespace UE::Ness

class FNessUObjectModule final
	: public IModuleInterface
{
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

IMPLEMENT_MODULE(FNessUObjectModule, NessUObject);

void FNessUObjectModule::StartupModule()
{
	using namespace UE::Ness;

	EBindMode BindMode = GetBindModeFromCommandLine();
	EBatchType BatchType = GetBatchTypeFromCommandLine();

	if (BindMode == EBindMode::None)
	{
		UE_LOGFMT(LogNessUObject, Log, "Ness is disabled (BindMode={BindMode}, BatchType={BatchType}).", uint8(BindMode), uint8(BatchType));
		return;
	}

	UE_LOGFMT(LogNessUObject, Display,
		"Ness is enabled with automatic binding registration on module loads (BindMode={BindMode}, BatchType={BatchType}).",
		uint8(BindMode), uint8(BatchType));
	DebugIdScopePtr = MakeUnique<DbgVis::FIdScope>(GUE.Names, "SensName");
	BindingScopePtr = MakeUnique<FNessBindingScope>();

	InitBatchedProperties();
	SetPropertyBindMode(BindMode);

	PatchUeLoadSaveSettings();

#if UE_WITH_NESS
	SetEngineHooks(IsHookingEditor(), IsRunningResaveCommandlet());
#endif
}

void FNessUObjectModule::ShutdownModule()
{
	using namespace UE::Ness;

	BindingScopePtr.Reset();
	DebugIdScopePtr.Reset();
}
