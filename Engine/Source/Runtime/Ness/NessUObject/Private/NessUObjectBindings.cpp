// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessUObjectBindingsInternal.h"
#include "NessFTextBindings.h"
#include "NessPropertyBindingFactories.h"
#include "NessRoundtripTest.h"
#include "NessUObjectHooks.h"
#include "NessUObjectMetaBindingsInternal.h"
#include "NessUObjectRuntime.h"
#include "NessUeCoreBindings.h"
#include "NessVisitMember.h"
#include "NessDiff.h"
#include "NessVisualize.h"
#include "NessRestoreOverridableInternal.h"
#include "NessSaveOverridableInternal.h"
#include "Algo/Compare.h"
#include "Algo/Find.h"
#include "Containers/PagedArray.h"
#include "HAL/IConsoleManager.h"
#include "Hash/xxhash.h"
#include "Logging/StructuredLog.h"
#include "Math/PreciseFP.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DefinePrivateMemberPtr.h"
#include "Misc/Parse.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "StructUtils/InstancedStructContainer.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/UserDefinedStruct.h"
#include "Templates/SharedPointer.h"
#include "Serialization/AsyncPackageLoader.h"
#include "Serialization/ArchiveSerializedPropertyChain.h"
#include "Templates/UniquePtr.h"
#include "UObject/AnsiStrProperty.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/FieldPathProperty.h"
#include "UObject/Object.h"
#include "UObject/ObjectHandle.h"
#include "UObject/ObjectResource.h"
#include "UObject/PropertyOptional.h"
#include "UObject/StrProperty.h"
#include "UObject/TextProperty.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UObjectThreadContext.h"
#include "UObject/UnrealType.h"
#include "UObject/Utf8StrProperty.h"
#include "UObject/VerseStringProperty.h"
#include "UObject/VerseValueProperty.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/OverriddenObjectsExternalHandler.h"
#include "VerseVM/VVMNativeString.h"


using FUnicastScriptDelegate = TScriptDelegate<FNotThreadSafeNotCheckedDelegateMode>;
using FMulticastInvocationList = TArray<FUnicastScriptDelegate>;
using FMulticastInvocationView = TConstArrayView<FUnicastScriptDelegate>;
using FDelegateBase = TDelegateAccessHandlerBase<FNotThreadSafeDelegateMode>;

// Temp hacks. Long-term either add FProperty getters for ctor/dtor/hash function pointers 
// and delegate APIs for non-intrusive serialization or integrate UE::Ness into Core/CoreUObject
UE_DEFINE_PRIVATE_MEMBER_PTR(void(void*) const, GInitPropertyValue, FProperty, InitializeValueInternal);
UE_DEFINE_PRIVATE_MEMBER_PTR(void(void*) const, GDestroyPropertyValue, FProperty, DestroyValueInternal);
UE_DEFINE_PRIVATE_MEMBER_PTR(uint32(const void*) const, GHashPropertyValue, FProperty, GetValueTypeHashInternal);
UE_DEFINE_PRIVATE_MEMBER_PTR(TArray<FName>, GFieldPathPath, FFieldPath, Path);
UE_DEFINE_PRIVATE_MEMBER_PTR(TWeakObjectPtr<UStruct>, GFieldPathOwner, FFieldPath, ResolvedOwner);
UE_DEFINE_PRIVATE_MEMBER_PTR(FWeakObjectPtr, GDelegateObject, FScriptDelegate, Object);
UE_DEFINE_PRIVATE_MEMBER_PTR(FName, GDelegateFunctionName, FScriptDelegate, FunctionName);
UE_DEFINE_PRIVATE_MEMBER_PTR(FWeakObjectPtr, GUnicastDelegateObject, FUnicastScriptDelegate, Object);
UE_DEFINE_PRIVATE_MEMBER_PTR(FName, GUnicastDelegateFunctionName, FUnicastScriptDelegate, FunctionName);
UE_DEFINE_PRIVATE_MEMBER_PTR(FMulticastInvocationList, GMulticastDelegateInvocationList, FMulticastScriptDelegate, InvocationList);
UE_DEFINE_PRIVATE_MEMBER_PTR(bool, GSparseDelegateIsBound, FSparseDelegate, bIsBound);

#if UE_DETECT_DELEGATES_RACE_CONDITIONS && 0
UE_DEFINE_PRIVATE_MEMBER_PTR(FMRSWRecursiveAccessDetector, GDelegateAccessDetector, FDelegateBase, AccessDetector);
struct FDelegateAccess : public FDelegateBase
{
	struct FReadScope : public FDelegateBase::FReadAccessScope
	{
		explicit FReadScope(const FDelegateBase& In) : FDelegateBase::FReadAccessScope(In.*GDelegateAccessDetector) {}
	};
	struct FWriteScope : public FDelegateBase::FWriteAccessScope
	{
		explicit FWriteScope(FDelegateBase& In) : FDelegateBase::FWriteAccessScope(In.*GDelegateAccessDetector) {}
	};
};
#else
struct FDelegateAccess
{
	struct FReadScope { FReadScope(const FDelegateBase& In) {} };
	using FWriteScope = FReadScope;
};
#endif // UE_DETECT_DELEGATES_RACE_CONDITIONS


DEFINE_LOG_CATEGORY(LogNessUObject);

namespace UE::Ness
{
	
////////////////////////////////////////////////////////////////////////////////////////////////

void			SetEngineHooks(bool bLoad, bool bSave);
EBatchType		GetBatchTypeFromCommandLine();
EBindMode		GetBindModeFromCommandLine();
bool			IsHookingEditor();
bool			IsNessCommandlineEnabled();
bool			IsRunningResaveCommandlet();

////////////////////////////////////////////////////////////////////////////////////////////////

inline ELeafWidth WidthOfEnum(const UEnum* Enum)
{
	using UnderlyingType = std::underlying_type_t<UEnum::EUnderlyingType>;
	static_assert(static_cast<UnderlyingType>(UEnum::EUnderlyingType::int8)   == 0);
	static_assert(static_cast<UnderlyingType>(UEnum::EUnderlyingType::int64)  == 3);
	static_assert(static_cast<UnderlyingType>(UEnum::EUnderlyingType::uint8)  == 4);
	static_assert(static_cast<UnderlyingType>(UEnum::EUnderlyingType::uint64) == 7);

	using enum ELeafWidth;
	static constexpr ELeafWidth Widths[8] = { B8, B16, B32, B64, B8, B16, B32, B64 };
	UnderlyingType Value = static_cast<UnderlyingType>(Enum->GetUnderlyingType());
	check(0 <= Value && Value < 8);
	return Widths[Value];
}

inline bool IsSigned(const UEnum* Enum)
{
	return Enum->GetUnderlyingType() < UEnum::EUnderlyingType::uint8;
}

////////////////////////////////////////////////////////////////////////////////////////////////

struct FDefaultStruct
{
	UScriptStruct::ICppStructOps&		Ops;
	alignas(16) uint8					Instance[0];
};

static FDefaultStruct* NewDefaultStruct(UScriptStruct::ICppStructOps& Ops)
{
	check(Ops.GetAlignment() <= 16);
	uint32 Size = sizeof(FDefaultStruct) + Ops.GetSize();
	FDefaultStruct Header = {Ops};
	FDefaultStruct* Out = new (FMemory::MallocZeroed(Size)) FDefaultStruct(Header);
	FUObjectThreadContext& ThreadContext = FUObjectThreadContext::Get();
	ThreadContext.IsInConstructor++; // Hack: FWaterBrushActorDefaults is doing ConstructorHelpers::FObjectFinder<UCurveFloat>
	Ops.Construct(Out->Instance);
	ThreadContext.IsInConstructor--;
	check(ThreadContext.IsInConstructor >= 0);
	return Out;
}

inline void	DeleteDefaultStruct(uint8* Instance)
{
	FDefaultStruct* Struct = reinterpret_cast<FDefaultStruct*>(Instance - offsetof(FDefaultStruct, Instance));
	if (Struct->Ops.HasDestructor())
	{
		Struct->Ops.Destruct(Instance);
	}
	FMemory::Free(Struct);
}

static constexpr uint64			DefaultInstanceStaticMask = 1;
inline FDefaultInstance			MakeStaticInstance(const void* Static)			{ return { reinterpret_cast<uint64>(Static) | DefaultInstanceStaticMask }; }
inline FDefaultInstance			MakeDefaultInstance(FDefaultStruct* Default)	{ return { reinterpret_cast<uint64>(Default->Instance) }; }
inline uint8*					GetInstance(FDefaultInstance Instance)			{ return reinterpret_cast<uint8*>(Instance.Ptr & ~DefaultInstanceStaticMask); }
inline void						DeleteInstance(FDefaultInstance Instance)
{
	if (!(Instance.Ptr & DefaultInstanceStaticMask))
	{
		DeleteDefaultStruct(reinterpret_cast<uint8*>(Instance.Ptr));
	}
}

static void ReserveZeroes(/* in-out */ FMutableMemoryView& Zeroes, SIZE_T Size, uint32 Alignment)
{
	Size +=  FMath::Max<int32>(0, Alignment - 16);
	Size = Align(Size, 4096);
	if (Zeroes.GetSize() < Size)
	{
		FMemory::Free(Zeroes.GetData());
		Zeroes = FMutableMemoryView(FMemory::MallocZeroed(Size, 16), Size);
	}
}

FDefaultStructs::~FDefaultStructs()
{
	for (TPair<FBindId, FDefaultInstance> Instance : Instances)
	{
		DeleteInstance(Instance.Value);
	}
}

inline bool Flip(FBitReference Bit)
{
	Bit = !Bit;
	return Bit;
}

void FDefaultStructs::ReserveFlags(uint32 Idx)
{
	if (Idx >= static_cast<uint32>(Instanced.Num()))
	{
		Instanced.SetNum(FMath::RoundUpToPowerOfTwo(Idx + 1), false);
		Bound.SetNum(Instanced.Num(), false);
	}
}

void FDefaultStructs::Bind(FBindId Id, const UScriptStruct* Struct)
{
	const EStructFlags Flags = Struct->StructFlags;
	const SIZE_T Size = Struct->GetStructureSize();
	const uint32 Alignment = Struct->GetMinAlignment();
	UScriptStruct::ICppStructOps* Ops = Struct->GetCppStructOps();

	ReserveFlags(Id.Idx);
	verifyf(Flip(Bound[Id.Idx]), TEXT("'%s' already bound"), *GUE.Debug.Print(Id));

	if (const UUserDefinedStruct* UserStruct = Cast<UUserDefinedStruct>(Struct))
	{
		const void* DefaultInstance = UserStruct->GetDefaultInstance();
		check(DefaultInstance);
		if (FMemory::MemIsZero(DefaultInstance, Size))
		{
			ReserveZeroes(Zeroes, Size, Alignment);
		}
		else
		{
			Instanced[Id.Idx] = true;
			Instances.Emplace(Id, MakeStaticInstance(DefaultInstance));
		}
	}
	else if (!!(Flags & STRUCT_ZeroConstructor) || Ops == nullptr)
	{
		ReserveZeroes(Zeroes, Size, Alignment);
	}
	else
	{
		check(Ops->GetSize() == Size);
		FDefaultStruct* Default = NewDefaultStruct(*Ops);
		if (FMemory::MemIsZero(Default->Instance, Size))
		{
			DeleteDefaultStruct(Default->Instance);
			ReserveZeroes(Zeroes, Size, Alignment);
		}
		else
		{
			Instanced[Id.Idx] = true;
			Instances.Add(Id, MakeDefaultInstance(Default));
		}
	}
}

void FDefaultStructs::BindZeroes(FBindId Id, SIZE_T Size, uint32 Alignment)
{
	ReserveFlags(Id.Idx);
	verifyf(Flip(Bound[Id.Idx]), TEXT("'%s' already bound"), *GUE.Debug.Print(Id));
	ReserveZeroes(Zeroes, Size, Alignment);
}

void FDefaultStructs::BindStatic(FBindId Id, const void* Struct)
{
	ReserveFlags(Id.Idx);
	verifyf(Flip(Bound[Id.Idx]), TEXT("'%s' already bound"), *GUE.Debug.Print(Id));
	check(!Instanced[Id.Idx]);
	check(GetInstance(MakeStaticInstance(Struct)) == Struct);

	Instanced[Id.Idx] = true;
	Instances.Add(Id, MakeStaticInstance(Struct));
}

void FDefaultStructs::Drop(FBindId Id)
{
	verifyf(!Flip(Bound[Id.Idx]), TEXT("'%s' isn't bound"), *GUE.Debug.Print(Id));
	if (Instanced[Id.Idx])
	{
		Instanced[Id.Idx] = false;
		DeleteInstance(Instances.FindAndRemoveChecked(Id));
	}
}

const void* FDefaultStructs::Find(FBindId Id)
{
	if (Id.Idx < static_cast<uint32>(Bound.Num()) && Bound[Id.Idx])
	{
		return Instanced[Id.Idx] ? GetInstance(Instances.FindChecked(Id)) : Zeroes.GetData(); 
	}
	static TSet<FBindId> MissingDefaults;
	if (!MissingDefaults.Contains(Id))
	{
		UE_LOGFMT(LogNessUObject, Display, "'{Struct}' lacks default", *GUE.Debug.Print(Id));
		MissingDefaults.Add(Id);
	}
	return nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////

FCommonScopeIds::FCommonScopeIds(TIdIndexer<FSensitiveName>& Names)
: CoreUObject(				Names.MakeScope("/Script/CoreUObject"))
, Engine(					Names.MakeScope("/Script/Engine"))
, VerseNative(				Names.MakeScope("/Script/VerseNative"))
{}

FCommonTypenameIds::FCommonTypenameIds(TIdIndexer<FSensitiveName>& Names)
: Optional(					Names.NameType("Optional"))
, Map(						Names.NameType("Map"))
, Set(						Names.NameType("Set"))
, Pair(						Names.NameType("Pair"))
, LeafArray(				Names.NameType("LeafArray"))
, TrivialArray(				Names.NameType("TrivialArray"))
, NonTrivialArray(			Names.NameType("NonTrivialArray"))
, StaticArray(				Names.NameType("StaticArray"))
, TrivialOptional(			Names.NameType("TrivialOptional"))
, IntrusiveOptional(		Names.NameType("IntrusiveOptional"))
, NonIntrusiveOptional(		Names.NameType("NonIntrusiveOptional"))
, String(					Names.NameType("String"))
, Utf8String(				Names.NameType("Utf8String"))
, AnsiString(				Names.NameType("AnsiString"))
, VerseString(				Names.NameType("VerseString"))
{}

FCommonEnumIds::FCommonEnumIds(const FCommonScopeIds& Scopes, TIdIndexer<FSensitiveName>& Names)
: PixelFormat(Names.IndexEnum({Scopes.CoreUObject, Names.MakeTypename("PixelFormat")}))
{}

FCommonPropertyStructIds::FCommonPropertyStructIds(const FCommonScopeIds& Scopes, TIdIndexer<FSensitiveName>& Names)
: Property(								Names.IndexStruct({NoId, Names.MakeTypename("Property")}))
, Int8Property(							Names.IndexStruct({NoId, Names.MakeTypename("Int8Property")}))
, ByteProperty(							Names.IndexStruct({NoId, Names.MakeTypename("ByteProperty")}))
, IntProperty(							Names.IndexStruct({NoId, Names.MakeTypename("IntProperty")}))
, FloatProperty(						Names.IndexStruct({NoId, Names.MakeTypename("FloatProperty")}))
, UInt64Property(						Names.IndexStruct({NoId, Names.MakeTypename("UInt64Property")}))
, ClassProperty(						Names.IndexStruct({NoId, Names.MakeTypename("ClassProperty")}))
, UInt32Property(						Names.IndexStruct({NoId, Names.MakeTypename("UInt32Property")}))
, InterfaceProperty(					Names.IndexStruct({NoId, Names.MakeTypename("InterfaceProperty")}))
, NameProperty(							Names.IndexStruct({NoId, Names.MakeTypename("NameProperty")}))
, StrProperty(							Names.IndexStruct({NoId, Names.MakeTypename("StrProperty")}))
, ObjectProperty(						Names.IndexStruct({NoId, Names.MakeTypename("ObjectProperty")}))
, BoolProperty(							Names.IndexStruct({NoId, Names.MakeTypename("BoolProperty")}))
, UInt16Property(						Names.IndexStruct({NoId, Names.MakeTypename("UInt16Property")}))
, StructProperty(						Names.IndexStruct({NoId, Names.MakeTypename("StructProperty")}))
, ArrayProperty(						Names.IndexStruct({NoId, Names.MakeTypename("ArrayProperty")}))
, Int64Property(						Names.IndexStruct({NoId, Names.MakeTypename("Int64Property")}))
, DelegateProperty(						Names.IndexStruct({NoId, Names.MakeTypename("DelegateProperty")}))
, NumericProperty(						Names.IndexStruct({NoId, Names.MakeTypename("NumericProperty")}))
, MulticastDelegateProperty(			Names.IndexStruct({NoId, Names.MakeTypename("MulticastDelegateProperty")}))
, ObjectPropertyBase(					Names.IndexStruct({NoId, Names.MakeTypename("ObjectPropertyBase")}))
, WeakObjectProperty(					Names.IndexStruct({NoId, Names.MakeTypename("WeakObjectProperty")}))
, LazyObjectProperty(					Names.IndexStruct({NoId, Names.MakeTypename("LazyObjectProperty")}))
, SoftObjectProperty(					Names.IndexStruct({NoId, Names.MakeTypename("SoftObjectProperty")}))
, TextProperty(							Names.IndexStruct({NoId, Names.MakeTypename("TextProperty")}))
, Int16Property(						Names.IndexStruct({NoId, Names.MakeTypename("Int16Property")}))
, DoubleProperty(						Names.IndexStruct({NoId, Names.MakeTypename("DoubleProperty")}))
, SoftClassProperty(					Names.IndexStruct({NoId, Names.MakeTypename("SoftClassProperty")}))
, MapProperty(							Names.IndexStruct({NoId, Names.MakeTypename("MapProperty")}))
, SetProperty(							Names.IndexStruct({NoId, Names.MakeTypename("SetProperty")}))
, EnumProperty(							Names.IndexStruct({NoId, Names.MakeTypename("EnumProperty")}))
, MulticastInlineDelegateProperty(		Names.IndexStruct({NoId, Names.MakeTypename("MulticastInlineDelegateProperty")}))
, MulticastSparseDelegateProperty(		Names.IndexStruct({NoId, Names.MakeTypename("MulticastSparseDelegateProperty")}))
, FieldPathProperty(					Names.IndexStruct({NoId, Names.MakeTypename("FieldPathProperty")}))
, OptionalProperty(						Names.IndexStruct({NoId, Names.MakeTypename("OptionalProperty")}))
, Utf8StrProperty(						Names.IndexStruct({NoId, Names.MakeTypename("Utf8StrProperty")}))
, AnsiStrProperty(						Names.IndexStruct({NoId, Names.MakeTypename("AnsiStrProperty")}))
, PrimitiveIds()
{
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FInt8Property))]						= Int8Property;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FByteProperty))]						= ByteProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FIntProperty))]						= IntProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FFloatProperty))]						= FloatProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FUInt64Property))]					= UInt64Property;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FClassProperty))]						= ClassProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FUInt32Property))]					= UInt32Property;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FInterfaceProperty))]					= InterfaceProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FNameProperty))]						= NameProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FStrProperty))]						= StrProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FObjectProperty))]					= ObjectProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FBoolProperty))]						= BoolProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FUInt16Property))]					= UInt16Property;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FStructProperty))]					= StructProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FInt64Property))]						= Int64Property;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FDelegateProperty))]					= DelegateProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FMulticastDelegateProperty))]			= MulticastDelegateProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FWeakObjectProperty))]				= WeakObjectProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FLazyObjectProperty))]				= LazyObjectProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FSoftObjectProperty))]				= SoftObjectProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FTextProperty))]						= TextProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FInt16Property))]						= Int16Property;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FDoubleProperty))]					= DoubleProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FSoftClassProperty))]					= SoftClassProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FMulticastInlineDelegateProperty))]	= MulticastInlineDelegateProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FMulticastSparseDelegateProperty))]	= MulticastSparseDelegateProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FFieldPathProperty))]					= FieldPathProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FLargeWorldCoordinatesRealProperty))]	= DoubleProperty; // FLargeWorldCoordinatesRealProperty is just an alias
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FUtf8StrProperty))]					= Utf8StrProperty;
	PrimitiveIds[static_cast<int32>(FMath::CountTrailingZeros64(CASTCLASS_FAnsiStrProperty))]					= AnsiStrProperty;
}

FCommonStructIds::FCommonStructIds(const FCommonScopeIds& Scopes, TIdIndexer<FSensitiveName>& Names)
: Name(						Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("Name")}))
, Text(						Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("Text")}))
, Guid(						Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("Guid")}))
, FieldPath(				Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("FieldPath")}))
, Struct(					Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("Struct")}))
, Class(					Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("Class")}))
, Function(					Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("Function")}))
, ScriptStruct(				Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("ScriptStruct")}))
, UserDefinedStruct(		Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("UserDefinedStruct")}))
, Enum(						Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("Enum")}))
, SoftObjectPath(			Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("SoftObjectPath")}))
, ClassPtr(					Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("ClassPtr")}))
, ObjectPtr(				Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("ObjectPtr")}))
, WeakObjectPtr(			Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("WeakObjectPtr")}))
, LazyObjectPtr(			Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("LazyObjectPtr")}))
, SoftObjectPtr(			Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("SoftObjectPtr")}))
, ScriptInterface(			Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("ScriptInterface")}))
, Delegate(					Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("Delegate")}))
, MulticastDelegate(		Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("MulticastDelegate")}))
, MulticastInlineDelegate(	Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("MulticastInlineDelegate")}))
, MulticastSparseDelegate(	Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("MulticastSparseDelegate")}))
, PropertyBag(				Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("PropertyBag")}))
, PropertyBagContainerTypes(Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("PropertyBagContainerTypes")}))
, PropertyBagMeta(			Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("PropertyBagMeta")}))
, InstancedStructTypeHandle(Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("InstancedStructTypeHandle")}))
, InstancedStruct(			Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("InstancedStruct")}))
, InstancedStructContainer(	Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("InstancedStructContainer")}))
, InstancedPropertyBag(		Names.IndexStruct({Scopes.CoreUObject, Names.MakeTypename("InstancedPropertyBag")}))
{}

FCommonMemberIds::FCommonMemberIds(TIdIndexer<FSensitiveName>& Names)
: Key(						Names.NameMember("Key"))
, Value(					Names.NameMember("Value"))
, Assign(					Names.NameMember("Assign"))
, Remove(					Names.NameMember("Remove"))
, Insert(					Names.NameMember("Insert"))
, Modify(					Names.NameMember("Modify"))
, Id(						Names.NameMember("Id"))
, Object(					Names.NameMember("Object"))
, Function(					Names.NameMember("Function"))
, Invocations(				Names.NameMember("Invocations"))
, Path(						Names.NameMember("Path"))
, Owner(					Names.NameMember("Owner"))
, Items(					Names.NameMember("Items"))
, DefaultStructInstance(	Names.NameMember("DefaultStructInstance"))
, ClassDefaultObject(		Names.NameMember("ClassDefaultObject"))
, Numerator(				Names.NameMember("Numerator"))
, Denominator(				Names.NameMember("Denominator"))
, Type(						Names.NameMember("Type"))
, Params(					Names.NameMember("Params"))
{}

FVersePrimitiveIds::FVersePrimitiveIds(const FCommonScopeIds& Scopes, TIdIndexer<FSensitiveName>& Names)
: Dynamic(					Names.IndexStruct({ Scopes.CoreUObject, Names.MakeTypename("DynamicallyTypedValue") }))
, Logic(					Names.IndexStruct({ Scopes.VerseNative, Names.MakeTypename("Logic") }))
, Float(					Names.IndexStruct({ Scopes.VerseNative, Names.MakeTypename("Float") }))
, Char8(					Names.IndexStruct({ Scopes.VerseNative, Names.MakeTypename("Char8") }))
, Char32(					Names.IndexStruct({ Scopes.VerseNative, Names.MakeTypename("Char32") }))
, Int64(					Names.IndexStruct({ Scopes.VerseNative, Names.MakeTypename("Int64") }))
, Rational(					Names.IndexStruct({ Scopes.CoreUObject, Names.MakeTypename("VerseRational") }))
, String(					Names.IndexStruct({ Scopes.VerseNative, Names.MakeTypename("String") }))
// The native FVerseFunction, not the reflected UVerseFunction.
, Function(					Names.IndexStruct({ NoId,				Names.MakeTypename("VerseFunction") }))
, ReferencePropertyValue(	Names.IndexStruct({ Scopes.CoreUObject, Names.MakeTypename("ReferencePropertyValue") }))
{}

////////////////////////////////////////////////////////////////////////////////////////////////

using FReverseDependencies = TMap<FBindId, TSet<FBindId>>;

struct FStructSupport
{
	FStructSupport();

	void					ClassifyBoundStruct(FBindId Id, const UStruct* Struct, const TSet<FBindId>& Dependencies, FReverseDependencies* ReverseDependencies);
	void					ComputeUnsupportedStructs(const FReverseDependencies& ReverseDependencies);

	bool					IsUnsupported(FBindId Id) const		{ return UnsupportedStructs.Contains(Id); }
	const TSet<FBindId>*	FindUnsupported(FBindId Id) const	{ return UnsupportedStructs.Find(Id); }

private:
	bool					IsExplicitlySupported(const UScriptStruct* Struct) const;
	bool					HasUnsupportedSerializer(const UScriptStruct* Struct) const;
	void					ComputeUnsupportedStruct(FBindId Id, const TSet<FBindId>& DirectDependencies);

	// Custom-serialize structs allowed anyway: their serializer is schema-faithful, or Ness custom-binds them.
	TSet<FName>						AllowedStructs;
	// Struct bind id -> set of unsupported struct bind ids it transitively contains.
	TMap<FBindId, TSet<FBindId>>	UnsupportedStructs;
};

////////////////////////////////////////////////////////////////////////////////////////////////

FGlobals::FGlobals()
: Enums(FDebugIds(Names))
, Schemas(FDebugIds(Names))
, Metadatas(FDebugIds(Names))
, Customs(FDebugIds(Names))
, Scopes(Names)
, EnumIds(Scopes, Names)
, Structs(Scopes, Names)
, Properties(Scopes, Names)
, Typenames(Names)
, Members(Names)
, VersePrimitiveIds(Scopes, Names)
, Debug(Names)
, Factories(MakeUnique<FPropertyBindingFactories>())
, StructSupport(MakeUnique<FStructSupport>())
{}

FGlobals::~FGlobals() = default;

FGlobals GUE;

////////////////////////////////////////////////////////////////////////////////////////////////

static constexpr uint64 LeafMask =			CASTCLASS_FNumericProperty | CASTCLASS_FEnumProperty| CASTCLASS_FBoolProperty;
static constexpr uint64 IntSMask =			CASTCLASS_FInt8Property | CASTCLASS_FInt16Property | CASTCLASS_FIntProperty | CASTCLASS_FInt64Property;
static constexpr uint64 IntUMask =			CASTCLASS_FByteProperty | CASTCLASS_FUInt16Property | CASTCLASS_FUInt32Property | CASTCLASS_FUInt64Property;
static constexpr uint64 ContainerMask =		CASTCLASS_FArrayProperty | CASTCLASS_FSetProperty | CASTCLASS_FMapProperty  | CASTCLASS_FOptionalProperty;
static constexpr uint64 StringMask =		CASTCLASS_FStrProperty | CASTCLASS_FUtf8StrProperty | CASTCLASS_FAnsiStrProperty | CASTCLASS_FVerseStringProperty;
static constexpr uint64 CommonStructMask =	CASTCLASS_FNameProperty | CASTCLASS_FTextProperty |  CASTCLASS_FFieldPathProperty | CASTCLASS_FClassProperty |
											CASTCLASS_FObjectProperty | CASTCLASS_FWeakObjectProperty | CASTCLASS_FSoftObjectProperty | CASTCLASS_FLazyObjectProperty |
											CASTCLASS_FDelegateProperty | CASTCLASS_FMulticastInlineDelegateProperty;
static constexpr uint64 MiscMask =			CASTCLASS_FMulticastSparseDelegateProperty | CASTCLASS_FInterfaceProperty;

static FBindId FlagsToCommonBindId(uint64 MaskedCastFlags)
{
	switch (MaskedCastFlags)
	{
		case CASTCLASS_FNameProperty:								return GUE.Structs.Name;
		case CASTCLASS_FClassProperty | CASTCLASS_FObjectProperty:	return GUE.Structs.ClassPtr;
		case CASTCLASS_FObjectProperty:								return GUE.Structs.ObjectPtr;
		case CASTCLASS_FWeakObjectProperty:							return GUE.Structs.WeakObjectPtr;
		case CASTCLASS_FSoftObjectProperty:							return GUE.Structs.SoftObjectPtr;
		case CASTCLASS_FLazyObjectProperty:							return GUE.Structs.LazyObjectPtr;
		case CASTCLASS_FDelegateProperty:							return GUE.Structs.Delegate;
		case CASTCLASS_FMulticastInlineDelegateProperty:			return GUE.Structs.MulticastInlineDelegate;
		case CASTCLASS_FTextProperty:								return GUE.Structs.Text;
		case CASTCLASS_FFieldPathProperty:							return GUE.Structs.FieldPath;
		default:													break; // error
	}

	check(MaskedCastFlags); // @pre violated
	check((MaskedCastFlags & CommonStructMask) == MaskedCastFlags); // @pre violated
	checkf(FMath::CountBits64(MaskedCastFlags) == 1, TEXT("Masked CASTCLASS flags %llx match more than one common property type"), MaskedCastFlags);
	check(false); // Mismatch between this function and CommonStructMask
	return {};
}

////////////////////////////////////////////////////////////////////////////////////////////////

static FScopeId IndexScope(const UObject* Object)
{
	// This wouldn't be needed in an intrusive or cached solution
	TArray<FFlatScopeId, TInlineAllocator<64>> ReversedOuters;
	for (const UObject* Outer = Object; Outer; Outer = Outer->GetOuter())
	{
		ReversedOuters.Add(GUE.Names.NameScope(Outer->GetFName()));
	}
	return GUE.Names.NestReversedScopes(ReversedOuters);
}

FType IndexType(const UField* Field)
{
	return { IndexScope(Field->GetOuter()), GUE.Names.MakeTypename(Field->GetFName()) };
}

FType IndexMetaType(const UField* Field)
{
	return { IndexScope(Field), GUE.Names.MakeTypename("Meta") };
}

FType IndexStructDefaultInstance(const UStruct* Struct)
{
	return { IndexScope(Struct), GUE.Names.MakeTypename("Default") };
}

static EMemberPresence GetOccupancy(const UStruct* Struct)
{
	if (Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct))
	{
		EStructFlags Flags = static_cast<const UScriptStruct*>(Struct)->StructFlags;
		return (Flags & (STRUCT_Immutable | STRUCT_Atomic)) ? EMemberPresence::RequireAll : EMemberPresence::AllowSparse; 
	}
	return EMemberPresence::AllowSparse;
}

////////////////////////////////////////////////////////////////////////////////////////////////

static FTypedRange SaveNames(TConstArrayView<FName> Names, const FSaveContext& Ctx)
{
	FBindId Id = GUE.Structs.Name;
	FStructRangeSaver Out(Ctx.Scratch, Names.Num());
	for (FName Name : Names)
	{
		Out.AddItem(SaveStruct(&Name, Id, Ctx));
	}
	return Out.Finalize(MakeStructRangeSchema(DefaultRangeMax, Id));
}

static void LoadNames(TArray<FName>& Dst, FStructRangeLoadView Src)
{
	Dst.SetNumUninitialized(static_cast<int32>(Src.Num()));
	FName* DstIt = Dst.GetData();
	for (FStructLoadView Name : Src)
	{
		LoadStruct(DstIt++, Name);
	}
}

FFieldPathBinding::FFieldPathBinding(TPropertySpecifier<2>& Spec)
: MemberIds{GUE.Members.Path, GUE.Members.Owner}
{
	Spec.Members[0] = DefaultRangeOf(GUE.Structs.Name);
	Spec.Members[1] = GUE.Structs.WeakObjectPtr;
}

void FFieldPathBinding::Save(FMemberBuilder& Dst, const FFieldPath& Src, const FFieldPath*, const FSaveContext& Ctx) const
{
	Dst.AddRange(GUE.Members.Path, SaveNames(Src.*GFieldPathPath, Ctx));
	Dst.AddStruct(GUE.Members.Owner, GUE.Structs.WeakObjectPtr, SaveStruct(&(Src.*GFieldPathOwner), GUE.Structs.WeakObjectPtr, Ctx));
}

void FFieldPathBinding::Load(FFieldPath& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	Dst.Reset(); // ClearCachedField() more optimal
	LoadNames(Dst.*GFieldPathPath, Members.GrabRange().AsStructs());
	LoadStruct(&(Dst.*GFieldPathOwner), Members.GrabStruct());
}

bool FFieldPathBinding::Diff(const FFieldPath& A, const FFieldPath& B, const FBindContext&)
{
	return A != B;
}

////////////////////////////////////////////////////////////////////////////////////////////////

FDelegateBinding::FDelegateBinding(TPropertySpecifier<2>& Out)
: MemberIds{GUE.Members.Object, GUE.Members.Function}
{
	Out.SetMembers(GUE.Structs.WeakObjectPtr, GUE.Structs.Name);
}

void FDelegateBinding::Save(FMemberBuilder& Dst, const FScriptDelegate& Src, const FScriptDelegate* Default, const FSaveContext& Ctx) const
{
	FDelegateAccess::FReadScope Scope(Src);
	if (FName Function = Src.*GDelegateFunctionName; Function != FName())
	{
		Dst.AddStruct(GUE.Members.Object, GUE.Structs.WeakObjectPtr, SaveStruct(&(Src.*GDelegateObject), GUE.Structs.WeakObjectPtr, Ctx));
		Dst.AddStruct(GUE.Members.Function, GUE.Structs.Name, SaveStruct(&Function, GUE.Structs.Name, Ctx));
	}
}

void FDelegateBinding::Load(FScriptDelegate& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	if (Members.HasMore())
	{
		FDelegateAccess::FWriteScope Scope(Dst);
		LoadStruct(&(Dst.*GDelegateObject), Members.GrabStruct());
		LoadStruct(&(Dst.*GDelegateFunctionName), Members.GrabStruct());
	}
	else
	{
		Dst.Clear();
	}
}

bool FDelegateBinding::Diff(const FScriptDelegate& A, const FScriptDelegate& B, const FBindContext&)
{
	return A != B;
}

////////////////////////////////////////////////////////////////////////////////////////////////

static void SaveUnicastDelegate(FMemberBuilder& Dst, const FUnicastScriptDelegate& Src, const FSaveContext& Ctx)
{
	Dst.AddStruct(GUE.Members.Object, GUE.Structs.WeakObjectPtr, SaveStruct(&(Src.*GUnicastDelegateObject), GUE.Structs.WeakObjectPtr, Ctx));
	Dst.AddStruct(GUE.Members.Function, GUE.Structs.Name, SaveStruct(&(Src.*GUnicastDelegateFunctionName), GUE.Structs.Name, Ctx));
}

static void LoadUnicastDelegate(FUnicastScriptDelegate& Dst, FStructLoadView Src)
{
	FMemberLoader Members(Src);
	LoadStruct(&(Dst.*GUnicastDelegateObject), Members.GrabStruct());
	LoadStruct(&(Dst.*GUnicastDelegateFunctionName), Members.GrabStruct());
}

static FTypedRange SaveInvocations(const FMulticastInvocationList& In, const FSaveContext& Ctx)
{
	FBindId ItemId = GUE.Structs.Delegate;
	FMemberSchema Schema = MakeStructRangeSchema(DefaultRangeMax, ItemId);
	if (int32 NumTotal = In.Num())
	{
		TBitArray<> Keep;
		Keep.Reserve(NumTotal);
		for (const FUnicastScriptDelegate& Invocation : In)
		{
			Keep.Add(!Invocation.IsCompactable());
		}
	
		if (int32 NumKept = Keep.CountSetBits())
		{
			const FStructDeclaration& ItemDecl = Ctx.GetDeclaration(ItemId);
			const FUnicastScriptDelegate* Src = In.GetData();
			FStructRangeSaver Dst(Ctx.Scratch, static_cast<uint64>(NumKept));
			FMemberBuilder Tmp;
			for (int32 Idx = 0; Idx < NumTotal; ++Idx)
			{
				if (Keep[Idx])
				{
					SaveUnicastDelegate(/* out */ Tmp, Src[Idx], Ctx);
					Dst.AddItem(Tmp.BuildAndReset(Ctx.Scratch, ItemDecl, GUE.Debug));
				}
			}
			return Dst.Finalize(Schema);
		}
	}

	return {Schema, nullptr};
}

static FStructDeclarationPtr DeclareMulticastDelegate()
{
	return Declare({GUE.Structs.MulticastDelegate, NoId, 0, EMemberPresence::RequireAll, {GUE.Members.Invocations}, {DefaultRangeOf(GUE.Structs.Delegate)}});
}

static void SaveMulticastDelegate(FMemberBuilder& Dst, const FMulticastScriptDelegate& Src, const FSaveContext& Ctx)
{
	FDelegateAccess::FReadScope Scope(Src);
	Dst.AddRange(GUE.Members.Invocations, SaveInvocations(Src.*GMulticastDelegateInvocationList, Ctx));
}

static void SaveEmptyMulticastDelegate(FMemberBuilder& Dst)
{
	Dst.AddRange(GUE.Members.Invocations, { MakeStructRangeSchema(DefaultRangeMax, GUE.Structs.Delegate), nullptr });
}

static void LoadInvocations(FMulticastInvocationList& Dst, FStructRangeLoadView Src)
{
	Dst.Reset(static_cast<int32>(Src.Num()));
	for (FStructLoadView Invocation : Src)
	{
		LoadUnicastDelegate(Dst.AddDefaulted_GetRef(), Invocation);
	}
}

static void LoadMulticastDelegate(FMulticastScriptDelegate& Dst, FMemberLoader& Src)
{
	FDelegateAccess::FWriteScope Scope(Dst);
	LoadInvocations(Dst.*GMulticastDelegateInvocationList, Src.GrabRange().AsStructs());
}

inline bool DiffInvocations(TConstArrayView<FUnicastScriptDelegate> A, TConstArrayView<FUnicastScriptDelegate> B)
{
	if (A.Num() + B.Num() == 0)
	{
		return false;
	}

	const FUnicastScriptDelegate* EndA = A.GetData() + A.Num();
	const FUnicastScriptDelegate* EndB = B.GetData() + B.Num();
	for (const FUnicastScriptDelegate* ItA = A.GetData(), *ItB = B.GetData(); true; ++ItA, ++ItB)
	{
		for (; ItA != EndA && ItA->IsCompactable(); ++ItA) {}
		for (; ItB != EndB && ItB->IsCompactable(); ++ItB) {}

		if (ItA == EndA || ItB == EndB)
		{
			return ItA != EndA || ItB != EndB;
		}
		else if (*ItA != *ItB)
		{
			return true;
		}
	}
}

static bool DiffMulticastDelegate(const FMulticastScriptDelegate& A, const FMulticastScriptDelegate& B)
{
	return DiffInvocations(A.*GMulticastDelegateInvocationList, B.*GMulticastDelegateInvocationList);
}

FMulticastInlineDelegateBinding::FMulticastInlineDelegateBinding(TPropertySpecifier<1>& Spec)
: MemberIds{GUE.Members.Invocations}
{
	Spec.Members[0] = DefaultRangeOf(GUE.Structs.Delegate);
}

void FMulticastInlineDelegateBinding::Save(FMemberBuilder& Dst, const FMulticastScriptDelegate& Src, const FMulticastScriptDelegate* Default, const FSaveContext& Ctx) const
{
	SaveMulticastDelegate(Dst, Src, Ctx);
}

void FMulticastInlineDelegateBinding::Load(FMulticastScriptDelegate& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	check(Method == ECustomLoadMethod::Assign);
	FMemberLoader Members(Src);
	LoadMulticastDelegate(Dst, Members);
}

bool FMulticastInlineDelegateBinding::Diff(const FMulticastScriptDelegate& A, const FMulticastScriptDelegate& B, const FBindContext&)
{
	return DiffMulticastDelegate(A, B);
}

////////////////////////////////////////////////////////////////////////////////////////////////

struct FMulticastSparseDelegateBinding final : FRefCountedCustomBinding
{
	explicit FMulticastSparseDelegateBinding(const USparseDelegateFunction* SignatureFunction)
	: OwningClassName(SignatureFunction->OwningClassName)
	, DelegateName(SignatureFunction->DelegateName)
	{}

	const FName OwningClassName;
	const FName DelegateName;

	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx) override
	{
		const void* Default = Base.Get();
		if (!Default || DiffCustom(Src, Default, Ctx))
		{
			Save(Dst, *static_cast<const FSparseDelegate*>(Src), Ctx);
		}
	}

	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const override
	{
		check(Method == ECustomLoadMethod::Assign);
		Load(*static_cast<FSparseDelegate*>(Dst), Src);
	}

	virtual bool DiffCustom(const void* A, const void* B, const FBindContext&) const override
	{
		return Diff(*static_cast<const FSparseDelegate*>(A), *static_cast<const FSparseDelegate*>(B));
	}

	const FMulticastScriptDelegate* GetMulticastDelegate(const FSparseDelegate& Sparse) const
	{
		if (Sparse.IsBound())
		{
			const UObject* Owner = FSparseDelegateStorage::ResolveSparseOwner(Sparse, OwningClassName, DelegateName);
			return FSparseDelegateStorage::GetMulticastDelegate(Owner, DelegateName);
		}
		return nullptr;
	}
	
	void Save(FMemberBuilder& Dst, const FSparseDelegate& Src, const FSaveContext& Ctx) const
	{
		if (const FMulticastScriptDelegate* Delegate = GetMulticastDelegate(Src))
		{
			SaveMulticastDelegate(Dst, *Delegate, Ctx);
		}
		else
		{
			SaveEmptyMulticastDelegate(Dst);
		}
	}
	
	void Load(FSparseDelegate& Dst, FStructLoadView Src) const
	{
		if (Dst.IsBound())
		{
			UObject* Owner = FSparseDelegateStorage::ResolveSparseOwner(Dst, OwningClassName, DelegateName);
			FSparseDelegateStorage::Clear(Owner, DelegateName);
			Dst.*GSparseDelegateIsBound = false;
		}

		FMemberLoader Members(Src);
		if (Members.HasMore())
		{
			UObject* Owner = FSparseDelegateStorage::ResolveSparseOwner(Dst, OwningClassName, DelegateName);
			FMulticastScriptDelegate Tmp;
			LoadMulticastDelegate(Tmp, Members);
			FSparseDelegateStorage::SetMulticastDelegate(Owner, DelegateName, MoveTemp(Tmp));
			Dst.*GSparseDelegateIsBound = true;
		}
	}

	bool Diff(const FSparseDelegate& SparseA, const FSparseDelegate& SparseB) const
	{
		const FMulticastScriptDelegate* A = GetMulticastDelegate(SparseA);
		const FMulticastScriptDelegate* B = GetMulticastDelegate(SparseB);
		if (A && B)
		{
			return DiffMulticastDelegate(*A, *B);
		}
		return !!A != !!B;
	}
};

FSparseDelegateBindings::FSparseDelegateBindings()
: Declaration(DeclareMulticastDelegate())
{}

FSparseDelegateBindings::~FSparseDelegateBindings()
{
	for (TPair<FBindId, FRefCountedCustomBinding*>& Cached : Bindings)
	{
		delete Cached.Value;
	}
}

FBindId FSparseDelegateBindings::Bind(FBindId Owner, FMulticastSparseDelegateProperty* Property)
{
	FType MulticastSparseDelegate = GUE.Names.Resolve(GUE.Structs.MulticastSparseDelegate);
	FType OwnerParam = GUE.Names.Resolve(Owner);
	FType PropertyParam = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.NameType(Property->GetFName())) };
	FType UniqueBindName = GUE.Names.MakeParametricType(MulticastSparseDelegate, {OwnerParam, PropertyParam});
	FBindId Id = GUE.Names.IndexBindId(UniqueBindName);

	if (FRefCountedCustomBinding** Cached = Bindings.Find(Id))
	{
		++(*Cached)->RefCount;
		return Id;
	}

	FRefCountedCustomBinding* New = new FMulticastSparseDelegateBinding(CastChecked<USparseDelegateFunction>(Property->SignatureFunction));
	GUE.Customs.BindStruct(Id, *New, FStructDeclarationPtr(Declaration), {});
	Bindings.Emplace(Id, New);
	return Id;
}

void FSparseDelegateBindings::Unbind(FBindId Id)
{
	FRefCountedCustomBinding*& Cached = Bindings.FindChecked(Id);
	if (--Cached->RefCount == 0)
	{
		// Todo: leak, load plans 
		//delete Cached;
		GUE.Customs.DropStruct(Id);
		Bindings.Remove(Id);
	}
}

static FBindId BindSparseDelegate(FBindId Owner, FMulticastSparseDelegateProperty* Property)
{
	return GUE.Factories->SparseDelegates.Bind(Owner, Property);
}

////////////////////////////////////////////////////////////////////////////////////////////////

// Todo: Temporary utilities that allow us to access overridable serialization state with just a pointer
// to property data. These should be replaced by keeping track of the current override node.

static void FindPropertyWithData(UObject* Owner, const void* PropertyData,
								 const TFunctionRef<void(const FPropertyVisitorContext& /*Context*/)> PropertyMatchFunc)
{
	TSet<const FProperty*> VisitedProperties;

	Owner->GetClass()->Visit(Owner, [&VisitedProperties, PropertyData, &PropertyMatchFunc](const FPropertyVisitorContext& Context)->EPropertyVisitorControlFlow
	{
		const FPropertyVisitorPath& PropertyPath = Context.Path;
		const FPropertyVisitorData& Data = Context.Data;

		const FProperty* Property = PropertyPath.Top().Property;

		if (!Property || VisitedProperties.Contains(Property))
		{
			return EPropertyVisitorControlFlow::StepOver;
		}

		if (Data.PropertyData == PropertyData)
		{
			// We don't stop the visit here because we want to find the innermost matching property.
			PropertyMatchFunc(Context);
		}

		VisitedProperties.Emplace(Property);

		// Don't step into references to other objects to avoid cycles.
		if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
		{
			return EPropertyVisitorControlFlow::StepOver;
		}
		else
		{
			return EPropertyVisitorControlFlow::StepInto;
		}
	});
}

static const FOverriddenPropertyNode* GetOverriddenNode(const FOverriddenPropertySet& Overrides, const void* PropertyData)
{
	const FOverriddenPropertyNode* CurrentNode = nullptr;

	FindPropertyWithData(Overrides.GetOwner(), PropertyData, [&CurrentNode, &Overrides](const FPropertyVisitorContext& Context)
	{
		const FPropertyVisitorPath& PropertyPath = Context.Path;

		FArchiveSerializedPropertyChain PropertyChain = PropertyPath.ToSerializedPropertyChain();

		if (const FOverriddenPropertyNode* Node = Overrides.GetOverriddenPropertyNode(&PropertyChain))
		{
			CurrentNode = Node;
		}
	});

	return CurrentNode;
}

static EOverriddenPropertyOperation GetOverriddenOperation(const FOverriddenPropertySet& Overrides, const void* PropertyData)
{
	FPropertyVisitorPath FoundPath;

	FindPropertyWithData(Overrides.GetOwner(), PropertyData, [&FoundPath](const FPropertyVisitorContext& Context)
	{
		FoundPath = Context.Path;
	});

	EOverriddenPropertyOperation Operation = EOverriddenPropertyOperation::None;

	if (FoundPath.Num() > 0)
	{
		Operation = Overrides.GetOverriddenPropertyOperation(FoundPath.GetRootIterator());
	}

	return Operation;
}

static FOverriddenPropertyNode* RestoreOverriddenOperation(FOverriddenPropertySet& Overrides, EOverriddenPropertyOperation Operation, const void* PropertyData, FPropertyVisitorPath* PathPtr = nullptr)
{
	FPropertyVisitorPath FoundPath;

	FindPropertyWithData(Overrides.GetOwner(), PropertyData, [&FoundPath](const FPropertyVisitorContext& Context)
	{
		FoundPath = Context.Path;
	});

	FOverriddenPropertyNode* OverriddenNode = nullptr;

	if (FoundPath.Num() > 0)
	{
		FArchiveSerializedPropertyChain PropertyChain = FoundPath.ToSerializedPropertyChain();
		OverriddenNode = Overrides.RestoreOverriddenPropertyOperation(Operation, &PropertyChain, /*Property*/nullptr);

	}

	if (PathPtr)
	{
		*PathPtr = FoundPath;
	}

	return OverriddenNode;
}
	
////////////////////////////////////////////////////////////////////////////////////////////////

FInstancedStructBinding::FInstancedStructBinding(TPropertySpecifier<2>& Spec)
	: MemberIds{ GUE.Names.NameMember("ScriptStruct"), GUE.Names.NameMember("ScriptMemory")}
{
	Spec.Members[0] = GUE.Structs.InstancedStructTypeHandle;
	Spec.Members[1] = SpecDynamicStruct;
}

void FInstancedStructBinding::Save(FMemberBuilder& Dst, const FInstancedStruct& Src, const FInstancedStruct* Default, const FSaveContext& Ctx) const
{
	const TObjectPtr<const UScriptStruct> StructRef(Src.GetScriptStruct());
	Dst.AddStruct(MemberIds[0], GUE.Structs.InstancedStructTypeHandle, SaveStruct(&StructRef, GUE.Structs.InstancedStructTypeHandle, Ctx));

	if (!StructRef)
	{
		return;
	}

	const FBindId BindId = GUE.DynamicIds.GetStruct(StructRef);
	if (Default && Default->GetScriptStruct() == StructRef)
	{
		Dst.AddStruct(MemberIds[1], BindId, SaveStructDelta(Src.GetMemory(), FBaseline(Default->GetMemory()), BindId, Ctx));
	}
	else 
	{
		Dst.AddStruct(MemberIds[1], BindId, SaveStructDelta(Src.GetMemory(), FBaseline(nullptr), BindId, Ctx));
	}
}

void FInstancedStructBinding::Load(FInstancedStruct& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader It(Src);

	TObjectPtr<UObject> StructRef;
	LoadStruct(&StructRef, It.GrabStruct());
	
	const UScriptStruct* ScriptStruct = Cast<UScriptStruct>(StructRef);
	if (!ScriptStruct)
	{
		Dst.Reset();
		return;
	}

	if (Dst.GetScriptStruct() != ScriptStruct)
	{
		Dst.InitializeAs(ScriptStruct);
	}

	LoadStruct(Dst.GetMutableMemory(), It.GrabStruct());
}

bool FInstancedStructBinding::Diff(const FInstancedStruct& A, const FInstancedStruct& B, const FBindContext& Ctx)
{
	if (A.GetScriptStruct() != B.GetScriptStruct())
	{
		return true;
	}
	else if (!A.GetScriptStruct())
	{
		return false;
	}

	const FBindId BindId = GUE.DynamicIds.GetStruct(A.GetScriptStruct());
	return DiffStructs(A.GetMemory(), B.GetMemory(), BindId, Ctx);
}

////////////////////////////////////////////////////////////////////////////////////////////////

FInstancedStructContainerBinding::FInstancedStructContainerBinding(TPropertySpecifier<1>& Spec)
	: IItemRangeBinding(FRuntimeIds::IndexTypename(ToAnsiView(RangeBindName)))
	, MemberIds{ GUE.Members.Items }
{
	Spec.Members[0] = DefaultRangeOf(FMemberSpec(GUE.Structs.InstancedStruct));
}

void FInstancedStructContainerBinding::Save(FMemberBuilder& Dst, const FInstancedStructContainer& Src, const FInstancedStructContainer* Default, const FSaveContext& Ctx) const
{
	const FRangeBinding RangeBinding(*this, RangeSizeOf(SizeType{}));
	const FMemberBindType InnermostType(DefaultStructBindType);
	FRangeMemberBinding RangeMember = { &InnermostType, &RangeBinding, 1, FInnerId(FDeclId(GUE.Structs.InstancedStruct)), 0 };
	Dst.AddRange(MemberIds[0], { CreateRangeSchema(Ctx.Scratch, RangeMember), SaveRange(&Src, RangeMember, Ctx) });
}

void FInstancedStructContainerBinding::Load(FInstancedStructContainer& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	const FRangeBinding RangeBinding(*this, RangeSizeOf(SizeType{}));
	FMemberLoader Loader(Src);
	LoadRange(&Dst, Loader.GrabRange(), MakeArrayView(&RangeBinding, 1));
}

bool FInstancedStructContainerBinding::Diff(const FInstancedStructContainer& A, const FInstancedStructContainer& B, const FBindContext& Ctx) const
{
	return DiffRanges(&A, &B, *static_cast<const IItemRangeBinding*>(this), FBindId(GUE.Structs.InstancedStruct), Ctx);
}

void FInstancedStructContainerBinding::ReadItems(FSaveRangeContext& Ctx) const
{
	const FInstancedStructContainer& Container = Ctx.Request.GetRange<FInstancedStructContainer>();
	const int32 CurrentIndex = static_cast<int32>(Ctx.Request.NumRead);

	constexpr uint64 ScratchSize = sizeof(FSaveRangeContext::Scratch);
	constexpr uint64 MaxSliceSize = ScratchSize / sizeof(FInstancedStruct);
	static_assert(MaxSliceSize > 0);
	static_assert(alignof(FInstancedStruct) <= alignof(decltype(FSaveRangeContext::Scratch)));
	
	FInstancedStruct* ScratchViews = reinterpret_cast<FInstancedStruct*>(Ctx.Scratch);

	if (Ctx.Request.IsFirstCall())
	{
		Ctx.Items.NumTotal = Container.Num();
		Ctx.Items.Stride = sizeof(FInstancedStruct);
	}

	const uint64 SliceSize = FMath::Min(MaxSliceSize, Ctx.Items.NumTotal - Ctx.Request.NumRead);
	for (uint64 ItemIndex = 0; ItemIndex < SliceSize; ++ItemIndex)
	{
		new (ScratchViews + ItemIndex) FInstancedStruct(Container[static_cast<int32>(CurrentIndex + ItemIndex)]);
	}
	Ctx.Items.Slice = { ScratchViews, SliceSize };
}

void FInstancedStructContainerBinding::MakeItems(FLoadRangeContext& Ctx) const
{
	FInstancedStructContainer& Container = Ctx.Request.GetRange<FInstancedStructContainer>();

	constexpr uint64 ScratchSize = sizeof(FLoadRangeContext::Scratch);
	constexpr uint64 MaxSliceSize = ScratchSize / sizeof(FInstancedStruct);
	static_assert(MaxSliceSize > 0);
	static_assert(alignof(FInstancedStruct) <= alignof(decltype(FLoadRangeContext::Scratch)));
	
	FInstancedStruct* ScratchItems = reinterpret_cast<FInstancedStruct*>(Ctx.Scratch);

	const uint64 SliceSize = FMath::Min(MaxSliceSize, Ctx.Request.NumTotal());

	if (Ctx.Request.IsFirstCall())
	{
		Container.Empty();

		if (Ctx.Request.NumTotal() == 0)
		{
			return;
		}

		for (uint64 ItemIndex = 0; ItemIndex < SliceSize; ++ItemIndex)
		{
			new (ScratchItems + ItemIndex) FInstancedStruct();
		}

		Ctx.Items.Set(ScratchItems, SliceSize);
		Ctx.Items.RequestFinalCall();
	}
	else
	{
		TArrayView<FInstancedStruct> LoadedItems = Ctx.Items.Get<FInstancedStruct>();
		Container.Append(MakeConstArrayView(LoadedItems));

		if (Ctx.Request.IsFinalCall())
		{
			for (uint64 ItemIndex = 0; ItemIndex < SliceSize; ++ItemIndex)
			{
				ScratchItems[ItemIndex].~FInstancedStruct(); //-V530 explicit destructor call, not a discarded temporary
			}
		}
		else
		{
			check(LoadedItems.Num());
			for (FInstancedStruct& Item : LoadedItems)
			{
				Item.Reset();
			}
			Ctx.Items.UpdateNum(FMath::Min(MaxSliceSize, Ctx.Request.NumMore()));
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

struct FInterfaceBinding final : FRefCountedCustomBinding
{
	explicit FInterfaceBinding(UClass* Class) : InterfaceClass(Class) {}

	const TObjectPtr<UClass> InterfaceClass;

	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx) override
	{
		const void* Default = Base.Get();
		if (!Default || DiffCustom(Src, Default, Ctx))
		{
			Save(Dst, *static_cast<const FScriptInterface*>(Src), Ctx);
		}
	}

	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const override
	{
		check(Method == ECustomLoadMethod::Assign);
		Load(*static_cast<FScriptInterface*>(Dst), Src);
	}

	virtual bool DiffCustom(const void* A, const void* B, const FBindContext&) const override
	{
		return *static_cast<const FScriptInterface*>(A) != *static_cast<const FScriptInterface*>(B);
	}
	
	void Save(FMemberBuilder& Dst, const FScriptInterface& Src, const FSaveContext& Ctx) const
	{
		const TObjectPtr<UObject>& ObjectRef = const_cast<FScriptInterface&>(Src).GetObjectRef();
		Dst.AddStruct(GUE.Members.Object, GUE.Structs.ObjectPtr, SaveStruct(&ObjectRef, GUE.Structs.ObjectPtr, Ctx));
	}

	void Load(FScriptInterface& Dst, FStructLoadView Src) const
	{
		LoadSoleStruct(&Dst.GetObjectRef(), Src);
		UObject* Object = Dst.GetObject();
		Dst.SetInterface(Object ? Object->GetInterfaceAddress(InterfaceClass) : nullptr);
	}
};

FInterfaceBindings::FInterfaceBindings()
: ScriptInterface(GUE.Names.Resolve(GUE.Structs.ScriptInterface))
, Declaration(Declare({GUE.Structs.ScriptInterface, NoId, 0, EMemberPresence::RequireAll, {GUE.Members.Object}, {FMemberSpec(GUE.Structs.ObjectPtr)}}))
{}

FInterfaceBindings::~FInterfaceBindings()
{
	for (TPair<FBindId, FRefCountedCustomBinding*>& Cached : Bindings)
	{
		delete Cached.Value;
	}
}

FBindId FInterfaceBindings::Bind(FInterfaceProperty* Property)
{
	FType Class = IndexType(Property->InterfaceClass);
	FType UniqueBindName = GUE.Names.MakeParametricType(ScriptInterface, {Class});
	FBindId BindId = GUE.Names.IndexBindId(UniqueBindName);

	if (FRefCountedCustomBinding** Cached = Bindings.Find(BindId))
	{
		++(*Cached)->RefCount;
		return BindId;
	}

	FRefCountedCustomBinding* New = new FInterfaceBinding(Property->InterfaceClass);
	GUE.Customs.BindStruct(BindId, *New, FStructDeclarationPtr(Declaration), {});
	GUE.Defaults.BindZeroes(BindId, Property->GetElementSize(), Property->GetMinAlignment());
	Bindings.Emplace(BindId, New);
	return BindId;
}

void FInterfaceBindings::Unbind(FBindId Id)
{
	FRefCountedCustomBinding*& Cached = Bindings.FindChecked(Id);
	if (--Cached->RefCount == 0)
	{
		// Todo: leak, load plans 
		//delete Cached;
		GUE.Customs.DropStruct(Id);
		GUE.Defaults.Drop(Id);
		Bindings.Remove(Id);
	}
}

static FBindId BindInterface(FInterfaceProperty* Property)
{
	return GUE.Factories->Interfaces.Bind(Property);
}

////////////////////////////////////////////////////////////////////////////////////////////////

template<const std::string_view& Suffix>
static bool EndsWithDelimitedSuffix(FName EnumName, FName ValueName)
{
	if (ValueName.GetNumber() != NAME_NO_NUMBER_INTERNAL)
	{
		return false;
	}

	// All type names and enum constants are ASCII
	ANSICHAR Buffer[NAME_SIZE];
	ValueName.GetComparisonNameEntry()->GetAnsiName(Buffer);
	FAnsiStringView Value(Buffer);
	if (Value.Len() >= Suffix.size() + 2 && Value.EndsWith(ToAnsiView(Suffix)))
	{
		// Todo: Check EnumName too, maybe based on ECppForm
		char Delimiter = Value[Value.Len() - Suffix.size() - 1];
		return Delimiter == ':' || Delimiter == '_';	
	}
	return false;
}

static bool DenyMaxValue(FName Enum)
{
	static const FName AllowsMax[] = {
		"ESlateBrushMirrorType",
		"EFortFeedbackAddressee",
		"ECameraFocusMethod",
		"EEdGraphPinDirection" };
	return !Algo::Find(AllowsMax, Enum);
}

static bool FitsInWidth(int64 Value, ELeafWidth Width)
{
	const uint32 Bits = 8u << (uint32)Width;
	const uint32 Shift = 64 - Bits;
	// The upper bits beyond the width are expected to be all zero (unsigned)
	// or the Value should survive a truncation + sign-extension roundtrip
	return (Value >> Bits) == 0 || Value == (static_cast<int64>(static_cast<uint64>(Value) << Shift) >> Shift);
}

void DropEnum(FEnumId Id, const UEnum* Enum)
{
	// todo: currently possible to have invalid calls because of the Roundtrip test code (DropPackages calls happening on both Baseline/Ness package)
	if (GUE.Enums.Find(Id))
	{
		GUE.Enums.Drop(Id);
		FEnumId DropId = GUE.DynamicIds.DropEnum(Enum);
		check(DropId == Id);
	}

	FBindId MetaId = GUE.Names.IndexBindId(IndexMetaType(Enum));
	if (GUE.Customs.FindStruct(MetaId))
	{
		UE_LOGFMT(LogNessUObject, Verbose, " Dropping meta schema {MetaId}", GUE.Debug.Print(MetaId));
		GUE.Customs.DropStruct(MetaId);
	}
}

bool DeclareEnum(FEnumId Id, const UEnum* Enum)
{
	if (GUE.Enums.Find(Id))
	{
		return false;
	}

	EEnumMode Mode = Enum->HasAnyEnumFlags(EEnumFlags::Flags) ? EEnumMode::Flag : EEnumMode::Flat;

	// Skip _MAX and _All enumerators
	FName EnumName = Enum->GetFName();
	int32 Num = Enum->NumEnums();
	if (Num > 0 && DenyMaxValue(EnumName))
	{
		static constexpr std::string_view Max = "MAX";
		static constexpr std::string_view All = "All";
		Num -= EndsWithDelimitedSuffix<Max>(EnumName, Enum->GetNameByIndex(Num - 1));
		Num -= Num > 0 && Mode == EEnumMode::Flag && 
				EndsWithDelimitedSuffix<All>(EnumName, Enum->GetNameByIndex(Num - 1));
	}

	const ELeafWidth Width = WidthOfEnum(Enum);
	const uint64 ValueMasks[4] = { uint8(~0), uint16(~0), uint32(~0), ~uint64(0) };
	const uint64 ValueMask = ValueMasks[(uint8)Width];
	TArray<FEnumerator, TInlineAllocator<64>> Enumerators;
	for (int32 Idx = 0; Idx < Num; ++Idx)
	{
		FName ValueName = Enum->GetNameByIndex(Idx);
		int64 Value = Enum->GetValueByIndex(Idx);
		Enumerators.Emplace(GUE.Names.MakeName(ValueName), static_cast<uint64>(Value) & ValueMask);
		checkf(FitsInWidth(Value, Width), TEXT("Enumerator constant %s=%llx doesn't fit in declared width"),
			*ValueName.ToString(), Value);
	}

#if WITH_METADATA
	// IsMax() classifies more names as "max" than Enum->ContainsExistingMax()
	checkSlow(Enumerators.Num() == Num || Enum->ContainsExistingMax() || Enum->HasMetaData(TEXT("Hidden"), Num));
#endif

	FType Type = IndexType(Enum);
	GUE.Enums.Declare(Id, Type, Mode, Width, Enumerators, EEnumAliases::Strip);
	GUE.DynamicIds.AddEnum(Enum, Id);
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////

inline uint64 NumBytes(int32 NumItems, SIZE_T ItemSize)
{
	return static_cast<uint64>(NumItems) * ItemSize;
}

inline bool HasConstructor(const FProperty* Property)
{
	return !(Property->PropertyFlags & CPF_ZeroConstructor);
}

inline bool HasDestructor(const FProperty* Property)
{
	return !(Property->PropertyFlags & (CPF_IsPlainOldData | CPF_NoDestructor));
}

inline bool HasHash(const FProperty* Property)
{
	return !!(Property->PropertyFlags & CPF_HasGetValueTypeHash);
}

inline void ConstructValue(const FProperty* Property, void* Value)
{
	((*Property).*GInitPropertyValue)(Value);
}

inline void DestroyValue(const FProperty* Property, void* Value)
{
	((*Property).*GDestroyPropertyValue)(Value);
}

inline uint32 HashValue(const FProperty* Property, const void* Item)
{
	return ((*Property).*GHashPropertyValue)(Item);
}

inline void ConstructValues(const FProperty* Property, uint8* Values, int32 Num, SIZE_T Stride)
{
	for (uint8* It = Values, *End = Values + Num*Stride; It != End; It += Stride)
	{
		((*Property).*GInitPropertyValue)(It);
	}
}

inline void MemzeroStrided(uint8* Values, int32 Num, SIZE_T Size, SIZE_T Stride)
{
	for (uint8* It = Values, *End = Values + Num*Stride; It != End; It += Stride)
	{
		FMemory::Memzero(It, Size);
	}
}

inline void DestroyValues(const FProperty* Property, uint8* Values, int32 Num, SIZE_T Stride)
{
	for (uint8* It = Values, *End = Values + Num*Stride; It != End; It += Stride)
	{
		((*Property).*GDestroyPropertyValue)(It);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

FArrayPropertyInfo::FArrayPropertyInfo(FArrayProperty* Property)
: bFreezable(!!(Property->ArrayFlags & EArrayPropertyFlags::UsesMemoryImageAllocator))
, bDestructor(HasDestructor(Property->Inner))
, bConstructor(HasConstructor(Property->Inner))
, ItemAlign(Property->Inner->GetMinAlignment())
, ItemSize(Property->Inner->GetElementSize())
{}

// Cacheable FArrayProperty binding
template<class ScriptArray>
struct TTrivialArrayBinding : FRefCountedItemRangeBinding
{
	const FArrayPropertyInfo Info;

	TTrivialArrayBinding(FArrayPropertyInfo InFo, FConcreteTypenameId BindName = GUE.Typenames.TrivialArray)
	: FRefCountedItemRangeBinding(BindName)
	, Info(InFo) {}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		const ScriptArray& Array = Ctx.Request.GetRange<ScriptArray>();
		Ctx.Items.SetAll(Array.GetData(), static_cast<uint64>(Array.Num()), Info.ItemSize);
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		ScriptArray& Array = Ctx.Request.GetRange<ScriptArray>();

		int32 NewNum = static_cast<int32>(Ctx.Request.NumTotal());
		Array.SetNumUninitialized(NewNum, Info.ItemSize, Info.ItemAlign);
		if (NewNum)
		{
			FMemory::Memzero(Array.GetData(), NumBytes(NewNum, Info.ItemSize));
		}
		
		Ctx.Items.Set(Array.GetData(), static_cast<uint64>(NewNum), Info.ItemSize);
	}
};

// Currently can't extract constructor/destructor function pointers from FProperty, which
// requires keeping FProperty* and prevents range binding reuse, @see FArrayPropertyBindings::RangeBindNonTrivial()
template<class ScriptArray>
struct TNonTrivialArrayBinding : TTrivialArrayBinding<ScriptArray>
{
	const FProperty* Inner;

	using TTrivialArrayBinding<ScriptArray>::Info;

	TNonTrivialArrayBinding(FArrayPropertyInfo InFo, const FProperty* InNer)
	: TTrivialArrayBinding<ScriptArray>(InFo, GUE.Typenames.NonTrivialArray)
	, Inner(InNer)
	{}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		ScriptArray& Array = Ctx.Request.GetRange<ScriptArray>();

		int32 NumDestroy = Info.bDestructor * Array.Num();
		DestroyValues(Inner, static_cast<uint8*>(Array.GetData()), NumDestroy, Info.ItemSize);

		uint64 NewNum = Ctx.Request.NumTotal();
		Array.SetNumUninitialized(static_cast<int32>(NewNum), Info.ItemSize, Info.ItemAlign);
		InitItems(NewNum, Array.GetData());
		
		Ctx.Items.Set(Array.GetData(), NewNum, Info.ItemSize);
	}

	inline void InitItems(uint64 Num, void* Items) const
	{
		if (Info.bConstructor)
		{
			ConstructValues(Inner, static_cast<uint8*>(Items), IntCastChecked<int32>(Num), Info.ItemSize);
		}
		else if (Num)
		{
			FMemory::Memzero(Items, Num * Info.ItemSize);
		}
	}
};

template<ELeafType Type, ELeafWidth Width>
TLeafArrayBinding<Type, Width>::TLeafArrayBinding()
: ILeafRangeBinding(GUE.Typenames.LeafArray)
{}

template<ELeafType Type, ELeafWidth Width>
void TLeafArrayBinding<Type, Width>::SaveLeaves(const void* Range, FLeafRangeAllocator& Out) const
{
	const FScriptArray& Array = *static_cast<const FScriptArray*>(Range);
	if (int32 Num = Array.Num())
	{
		void* Dst = Out.AllocateNonEmptyRange(Num, Width);
		FMemory::Memcpy(Dst, Array.GetData(), NumBytes(Num));
	}
}

template<ELeafType Type, ELeafWidth Width>
void TLeafArrayBinding<Type, Width>::LoadLeaves(void* Range, FLeafRangeLoadView Leaves) const
{
	FScriptArray& Array = *static_cast<FScriptArray*>(Range);
	Array.SetNumUninitialized(static_cast<int32>(Leaves.Num()), LeafSize, LeafSize);
	Leaves.AsBitCast<Type, Width>().Copy(Array.GetData(), NumBytes(Array.Num()));
}

template<ELeafType Type, ELeafWidth Width>
bool TLeafArrayBinding<Type, Width>::DiffLeaves(const void* RangeA, const void* RangeB) const
{
	const FScriptArray& A = *static_cast<const FScriptArray*>(RangeA);
	const FScriptArray& B = *static_cast<const FScriptArray*>(RangeB);
	return Diff(A.Num(), B.Num(), A.GetData(), B.GetData(), LeafSize);
}

struct FLargeStaticArrayBinding : FRefCountedItemRangeBinding
{
	uint32 Num;
	uint32 Stride;

	FLargeStaticArrayBinding(uint32 InNum, uint32 InStride)
	: FRefCountedItemRangeBinding(GUE.Typenames.StaticArray)
	, Num(InNum)
	, Stride(InStride)
	{}

	virtual void				ReadItems(FSaveRangeContext& Ctx) const override	{ Ctx.Items.SetAll(Ctx.Request.Range, Num, Stride); }
	virtual void				MakeItems(FLoadRangeContext& Ctx) const override	{ Ctx.Items.Set(&Ctx.Request.GetRange<uint8>(), Num, Stride); }
};

inline FRefCountedCustomBinding* CreateOverridableArrayBinding(FArrayProperty* ArrayProperty, FMemberBinding InnerBinding, FBindId BindId, FDeclId DeclId);

FArrayPropertyBindings::~FArrayPropertyBindings()
{
	for (TPair<FArrayPropertyInfo, FRefCountedItemRangeBinding*>& Cached : Trivials)
	{
		FMemory::Free(Cached.Value);
	}
	for (TPair<uint64, FRefCountedItemRangeBinding*>& Cached : LargeStaticArrays)
	{
		FMemory::Free(Cached.Value);
	}
	for (TPair<FBindId, FRefCountedCustomBinding*>& Cached : OverridableBindings)
	{
		delete Cached.Value;
	}
}

template<typename ScriptArray>
FRefCountedItemRangeBinding* FArrayPropertyBindings::CreateTrivial(FArrayPropertyInfo Info)
{
	static_assert(std::is_trivially_destructible_v<TTrivialArrayBinding<ScriptArray>>);
	return Trivials.Emplace(Info, new TTrivialArrayBinding<ScriptArray>(Info));
}

template<typename ScriptArray>
IItemRangeBinding* FArrayPropertyBindings::CreateNonTrivial(FArrayPropertyInfo Info, FProperty* Inner)
{
	static_assert(std::is_trivially_destructible_v<TNonTrivialArrayBinding<ScriptArray>>);
	IItemRangeBinding* Out = new TNonTrivialArrayBinding<ScriptArray>(Info, Inner);
	return Out;
}

FRangeBinding FArrayPropertyBindings::RangeBindTrivial(FArrayPropertyInfo Info, uint64 InnerCastFlags)
{
	if (HasAny<LeafMask>(InnerCastFlags) && !Info.bFreezable)
	{
		uint32 SizeIdx = FMath::FloorLog2NonZero(Info.ItemSize);
		check(SizeIdx < 4);

		// Note that we throw away enum schema, only size not needed to load/save enums
		if (HasAny<IntSMask | IntUMask | CASTCLASS_FEnumProperty>(InnerCastFlags))
		{
			return Integers[HasAny<IntSMask>(InnerCastFlags)][SizeIdx];
		}

		check(HasAny<CASTCLASS_FFloatProperty | CASTCLASS_FDoubleProperty | CASTCLASS_FBoolProperty >(InnerCastFlags));
		const ILeafRangeBinding& Binding = HasAny<CASTCLASS_FBoolProperty>(InnerCastFlags)
			? DownCast(Bool) : (HasAny<CASTCLASS_FFloatProperty>(InnerCastFlags) ? DownCast(Float) : Double);
		return FRangeBinding(Binding, SizeType);
	}
	else if (FRefCountedItemRangeBinding** Cached = Trivials.Find(Info))
	{
		++(*Cached)->RefCount;
		return FRangeBinding(**Cached, SizeType);
	}

	FRefCountedItemRangeBinding* New = Info.bFreezable	? CreateTrivial<FFreezableScriptArray>(Info)
														: CreateTrivial<FScriptArray>(Info);
	return FRangeBinding(*New, SizeType);
}

FRangeBinding FArrayPropertyBindings::RangeBindNonTrivial(FArrayPropertyInfo Info, FProperty* Inner)
{
	// Todo: Ownership, Cache and share per shape instead of per property
	// by making FProperty ctor/dtor extractable, currently unique
	IItemRangeBinding* Out = Info.bFreezable
		? CreateNonTrivial<FFreezableScriptArray>(Info, Inner)
		: CreateNonTrivial<FScriptArray>(Info, Inner);
	return FRangeBinding(*Out, ESizeType::S32);
}

FRangeBinding FArrayPropertyBindings::RangeBindLargeStaticArray(uint32 Num, uint32 Stride, bool bAddSchemaRef)
{
	uint64 Key = static_cast<uint64>(Num) << 32 | Stride;
	if (FRefCountedItemRangeBinding** Cached = LargeStaticArrays.Find(Key))
	{
		(*Cached)->RefCount += bAddSchemaRef;
		return FRangeBinding(**Cached, ESizeType::U32);
	}

	// A cache miss implies no live wrapper schema references this shape yet
	check(bAddSchemaRef);
	static_assert(std::is_trivially_destructible_v<FLargeStaticArrayBinding>);
	FRefCountedItemRangeBinding* New = new FLargeStaticArrayBinding(Num, Stride);
	LargeStaticArrays.Emplace(Key, New);
	return FRangeBinding(*New, ESizeType::U32);
}

FBindId FArrayPropertyBindings::BindOverridableArray(FArrayProperty* Property, FMemberBinding InnerBinding)
{
	FProperty* Inner = Property->Inner;
	FArrayPropertyInfo Info(Property);

	check(Info.IsTrivial());

	FBothType Param = InnerBinding.IndexParameterName(GUE.Names);
	FType BindType = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.TrivialArray, MakeArrayView(&Param.BindType, 1))) };
	FBindId BindId = GUE.Names.IndexBindId(BindType);

	if (FRefCountedCustomBinding** Cached = OverridableBindings.Find(BindId))
	{
		++(*Cached)->RefCount;
		return BindId;
	}

	FType DeclType = Param.IsLowered()
		? FType{ GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.TrivialArray, MakeArrayView(&Param.DeclType, 1))) }
	: BindType;
	FDeclId DeclId = Param.IsLowered() ? GUE.Names.IndexDeclId(DeclType) : LowerCast(BindId);

	OverridableBindings.Emplace(BindId, CreateOverridableArrayBinding(Property, InnerBinding, BindId, DeclId));
	return BindId;
}

FRangeBinding FArrayPropertyBindings::RangeBind(FArrayProperty* Property)
{
	FProperty* Inner = Property->Inner;
	FArrayPropertyInfo Info(Property);
	if (Info.IsTrivial())
	{
		return RangeBindTrivial(Info, Inner->GetCastFlags());
	}
	return RangeBindNonTrivial(Info, Inner);
}

void FArrayPropertyBindings::RangeUnbind(FRangeMemberBinding RangeMember, FArrayProperty* Property)
{
	// Todo: remove FProperty need

	FProperty* Inner = Property->Inner;
	uint64 InnerCastFlags = Inner->GetCastFlags();
	FArrayPropertyInfo Info(Property);
	if (!Info.IsTrivial())
	{
		// Non Trivials are unique and not shared, so there is no refcount to drop
		// Todo: leak, load plans reference the binding directly and blueprint regeneration
		// drops mid-load, corrupting live batches. Leak it until load plans are handled
		//IItemRangeBinding* Binding = const_cast<IItemRangeBinding*>(&RangeMember.RangeBindings[0].AsItemBinding());
		//FMemory::Free(Binding);
	}
	// Shared leaf bindings are factory members and never released
	else if (!HasAny<LeafMask>(Inner->GetCastFlags()) || Info.bFreezable)
	{
		FRefCountedItemRangeBinding*& Cached = Trivials.FindChecked(Info);
		if (--Cached->RefCount == 0)
		{
			// Todo: leak, load plans reference the binding directly and blueprint regeneration
			// drops mid-load, corrupting live batches. Leak it until load plans are handled
			//FMemory::Free(Cached);
			Trivials.Remove(Info);
		}
	}
}

void FArrayPropertyBindings::UnbindBindStaticArray(FBindId StaticArrayId, uint32 ArrayDim, uint32 ElementSize)
{
	// if the array dim is bigger than the max member declaration 
	// then the static array will be bound as a struct with one range binding
	// otherwise it will be bound a regular struct with members which simply needs to be dropped
	if (ArrayDim > FStructDeclaration::MaxMembers)
	{
		uint64 Key = static_cast<uint64>(ArrayDim) << 32 | ElementSize;
		RangeUnbindLargeStaticArray(Key);
	}
	GUE.Schemas.DropStruct(StaticArrayId);
}

void FArrayPropertyBindings::RangeUnbindLargeStaticArray(uint64 Key)
{
	FRefCountedItemRangeBinding*& Cached = LargeStaticArrays.FindChecked(Key);
	if (--Cached->RefCount == 0)
	{
		// Todo: leak, load plans reference the binding directly and blueprint regeneration
		// drops mid-load, corrupting live batches. Leak it until load plans are handled
		//FMemory::Free(Cached);
		LargeStaticArrays.Remove(Key);
	}
}

void FArrayPropertyBindings::UnbindOverridableArray(FBindId Id, FArrayProperty*)
{
	FRefCountedCustomBinding*& Cached = OverridableBindings.FindChecked(Id);
	if (--Cached->RefCount == 0)
	{
		// Todo: leak, load plans 
		//delete Cached;
		GUE.Customs.DropStruct(Id);
		OverridableBindings.Remove(Id);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

// Helpers to avoid using leaf FProperty instances after binding
//
// Below must match FFloatProperty, FDoubleProperty, FBoolProperty, FEnumProperty, TNumericProperty
// Identical() and GetValueTypeHashInternal() implementations perfectly except not supporting nullptrs
inline uint32	LeafPropertyHash(float In)											{ return ::UE::PreciseFPHash(In); }
inline uint32	LeafPropertyHash(double In)											{ return ::UE::PreciseFPHash(In); }
inline bool		LeafPropertyIdentical(float A, float B)								{ return ::UE::PreciseFPEqual(A, B); }
inline bool		LeafPropertyIdentical(double A, double B)							{ return ::UE::PreciseFPEqual(A, B); }
template<typename T>
inline uint32	LeafPropertyHash(T In) requires (std::is_unsigned_v<T>)				{ return ::GetTypeHash(In); }
template<typename T>
inline bool		LeafPropertyIdentical(T A, T B) requires (std::is_unsigned_v<T>)	{ return A == B; }

template<EPropertyKind Kind>
struct TEquivalentLeafType									{ using Type = void; };
template<> struct TEquivalentLeafType<EPropertyKind::Bool>	{ using Type = bool; };
template<> struct TEquivalentLeafType<EPropertyKind::U8>	{ using Type = uint8; };
template<> struct TEquivalentLeafType<EPropertyKind::U16>	{ using Type = uint16; };
template<> struct TEquivalentLeafType<EPropertyKind::U32>	{ using Type = uint32; };
template<> struct TEquivalentLeafType<EPropertyKind::U64>	{ using Type = uint64; };
template<> struct TEquivalentLeafType<EPropertyKind::F32>	{ using Type = float; };
template<> struct TEquivalentLeafType<EPropertyKind::F64>	{ using Type = double; };

template<EPropertyKind Kind>
using EquivalentLeafType = typename TEquivalentLeafType<Kind>::Type;

template<typename LeafType>
uint32 LeafHash(const void* In)
{
	return LeafPropertyHash(*static_cast<const LeafType*>(In));
}

template<typename LeafType>
bool LeafIdentical(const void* A, const void* B)
{
	return LeafPropertyIdentical(*static_cast<const LeafType*>(A), *static_cast<const LeafType*>(B));
}

template<typename LeafType>
inline auto CastAs(FLeafRangeLoadView In)
{
	if constexpr (std::is_floating_point_v<LeafType>)
	{
		return In.As<LeafType>();
	}
	else
	{
		return In.AsBitCast<LeafType>();
	}
}

inline EPropertyKind GetPropertyKind(FLeafBindType In)
{
	ELeafType Type = ToLeafType(In.Bind.Type);
	ELeafWidth Width = In.Basic.Width;

	if (Type == ELeafType::Float)
	{
		return Width == ELeafWidth::B32 ? EPropertyKind::F32 : EPropertyKind::F64;
	}
	else if (Type == ELeafType::Bool)
	{
		return EPropertyKind::Bool;
	}
	else switch (Width)
	{
		case ELeafWidth::B8:	return EPropertyKind::U8;
		case ELeafWidth::B16:	return EPropertyKind::U16;
		case ELeafWidth::B32:	return EPropertyKind::U32;
		default:				return EPropertyKind::U64;
	}								
}

static EPropertyKind GetPropertyKind(FMemberBinding In)
{
	return (In.RangeBindings.Num() > 0) ? EPropertyKind::Range
										: In.InnermostType.IsStruct()
										? EPropertyKind::Struct
										: GetPropertyKind(In.InnermostType.AsLeaf());
}

////////////////////////////////////////////////////////////////////////////////////////////////

// Inner leaf property, e.g. FEnumProperty, FNumericProperty
template<Arithmetic EquivalentType>
struct TInnerLeafProperty
{
	static constexpr EMemberKind	Kind = EMemberKind::Leaf;
	static constexpr bool			bConstruct = false;
	static constexpr bool			bDestruct = false;
	static constexpr bool			bHashable = true;
	static constexpr int32			Size = sizeof(EquivalentType);

	TInnerLeafProperty(FProperty* In) { check(Size == In->GetElementSize());}

	inline static void				InitItem(void* In)						{} // Note doesn't zero out items about to be overwritten
	inline static void				DestroyItem(void* In)					{}
	inline static EquivalentType	Cast(const void* In)					{ return *static_cast<const EquivalentType*>(In); } // Todo: Consider if BitCast is needed
	inline static uint32			Hash(const void* In)					{ return LeafPropertyHash(Cast(In)); }
	inline static bool				Identical(const void* A, const void* B) { return LeafPropertyIdentical(Cast(A), Cast(B)); }
};

// Inner struct-bound property, e.g. FStructProperty, FNameProperty, FObjectProperty
// Inner range-bound property, e.g. FArrayProperty, FStringProperty, FSetProperty, FOptionalProperty
template <EMemberKind InKind>
struct TInnerStructuralProperty
{
	static constexpr EMemberKind	Kind = InKind;

	FProperty*						Property;
	uint32							Size;
	bool							bConstruct;
	bool							bDestruct;
	bool							bHashable;

	TInnerStructuralProperty(FProperty* In)
	: Property(In)
	, Size(In->GetElementSize())
	, bConstruct(HasConstructor(In))
	, bDestruct(HasDestructor(In))
	, bHashable(HasHash(In))
	{}

	inline void						InitItem(void* Item) const
	{ 
		if (bConstruct)
		{
			ConstructValue(Property, Item);
		}
		else
		{
			FMemory::Memzero(Item, Size);
		}
	}

	inline void						DestroyItem(void* Item) const
	{
		if (bDestruct)
		{
			DestroyValue(Property, Item);
		}
	}
};

template<EPropertyKind Kind> struct TSelectInnerProperty		{ using Type = TInnerLeafProperty<EquivalentLeafType<Kind>>; };
template<> struct TSelectInnerProperty<EPropertyKind::Range>	{ using Type = TInnerStructuralProperty<EMemberKind::Range>; };
template<> struct TSelectInnerProperty<EPropertyKind::Struct>	{ using Type = TInnerStructuralProperty<EMemberKind::Struct>; };

template<EPropertyKind Kind>
using TInnerProperty = typename TSelectInnerProperty<Kind>::Type;

template<typename InnerPropertyType>
inline auto	MakeHashFn(const InnerPropertyType& Inner)
{
	if constexpr (InnerPropertyType::Kind == EMemberKind::Leaf)
	{
		return &InnerPropertyType::Hash;
	}
	else
	{
		return [P = Inner.Property](const void* In) { return HashValue(P, In); };
	}
}

template<typename InnerPropertyType>
inline auto	MakeIdenticalFn(const InnerPropertyType& Inner)
{
	if constexpr (InnerPropertyType::Kind == EMemberKind::Leaf)
	{
		return &InnerPropertyType::Identical;
	}
	else
	{
		return [P = Inner.Property](const void* A, const void* B) { return P->Identical(A, B); };
	}
}

template<typename InnerPropertyType>
inline void InitStridedItems(const InnerPropertyType& Inner, void* Items, uint64 Num, SIZE_T Stride)
{
	if constexpr (InnerPropertyType::Kind == EMemberKind::Leaf)
	{}
	else if (Inner.bConstruct)
	{
		ConstructValues(Inner.Property, static_cast<uint8*>(Items), IntCastChecked<int32>(Num), Stride);
	}
	else
	{
		MemzeroStrided(static_cast<uint8*>(Items), IntCastChecked<int32>(Num), Inner.Size, Stride);
	}
}

template<typename InnerPropertyType>
inline void DestroyStridedItems(const InnerPropertyType& Inner, void* Items, uint64 Num, SIZE_T Stride)
{
	if constexpr (InnerPropertyType::Kind == EMemberKind::Leaf)
	{}
	else if (Inner.bDestruct)
	{
		DestroyValues(Inner.Property, static_cast<uint8*>(Items), IntCastChecked<int32>(Num), Stride);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

template<typename EquivalentType>
struct TLeafRangeSerializer
{
	using RangeSaver = TLeafRangeSaver<EquivalentType>;
	static constexpr SIZE_T	Size = sizeof(EquivalentType);

	FLeafBindType			LeafBindType;
	FMemberType				InnerType;
	FOptionalInnerId		EnumId;

	explicit TLeafRangeSerializer(FMemberBinding In)
	: LeafBindType(In.InnermostType.AsLeaf())
	, InnerType(ToLeafType(LeafBindType))
	, EnumId(In.InnermostId)
	{
		check(In.RangeBindings.IsEmpty());
		check(InnerType.AsLeaf().Width == WidthOf(Size));
	}

	inline static EquivalentType Cast(const void* In)
	{
		return *static_cast<const EquivalentType*>(In);
	}

	inline FMemberSchema MakeMemberSchema() const
	{
		return { FMemberType(DefaultRangeMax), InnerType, 1, EnumId, nullptr };
	}

	inline FMemberSpec SpecMember() const
	{
		return DefaultRangeOf(FMemberSpec(InnerType, FOptionalInnerId(EnumId)));
	}

	inline FLeafMemberBinding GetMemberBinding() const
	{
		return { FUnpackedLeafBindType(LeafBindType), ToOptionalEnum(EnumId), 0 };
	}

	inline static EquivalentType SaveItem(const void* In, const FSaveContext&)
	{
		return Cast(In);
	}

	inline static void LoadItem(void* Dst, FByteReader& SrcBytes, FBitCacheReader& SrcBits, FOptionalSchemaId, const FLoadBatch&) requires (std::is_same_v<EquivalentType, bool>)
	{
		*static_cast<bool*>(Dst) = SrcBits.GrabNext(SrcBytes);
	}

	inline static void LoadItem(void* Dst, FByteReader& SrcBytes, FBitCacheReader&, FOptionalSchemaId, const FLoadBatch&)
	{
		*static_cast<EquivalentType*>(Dst) = Cast(SrcBytes.GrabBytes(Size));
	}
};

struct FStructRangeSerializer
{
	using RangeSaver = FStructRangeSaver;
	
	FMemberType				InnerType;
	FBindId					SaveId;

	explicit FStructRangeSerializer(FMemberBinding Item)
	: InnerType(Item.InnermostType.AsStruct())
	, SaveId(Item.InnermostId.Get().AsStruct())
	{
		check(Item.RangeBindings.IsEmpty());
	}

	inline FMemberSchema MakeMemberSchema() const
	{
		return { FMemberType(DefaultRangeMax), InnerType, 1, FInnerId(SaveId), nullptr };
	}

	inline FMemberSpec SpecMember() const
	{
		// Lowercast is safe since FProperty doesnt support type-erasure
		return DefaultRangeOf(LowerCast(SaveId));
	}

	inline FStructMemberBinding GetMemberBinding() const
	{
		return { InnerType.AsStruct(), SaveId, 0 };
	}

	inline FBuiltStruct* SaveItem(const void* In, const FSaveContext& Ctx) const
	{
		return SaveStruct(In, SaveId, Ctx);
	}

	void LoadItem(void* Dst, FByteReader& SrcBytes, FBitCacheReader&, FOptionalSchemaId LoadId, const FLoadBatch& Batch) const
	{
		LoadStruct(Dst, FByteReader(SrcBytes.GrabSkippableSlice()), static_cast<FStructSchemaId>(LoadId.Get()), Batch);
	}
};

struct FNestedRangeSerializer
{
	using RangeSaver = FNestedRangeSaver;

	FOptionalInnerId								InnermostSaveId;
	uint16											NumInners;
	TArray<FMemberType, TInlineAllocator<8>>		InnerTypes;
	TArray<FMemberBindType, TInlineAllocator<8>>	InnerBindTypes;
	TArray<FRangeBinding, TInlineAllocator<2>>		InnerBindings;

	explicit FNestedRangeSerializer(FMemberBinding Item)
	: InnermostSaveId(Item.InnermostId)
	, NumInners(IntCastChecked<uint16>(1 + Item.RangeBindings.Num()))
	, InnerBindings(Item.RangeBindings)
	{
		check(NumInners >= 2);
		for (FRangeBinding Inner : Item.RangeBindings)
		{
			InnerTypes.Emplace(Inner.GetSizeType());
			InnerBindTypes.Emplace(Inner.GetSizeType());
		}
		InnerTypes.Emplace(Item.InnermostType.IsStruct() ? FMemberType(Item.InnermostType.AsStruct()) 
														 : FMemberType(ToLeafType(Item.InnermostType.AsLeaf())));
		InnerBindTypes.Emplace(Item.InnermostType);
	}

	inline FMemberSchema MakeMemberSchema() const
	{
		return { FMemberType(DefaultRangeMax), InnerTypes[0], NumInners, InnermostSaveId, InnerTypes.GetData() };
	}

	inline FMemberSpec SpecMember() const
	{
		// InnermostSaveId is safe since FProperty doesnt support type-erasure
		return DefaultRangeOf(FMemberSpec(InnerTypes, InnermostSaveId));
	}

	inline FRangeMemberBinding GetMemberBinding() const
	{
		return { InnerBindTypes.GetData() + 1, InnerBindings.GetData(), static_cast<uint16>(NumInners - 1), InnermostSaveId, 0 };
	}

	FBuiltRange* SaveItem(const void* In, const FSaveContext& Ctx) const
	{
		return SaveRange(In, GetMemberBinding(), Ctx);
	}

	inline void LoadItem(void* Dst, FByteReader& SrcBytes, FBitCacheReader& SrcBits, FOptionalSchemaId InnermostLoadId, const FLoadBatch& Batch) const
	{
		FRangeLoadSchema Schema = { InnerTypes[1], InnermostLoadId, InnerTypes.GetData() + 2, Batch};
		LoadRange(Dst, SrcBytes, SrcBits, DefaultRangeMax, Schema, InnerBindings);
	}
};

template<EPropertyKind Kind> struct TSelectRangeSerializer		{ using Type = TLeafRangeSerializer<EquivalentLeafType<Kind>>; };
template<> struct TSelectRangeSerializer<EPropertyKind::Range>	{ using Type = FNestedRangeSerializer; };
template<> struct TSelectRangeSerializer<EPropertyKind::Struct>	{ using Type = FStructRangeSerializer; };

template<EPropertyKind Kind>
using TPropertyRangeSerializer = typename TSelectRangeSerializer<Kind>::Type;

template<EPropertyKind Kind> struct TSelectMemberBinding { using Type = FLeafMemberBinding; };
template<> struct TSelectMemberBinding<EPropertyKind::Range> { using Type = FRangeMemberBinding; };
template<> struct TSelectMemberBinding<EPropertyKind::Struct> { using Type = FStructMemberBinding; };

template<EPropertyKind Kind>
using TPropertyMemberBinding = typename TSelectMemberBinding<Kind>::Type;

template<EPropertyKind KeyKind, EPropertyKind ValueKind>
struct TPairRangeSerializer : public FStructRangeSerializer
{
	uint64										ValueOffset;
	TPropertyMemberBinding<KeyKind>				KeyMemberBinding;
	TPropertyMemberBinding<ValueKind>			ValueMemberBinding;
	mutable FStructDeclarationPtr				DeclarationPtr;

	TPairRangeSerializer(FMemberBinding Pair, const TPropertyMemberBinding<KeyKind>& InKeyMemberBinding, const TPropertyMemberBinding<ValueKind>& InValueMemberBinding, uint64 InValueOffset)
	: FStructRangeSerializer(Pair)
	, ValueOffset(InValueOffset)
	, KeyMemberBinding(InKeyMemberBinding)
	, ValueMemberBinding(InValueMemberBinding)
	{
		check(Pair.InnermostType.IsStruct());
	}

	inline FBuiltStruct* SaveItem(const void* In, const FSaveContext& Ctx) const
	{
		if (!DeclarationPtr)
		{
			DeclarationPtr = &Ctx.Schemas.GetDeclaration(SaveId);
		}
		
		const FStructDeclaration& Declaration = *DeclarationPtr;
		
		// todo: find a way to reuse this instead of reconstructing (might be able to keep as a reusable mutable member if there are no thread safety concerns)
		FMemberBuilder Builder;
		const uint8* Pair = static_cast<const uint8*>(In);

		// todo: temp solution to disable delta serialization until we extend SaveMember API
		FSaveContext NoDefaults(Ctx);
		NoDefaults.Defaults = nullptr;
		SaveMember(Builder, Pair,				GUE.Members.Key,	NoDefaults, KeyMemberBinding);
		SaveMember(Builder, Pair + ValueOffset,	GUE.Members.Value,	Ctx,		ValueMemberBinding);
		return Builder.BuildAndReset(Ctx.Scratch, Declaration, Ctx.Schemas.GetDebug());
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////

#if !UE_USE_COMPACT_SET_AS_DEFAULT
inline FScriptSparseArray& AsSparseArray(FScriptSet& In) { return reinterpret_cast<FScriptSparseArray&>(In); }
inline FScriptSparseArray& AsSparseArray(FScriptMap& In) { return reinterpret_cast<FScriptSparseArray&>(In); }

// @pre Elems.Num() > 0
inline FExistingItemSlice GetContiguousSlice(int32 Idx, const FScriptSparseArray& Elems, const uint8* Data, SIZE_T Stride)
{
	checkSlow(!Elems.IsEmpty());
	int32 Num = 1;
	for (;!Elems.IsValidIndex(Idx); ++Idx) { checkSlow(Idx < Elems.GetMaxIndex()); }
	for (; Elems.IsValidIndex(Idx + Num); ++Num) {}
	return { Data + NumBytes(Idx, Stride), static_cast<uint64>(Num) };
}

// Save flat TSet/TMap
inline void ReadSparseItems(FExistingItems& Dst, const FScriptSparseArray& Src, const FScriptSparseArrayLayout& Layout)
{
	const uint8* Data = static_cast<const uint8*>(Src.GetData(0, Layout));

	if (Src.IsEmpty())
	{
		Dst.SetAll(nullptr, 0, Layout.Size);
	}
	else if (FExistingItemSlice LastRead = Dst.Slice)
	{
		// Continue partial response
		int64 PriorBytesRead = static_cast<const uint8*>(LastRead.Data) - Data;
		check(PriorBytesRead % Layout.Size == 0);
		int32 LastIdx = (int32)(PriorBytesRead / Layout.Size);
		int32 NextIdx = (int32)(LastIdx + LastRead.Num + /* skip one known invalid */ 1);
		check(NextIdx < Src.GetMaxIndex());
		Dst.Slice = GetContiguousSlice(NextIdx, Src, Data, Layout.Size);
	}
	else if (Src.IsCompact())
	{
		Dst.SetAll(Data, static_cast<uint64>(Src.Num()), Layout.Size);
	}
	else
	{
		// Start partial response
		Dst.NumTotal = Src.Num();
		Dst.Stride = Layout.Size;
		Dst.Slice = GetContiguousSlice(0, Src, Data, Layout.Size);
	}
}
#endif

template<typename ScriptSet>
inline bool IsCompact(const ScriptSet& Set)
{
	return Set.NumUnchecked() == Set.GetMaxIndex();
}

// There's no TScriptSparseArray::SetNumUninitialized() (yet), 
// reserve using Empty() and add items one by one instead
template<class ScriptType, class LayoutType>
uint8* SetNumUninitialized(ScriptType& Dst, const LayoutType& Layout, uint64 Num)
{
	check(Dst.IsEmpty());
	Dst.Empty(static_cast<int32>(Num), Layout);
	for (uint64 Idx = 0; Idx < Num; ++Idx)
	{
		Dst.AddUninitialized(Layout);
	}
	check(IsCompact(Dst));

	return static_cast<uint8*>(Dst.GetData(0, Layout));
}

////////////////////////////////////////////////////////////////////////////////////////////////

// Helps save TSet/TMap deltas
template<class ScriptType, class LayoutType>
struct TSubSetIterator
{
	const LayoutType			Layout;
	const ScriptType&			Set;
	const TBitArray<>&			Subset;
	const int32					Max;
	int32						Idx;

	TSubSetIterator(const LayoutType& InLayout, const ScriptType& InSet, const TBitArray<>& InSubset)
	: Layout(InLayout)
	, Set(InSet)
	, Subset(InSubset)
	, Max(InSet.GetMaxIndex())
	, Idx(Max > 0 ? Subset.Find(true) : INDEX_NONE)
	{}

	explicit operator bool() const	{ return Idx != INDEX_NONE; }
	const void* operator*() const	{ return Set.GetData(Idx, Layout); }
	void operator++()				{ Idx = ++Idx < Max ? Subset.FindFrom(true, Idx) : INDEX_NONE; }
	uint32 CountNum() const			{ return Subset.CountSetBits(); }
};

// Helps save TSet/TMap deltas
template<class ScriptType, class LayoutType, class SerializerType>
FTypedRange SaveAll(const ScriptType& Set, const LayoutType& Layout, const SerializerType& Serializer, const FSaveContext& Ctx)
{
	if (Set.IsEmpty())
	{
		return { Serializer.MakeMemberSchema(), nullptr };
	}

	typename SerializerType::RangeSaver Range(Ctx.Scratch, static_cast<uint64>(Set.Num()));
	for (int32 Idx = 0, Max = Set.GetMaxIndex(); Idx < Max; ++Idx)
	{
		if (Set.IsValidIndex(Idx))
		{
			Range.AddItem(Serializer.SaveItem(Set.GetData(Idx, Layout), Ctx));
		}
	}
	return Range.Finalize(Serializer.MakeMemberSchema());
}

// Helps save TSet/TMap deltas
template<class SubSetIteratorType, class SerializerType>
FTypedRange SaveSome(SubSetIteratorType& It, const SerializerType& Serializer, const FSaveContext& Ctx)
{
	typename SerializerType::RangeSaver Range(Ctx.Scratch, It.CountNum());
	for (; It; ++It)
	{
		Range.AddItem(Serializer.SaveItem(*It, Ctx));
	}
	return Range.Finalize(Serializer.MakeMemberSchema());
}

template<typename BindingType, typename ScriptType>
void SaveSetDelta(const BindingType& Binding, FMemberBuilder& Dst, const ScriptType& Src, const ScriptType* Default, const FSaveContext& Ctx)
{
	if (!Default)
	{
		Dst.AddRange(GUE.Members.Assign, SaveAll(Src, Binding.Layout, Binding.GetItemRange(), Ctx));
	}
	else if (Default->IsEmpty())
	{
		if (!Src.IsEmpty())
		{
			Dst.AddRange(GUE.Members.Insert, SaveAll(Src, Binding.Layout, Binding.GetItemRange(), Ctx));
		}
	}
	else if (Src.IsEmpty())
	{
		Dst.AddRange(GUE.Members.Remove, SaveAll(*Default, Binding.Layout, Binding.GetKeyRange(), Ctx));
	}
	else // Neither are empty
	{
		TBitArray<> RemoveIds(false, Default->GetMaxIndex());
		for (int32 Idx = 0, Max = Default->GetMaxIndex(); Idx < Max; ++Idx)
		{
			RemoveIds[Idx] = Default->IsValidIndex(Idx) && !Binding.HasKey(Src, Default->GetData(Idx, Binding.Layout));
		}
		if (typename BindingType::SubSetIterator Removed{Binding.Layout, *Default, RemoveIds})
		{
			Dst.AddRange(GUE.Members.Remove, SaveSome(Removed, Binding.GetKeyRange(), Ctx));
		}
			
		TBitArray<> InsertIds(false, Src.GetMaxIndex());
		for (int32 Idx = 0, Max = Src.GetMaxIndex(); Idx < Max; ++Idx)
		{
			InsertIds[Idx] = Src.IsValidIndex(Idx) && !Binding.HasItem(*Default, Src.GetData(Idx, Binding.Layout));
		}
		if (typename BindingType::SubSetIterator Inserted{Binding.Layout, Src, InsertIds})
		{
			Dst.AddRange(GUE.Members.Insert, SaveSome(Inserted, Binding.GetItemRange(), Ctx));
		}
	}
}

template<typename BindingType, typename ScriptType>
void SaveSetOverrides(const BindingType& Binding, FMemberBuilder& Dst, const ScriptType& Src, const ScriptType* Default, const FSaveContext& Ctx,
					  const FOverriddenPropertySet* Overrides)
{
	if (Overrides && Default)
	{
		TBitArray<> RemoveIds(false, Default->GetMaxIndex());
		TBitArray<> InsertIds(false, Src.GetMaxIndex());
		TBitArray<> ModifyIds(false, Src.GetMaxIndex());
		bool bIsFullyReplaced = false;

		Binding.SaveOverrides(Dst, Src, *Default, *Overrides, RemoveIds, InsertIds, ModifyIds, bIsFullyReplaced);

		if (bIsFullyReplaced)
		{
			Dst.AddRange(GUE.Members.Assign, SaveAll(Src, Binding.Layout, Binding.GetItemRange(), Ctx));
		}
		else
		{
			if (typename BindingType::SubSetIterator Removed{ Binding.Layout, *Default, RemoveIds })
			{
				Dst.AddRange(GUE.Members.Remove, SaveSome(Removed, Binding.GetKeyRange(), Ctx));
			}
			if (typename BindingType::SubSetIterator Inserted{ Binding.Layout, Src, InsertIds })
			{
				Dst.AddRange(GUE.Members.Insert, SaveSome(Inserted, Binding.GetItemRange(), Ctx));
			}
			if (typename BindingType::SubSetIterator Modified{ Binding.Layout, Src, ModifyIds })
			{
				Dst.AddRange(GUE.Members.Modify, SaveSome(Modified, Binding.GetItemRange(), Ctx));
			}
		}
	}
	else
	{
		SaveSetDelta(Binding, Dst, Src, Default, Ctx);
	}
}

template<typename BindingType, typename ScriptType>
void InsertSetItems(const BindingType& Binding, ScriptType& Dst, FRangeLoadView Items)
{
	// Insert
	if (Dst.IsEmpty())
	{
		Binding.AssignEmpty(Dst, Items);
	}
	else
	{
		Binding.InsertNonEmpty(Dst, Items);
	}
}

template<typename BindingType, typename ScriptType>
void LoadSetDelta(const BindingType& Binding, ScriptType& Dst, FStructLoadView Src, FOverriddenPropertySet* Overrides = nullptr)
{
	FMemberLoader Members(Src);
	FOptionalMemberId Name = Members.PeekName();
	FRangeLoadView Range = Members.GrabRange();
	if (Name == GUE.Members.Insert)
	{
		InsertSetItems(Binding, Dst, Range);

		Binding.RestoreOverrides(Dst, Range, Overrides, EOverriddenPropertyOperation::Add);
	}
	else if (Name == GUE.Members.Assign)
	{
		Binding.DestroyAll(Dst);
		Dst.Empty(Dst.Max(), Binding.Layout);
		Binding.AssignEmpty(Dst, Range);

		Binding.RestoreOverrides(Dst, Range, Overrides, EOverriddenPropertyOperation::Replace);
	}
	else if (Name == GUE.Members.Remove)
	{
		Binding.RestoreOverrides(Dst, Range, Overrides, EOverriddenPropertyOperation::Remove);

		Binding.Remove(Dst, Range);
		if (Members.HasMore())
		{
			checkSlow(Members.PeekNameUnchecked() == GUE.Members.Insert);
			InsertSetItems(Binding, Dst, Members.GrabRange());
		}
	}
	else
	{
		checkSlow(Name == GUE.Members.Modify);

		Binding.RestoreOverrides(Dst, Range, Overrides, EOverriddenPropertyOperation::Modified);
	}

	checkSlow(!Members.HasMore());
}

template<typename BindingType, typename ScriptType>
inline bool DiffSet(const BindingType& Binding, const ScriptType& A, const ScriptType& B)
{
	if (A.NumUnchecked() != B.NumUnchecked())
	{
		return true;
	}

	if (A.NumUnchecked() > 0)
	{
		for (int32 IdxA = 0, MaxA = A.GetMaxIndex(); IdxA < MaxA; ++IdxA)
		{
			if (A.IsValidIndex(IdxA) && !Binding.HasItem(B, A.GetData(IdxA, Binding.Layout)))
			{
				return true;
			}
		}
	}

	return false;
}

// FDiffContext version of DiffSet that tries to generate extra debug info for nested differences inside TMaps
template<typename BindingType, typename ScriptType>
bool DiffMap(const BindingType& Binding, const ScriptType& A, const ScriptType& B, FDiffContext& Ctx)
{
	auto VerifyDebugDiff = [&Binding, &A, &B](bool bDebugDiff) -> bool
	{
#if DO_CHECK
		bool bActualDiff = DiffSet<BindingType, ScriptType>(Binding, A, B);
		check(bDebugDiff == bActualDiff);
		return bActualDiff;
#else
		return bDebugDiff;
#endif
	};

	if (A.NumUnchecked() != B.NumUnchecked())
	{
		return VerifyDebugDiff(true);
	}

	if (A.NumUnchecked() > 0)
	{
		for (int32 IdxA = 0, MaxA = A.GetMaxIndex(); IdxA < MaxA; ++IdxA)
		{
			if (!A.IsValidIndex(IdxA))
			{
				continue;
			}
			const void* KeyA = A.GetData(IdxA, Binding.Layout);
			int32 IdxB = Binding.FindKey(B, KeyA);
			if (IdxB == INDEX_NONE)
			{
				return VerifyDebugDiff(true);
			}

			const void* PairA = KeyA;
			const void* PairB = B.GetData(IdxB, Binding.Layout);
			FBindId ValueId = Binding.PairRange.SaveId;
			// Diff the whole Pair to try to generate extra nested diffs for the different values
			if (DiffStructs(PairA, PairB, ValueId, Ctx))
			{
				return VerifyDebugDiff(true);
			}

			// Fallback to the DiffSet version.
			// This is required since custom bindings may diff a more restricted subset of members than Identical.
			if (!Binding.HasItem(B, PairA))
			{
				return VerifyDebugDiff(true);
			}
		}
	}

	return VerifyDebugDiff(false);
}

////////////////////////////////////////////////////////////////////////////////////////////////

template<EPropertyKind ElemKind>
struct TSetPropertyBinding : IItemRangeBinding, FRefCountedCustomBinding
{
	using SetType = FScriptSet;
	using LeafType = EquivalentLeafType<ElemKind>;
	using SubSetIterator = TSubSetIterator<FScriptSet, FScriptSetLayout>;
	static constexpr bool bLeaves = !std::is_void_v<LeafType>;

	const FScriptSetLayout							Layout;
	const TInnerProperty<ElemKind>					Inner;
	const TPropertyRangeSerializer<ElemKind>		Range;

	const TPropertyRangeSerializer<ElemKind>& GetKeyRange() const { return Range; }
	const TPropertyRangeSerializer<ElemKind>& GetItemRange() const { return Range; }

	TSetPropertyBinding(FSetProperty* In, FMemberBinding Elem)
	: IItemRangeBinding(GUE.Typenames.Set)
	, Layout(In->SetLayout)
	, Inner(In->ElementProp)
	, Range(Elem)
	{
		check(Layout.Size == GetStride());
		check(Inner.bHashable);
	}

	inline FStructDeclarationPtr DeclareCustom(FDeclId Id) const
	{
		FMemberId Members[] = { GUE.Members.Assign, GUE.Members.Remove, GUE.Members.Insert };
		FMemberSpec RangeSpec = Range.SpecMember();
		return Declare({Id, NoId, 0, EMemberPresence::AllowSparse, Members, {RangeSpec, RangeSpec, RangeSpec}});
	}

#if UE_USE_COMPACT_SET_AS_DEFAULT
	inline SIZE_T GetStride() const requires (bLeaves)	{ return sizeof(LeafType); }
#else
	inline SIZE_T GetStride() const requires (bLeaves)	{ return sizeof(TSparseSetElement<LeafType>); }
#endif
	inline SIZE_T GetStride() const						{ return Layout.Size; }

	inline int32 FindIndex(const FScriptSet& Set, const void* Elem) const
	{
		return Set.FindIndex(Elem, Layout, MakeHashFn(Inner), MakeIdenticalFn(Inner));
	}

#if UE_USE_COMPACT_SET_AS_DEFAULT
	inline void RemoveElem(FScriptSet& Set, const void* Elem) const
	{
		if (int32 Idx = FindIndex(Set, Elem); Idx != INDEX_NONE)
		{
			Set.RemoveAt(Idx, Layout, MakeHashFn(Inner), [this](void* Data)
				{
					Inner.DestroyItem(Data);
				});
		}
	}
#else
	inline void DestroyElem(FScriptSet& Set, int32 Idx) const
	{
		Inner.DestroyItem(Set.GetData(Idx, Layout));
	}

	inline void RemoveElem(FScriptSet& Set, const void* Elem) const
	{
		if (int32 Idx = FindIndex(Set, Elem); Idx != INDEX_NONE)
		{
			DestroyElem(Set, Idx);
			Set.RemoveAt(Idx, Layout);
		}
	}
#endif
	
	inline bool HasItem(const FScriptSet& Set, const void* Elem) const
	{
		return FindIndex(Set, Elem) != INDEX_NONE;
	}

	inline bool HasKey(const FScriptSet& Set, const void* Elem) const
	{
		return HasItem(Set, Elem);
	}
	
	inline void DestroyAll(FScriptSet& Set) const requires (bLeaves) {}
	inline void DestroyAll(FScriptSet& Set) const
	{
		uint8* It = static_cast<uint8*>(Set.GetData(0, Layout));
		SIZE_T Stride = GetStride();
		if (IsCompact(Set))
		{
			DestroyStridedItems(Inner, It, Set.NumUnchecked(), Stride);
		}
		else
		{
			for (int32 Idx = 0, Max = Set.GetMaxIndex(); Idx < Max; ++Idx)
			{
				if (Set.IsValidIndex(Idx))
				{
					DestroyValue(Inner.Property, It);
				}
				It += Stride;
			}
		}
	}

	inline void RestoreOverrides(const FScriptSet& Set, FRangeLoadView Items, FOverriddenPropertySet* Overrides, EOverriddenPropertyOperation Operation) const
	{
	}
	
	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
#if UE_USE_COMPACT_SET_AS_DEFAULT
		const FScriptSet& Set = Ctx.Request.GetRange<FScriptSet>();
		Ctx.Items.SetAll(Set.GetData(0, Layout), Set.Num(), Layout.Size);
#else
		ReadSparseItems(/* out */ Ctx.Items, Ctx.Request.GetRange<FScriptSparseArray>(), Layout.SparseArrayLayout);
#endif
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		FScriptSet& Set = Ctx.Request.GetRange<FScriptSet>();
		int32 NewNum = static_cast<int32>(Ctx.Request.NumTotal());

		if (Ctx.Request.IsFirstCall())
		{
			DestroyAll(Set);
			Set.Empty(NewNum, Layout);
			if (NewNum)
			{
				uint8* Items = SetNumUninitialized(Set, Layout, NewNum);
				InitStridedItems(Inner, Items, NewNum, GetStride());
				Ctx.Items.Set(Items, Ctx.Request.NumTotal(), static_cast<uint32>(GetStride()));
				Ctx.Items.RequestFinalCall();
			}
		}
		else
		{
			check(Ctx.Request.IsFinalCall());
			Set.Rehash(Layout, MakeHashFn(Inner));
		}
	}

	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx) override
	{
		SaveSetDelta(*this, Dst, *static_cast<const FScriptSet*>(Src), static_cast<const FScriptSet*>(Base.Get()), Ctx);
	}

	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const override
	{
		check(Method == ECustomLoadMethod::Assign);
		LoadSetDelta(*this, *static_cast<FScriptSet*>(Dst), Src);
	}

	virtual bool DiffCustom(const void* A, const void* B, const FBindContext&) const override
	{
		return DiffSet(*this, *static_cast<const FScriptSet*>(A), *static_cast<const FScriptSet*>(B));
	}

	// Load into empty set
	inline void AssignEmpty(FScriptSet& Dst, FRangeLoadView Src) const
	{
		SIZE_T Stride = GetStride();
		uint8* It = SetNumUninitialized(Dst, Layout, Src.Num());
		InitStridedItems(Inner, It, Src.Num(), Stride);

		if constexpr (bLeaves)
		{
			for (LeafType Item : CastAs<LeafType>(Src.AsLeaves()))
			{
				*reinterpret_cast<LeafType*>(It) = Item;
				It += Stride;
			}
		}
		else if constexpr (ElemKind == EPropertyKind::Range)
		{
			TConstArrayView<FRangeBinding> InnerBindings = Range.InnerBindings;
			for (FRangeLoadView Item : Src.AsRanges())
			{
				LoadRange(It, Item, InnerBindings);
				It += Stride;
			}
		}
		else
		{
			for (FStructLoadView Item : Src.AsStructs())
			{
				LoadStruct(It, Item);
				It += Stride;
			}
		}

		Dst.Rehash(Layout, MakeHashFn(Inner));
	}

	// Load leaves into non-empty set
	inline void InsertNonEmpty(FScriptSet& Dst, FRangeLoadView Src) const requires(bLeaves)
	{
		auto HashFn = MakeHashFn(Inner);
		auto IdenticalFn = MakeIdenticalFn(Inner);
		for (LeafType Item : CastAs<LeafType>(Src.AsLeaves()))
		{
			Dst.FindOrAdd(&Item, Layout, HashFn, IdenticalFn, [&Item](void* Elem)
			{
				*static_cast<LeafType*>(Elem) = Item;
			});
		}
	}

	// Load structs or ranges into non-empty set
	inline void InsertNonEmpty(FScriptSet& Dst, FRangeLoadView Src) const
	{
		// Written to avoid FProperty::CopyCompleteValue_InContainer dependency
		// Items are loaded into a temporary and relocated into the set unless a duplicate existed
		TArray<uint8, TInlineAllocator<64>> TmpData;
		TmpData.SetNumUninitialized(Inner.Size);
		void* Tmp = TmpData.GetData();
		Inner.InitItem(Tmp);

		auto HashFn = MakeHashFn(Inner);
		auto IdenticalFn = MakeIdenticalFn(Inner);
		auto ConstructFn = [this, Tmp](void* Elem)
		{
			FMemory::Memcpy(Elem, Tmp, Inner.Size);	// Move construct Elem (assuming trivial relocatability)
			Inner.InitItem(Tmp);					// Reinit moved from tmp
		};

		if constexpr (ElemKind == EPropertyKind::Range)
		{
			TConstArrayView<FRangeBinding> InnerBindings = Range.InnerBindings;
			for (FRangeLoadView Item : Src.AsRanges())
			{
				LoadRange(Tmp, Item, InnerBindings);
				Dst.FindOrAdd(Tmp, Layout, HashFn, IdenticalFn, ConstructFn);
			}
		}
		else
		{
			for (FStructLoadView Item : Src.AsStructs())
			{
				LoadStruct(Tmp, Item);
				Dst.FindOrAdd(Tmp, Layout, HashFn, IdenticalFn, ConstructFn);
			}
		}

		Inner.DestroyItem(Tmp);
	}

	inline void Remove(FScriptSet& Dst, FRangeLoadView Src) const requires(bLeaves)
	{
		for (LeafType Item : CastAs<LeafType>(Src.AsLeaves()))
		{
			RemoveElem(Dst, &Item);
		}
	}

	inline void Remove(FScriptSet& Dst, FRangeLoadView Src) const
	{
		TArray<uint8, TInlineAllocator<64>> Buffer;
		Buffer.SetNumUninitialized(Inner.Size);
		Inner.InitItem(Buffer.GetData());
		void* Tmp = Buffer.GetData();

		if constexpr (ElemKind == EPropertyKind::Range)
		{
			TConstArrayView<FRangeBinding> Inners = Range.InnerBindings;
			for (FRangeLoadView Item : Src.AsRanges())
			{
				LoadRange(Tmp, Item, Inners);
				RemoveElem(Dst, Tmp);
			}
		}
		else
		{
			for (FStructLoadView Item : Src.AsStructs())
			{
				LoadStruct(Tmp, Item);
				RemoveElem(Dst, Tmp);
			}
		}

		Inner.DestroyItem(Tmp);
	}

	inline void DestroyRemoved(FScriptSet& Dst, int32 Idx) const
	{
		checkSlow(Idx < Dst.GetMaxIndex());
		checkSlow(!Dst.IsValidIndex(Idx));
		void* Elem = Dst.GetData(Idx, Layout);
		Inner.DestroyItem(Elem);
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////

FSetBindings::~FSetBindings()
{
	for (TPair<FBindId, FRefCountedCustomBinding*>& Cached : Bindings)
	{
		delete Cached.Value;
	}
}

template<EPropertyKind ItemKind>
FRefCountedCustomBinding* FSetBindings::BindNew(FSetProperty* Property, FMemberBinding Elem, FBothStructId Both)
{
	// Todo: captures Property->ElementProp for struct/range elements,
	// should own a duplicate to survive the creating class
	TSetPropertyBinding<ItemKind>* New = new TSetPropertyBinding<ItemKind>(Property, Elem);
	GUE.Customs.BindStruct(Both.BindId, *New, New->DeclareCustom(Both.DeclId), {});
	GUE.Defaults.BindZeroes(Both.BindId, Property->GetElementSize(), Property->GetMinAlignment());
	return New;
}

FRefCountedCustomBinding* FSetBindings::DeltaBindNew(FSetProperty* Property, FMemberBinding Elem, FBothStructId Both)
{
	switch (GetPropertyKind(Elem))
	{
	case EPropertyKind::Range:		return BindNew<EPropertyKind::Range >(Property, Elem, Both);
	case EPropertyKind::Struct:		return BindNew<EPropertyKind::Struct>(Property, Elem, Both);
	case EPropertyKind::Bool:		return BindNew<EPropertyKind::Bool	>(Property, Elem, Both);
	case EPropertyKind::U8:			return BindNew<EPropertyKind::U8	>(Property, Elem, Both);
	case EPropertyKind::U16:		return BindNew<EPropertyKind::U16	>(Property, Elem, Both);
	case EPropertyKind::U32:		return BindNew<EPropertyKind::U32	>(Property, Elem, Both);
	case EPropertyKind::U64:		return BindNew<EPropertyKind::U64	>(Property, Elem, Both);
	case EPropertyKind::F32:		return BindNew<EPropertyKind::F32	>(Property, Elem, Both);
	case EPropertyKind::F64:		return BindNew<EPropertyKind::F64	>(Property, Elem, Both);
	default:						check(false); return nullptr;
	}
}

FBindId FSetBindings::Bind(FSetProperty* Property, FMemberBinding Elem)
{
	check(Elem.Offset == 0);

	// Index custom delta binding struct name
	FBothType Param = Elem.IndexParameterName(GUE.Names);
	FType BindType = FType{ GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.Set, MakeArrayView(&Param.BindType, 1))) };
	FBindId BindId = GUE.Names.IndexBindId(BindType);

	if (FRefCountedCustomBinding** Cached = Bindings.Find(BindId))
	{
		++(*Cached)->RefCount;
		return BindId;
	}

	FType DeclType = Param.IsLowered()
					 ? FType{ GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.Set, MakeArrayView(&Param.DeclType, 1))) }
					 : BindType;
	FDeclId DeclId = Param.IsLowered() ? GUE.Names.IndexDeclId(DeclType) : LowerCast(BindId);

	Bindings.Emplace(BindId, DeltaBindNew(Property, Elem, {BindId, DeclId}));
	return BindId;
}

void FSetBindings::Unbind(FBindId Id, FSetProperty*)
{
	// Element bindings need no recursive unbinding: set properties can't nest
	// containers, and leaf/struct/string element bindings own no factory instances
	FRefCountedCustomBinding*& Cached = Bindings.FindChecked(Id);
	if (--Cached->RefCount == 0)
	{
		// Todo: leak, load plans 
		//delete Cached;
		GUE.Customs.DropStruct(Id);
		GUE.Defaults.Drop(Id);
		Bindings.Remove(Id);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

// Flat TMap binding
template<class ScriptMap, EPropertyKind KeyKind, EPropertyKind ValueKind>
struct TMapPropertyItemBinding : FRefCountedItemRangeBinding
{
	const FScriptMapLayout							Layout;
	const TInnerProperty<KeyKind>					InnerKey;
	const TInnerProperty<ValueKind>					InnerValue;

	TMapPropertyItemBinding(FMapProperty* In)
	: FRefCountedItemRangeBinding(GUE.Typenames.Map)
	, Layout(In->MapLayout)
	, InnerKey(In->KeyProp)
	, InnerValue(In->ValueProp)
	{
		check(InnerKey.Size <= static_cast<uint64>(Layout.ValueOffset));
		check(InnerValue.Size <= static_cast<uint64>(Layout.SetLayout.Size - Layout.ValueOffset));
	}

	inline SIZE_T GetStride() const	{ return Layout.SetLayout.Size; }

	inline uint8* InitMap(ScriptMap& Map, int32 Num) const
	{
		uint8* It = SetNumUninitialized(Map, Layout, Num);
		InitStridedItems(InnerKey, It, Num, GetStride());
		InitStridedItems(InnerValue, It + Layout.ValueOffset, Num, GetStride());
		return It;
	}
	
	inline void Rehash(ScriptMap& Map) const
	{
		Map.Rehash(Layout, MakeHashFn(InnerKey));
	}

	inline void DestroyAll(ScriptMap& Map) const
	{
		if (InnerKey.bDestruct || InnerValue.bDestruct)
		{
			const SIZE_T Stride = GetStride();
			const int32 ValueOffset = Layout.ValueOffset;
			const int32 Num = Map.NumUnchecked();
			uint8* It = static_cast<uint8*>(Map.GetData(0, Layout));
			if (IsCompact(Map))
			{
				DestroyStridedItems(InnerKey, It, Num, Stride);
				DestroyStridedItems(InnerValue, It + ValueOffset, Num, Stride);
			}
			else
			{
				for (int32 Idx = 0, Max = Map.GetMaxIndex(); Idx < Max; ++Idx)
				{
					if (Map.IsValidIndex(Idx))
					{
						InnerKey.DestroyItem(It);
						InnerValue.DestroyItem(It + ValueOffset);
					}
					It += Stride;
				}
			}
		}
	}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
#if UE_USE_COMPACT_SET_AS_DEFAULT
		const FScriptMap& Set = Ctx.Request.GetRange<FScriptMap>();
		Ctx.Items.SetAll(Set.GetData(0, Layout), Set.Num(), Layout.SetLayout.Size);
#else
		ReadSparseItems(/* out */ Ctx.Items, Ctx.Request.GetRange<FScriptSparseArray>(), Layout.SetLayout.SparseArrayLayout);
#endif
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		ScriptMap& Map = Ctx.Request.GetRange<ScriptMap>();
		int32 NewNum = static_cast<int32>(Ctx.Request.NumTotal());

		if (Ctx.Request.IsFirstCall())
		{
			DestroyAll(Map);
			Map.Empty(NewNum, Layout);
			if (NewNum)
			{
				void* Items = InitMap(Map, NewNum);
				Ctx.Items.Set(Items, Ctx.Request.NumTotal(), static_cast<uint32>(GetStride()));
				Ctx.Items.RequestFinalCall();
			}
		}
		else
		{
			check(Ctx.Request.IsFinalCall());
			Rehash(Map);
		}
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////

struct FMapMemberBindings
{
	FMemberBinding Key;
	FMemberBinding Value;
	FMemberBinding Pair;
};

template <EPropertyKind KeyKind, EPropertyKind ValueKind>
struct TMapPropertyCustomBinding : TMapPropertyItemBinding<FScriptMap, KeyKind, ValueKind>, FRefCountedCustomBinding
{
	using Super = TMapPropertyItemBinding<FScriptMap, KeyKind, ValueKind>;
	using Super::Layout;
	using Super::InnerKey;
	using Super::InnerValue;
	using Super::GetStride;
	using Super::InitMap;
	using Super::Rehash;
	using SubSetIterator = TSubSetIterator<FScriptMap, FScriptMapLayout>;
	
	const TPropertyRangeSerializer<KeyKind>			KeyRange;
	const TPropertyRangeSerializer<ValueKind>		ValueRange;
	const TPairRangeSerializer<KeyKind, ValueKind>	PairRange;

	const TPropertyRangeSerializer<KeyKind>&		GetKeyRange() const { return KeyRange; }
	const TPairRangeSerializer<KeyKind, ValueKind>& GetItemRange() const { return PairRange; }

	TMapPropertyCustomBinding(FMapProperty* Map, FMapMemberBindings Members)
	: Super(Map)
	, KeyRange(Members.Key)
	, ValueRange(Members.Value)
	, PairRange(Members.Pair, KeyRange.GetMemberBinding(), ValueRange.GetMemberBinding(), Members.Value.Offset)
	{}

	FStructDeclarationPtr Declare(FDeclId Id) const
	{
		FMemberId Members[] = { GUE.Members.Assign, GUE.Members.Remove, GUE.Members.Insert };
		FMemberSpec KeysSpec = KeyRange.SpecMember();
		FMemberSpec PairsSpec = PairRange.SpecMember();
		return UE::Ness::Declare({Id, NoId, 0, EMemberPresence::AllowSparse, Members, {PairsSpec, KeysSpec, PairsSpec}});
	}

	inline const void* GetValue(const void* Pair) const
	{
		return static_cast<const uint8*>(Pair) + Layout.ValueOffset;
	} 

	inline int32 FindKey(const FScriptMap& Map, const void* Key) const
	{
		return Map.FindPairIndex(Key, Layout, MakeHashFn(InnerKey), MakeIdenticalFn(InnerKey));
	}

	inline bool HasKey(const FScriptMap& Map, const void* Key) const
	{
		return FindKey(Map, Key) != INDEX_NONE;
	}

	inline bool HasItem(const FScriptMap& Map, const void* Pair) const
	{
		const void* Key = Pair;
		if (int32 Idx = FindKey(Map, Key); Idx != INDEX_NONE)
		{
			const void* FoundPair = Map.GetData(Idx, Layout);
			return MakeIdenticalFn(InnerValue)(GetValue(Pair), GetValue(FoundPair));
		}
		return false;
	}

	inline void RestoreOverrides(const FScriptMap& Map, FRangeLoadView Src, FOverriddenPropertySet* Overrides, EOverriddenPropertyOperation Operation) const
	{
	}

#if UE_USE_COMPACT_SET_AS_DEFAULT
	inline void RemoveKey(FScriptMap& Map, const void* Key) const
	{
		if (int32 Idx = FindKey(Map, Key); Idx != INDEX_NONE)
		{
			Map.RemoveAt(Idx, Layout, MakeHashFn(InnerKey), [this](void* Pair)
				{
					InnerKey.DestroyItem(Pair);
					InnerValue.DestroyItem(static_cast<uint8*>(Pair) + Layout.ValueOffset);
				});
		}
	}
#else
	inline void DestroyPair(FScriptMap& Map, int32 Idx) const
	{
		if (InnerKey.bDestruct || InnerValue.bDestruct)
		{
			void* Pair = Map.GetData(Idx, Layout);
			InnerKey.DestroyItem(Pair);
			InnerValue.DestroyItem(static_cast<uint8*>(Pair) + Layout.ValueOffset);
		}
	}

	inline void RemoveKey(FScriptMap& Map, const void* Key) const
	{
		if (int32 Idx = FindKey(Map, Key); Idx != INDEX_NONE)
		{
			DestroyPair(Map, Idx);
			Map.RemoveAt(Idx, Layout);
		}
	}
#endif

	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx) override
	{
		SaveSetDelta(*this, Dst, *static_cast<const FScriptMap*>(Src), static_cast<const FScriptMap*>(Base.Get()), Ctx);
	}

	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const override
	{
		check(Method == ECustomLoadMethod::Assign);
		LoadSetDelta(*this, *static_cast<FScriptMap*>(Dst), Src);
	}

	// Load into empty set
	inline void AssignEmpty(FScriptMap& Dst, FRangeLoadView Src) const
	{
		const int32 ValueOffset = Layout.ValueOffset;
		const SIZE_T Stride = GetStride();

		uint8* It = InitMap(Dst, IntCastChecked<int32>(Src.Num()));
		
		if (!Src.IsEmpty())
		{
			FOptionalSchemaId InnerLoadIds[2];
			FStructRangeLoadView Structs = Src.AsStructs();
			Structs.GetSchema().GetInnerLoadIds(/* out */ MakeArrayView(InnerLoadIds));
			for (FStructLoadView Struct : Structs)
			{
				// Equivalent to LoadStruct(It, Struct);
				FBitCacheReader Bits;
				KeyRange.LoadItem(It,					/* in-out */ Struct.Values, /* in-out */ Bits, InnerLoadIds[0], Struct.Schema.Batch);
				ValueRange.LoadItem(It + ValueOffset,	/* in-out */ Struct.Values, /* in-out */ Bits, InnerLoadIds[1], Struct.Schema.Batch);
				It += Stride;
			}
		}

		Rehash(Dst);
	}

	// Load structs or ranges into non-empty map
	inline void InsertNonEmpty(FScriptMap& Dst, FRangeLoadView Src) const
	{		
		// Create temporary key
		TArray<uint8, TInlineAllocator<32>> TmpData;
		TmpData.SetNumUninitialized(InnerKey.Size);
		void* TmpKey = TmpData.GetData();
		InnerKey.InitItem(TmpKey);

		auto HashFn = MakeHashFn(InnerKey);
		auto IdenticalFn = MakeIdenticalFn(InnerKey);
		auto ConstructFn = [this, TmpKey](void* Pair)
		{
			FMemory::Memcpy(Pair, TmpKey, InnerKey.Size);							// Move construct key (assuming trivial relocatability)
			InnerKey.InitItem(TmpKey);												// Reinit moved from tmp key
			InnerValue.InitItem(static_cast<uint8*>(Pair) + Layout.ValueOffset);	// Default construct value
		};

		FOptionalSchemaId InnerLoadIds[2];
		FStructRangeLoadView Structs = Src.AsStructs();
		Structs.GetSchema().GetInnerLoadIds(/* out */ MakeArrayView(InnerLoadIds));
		for (FStructLoadView Struct : Structs)
		{
			// Equivalent to LoadStruct(It, Struct);
			FBitCacheReader Bits;
			KeyRange.LoadItem(/* out*/ TmpKey,	/* in-out */ Struct.Values, /* in-out */ Bits, InnerLoadIds[0], Struct.Schema.Batch);

			void* Value = Dst.FindOrAdd(TmpKey, Layout, HashFn, IdenticalFn, ConstructFn);

			ValueRange.LoadItem(/* out */ Value, /* in-out */ Struct.Values, /* in-out */ Bits, InnerLoadIds[1], Struct.Schema.Batch);
		}

		InnerKey.DestroyItem(TmpKey);
	}

	inline void Remove(FScriptMap& Dst, FRangeLoadView Src) const
	{
		using LeafType = EquivalentLeafType<KeyKind>;
		for (LeafType Item : CastAs<LeafType>(Src.AsLeaves()))
		{
			RemoveKey(Dst, &Item);
		}
	}

	inline void Remove(FScriptMap& Dst, FRangeLoadView Src) const requires (KeyKind == EPropertyKind::Range)
	{
		TArray<uint8, TInlineAllocator<64>> Buffer;
		Buffer.SetNumUninitialized(InnerKey.Size);
		void* Tmp = Buffer.GetData();

		InnerKey.InitItem(Tmp);
		for (FRangeLoadView Item : Src.AsRanges())
		{
			LoadRange(Tmp, Item, KeyRange.InnerBindings);
			RemoveKey(Dst, Tmp);
		}
		InnerKey.DestroyItem(Tmp);
	}

	inline void Remove(FScriptMap& Dst, FRangeLoadView Src) const requires (KeyKind == EPropertyKind::Struct)
	{
		TArray<uint8, TInlineAllocator<64>> Buffer;
		Buffer.SetNumUninitialized(InnerKey.Size);
		void* Tmp = Buffer.GetData();

		InnerKey.InitItem(Tmp);
		for (FStructLoadView Item : Src.AsStructs())
		{
			LoadStruct(Tmp, Item);
			RemoveKey(Dst, Tmp);
		}
		InnerKey.DestroyItem(Tmp);
	}

	virtual bool DiffCustom(const void* A, const void* B, const FBindContext&) const override
	{
		return DiffSet(*this, *static_cast<const FScriptMap*>(A), *static_cast<const FScriptMap*>(B));
	}
	
	virtual bool DiffCustom(const void* A, const void* B, FDiffContext& Ctx) const override
	{
		return DiffMap(*this, *static_cast<const FScriptMap*>(A), *static_cast<const FScriptMap*>(B), Ctx);
	}
};

template <EPropertyKind KeyKind, EPropertyKind ValueKind>
struct TOverridableMapBinding : TMapPropertyCustomBinding<KeyKind, ValueKind>
{
	using Super = TMapPropertyCustomBinding<KeyKind, ValueKind>;
	using Super::Layout;
	using Super::InnerKey;
	using Super::InnerValue;
	using Super::KeyRange;
	using Super::PairRange;

	FMapProperty*	MapProperty;

	TOverridableMapBinding(FMapProperty* Map, FMapMemberBindings Members)
		: Super(Map, Members)
		, MapProperty(Map)
	{
	}

	FStructDeclarationPtr Declare(FDeclId Id) const
	{
		FMemberId Members[] = { GUE.Members.Assign, GUE.Members.Remove, GUE.Members.Insert, GUE.Members.Modify };
		FMemberSpec KeysSpec = KeyRange.SpecMember();
		FMemberSpec PairsSpec = PairRange.SpecMember();
		return UE::Ness::Declare({ Id, NoId, 0, EMemberPresence::AllowSparse, Members, {PairsSpec, KeysSpec, PairsSpec, PairsSpec} });
	}

	inline void SaveOverrides(FMemberBuilder& Dst, const FScriptMap& Map, const FScriptMap& Default,
							  const FOverriddenPropertySet& Overrides,
							  TBitArray<>& RemoveIds, TBitArray<>& InsertIds, TBitArray<>& ModifyIds, bool& bIsFullyReplaced) const
	{
		bIsFullyReplaced = false;

		if (const FOverriddenPropertyNode* MapNode = GetOverriddenNode(Overrides, &Map))
		{
			if (MapNode->GetOperation() == EOverriddenPropertyOperation::Replace)
			{
				bIsFullyReplaced = true;
			}
			else
			{
				FScriptMapHelper MapHelper(MapProperty, &Map);
				FScriptMapHelper DefaultMapHelper(MapProperty, &Default);

				for (const FOverriddenPropertyNode& SubNode : MapNode->GetSubPropertyNodes())
				{
					switch (SubNode.GetOperation())
					{
					case EOverriddenPropertyOperation::Remove:
					{
						const int32 InternalIndex = SubNode.GetNodeID().ToMapInternalIndex(DefaultMapHelper);
						if (InternalIndex != INDEX_NONE)
						{
							check(InternalIndex < Default.GetMaxIndex());
							RemoveIds[InternalIndex] = 1;
						}
						break;
					}
					case EOverriddenPropertyOperation::Add:
					{
						const int32 InternalIndex = SubNode.GetNodeID().ToMapInternalIndex(MapHelper);
						if (InternalIndex != INDEX_NONE)
						{
							check(InternalIndex < Map.GetMaxIndex());
							InsertIds[InternalIndex] = 1;
						}
						break;
					}
					case EOverriddenPropertyOperation::Modified:
					{
						const int32 InternalIndex = SubNode.GetNodeID().ToMapInternalIndex(MapHelper);
						if (InternalIndex != INDEX_NONE)
						{
							check(InternalIndex < Map.GetMaxIndex());
							ModifyIds[InternalIndex] = 1;
						}
						break;
					}
					case EOverriddenPropertyOperation::Externalized:
					{
						// Todo: Handle external objects.
						break;
					}
					default:
						checkf(false, TEXT("Unsupported map operation"));
						break;
					}
				}
			}
		}
	}

	inline void RestoreOverrides(const FScriptMap& Map, FRangeLoadView Src,
								 FOverriddenPropertySet* Overrides, EOverriddenPropertyOperation Operation) const
	{
		if (Overrides)
		{
			if (Operation == EOverriddenPropertyOperation::Replace)
			{
				RestoreOverriddenOperation(*Overrides, EOverriddenPropertyOperation::Replace, &Map);
			}
			else if (Operation == EOverriddenPropertyOperation::Add ||
					 Operation == EOverriddenPropertyOperation::Remove ||
					 Operation == EOverriddenPropertyOperation::Modified)
			{
				TArray<uint8, TInlineAllocator<64>> Buffer;
				Buffer.SetNumUninitialized(Layout.SetLayout.Size);
				void* Tmp = Buffer.GetData();

				InnerKey.InitItem(Tmp);
				InnerValue.InitItem(static_cast<uint8*>(Tmp) + Layout.ValueOffset);

				if (!Src.IsEmpty())
				{
					FOptionalSchemaId InnerLoadIds[2];
					FStructRangeLoadView Structs = Src.AsStructs();
					Structs.GetSchema().GetInnerLoadIds(/* out */ MakeArrayView(InnerLoadIds));
					for (FStructLoadView Struct : Structs)
					{
						LoadStruct(Tmp, Struct);

						// Need to fetch the ArrayNode every loop as the previous iteration might have reallocated the node.
						if (FOverriddenPropertyNode* MapNode = RestoreOverriddenOperation(*Overrides, EOverriddenPropertyOperation::Modified, &Map))
						{
							FOverriddenPropertyNodeID KeyID = FOverriddenPropertyNodeID::FromMapKey(MapProperty->GetKeyProperty(), Tmp);
							Overrides->RestoreSubPropertyOperation(Operation, *MapNode, KeyID);
						}
					}
				}

				InnerKey.DestroyItem(Tmp);
				InnerValue.DestroyItem(static_cast<uint8*>(Tmp) + Layout.ValueOffset);
			}
			else
			{
				checkf(false, TEXT("Unsupported override operation for maps"));
			}
		}
	}

	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx) override
	{
		SaveSetOverrides(*this, Dst, *static_cast<const FScriptMap*>(Src), static_cast<const FScriptMap*>(Base.Get()), Ctx, GetSaveOverrides());
	}

	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const override
	{
		check(Method == ECustomLoadMethod::Assign);
		LoadSetDelta(*this, *static_cast<FScriptMap*>(Dst), Src, GetRestoreOverrides());
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////

FMapBindings::~FMapBindings()
{
	for (TPair<FBindId, FRefCountedMap>& Cached : NormalBindings)
	{
		delete Cached.Value.Binding;
	}
	for (TPair<FBindId, FRefCountedItemRangeBinding*>& Cached : FrozenBindings)
	{
		FMemory::Free(Cached.Value);
	}
}

template<EPropertyKind KeyKind, EPropertyKind ValueKind>
FRefCountedItemRangeBinding* FMapBindings::New3(FMapProperty* Property, FMapMemberBindings Members, const FBothStructId* BothMap, TConstArrayView<FInnerStruct> Inners, FRefCountedCustomBinding** OutCustom)
{
	if (BothMap == nullptr) // Freezable maps aren't delta serialized
	{
		static_assert(std::is_trivially_destructible_v<TMapPropertyItemBinding<FFreezableScriptMap, KeyKind, ValueKind>>);
		return new TMapPropertyItemBinding<FFreezableScriptMap, KeyKind, ValueKind>(Property);
	}

	// Todo: Property and its inners are owned and leaked by the factory, not the creating class.
	TMapPropertyCustomBinding<KeyKind, ValueKind>* Out = nullptr;

	if (Property->HasAnyPropertyFlags(CPF_ExperimentalOverridableLogic))
	{
		auto Binding = new TOverridableMapBinding<KeyKind, ValueKind>(Property, Members);
		GUE.Customs.BindStruct(BothMap->BindId, *Binding, Binding->Declare(BothMap->DeclId), Inners);
		Out = Binding;
	}
	else
	{
		Out = new TMapPropertyCustomBinding<KeyKind, ValueKind>(Property, Members);
		GUE.Customs.BindStruct(BothMap->BindId, *Out, Out->Declare(BothMap->DeclId), Inners);
		GUE.Defaults.BindZeroes(BothMap->BindId, Property->GetElementSize(), Property->GetMinAlignment());
	}

	*OutCustom = Out;
	return Out;
}

template<EPropertyKind KeyKind>
FRefCountedItemRangeBinding* FMapBindings::New2(FMapProperty* Property, FMapMemberBindings Members, const FBothStructId* BothMap, TConstArrayView<FInnerStruct> Inners, FRefCountedCustomBinding** OutCustom)
{
	switch (GetPropertyKind(Members.Value))
	{
	case EPropertyKind::Range:		return New3<KeyKind, EPropertyKind::Range>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::Struct:		return New3<KeyKind, EPropertyKind::Struct>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::Bool:		return New3<KeyKind, EPropertyKind::Bool>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U8:			return New3<KeyKind, EPropertyKind::U8>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U16:		return New3<KeyKind, EPropertyKind::U16>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U32:		return New3<KeyKind, EPropertyKind::U32>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U64:		return New3<KeyKind, EPropertyKind::U64>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::F32:		return New3<KeyKind, EPropertyKind::F32>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::F64:		return New3<KeyKind, EPropertyKind::F64>(Property, Members, BothMap, Inners, OutCustom);
	default:						check(false); return nullptr;
	}
}

FRefCountedItemRangeBinding* FMapBindings::New(FMapProperty* Property, FMapMemberBindings Members, const FBothStructId* BothMap, TConstArrayView<FInnerStruct> Inners, FRefCountedCustomBinding** OutCustom)
{
	switch (GetPropertyKind(Members.Key))
	{
	case EPropertyKind::Range:		return New2<EPropertyKind::Range>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::Struct:		return New2<EPropertyKind::Struct>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::Bool:		return New2<EPropertyKind::Bool>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U8:			return New2<EPropertyKind::U8>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U16:		return New2<EPropertyKind::U16>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U32:		return New2<EPropertyKind::U32>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U64:		return New2<EPropertyKind::U64>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::F32:		return New2<EPropertyKind::F32>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::F64:		return New2<EPropertyKind::F64>(Property, Members, BothMap, Inners, OutCustom);
	default:						check(false); return nullptr;
	}
}

FBindId FMapBindings::BindNormal(FMapProperty* Property, FBindId PairId, FMapMemberBindings Members)
{
	const bool bIsOverridable = Property->HasAnyPropertyFlags(CPF_ExperimentalOverridableLogic);

	// Index custom delta binding struct name
	FBothStructId BothMap;
	TArray<FInnerStruct, TInlineAllocator<3>> Inners;
	if (Members.Key.RangeBindings.Num() + Members.Value.RangeBindings.Num() > 0)
	{
		FBothType BothKey = Members.Key.IndexParameterName(GUE.Names);
		FBothType BothValue = Members.Value.IndexParameterName(GUE.Names);
		checkf(BothKey.IsLowered() || BothValue.IsLowered(), TEXT("Key or Value is range-bound and should be type-erased / lowered"));
		FType BindParams[2] = {BothKey.BindType, BothValue.BindType};
		FType DeclParams[2] = {BothKey.DeclType, BothValue.DeclType};
		FType BindType = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.Map, BindParams)) };
		FType DeclType = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.Map, DeclParams)) };
		BothMap = { GUE.Names.IndexBindId(BindType), GUE.Names.IndexDeclId(DeclType) };

		if (BothKey.IsLowered())
		{
			FBindId KeyId = GUE.Names.IndexBindId(BothKey.BindType);
			Inners.Emplace(GUE.Members.Assign, PairId);
			Inners.Emplace(GUE.Members.Remove, KeyId);
			Inners.Emplace(GUE.Members.Insert, PairId);
		}
		else
		{
			Inners.Emplace(GUE.Members.Assign, PairId);
			Inners.Emplace(GUE.Members.Insert, PairId);
		}

		if (bIsOverridable)
		{
			Inners.Emplace(GUE.Members.Modify, PairId);
		}
	}
	else
	{
		checkf(!Members.Key.IndexParameterName(GUE.Names).IsLowered(), TEXT("Only range-bound keys or values should be type-erased / lowered"));
		checkf(!Members.Value.IndexParameterName(GUE.Names).IsLowered(), TEXT("Only range-bound keys or values should be type-erased / lowered"));

		FParametricTypeId PairTypename = GUE.Names.Resolve(Members.Pair.InnermostId.Get().AsStruct()).Name.AsParametric();
		TConstArrayView<FType> PairParams = GUE.Names.Resolve(PairTypename).GetParameters();
		FType MapParams[2] = { PairParams[0], PairParams[1] };
		FType Type = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.Map, MapParams)) };
		FDualStructId Dual{GUE.Names.IndexStruct(Type)};
		BothMap = { Dual, Dual };
	}

	if (FRefCountedMap* Cached = NormalBindings.Find(BothMap.BindId))
	{
		++Cached->Binding->RefCount;
		return BothMap.BindId;
	}

	// Todo: clone and leak a factory owned property (the creating class may go out of scope)
	FMapProperty* Clone = CastFieldChecked<FMapProperty>(FField::Duplicate(Property, GetTransientPackage()));
	// PostDuplicate copies the layout and inner properties, but not the allocator flags.
	Clone->MapFlags = Property->MapFlags;

	FRefCountedCustomBinding* Custom = nullptr;
	New(Clone, Members, &BothMap, Inners, /* out */ &Custom);
	NormalBindings.Emplace(BothMap.BindId, FRefCountedMap{Custom, PairId, !bIsOverridable});
	return BothMap.BindId;
}

FRangeBinding FMapBindings::BindFreezable(FMapProperty* Property, FBindId PairId, FMapMemberBindings Members)
{
	if (FRefCountedItemRangeBinding** Cached = FrozenBindings.Find(PairId))
	{
		++(*Cached)->RefCount;
		return FRangeBinding(**Cached, DefaultRangeMax);
	}

	FRefCountedItemRangeBinding* Binding = New(Property, Members, nullptr, {}, nullptr);
	FrozenBindings.Emplace(PairId, Binding);
	return FRangeBinding(*Binding, DefaultRangeMax);
}

FBindId FMapBindings::UnbindNormal(FBindId CustomId)
{
	FRefCountedMap& Cached = NormalBindings.FindChecked(CustomId);
	FBindId PairId = Cached.PairId;
	if (--Cached.Binding->RefCount == 0)
	{
		// Todo: leak, load plans reference the binding directly and blueprint regeneration
		// drops mid-load, corrupting live batches. Leak it until load plans are handled
		//delete Cached.Binding;
		GUE.Customs.DropStruct(CustomId);
		if (Cached.bDefaultsBound)
		{
			GUE.Defaults.Drop(CustomId);
		}
		NormalBindings.Remove(CustomId);
	}
	return PairId;
}

void FMapBindings::UnbindFreezable(FBindId PairId)
{
	FRefCountedItemRangeBinding*& Cached = FrozenBindings.FindChecked(PairId);
	if (--Cached->RefCount == 0)
	{
		// Todo: leaked like the normal map bindings, schema footers and cloned load
		// plans hold the instance pointer
		//FMemory::Free(Cached);
		FrozenBindings.Remove(PairId);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

// Utilities to allow the overridable array binding to use the underlying array as a set.
// This is so we can use the templated set utilities (Save, Load, Diff, etc).

struct FOverridableScriptArrayLayout
{
	int32 NumBytesPerElement;
	uint32 AlignmentOfElement;
};

class FOverridableScriptArray : public FScriptArray
{
public:

	[[nodiscard]] int32 GetMaxIndex() const
	{
		return Num();
	}
	[[nodiscard]] void* GetData(int32 Index, const FOverridableScriptArrayLayout& Layout)
	{
		void* Elems = FScriptArray::GetData();
		return static_cast<uint8*>(Elems) + (Index * Layout.NumBytesPerElement);
	}
	[[nodiscard]] const void* GetData(int32 Index, const FOverridableScriptArrayLayout& Layout) const
	{
		const void* Elems = FScriptArray::GetData();
		return static_cast<const uint8*>(Elems) + (Index * Layout.NumBytesPerElement);
	}
	void Empty(int32 Slack, const FOverridableScriptArrayLayout& Layout)
	{
		FScriptArray::Empty(Slack, Layout.NumBytesPerElement, Layout.AlignmentOfElement);
	}
	int32 AddUninitialized(const FOverridableScriptArrayLayout& Layout)
	{
		return Add(1, Layout.NumBytesPerElement, Layout.AlignmentOfElement);
	}
	void RemoveAtUninitialized(const FOverridableScriptArrayLayout& Layout, int32 Index)
	{
		FScriptArray::Remove(Index, /*Count*/1, Layout.NumBytesPerElement, Layout.AlignmentOfElement);
	}
};

struct FOverridableArrayPropertyBinding : IItemRangeBinding, FRefCountedCustomBinding
{
	using SubSetIterator = TSubSetIterator<FOverridableScriptArray, FOverridableScriptArrayLayout>;

	const FMemberId 										MemberExternalized;
	const FOverridableScriptArrayLayout						Layout;
	const TInnerProperty<EPropertyKind::Struct>				Inner;
	const TPropertyRangeSerializer<EPropertyKind::Struct>	Range;

	const TPropertyRangeSerializer<EPropertyKind::Struct>& GetKeyRange() const { return Range; }
	const TPropertyRangeSerializer<EPropertyKind::Struct>& GetItemRange() const { return Range; }

	FOverridableArrayPropertyBinding(FArrayProperty* In, FMemberBinding Elem)
		: IItemRangeBinding(GUE.Typenames.TrivialArray)
		, MemberExternalized(GUE.Names.NameMember("Externalized"))
		, Layout(In->Inner->GetElementSize(), In->Inner->GetMinAlignment())
		, Inner(In->Inner)
		, Range(Elem)
	{
		check(Inner.bHashable);
		checkf(CastField<FObjectProperty>(Inner.Property) && Inner.Property->HasAnyPropertyFlags(CPF_PersistentInstance), 
			TEXT("Only instanced sub-object arrays can be overridable"));
	}

	inline FStructDeclarationPtr DeclareCustom(FDeclId Id) const
	{
		FMemberId Members[] = { MemberExternalized, GUE.Members.Assign, GUE.Members.Remove, GUE.Members.Insert, GUE.Members.Modify };
		FMemberSpec ExternalizedSpec = FMemberSpec(SpecBool);
		FMemberSpec RangeSpec = Range.SpecMember();
		return Declare({ Id, NoId, 0, EMemberPresence::AllowSparse, Members, { ExternalizedSpec, RangeSpec, RangeSpec, RangeSpec, RangeSpec} });
	}

	inline SIZE_T GetStride() const { return Layout.NumBytesPerElement; }

	inline int32 FindIndex(const FOverridableScriptArray& Array, const void* Elem) const
	{
		int32 Num = Array.Num();
		int32 Result = INDEX_NONE;

		if (const UObject** Obj = (const UObject**)Elem)
		{
			for (int32 Idx = 0; Idx < Num; ++Idx)
			{
				UObject** TestObj = (UObject**)Array.GetData(Idx, Layout);

				if (TestObj && *TestObj == *Obj)
				{
					Result = Idx;
					break;
				}
			}
		}

		return Result;
	}

	inline int32 FindIndexFromNode(const FOverriddenPropertyNodeID& Node, const FOverridableScriptArray& Array) const
	{
		int32 Num = Array.Num();

		for (int32 Idx = 0; Idx < Num; ++Idx)
		{
			UObject** Item = (UObject**)Array.GetData(Idx, Layout);

			if (Node == FOverriddenPropertyNodeID(*Item))
			{
				return Idx;
			}
		}

		return INDEX_NONE;
	}

	inline void SaveOverrides(FMemberBuilder& Dst, const FOverridableScriptArray& Array, const FOverridableScriptArray& Default,
								const FOverriddenPropertySet& Overrides, 
								TBitArray<>& RemoveIds, TBitArray<>& InsertIds, TBitArray<>& ModifyIds, bool& bIsFullyReplaced) const
	{
		bIsFullyReplaced = false;

		if (const FOverriddenPropertyNode* ArrayNode = GetOverriddenNode(Overrides, &Array))
		{
			if (ArrayNode->GetOperation() == EOverriddenPropertyOperation::Replace)
			{
				bIsFullyReplaced = true;
			}
			else
			{
				for (const FOverriddenPropertyNode& SubNode : ArrayNode->GetSubPropertyNodes())
				{
					EOverriddenPropertyOperation Op = SubNode.GetOperation();

					switch (Op)
					{
					case EOverriddenPropertyOperation::Remove:
					{
						const int32 DefaultIdx = FindIndexFromNode(SubNode.GetNodeID(), Default);
						if (DefaultIdx != INDEX_NONE)
						{
							RemoveIds[DefaultIdx] = 1;
						}
						else
						{
							UE_LOGFMT(LogNessUObject, VeryVerbose, "Unable to save deleted item '{Item}'.", *SubNode.GetNodeID().ToDebugString());
						}
						break;
					}
					case EOverriddenPropertyOperation::Add:
					{
						const int32 Idx = FindIndexFromNode(SubNode.GetNodeID(), Array);
						if (Idx != INDEX_NONE)
						{
							InsertIds[Idx] = 1;
						}
						else
						{
							UE_LOGFMT(LogNessUObject, VeryVerbose, "Unable to save added item '{Item}'.", *SubNode.GetNodeID().ToDebugString());
						}
						break;
					}
					case EOverriddenPropertyOperation::Modified:
					{
						const int32 Idx = FindIndexFromNode(SubNode.GetNodeID(), Array);
						if (Idx != INDEX_NONE)
						{
							ModifyIds[Idx] = 1;
						}
						else
						{
							UE_LOGFMT(LogNessUObject, VeryVerbose, "Unable to save modified item '{Item}'.", *SubNode.GetNodeID().ToDebugString());
						}
						break;
					}
					case EOverriddenPropertyOperation::Externalized:
					{
						checkf(false, TEXT("Array with Externalized sub-node should not reach SaveOverrides. see FOverridableArrayPropertyBinding::SaveCustom"));
						break;
					}
					default:
						checkf(false, TEXT("Unsupported operation type"));
						break;
					}
				}
			}
		}
	}

	inline void RestoreOverrides(const FOverridableScriptArray& Array, FRangeLoadView Items,
								 FOverriddenPropertySet* Overrides, EOverriddenPropertyOperation Operation) const
	{
		if (Overrides)
		{
			if (Operation == EOverriddenPropertyOperation::Replace)
			{
				RestoreOverriddenOperation(*Overrides, EOverriddenPropertyOperation::Replace, &Array);
			}
			else if (Operation == EOverriddenPropertyOperation::Add || 
					 Operation == EOverriddenPropertyOperation::Remove ||
					 Operation == EOverriddenPropertyOperation::Modified)
			{
				// We need to add a temporary item to the array which we will remove
				// after iterating over the items.
				FOverridableScriptArray& MutArray = const_cast<FOverridableScriptArray&>(Array);

				int32 TmpIdx;
				void* Tmp = AddItem(MutArray, /* out */ TmpIdx);
				for (FStructLoadView Item : Items.AsStructs())
				{
					LoadStruct(Tmp, Item);
					int32 Idx = FindIndex(Array, Tmp);

					if (Idx != INDEX_NONE && Idx != TmpIdx)
					{
						UObject** SubObject = (UObject**)Array.GetData(Idx, Layout);

						if (*SubObject)
						{
							// Need to fetch the ArrayNode every loop as the previous iteration might have reallocated the node.
							if (FOverriddenPropertyNode* ArrayNode = RestoreOverriddenOperation(*Overrides, EOverriddenPropertyOperation::Modified, &Array))
							{
								// Rebuild the overridden info
								Overrides->RestoreSubObjectOperation(Operation, *ArrayNode, *SubObject);
							}
						}
					}
				}

				Inner.DestroyItem(Tmp);
				MutArray.RemoveAtUninitialized(Layout, TmpIdx);
			}
			else
			{
				checkf(false, TEXT("Unsupported override operation for arrays"));
			}
		}
	}

	inline void LoadExternalized(FOverridableScriptArray& Array, FOverriddenPropertySet* Overrides) const
	{
		if (!Overrides)
		{
			return;
		}

		// Restore the externalized setting
		FPropertyVisitorPath FoundPath;
		if (FOverriddenPropertyNode* ArrayNode = RestoreOverriddenOperation(*Overrides, EOverriddenPropertyOperation::Modified, &Array, &FoundPath))
		{
			Overrides->RestoreSubPropertyOperation(EOverriddenPropertyOperation::Externalized, *ArrayNode, FOverriddenPropertyNodeID());
		
			// Resolve External Objects and associated overrides
			// TODO: do not rely on GetExternalOverrides, only the internal call to gather AR tags
			UObject* Owner = Overrides->GetOwner();
			const FProperty* Property = FoundPath.Top().Property;
			FOverridableObjectArrayOverrides ArrayOverrides;
		#if WITH_EDITOR
			auto& Handler = FPropertyArrayExternalObjectHandler::Get();
			Handler.GetExternalOverrides(Owner, Property, &ArrayOverrides);
		#endif
			// Restore operations
			// Array manipulation currently handled by GetExternalOverrides
			for (UObject* Remove : ArrayOverrides.RemovedArchetypes)
			{			
				Overrides->RestoreSubObjectOperation(EOverriddenPropertyOperation::Remove, *ArrayNode, Remove);
			}
			for (UObject* Add : ArrayOverrides.Added)
			{
				Overrides->RestoreSubObjectOperation(EOverriddenPropertyOperation::Add, *ArrayNode, Add);
			}
		}
	}

	inline void DestroyElem(FOverridableScriptArray& Array, int32 Idx) const
	{
		if (Idx < Array.Num())
		{
			Inner.DestroyItem(Array.GetData(Idx, Layout));
		}
	}

	inline void RemoveElem(FOverridableScriptArray& Array, const void* Elem) const
	{
		if (int32 Idx = FindIndex(Array, Elem); Idx != INDEX_NONE)
		{
			DestroyElem(Array, Idx);
			Array.Remove(Idx, 1, 8, 16);
		}
	}

	inline bool HasItem(const FOverridableScriptArray& Array, const void* Elem) const
	{
		return FindIndex(Array, Elem) != INDEX_NONE;
	}

	inline bool HasKey(const FOverridableScriptArray& Array, const void* Elem) const
	{
		return HasItem(Array, Elem);
	}

	inline void DestroyAll(FOverridableScriptArray& Array) const
	{
		for (int32 Idx = 0; Idx < Array.Num(); ++Idx)
		{
			void* Item = Array.GetData(Idx, Layout);
			DestroyValue(Inner.Property, Item);
		}
	}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		const FScriptArray& Array = Ctx.Request.GetRange<FScriptArray>();
		Ctx.Items.SetAll(Array.GetData(), static_cast<uint64>(Array.Num()), static_cast<uint32>(GetStride()));
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		FScriptArray& Array = Ctx.Request.GetRange<FScriptArray>();

		SIZE_T Stride = GetStride();

		int32 NewNum = static_cast<int32>(Ctx.Request.NumTotal());
		Array.SetNumUninitialized(NewNum, static_cast<int32>(Stride), Layout.AlignmentOfElement);
		if (NewNum)
		{
			FMemory::Memzero(Array.GetData(), NumBytes(NewNum, Stride));
		}

		Ctx.Items.Set(Array.GetData(), static_cast<uint64>(NewNum), static_cast<uint32>(Stride));
	}

	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx) override
	{
		const FOverridableScriptArray& Array = *static_cast<const FOverridableScriptArray*>(Src);
		const FOverriddenPropertySet* Overrides = GetSaveOverrides();

		if (Overrides && IsExternalizedArray(GetOverriddenNode(*Overrides, &Array)))
		{
			Dst.AddLeaf(MemberExternalized, FUnpackedLeafType(ELeafType::Bool, ELeafWidth::B8), NoId, 1u);
			return;
		}
		SaveSetOverrides(*this, Dst, Array, static_cast<const FOverridableScriptArray*>(Base.Get()), Ctx, Overrides);
	}

	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const override
	{
		check(Method == ECustomLoadMethod::Assign);
		FOverriddenPropertySet* Overrides = GetRestoreOverrides();
		FMemberLoader Member(Src);
		bool bLoadExternalized = false;
		FOverridableScriptArray& Array = *static_cast<FOverridableScriptArray*>(Dst);
		if (Member.HasMore() && Member.PeekName() == FOptionalMemberId(MemberExternalized))
		{
			bLoadExternalized = Member.GrabLeaf().AsBool();
			// if there's an externalized member there shouldn't be any additional emitted member
			checkf(!bLoadExternalized || !Member.HasMore(), TEXT("No more member should be present if the overridable array is externalized"));
		}
		
		if (!bLoadExternalized)
		{
			LoadSetDelta(*this, Array, Src, Overrides);
		}
		else
		{
			LoadExternalized(Array, Overrides);
		}
	}

	virtual bool DiffCustom(const void* A, const void* B, const FBindContext&) const override
	{
		return DiffSet(*this, *static_cast<const FOverridableScriptArray*>(A), *static_cast<const FOverridableScriptArray*>(B));
	}

	// Load into empty array
	inline void AssignEmpty(FOverridableScriptArray& Dst, FRangeLoadView Src) const
	{
		SIZE_T Stride = GetStride();
		uint8* It = SetNumUninitialized(Dst, Layout, Src.Num());
		InitStridedItems(Inner, It, Src.Num(), Stride);

		for (FStructLoadView Item : Src.AsStructs())
		{
			LoadStruct(It, Item);
			It += Stride;
		}
	}

	inline void* AddItem(FOverridableScriptArray& Dst, int32& OutIdx) const
	{
		OutIdx = Dst.AddUninitialized(Layout);
		void* Out = Dst.GetData(OutIdx, Layout);
		Inner.InitItem(Out);
		return Out;
	}

	// Load structs into non-empty array
	inline void InsertNonEmpty(FOverridableScriptArray& Dst, FRangeLoadView Src) const
	{
		// Written to avoid FProperty::CopyCompleteValue_InContainer dependency
		// Items are loaded directly into a temporary entry at the end of the array 
		// and then removed if a duplicate existed.

		int32 TmpIdx;
		void* Tmp = AddItem(Dst, /* out */ TmpIdx);
		for (FStructLoadView Item : Src.AsStructs())
		{
			LoadStruct(Tmp, Item);
			int32 FoundIdx = FindIndex(Dst, Tmp);

			if (FoundIdx == TmpIdx)
			{
				Tmp = AddItem(Dst, /* out */ TmpIdx);
			}
		}

		Inner.DestroyItem(Tmp);
		Dst.RemoveAtUninitialized(Layout, TmpIdx);

		check(Dst.NumUnchecked() >= Src.Num());
	}

	inline void Remove(FOverridableScriptArray& Dst, FRangeLoadView Src) const
	{
		TArray<uint8, TInlineAllocator<64>> Buffer;
		Buffer.SetNumUninitialized(Inner.Size);
		Inner.InitItem(Buffer.GetData());
		void* Tmp = Buffer.GetData();

		for (FStructLoadView Item : Src.AsStructs())
		{
			LoadStruct(Tmp, Item);
			RemoveElem(Dst, Tmp);
		}

		Inner.DestroyItem(Tmp);
	}

	inline void DestroyRemoved(FOverridableScriptArray& Dst, int32 Idx) const
	{
		checkSlow(Idx < Dst.GetMaxIndex());
		checkSlow(!Dst.IsValidIndex(Idx));
		void* Elem = Dst.GetData(Idx, Layout);
		Inner.DestroyItem(Elem);
	}
};

// Utility that allows us to forward declare FOverridableArrayPropertyBinding.
inline FRefCountedCustomBinding* CreateOverridableArrayBinding(FArrayProperty* Property, FMemberBinding InnerBinding,
																			  FBindId BindId, FDeclId DeclId)
{
	FOverridableArrayPropertyBinding* New = new FOverridableArrayPropertyBinding(Property, InnerBinding);
	GUE.Customs.BindStruct(BindId, *New, New->DeclareCustom(DeclId), {});
	return New;
}

////////////////////////////////////////////////////////////////////////////////////////////////

// @pre Binding.InnermostId isn't lowered
static FMemberSpec ToSpec(FMemberBinding Binding)
{
	FMemberSpec Out = Binding.InnermostType.IsLeaf() 
		? FMemberSpec(ToLeafType(Binding.InnermostType.AsLeaf()), ToOptionalEnum(Binding.InnermostId))
		: FMemberSpec(Binding.InnermostId.Get().AsStructDeclId());

	for (FRangeBinding RangeBinding : ReverseIterate(Binding.RangeBindings))
	{
		Out.RangeWrap(RangeBinding.GetSizeType());
	}

	return Out;
}

static FType MakeInnermostParameter(FMemberBindType Type, FOptionalInnerId Id)
{
	if (!Id)
	{
		return GUE.Names.MakeLeafParameter(ToLeafType(Type.AsLeaf()));
	}
	return Type.IsStruct() ? GUE.Names.Resolve(Id.Get().AsStruct()) : GUE.Names.Resolve(Id.Get().AsEnum());
}

static FType MakeRangeParameter(FType T, ESizeType MaxSize)
{
	FType R = GUE.Names.MakeRangeParameter(MaxSize);
	return GUE.Names.MakeAnonymousParametricType({T, R});
}

// e.g. float[3] -> static_array<f32, 3>
static FType MakeStaticArrayTypename(const FMemberBinding& Element, uint64 Extent)
{
	check(Element.RangeBindings.Num() <= 1);

	FType StaticArray = { NoId, FTypenameId(GUE.Typenames.StaticArray) };
	FType T = MakeInnermostParameter(Element.InnermostType, Element.InnermostId);
	T = Element.RangeBindings.IsEmpty() ? T : MakeRangeParameter(T, Element.RangeBindings[0].GetSizeType());
	FType N = { NoId, FTypenameId(GUE.Names.IndexTypenameDecimal(Extent)) };

	return GUE.Names.MakeParametricType(StaticArray, {T, N});
}

// Wraps a static array property in a synthetic struct schema to enable delta-serialization
// @pre Element.Offset == 0
FDualStructId FArrayPropertyBindings::BindStaticArray(FMemberBinding Element, uint32 ArrayDim, uint32 ElementSize)
{
	FType StaticArrayType = MakeStaticArrayTypename(Element, ArrayDim);
	FDualStructId StaticArrayId{GUE.Names.IndexStruct(StaticArrayType)};

	// Only a newly created wrapper schema captures the range binding in its footer,
	// re-binds increfs the existing schema and its footer reference
	const bool bNewWrapper = !GUE.Schemas.FindStruct(StaticArrayId);

	TArray<FMemberBinding, TInlineAllocator<64>> Elements;
	if (ArrayDim > FStructDeclaration::MaxMembers)
	{
		// Create range binding that isn't delta-serializable
		//
		// Could generate nested numeral structs instead. Unsure if automatic
		// per-element delta serialization for massive arrays is desirable.
		//
		// To delta-serialize massive arrays, custom-bind the owning struct
		// and implement delta serialization manually

		FRangeBinding ItemBinding = RangeBindLargeStaticArray(ArrayDim, ElementSize, bNewWrapper);
		Element.RangeBindings = GUE.Factories->BindScratch.Clone(ItemBinding, Element.RangeBindings);

		Elements.Add(Element);
	}
	else
	{
		Elements.Init(Element, ArrayDim);
		uint64 Offset = 0;
		for (FMemberBinding& Elem : Elements)
		{
			Elem.Offset = Offset;
			Offset += ElementSize;
		}
	}

	// Specify and bind struct
	TArray<FMemberSpec, TInlineAllocator<64>> ElemSpecs;
	ElemSpecs.Init(ToSpec(Elements[0]), Elements.Num());
	TConstArrayView<FMemberId> Numerals = GUE.Names.IndexMemberNumerals(IntCastChecked<uint16>(Elements.Num()));
	FStructSpec Spec = {StaticArrayId, NoId, 0, EMemberPresence::AllowSparse, Numerals, { ElemSpecs }};
	// Outer schema now drop its inner binding
	GUE.Schemas.BindStruct(StaticArrayId, Elements, Spec);

	return StaticArrayId;
}

FBindId FPairBindings::BindImpl(FMemberBinding Key, FMemberBinding Value)
{
	check(Key.Offset == 0 && Value.Offset > 0);

	// Index names, can be optimized by checking if KeyParam / BindParam IsLowered()
	// or better checking if either one of them is a range
	FBothType KeyParam = Key.IndexParameterName(GUE.Names);
	FBothType ValueParam = Value.IndexParameterName(GUE.Names);
	FType BindParams[2] = { KeyParam.BindType, ValueParam.BindType };
	FType BindType = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.Pair, BindParams)) };
	FBindId BindId = GUE.Names.IndexBindId(BindType);

	if (FRefCountedPair* Cached = Bindings.Find(BindId))
	{
		++Cached->RefCount;
		return BindId;
	}

	FType DeclParams[2] = { KeyParam.DeclType, ValueParam.DeclType };
	FType DeclType = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.Pair, DeclParams)) };
	FDeclId DeclId = GUE.Names.IndexDeclId(DeclType);

	FMemberBinding KV[2] = { Key, Value };
	FMemberId Members[2] = { GUE.Members.Key, GUE.Members.Value };
	FMemberSpec Specs[2] = { ToSpec(Key), ToSpec(Value) };

	GUE.Schemas.BindStruct(BindId, KV, {DeclId, NoId, 0, EMemberPresence::RequireAll, Members, {Specs}});

	Bindings.Emplace(BindId, FRefCountedPair{1});
	return BindId;
}

void FPairBindings::Unbind(FBindId Id)
{
	FRefCountedPair& Cached = Bindings.FindChecked(Id);
	if (--Cached.RefCount == 0)
	{
		// Todo: leak: exact-match load plans point directly at the registry FSchemaBinding and
		// blueprint regeneration drops mid-load, so dropping the schema here corrupts live
		// batches. Leak it until load plans pin their schemas, evicting the cache entry
		// still makes rebinds re-index and revalidate the schema
		//GUE.Schemas.DropStruct(Id);
		Bindings.Remove(Id);
	}
}

//////////////////////////////////////////////////////////////////////////////////////////////

inline void ReadBoolOptionalItem(FSaveRangeContext& Ctx, uint32 ItemSize)
{
	checkf((&Ctx.Request.GetRange<uint8>())[ItemSize] <= uint8(true),
		TEXT("Non-intrusive TOptional::bIsSet should be true or false, but byte at offset %d was %d"), ItemSize, (&Ctx.Request.GetRange<uint8>())[ItemSize]);
	bool bSet = (&Ctx.Request.GetRange<bool>())[ItemSize];
	Ctx.Items.SetAll(bSet ? Ctx.Request.Range : nullptr, uint64(bSet), ItemSize);
}

inline void MakeBoolOptionalItem(FLoadRangeContext& Ctx, uint32 ItemSize)
{
	check((&Ctx.Request.GetRange<uint8>())[ItemSize] <= 1);
	bool& bSet = (&Ctx.Request.GetRange<bool>())[ItemSize];
	bSet = Ctx.Request.NumTotal() > 0;
	Ctx.Items.Set(&Ctx.Request.GetRange<uint8>(), uint64(bSet), ItemSize);
}

static constexpr std::string_view TrivialOptionalName = "TrivialOptional";
template<uint32 ItemSize>
TTrivialOptionalBinding<ItemSize>::TTrivialOptionalBinding()
: IItemRangeBinding(GUE.Names.IndexRangeBindName(ToAnsiView(Concat<TrivialOptionalName, HexString<ItemSize>>)))
{}

template<uint32 ItemSize>
void TTrivialOptionalBinding<ItemSize>::ReadItems(FSaveRangeContext& Ctx) const
{
	ReadBoolOptionalItem(Ctx, ItemSize);
}

template<uint32 ItemSize>
void TTrivialOptionalBinding<ItemSize>::MakeItems(FLoadRangeContext& Ctx) const
{
	MakeBoolOptionalItem(Ctx, ItemSize);
}

struct FTrivialOptionalBinding : FRefCountedItemRangeBinding
{
	const uint32 ItemSize;
	explicit FTrivialOptionalBinding(uint32 Size) : FRefCountedItemRangeBinding(GUE.Typenames.TrivialOptional), ItemSize(Size) {}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override { ReadBoolOptionalItem(Ctx, ItemSize); }
	virtual void MakeItems(FLoadRangeContext& Ctx) const override { MakeBoolOptionalItem(Ctx, ItemSize); }
};

struct FOptionalBindingBase : FRefCountedItemRangeBinding
{
	const FProperty*	Inner;
	const uint32		ItemSize;
	const bool			bConstructor;
	const bool			bDestructor;
	
	explicit FOptionalBindingBase(const FProperty* In, FConcreteTypenameId BindName)
	: FRefCountedItemRangeBinding(BindName)
	, Inner(In)
	, ItemSize(In->GetElementSize())
	, bConstructor(HasConstructor(In))
	, bDestructor(HasDestructor(In))
	{}

	void InitItem(void* Value) const
	{
		if (bConstructor)
		{
			ConstructValue(Inner, Value);
		}
		else
		{
			FMemory::Memzero(Value, ItemSize);
		}
	}
};

struct FIntrusiveOptionalBinding : FOptionalBindingBase
{
	explicit FIntrusiveOptionalBinding(const FProperty* In)
	: FOptionalBindingBase(In, GUE.Typenames.IntrusiveOptional)
	{}
	
	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		bool bSet = Inner->IsIntrusiveOptionalValueSet(Ctx.Request.Range);
		Ctx.Items.SetAll(bSet ? Ctx.Request.Range : nullptr, uint64(bSet), ItemSize);
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		uint8* Value = &Ctx.Request.GetRange<uint8>();
		Inner->ClearIntrusiveOptionalValue(Value);

		if (Ctx.Request.NumTotal() > 0)
		{
			InitItem(Value);
			Ctx.Items.Set(Value, 1, ItemSize);
		}
		else
		{
			Ctx.Items.Set(nullptr, 0, ItemSize);
		}
	}
};

struct FNonIntrusiveOptionalBinding : FOptionalBindingBase
{
	explicit FNonIntrusiveOptionalBinding(const FProperty* In)
	: FOptionalBindingBase(In, GUE.Typenames.NonIntrusiveOptional)
	{}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		ReadBoolOptionalItem(Ctx, ItemSize);
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		uint8* Value = &Ctx.Request.GetRange<uint8>();
		bool& bSet = reinterpret_cast<bool&>(Value[ItemSize]);
		if (bDestructor && bSet)
		{
			DestroyValue(Inner, Value);
		}

		bSet = Ctx.Request.NumTotal() > 0;
		if (bSet)
		{
			InitItem(Value);
			Ctx.Items.Set(Value, 1, ItemSize);
		}
		else
		{
			Ctx.Items.Set(nullptr, 0, ItemSize);
		}
	}
};

FOptionalBindings::~FOptionalBindings()
{
	for (TPair<FParameterBinding, FRefCountedItemRangeBinding*>& Cached : Bindings)
	{
		FMemory::Free(Cached.Value);
	}
}

IItemRangeBinding* FOptionalBindings::BindNew(FProperty* Inner, bool& bOutAllocated)
{
	static_assert(std::is_trivially_destructible_v<FIntrusiveOptionalBinding>);
	static_assert(std::is_trivially_destructible_v<FNonIntrusiveOptionalBinding>);
	static_assert(std::is_trivially_destructible_v<FTrivialOptionalBinding>);

	bOutAllocated = true;
	if (Inner->HasIntrusiveUnsetOptionalState())
	{
		return new FIntrusiveOptionalBinding(Inner);
	}
	if (HasConstructor(Inner) || HasDestructor(Inner))
	{
		return new FNonIntrusiveOptionalBinding(Inner);
	}

	bOutAllocated = false;
	switch (Inner->GetElementSize())
	{
		case 1:		return &Trivial1;
		case 2:		return &Trivial2;
		case 4:		return &Trivial4;
		case 8:		return &Trivial8;
		case 12:	return &Trivial12;
		case 16:	return &Trivial16;
		case 24:	return &Trivial24;
		case 32:	return &Trivial32;
		default:	
			bOutAllocated = true;
			return new FTrivialOptionalBinding(Inner->GetElementSize());
	}
}

FRangeBinding FOptionalBindings::Bind(FProperty* Inner, FMemberBinding Key)
{
	check(Key.Offset == 0);

	if (FRefCountedItemRangeBinding** Cached = Bindings.Find(FParameterBinding(Key)))
	{
		++(*Cached)->RefCount;
		return FRangeBinding(**Cached, ESizeType::Uni);
	}

	// Todo: captures Inner for ctor/dtor and intrusive state,
	// should own a duplicate to survive the creating class
	bool bAllocated = true;
	IItemRangeBinding* Out = BindNew(Inner, /* out */ bAllocated);
	if (Key.RangeBindings.Num())
	{
		Key.RangeBindings = GUE.Factories->PersistentRanges.Clone(Key.RangeBindings);
	}
	// if allocated track it in the bindings list
	if (bAllocated)
	{
		Bindings.Emplace(Key, static_cast<FRefCountedItemRangeBinding*>(Out));
	}
	return FRangeBinding(*Out, ESizeType::Uni);
}

void FOptionalBindings::Unbind(FRangeMemberBinding Member, FProperty* Inner)
{
	// Reconstruct the cache key from the member's inner shape,
	// HashSkipOffset only reads the innermost type/id and the inner range bindings
	FMemberBinding Key(0);
	Key.InnermostType = Member.InnerTypes[Member.NumRanges - 1];
	Key.InnermostId = Member.InnermostId;
	Key.RangeBindings = MakeArrayView(Member.RangeBindings + 1, Member.NumRanges - 1);

	FRefCountedItemRangeBinding** Cached = Bindings.Find(FParameterBinding(Key));
	if (Cached && --(*Cached)->RefCount == 0)
	{
		FMemory::Free(*Cached);
		Bindings.Remove(FParameterBinding(Key));
	}
}

//////////////////////////////////////////////////////////////////////////////////////////////

void FVerseStringBinding::SaveLeaves(const void* Range, FLeafRangeAllocator& Out) const
{
	const FUtf8String* const* Payload = reinterpret_cast<const FUtf8String* const*>(Range);
	if (*Payload)
	{
		TStringBinding<FUtf8String>::SaveLeaves(*Payload, Out);
	}
	else
	{
		// Default Verse strings does not have an allocated payload
		FUtf8String Empty;
		TStringBinding<FUtf8String>::SaveLeaves(&Empty, Out);
	}
}

void FVerseStringBinding::LoadLeaves(void* Range, FLeafRangeLoadView Items) const
{
	FUtf8String Str;
	TStringBinding<FUtf8String>::LoadLeaves(&Str, Items);

	Verse::FNativeString& Dst = *static_cast<Verse::FNativeString*>(Range);
	if (Str.IsEmpty())
	{
		// Assign default to avoid allocating an empty FUtf8String
		Dst = Verse::FNativeString();
	}
	else
	{
		Dst = MoveTemp(Str);
	}
}

bool FVerseStringBinding::DiffLeaves(const void* RangeA, const void* RangeB) const
{
	FUtf8String Empty;
	const FUtf8String* A = *reinterpret_cast<const FUtf8String* const*>(RangeA);
	const FUtf8String* B = *reinterpret_cast<const FUtf8String* const*>(RangeB);
	return TStringBinding<FUtf8String>::DiffLeaves(A ? A : &Empty, B ? B : &Empty);
}

FStringBindings::FStringBindings()
: TCharInstance(GUE.Typenames.String)
, Utf8Instance(GUE.Typenames.Utf8String)
, AnsiInstance(GUE.Typenames.AnsiString)
, VerseInstance(GUE.Typenames.VerseString)
, TChar(TCharInstance, DefaultRangeMax)
, Utf8(Utf8Instance, DefaultRangeMax)
, Ansi(AnsiInstance, DefaultRangeMax)
, Verse(VerseInstance, DefaultRangeMax)
{}

const FRangeBinding& FStringBindings::SelectBinding(uint64 CastFlags) const
{
	switch (CastFlags & StringMask)
	{
		case CASTCLASS_FStrProperty:			return TChar;
		case CASTCLASS_FUtf8StrProperty:		return Utf8;
		case CASTCLASS_FAnsiStrProperty:		return Ansi;
		case CASTCLASS_FVerseStringProperty:	return Verse;
		default:								break;
	}
	check(FMath::CountBits64(CastFlags & StringMask) == 1);
	check(false);
	return TChar;
}

FMemberBinding FStringBindings::Bind(FProperty* Property, uint64 CastFlags) const
{
	const FRangeBinding& Binding = SelectBinding(CastFlags);

	FMemberBinding Out(Property->GetOffset_ForInternal());
	Out.InnermostType = FMemberBindType(ReflectLeaf<char8_t>);
	Out.RangeBindings = MakeArrayView(&Binding, 1);
	return Out;
}

const ILeafRangeBinding& GetVerseStringLeafBinding()
{
	return GUE.Factories->Strings.VerseInstance;
}

////////////////////////////////////////////////////////////////////////////////////////////////

const UScriptStruct* GetEffectiveStruct(const UScriptStruct* InStruct);

class FPropertyBinder
{
public:
	FPropertyBinder(FBindId Id, EMemberPresence InOccupancy)
	: Owner(Id)
	, Occupancy(InOccupancy)
	{}

	void											BindSuper(FDeclId SuperId);
	void											BindMember(FProperty* Property);
	void											Interlace(TConstArrayView<FAuxMember> Members);
	TConstArrayView<FMemberBinding>					GetMembers() const { return Members; }
	TConstArrayView<EPropertyFlags>					GetMembersFlags() const { return MemberFlags; }

	FStructDeclarationPtr							Declare() const;	

	// Only true for noexport UScriptStruct with STRUCT_Immutable | STRUCT_Atomic flags
	bool											IsDense() { return Occupancy == EMemberPresence::RequireAll; }

	const TSet<FBindId>&							GetDirectStructDependencies() const { return DirectStructDependencies; }

private:
	const FBindId									Owner;
	FOptionalDeclId									Super;
	TOptional<FScopeId>								OwnerScope;
	const EMemberPresence							Occupancy;
	TArray<FMemberId, TInlineAllocator<64>>			Names;
	TArray<FMemberBinding, TInlineAllocator<64>>	Members;
	TArray<FMemberSpec, TInlineAllocator<64>>		Specs;
	TArray<EPropertyFlags, TInlineAllocator<64>>	MemberFlags;
	TSet<FBindId>									DirectStructDependencies;

	// BPVM only?
	const FName										VerseFunctionProperty{"VerseFunctionProperty"};
	const FName										VerseDynamicProperty{"VerseDynamicProperty"};
	const FName										ReferenceProperty{"ReferenceProperty"}; // Verse reference + FProperty*

	static FMemberBinding Todo(FProperty* Property)
	{
		return FMemberBinding(Property->GetOffset_ForInternal());
	}

	FScopeId GetOwnerScope()
	{
		if (!OwnerScope)
		{
			FType OwnerType = GUE.Names.Resolve(Owner);
			OwnerScope = GUE.Names.NestFlatScope(OwnerType.Scope, {OwnerType.Name.AsConcrete().Id});
		}

		return OwnerScope.GetValue();
	}

	inline FMemberBinding BindAsRange(FProperty* Property, FRangeBinding RangeBinding, FMemberBinding Inner)
	{
		if (Inner.InnermostType.IsLeaf() && Inner.InnermostType.AsLeaf().Bind.Type == ELeafBindType::BitfieldBool)
		{
			UE_LOGFMT(LogNessUObject, Warning,
				"Property '{Property}' in '{Owner}' is a '{Container}' of bitfield bools, which make no sense. Binding as range of bools.", 
				Property->GetFName(), *Property->GetOwnerStruct()->GetPathName(), GUE.Debug.Print(RangeBinding.GetBindName()));
			Inner.InnermostType = FMemberBindType(ReflectArithmetic<bool>);
		}

		FMemberBinding Out(Property->GetOffset_ForInternal());
		Out.InnermostType = Inner.InnermostType;
		Out.InnermostId = Inner.InnermostId;
		Out.RangeBindings = GUE.Factories->BindScratch.Clone(RangeBinding, Inner.RangeBindings);
		return Out;
	}

	inline FMemberBinding BindAsStruct(FProperty* Property, FBindId Id)
	{
		FMemberBinding Out(Property->GetOffset_ForInternal());
		Out.InnermostId = FInnerId(Id);
		Out.InnermostType = DefaultStructBindType;
		return Out;
	}

	inline FMemberBinding BindAsStruct(FProperty* Property, UScriptStruct* Struct)
	{
		const FType Type = IndexType(GetEffectiveStruct(Struct));
		const FBindId BindId = GUE.Names.IndexBindId(Type);
		DirectStructDependencies.Add(BindId);
		return BindAsStruct(Property, BindId);
	}

	inline static FBitfieldBoolBindType MakeBitfieldBool(uint8 BitIdx)
	{
		return {EMemberKind::Leaf, ELeafBindType::BitfieldBool, BitIdx};
	}
	
	inline FMemberBinding BindBool(FBoolProperty* Property)
	{
		check(Property->GetByteOffset() == 0);
		FMemberBinding Out(Property->GetOffset_ForInternal());
		uint8 BitIdx = static_cast<uint8>(FMath::FloorLog2NonZero(Property->GetFieldMask()));
		FLeafBindType Type = Property->IsNativeBool()	? FLeafBindType(ELeafBindType::Bool, ELeafWidth::B8)
														: FLeafBindType(MakeBitfieldBool(BitIdx));
		Out.InnermostType = FMemberBindType(Type);
		return Out;
	}

	inline FMemberBinding BindEnum(FEnumProperty* Property)
	{
		FMemberBinding Out(Property->GetOffset_ForInternal());
		FEnumId Id = GUE.Names.IndexEnum(IndexType(Property->GetEnum()));
		Out.InnermostId = FInnerId(Id);
		FUnpackedLeafType Leaf = {ELeafType::Enum, WidthOfEnum(Property->GetEnum())};
		Out.InnermostType = FMemberBindType(Leaf);
		return Out;
	}

	inline FLeafBindType BindByte(FByteProperty* Property, FOptionalInnerId& OutEnumId)
	{
		if (const UEnum* Enum = Property->GetIntPropertyEnum())
		{
			OutEnumId = FInnerId(GUE.Names.IndexEnum(IndexType(Enum)));
			return FLeafBindType(ELeafBindType::Enum, ELeafWidth::B8);
		}
		return FLeafBindType(ELeafBindType::IntU, ELeafWidth::B8);
	}

	inline FMemberBinding BindNumeric(FNumericProperty* Property, uint64 Flags)
	{
		FMemberBinding Out(Property->GetOffset_ForInternal());
		bool bFloat = HasAny<CASTCLASS_FFloatProperty | CASTCLASS_FDoubleProperty>(Flags);
		bool bIntS = HasAny<CASTCLASS_FInt8Property | CASTCLASS_FInt16Property | CASTCLASS_FIntProperty | CASTCLASS_FInt64Property>(Flags);
		if (HasAny<CASTCLASS_FByteProperty>(Flags))
		{
			FLeafBindType Leaf = BindByte(static_cast<FByteProperty*>(Property), /* out enum */ Out.InnermostId);
			Out.InnermostType = FMemberBindType(Leaf);
		}
		else
		{
			ELeafType Type = bFloat ? ELeafType::Float : (bIntS ? ELeafType::IntS : ELeafType::IntU);
			FUnpackedLeafType Leaf = {Type, WidthOf(Property->GetElementSize())};
			Out.InnermostType = FMemberBindType(Leaf);	
		}
		
		return Out;
	}
	
	inline FMemberBinding BindArray(FArrayProperty* Property)
	{
		FMemberBinding Inner = BindSingleProperty(Property->Inner);

		const bool bIsOverridable = Property->HasAnyPropertyFlags(CPF_ExperimentalOverridableLogic) 
			&& Property->Inner->IsA<FObjectProperty>();

		if (bIsOverridable)
		{
			return BindAsStruct(Property, GUE.Factories->Arrays.BindOverridableArray(Property, Inner));
		}
		else
		{
			return BindAsRange(Property, GUE.Factories->Arrays.RangeBind(Property), Inner);
		}
	}
	inline FMemberBinding BindMap(FMapProperty* Property)
	{
		FMemberBinding Key = BindSingleProperty(Property->KeyProp);
		FMemberBinding Value = BindSingleProperty(Property->ValueProp);
		FMemberBinding Pair = GUE.Factories->Pairs.Bind(Key, Value);
		FBindId PairId = Pair.InnermostId.Get().AsStructBindId();

		bool bFreezable = EnumHasAnyFlags(Property->MapFlags, EMapPropertyFlags::UsesMemoryImageAllocator);
		return bFreezable	? BindAsRange(Property, GUE.Factories->Maps.BindFreezable(Property, PairId, {Key, Value, Pair}), Pair)
							: BindAsStruct(Property, GUE.Factories->Maps.BindNormal(Property, PairId, {Key, Value, Pair}));
	}
	inline FMemberBinding BindSet(FSetProperty* Property)
	{
		FMemberBinding Elem = BindSingleProperty(Property->ElementProp);
		return BindAsStruct(Property, GUE.Factories->Sets.Bind(Property, Elem));
	}
	inline FMemberBinding BindOptional(FOptionalProperty* Property)
	{
		FProperty* InnerProp = Property->GetValueProperty();
		FMemberBinding Inner = BindSingleProperty(InnerProp);
		return BindAsRange(Property, GUE.Factories->Optionals.Bind(InnerProp, Inner), Inner);
	}

	#if WITH_VERSE_VM
	inline FMemberBinding BindVValue(FVValueProperty* Property) { return Todo(Property); }
	inline FMemberBinding BindVRestValue(FVRestValueProperty* Property) { return Todo(Property); }
	#endif

	FMemberBinding BindSingleProperty(FProperty* Property)
	{
		FName PropertyTypename = Property->GetClass()->GetFName();
		uint64 Flags = Property->GetCastFlags();
		if (HasAny<LeafMask>(Flags))
		{
			if (HasAny<CASTCLASS_FNumericProperty>(Flags))
			{
				return BindNumeric(static_cast<FNumericProperty*>(Property), Flags);
			}
			return HasAny<CASTCLASS_FEnumProperty>(Flags)
				? BindEnum(static_cast<FEnumProperty*>(Property))
				: BindBool(static_cast<FBoolProperty*>(Property));
		}
		else if (HasAny<CommonStructMask>(Flags))
		{
			return BindAsStruct(Property, FlagsToCommonBindId(Flags & CommonStructMask));
		}
		else if (HasAny<CASTCLASS_FStructProperty>(Flags))
		{
			return BindAsStruct(Property, static_cast<FStructProperty*>(Property)->Struct);
		}
		else if (HasAny<ContainerMask>(Flags))
		{
			if (HasAny<CASTCLASS_FArrayProperty>(Flags))
			{
				return BindArray(static_cast<FArrayProperty*>(Property));
			}
			if (HasAny<CASTCLASS_FMapProperty>(Flags))
			{
				return BindMap(static_cast<FMapProperty*>(Property));
			}
			return HasAny<CASTCLASS_FSetProperty>(Flags)
				? BindSet(static_cast<FSetProperty*>(Property))
				: BindOptional(static_cast<FOptionalProperty*>(Property));
		}
		else if (HasAny<StringMask>(Flags))
		{
			return GUE.Factories->Strings.Bind(Property, Flags);
		}
		else if (HasAny<MiscMask>(Flags))
		{
			FBindId BindId = HasAny<CASTCLASS_FInterfaceProperty>(Flags)
				? BindInterface(static_cast<FInterfaceProperty*>(Property))
				: BindSparseDelegate(Owner, static_cast<FMulticastSparseDelegateProperty*>(Property));
			return BindAsStruct(Property, BindId);
		}
#if WITH_VERSE_VM
		else if (HasAny<CASTCLASS_FVValueProperty | CASTCLASS_FVRestValueProperty>(Flags))
		{
			return HasAny<CASTCLASS_FVValueProperty>(Flags)
				? BindVValue(static_cast<FVValueProperty*>(Property))
				: BindVRestValue(static_cast<FVRestValueProperty*>(Property)); 
		}
#else // Verse BPVM
		else
		{
			if (PropertyTypename == VerseFunctionProperty) // FVerseFunctionProperty
			{
				return BindAsStruct(Property, GUE.VersePrimitiveIds.Function);
			}
			else if (PropertyTypename == VerseDynamicProperty) // FVerseDynamicProperty
			{
				return BindAsStruct(Property, GUE.VersePrimitiveIds.Dynamic);
			}
			else if (PropertyTypename == ReferenceProperty) // FReferenceProperty
			{
				return BindAsStruct(Property, GUE.VersePrimitiveIds.ReferencePropertyValue);
			}
		}
#endif

		checkf(false, TEXT("Unrecognized class cast flags %llx in %s %s"), Flags, *PropertyTypename.ToString(), *Property->GetNameCPP());
		return FMemberBinding(Property->GetOffset_ForInternal());
	}

	FMemberBinding BindProperty(FProperty* Property)
	{
		FMemberBinding Out = BindSingleProperty(Property);
		if (Property->GetSize() == Property->GetElementSize())
		{
			return Out;
		}

		// Bind static array
		uint32 TotalSize = static_cast<uint32>(Property->GetSize());
		uint32 ElementSize = static_cast<uint32>(Property->GetElementSize());
		uint32 ArrayDim = TotalSize / ElementSize;
		check(ArrayDim * ElementSize == TotalSize);
		check(ArrayDim > 1);

		FMemberBinding Element = Out;
		Element.Offset = 0;
		FDualStructId StaticArrayId = GUE.Factories->Arrays.BindStaticArray(Element, ArrayDim, ElementSize);

		Out.InnermostType = DefaultStructBindType;
		Out.InnermostId = FInnerId(StaticArrayId);
		Out.RangeBindings = {};
		return Out;
	}
};

void FPropertyBinder::BindSuper(FDeclId SuperId)
{
	check(!IsDense());

	Super = SuperId;

	FMemberBinding Member;
	Member.InnermostType = SuperStructBindType;
	Member.InnermostId = FInnerId(SuperId);
	Members.Emplace(Member);

	DirectStructDependencies.Add(UpCast(SuperId));
}

void FPropertyBinder::BindMember(FProperty* Property)
{
	Members.Emplace(BindProperty(Property));
	Specs.Emplace(ToSpec(Members.Last()));
	Names.Emplace(GUE.Names.NameMember(Property->GetFName()));
	MemberFlags.Emplace(Property->PropertyFlags);
}

FStructDeclarationPtr FPropertyBinder::Declare() const
{
	return UE::Ness::Declare({LowerCast(Owner), Super, 0, Occupancy, Names, {Specs}});
}

void FMetadataBindings::BindMetadata(FBindId Id, TConstArrayView<EPropertyFlags> Members)
{
	if (Id.Idx >= static_cast<uint32>(Metadatas.Num()))
	{
		Metadatas.SetNum(Id.Idx + 1);
	}
	checkf(!Metadatas[Id.Idx].IsValid(), TEXT("'%s' metadata already bound"), *Debug.Print(Id));
	Metadatas[Id.Idx] = FMemberMetadata { .Flags = TArray<EPropertyFlags>(Members) };
}

void FMetadataBindings::DropMetadata(FBindId Id)
{
	checkf(Id.Idx < (uint32)Metadatas.Num(), TEXT("'%s' is unbound"), *Debug.Print(Id));
	Metadatas[Id.Idx].Reset();
}

TConstArrayView<EPropertyFlags> FMetadataBindings::GetMemberFlags(FBindId Id) const
{
	checkf(Id.Idx < (uint32)Metadatas.Num(), TEXT("'%s' is unbound"), *Debug.Print(Id));
	return Metadatas[Id.Idx].Flags;
}

////////////////////////////////////////////////////////////////////////////////////////////////

static EPropertyFlags GDontBind;

static const UStruct* FindNearestStructToBind(const UStruct* Struct);

static bool ShouldBind(const FProperty* Property)
{
	if (Property->PropertyFlags & GDontBind)
	{
		return false;
	}

	// Direct members of structs with no serializable state can safely be excluded from the schema
	// as an optimization. For TPS compliance such an exclusion is not applicable for container properties.
	if (HasAny<CASTCLASS_FStructProperty>(Property->GetCastFlags()))
	{
		return !!FindNearestStructToBind(static_cast<const FStructProperty*>(Property)->Struct);
	}

	return true;
}

// Helper to enable serializing empty UObject and UScriptStructs as their super class.
//
// E.g. FVector_NetQuantize10 is a pure runtime abstraction serialized as FVector.
//		FAttenuationSubmixSendSettings is just a FSoundSubmixSendInfoBase but has a different 
//		default constructor that matters in sparse delta serialization.
//		UObjects are never instantiated during serialization so can be safely simplified.
//
// This heuristic might need more tuning
static bool ShouldBindAsSelf(const UStruct* Struct)
{
	for (const FField* Field = Struct->ChildProperties; Field; Field = Field->Next)
	{
		checkSlow(Field->IsA<FProperty>());
		if (ShouldBind(static_cast<const FProperty*>(Field)))
		{
			return true;
		}
	}

	if (const UScriptStruct* ScriptStruct = Cast<const UScriptStruct>(Struct))
	{
		if (ScriptStruct->StructFlags & STRUCT_SerializeNative)
		{
			return true;
		}
		if (!(ScriptStruct->StructFlags & STRUCT_ZeroConstructor))
		{
			return true;
		}
	}

	// Todo: Optimize this and replace with a UHT-generated CLASS_HasSerializer (similar to STRUCT_SerializeNative)
	// or with some ness specific mechanism. Needs to catch classes where the custom binding may not exist yet.
	return GUE.Customs.FindStruct(GUE.Names.IndexBindId(IndexType(Struct))) != nullptr;
}

static const UStruct* FindNearestStructToBind(const UStruct* Struct)
{
	for (const UStruct* It = Struct; It; It = It->GetInheritanceSuper())
	{
		if (ShouldBindAsSelf(It))
		{
			return It;
		}
	}
	return nullptr;
}

const UScriptStruct* GetEffectiveStruct(const UScriptStruct* InStruct)
{
	const UStruct* Found = FindNearestStructToBind(InStruct);
	return static_cast<const UScriptStruct*>(Found ? Found : InStruct);
}

const UClass* FindEffectiveClass(const UClass* InClass)
{
	// Duplicate the ShouldBindStructSchema class filter that is currently not part of the inner ShouldBindAsSelf heuristic
	if (InClass && !InClass->HasAnyClassFlags(CLASS_NewerVersionExists))
	{
		return static_cast<const UClass*>(FindNearestStructToBind(InClass));
	}
	return nullptr;
}

bool ShouldSavePartialExports()
{
	check(FCommandLine::IsInitialized());
	static const bool bSavePartialExports = FParse::Param(FCommandLine::Get(), TEXT("savepartialexports"));
	return bSavePartialExports;
}

// FStructSupport accessors for other translation units (the type is only complete in this file).
bool IsUnsupportedStruct(FBindId Id)
{
	return GUE.StructSupport->IsUnsupported(Id);
}

const TSet<FBindId>* FindUnsupportedStructs(FBindId Id)
{
	return GUE.StructSupport->FindUnsupported(Id);
}

////////////////////////////////////////////////////////////////////////////////////////////////
// Strict-save classification (bind time): each bound type seeds UnsupportedStructs or records its
// member-struct dependency edges, ComputeUnsupportedStructs() closes over those edges, save-time
// skip is a single UnsupportedStructs lookup.

// Populates the allowlist: compile-time knowledge, not runtime/CLI input (todo: non-hardcoded mechanism).
FStructSupport::FStructSupport()
{
	AllowedStructs =
	{
		////////////////////////////////////////////////////////////////////////////////////////
		// Schema-bindable structs: declare a custom serializer but their current-version on-disk data
		// is fully captured by their reflected properties, so they round-trip faithfully through the
		// schema binding.
		////////////////////////////////////////////////////////////////////////////////////////

		// Core math (noexport intrinsic USTRUCTs; operator<< / SerializeFromMismatchedTag write exactly the reflected components)
		"Vector",					// operator<< writes X/Y/Z; SerializeFromMismatchedTag only does LWC float/double variant conversion of the same components
		"Rotator",					// operator<< writes Pitch/Yaw/Roll
		"Quat",						// operator<< writes X/Y/Z/W
		"Quat4f",					// TQuat<float>: X/Y/Z/W
		"Vector2D",					// operator<< writes X/Y (structured + LWC variants, same components)
		"Vector2f",					// TVector2<float>: X/Y
		"Vector3f",					// TVector<float>: X/Y/Z
		"Vector4",					// operator<< writes X/Y/Z/W (LWC variant)
		"Vector4f",					// TVector4<float>: X/Y/Z/W
		"Vector4d",					// TVector4<double>: X/Y/Z/W
		"Plane",					// FPlane : FVector + reflected W; SerializeFromMismatchedTag/operator<< write exactly X/Y/Z/W
		"IntPoint",					// operator<< writes int32 X/Y
		"IntVector",				// TIntVector3: int32 X/Y/Z
		"IntVector2",				// TIntVector2: int32 X/Y
		"Box",						// operator<< writes Min/Max/IsValid - the validity flag is a reflected bool UPROPERTY, not hidden state
		"Matrix",					// operator<< writes 16 floats == the 4 reflected FPlane rows (XPlane/YPlane/ZPlane/WPlane), byte-identical
		"FrameNumber",				// sole member int32 Value is reflected

		// Material expression inputs (noexport USTRUCTs; SerializeExpressionInput/SerializeMaterialInput write only the reflected base + constant fields)
		"ExpressionInput",			// version-gated (old data falls back to tagged), else writes reflected Expression/OutputIndex/InputName/Mask/MaskR..A
		"MaterialAttributesInput",	// SerializeExpressionInput only; extra PropertyConnectedMask is UPROPERTY(transient) and not serialized
		"VectorMaterialInput",		// base fields + reflected UseConstant + FVector3f Constant
		"ScalarMaterialInput",		// base fields + reflected UseConstant + float Constant
		"Vector2MaterialInput",		// base fields + reflected UseConstant + ConstantX/ConstantY (== the FVector2f Constant bytes)
		"ColorMaterialInput",		// current path writes base + UseConstant + FLinearColor Constant; legacy FColor path migrates into the same reflected fields

		// Core / property containers
		"EdGraphPinType",			// writes exactly the reflected pin fields + FString->FName / asset->softobject legacy migration
		"PerPlatformFloat",			// TPerPlatformProperty: reflected Default/PerPlatform + cook-time strip flag
		"PerPlatformInt",
		"PerPlatformBool",
		"PerPlatformFrameRate",
		"PerQualityLevelInt",		// reflected Default/PerQuality + bCooked marker + quality-level strip
		"PerQualityLevelFloat",
		"MaterialOverrideNanite",	// cook-time strip flag + hard ref mirroring the reflected editor property; else tagged fallback
		"SoftClassPath",			// FSoftObjectPath: persists reflected AssetPath + SubPathString via SerializePath fixups
		"DeprecateSlateVector2D",	// always writes reflected FVector2f base; mismatched-tag only converts legacy 2d/2f
		"ScalableFloat",			// persisted Value/Curve/RegistryType are UPROPERTY; PostSerialize clears transient cache
		"DataTableRowHandle",		// PostSerialize only registers searchable name; DataTable/RowName reflected
		"Key",						// only reflected state is KeyName; KeyDetails is a runtime cache
		"NavAgentSelector",			// PackedBits uint32 is the union alias of the reflected bSupportsAgentN bitfields

		// Curves / animation data
		"RichCurveKey",				// hand-writes all nine reflected key fields untagged; heals invalid enum on load
		"AnimCurveBase",			// base Serialize returns false (tagged fallback); PostSerialize is version-only
		"TransformCurve",			// FAnimCurveBase; members are FVectorCurves (reflected)
		"VectorCurve",				// FAnimCurveBase; sole member FRichCurve FloatCurves[3] (reflected) - unshadowed once TransformCurve is marked
		"FloatCurve",
		"AnimNotifyEvent",			// version stamp + tagged fallback; PostSerialize assigns Guid; cached name not serialized
		"AnimSyncMarker",			// SerializeTaggedProperties over reflected fields + invalid-Guid fixup
		"RawAnimSequenceTrack",		// bulk-encodes reflected Pos/Rot/Scale key arrays
		"AlphaBlend",				// version stamp + default fixup; tagged fallback; all fields reflected
		"InputAlphaBoolBlend",		// version stamp + default fixup; tagged fallback
		"AnimationCurveIdentifier",	// PostSerialize migrates deprecated InternalName; live fields reflected
		"PoseDataContainer",		// version stamp + tagged fallback; SortedCurveIndices is a rebuilt cache
		"ConstraintInstance",		// version stamps + tagged fallback; PostSerialize migrates into reflected ProfileInstance

		// MovieScene / sequencer
		"MovieSceneFloatChannel",	// bulk-encodes the same reflected Times/Values/DefaultValue/extrap/TickResolution
		"MovieSceneDoubleChannel",
		"MovieScenePropertyBinding",// editor PostSerialize recomputes a flag from reflected PropertyPath
		"MovieSceneObjectBindingID",// PostSerialize upgrades deprecated Space into reflected ResolveParentIndex

		// Sound / Slate / UI styles
		"SoundSubmixSendInfo",		// PostSerialize legacy LPF/HPF migration only; all reflected
		"SoundSourceBusSendInfo",
		"SoundAttenuationSettings",	// PostSerialize legacy migration; AddStructReferencedObjects only collects reflected ref
		"SlateFontInfo",			// tagged-property default; runtime-only CompositeFont/FontFallback never serialized
		"FontOutlineSettings",		// FFontOutlineSettings::Serialize returns false -> falls back to tagged property serialization
		"FontData",					// version-stamped, tagged fallback; cooked path writes reflected props + bIsCooked
		"FontCharacter",			// writes exactly the six reflected fields
		"ButtonStyle",				// editor PostSerialize migrates legacy sound names into reflected FSlateSound
		"ComboBoxStyle",
		"EditedDocumentInfo",		// PostSerialize migrates legacy hard ref into reflected soft path

		// World / rendering settings
		"InteriorSettings",			// PostSerialize rescales legacy reflected LPF fields
		"ReverbSettings",			// PostSerialize loads replacement asset (reflected) from deprecated enum
		"PostProcessSettings",		// version stamps then tagged fallback; PostSerialize legacy migration
		"HierarchicalSimplification",// version stamp + deprecated-flag migration
		"MeshMergingSettings",		// deprecated-property fixup; non-reflected MergeType never serialized

		// Gameplay tags / abilities
		"GameplayTag",				// operator<< writes only the reflected TagName; PostSerialize applies redirects
		"GameplayTagContainer",		// writes reflected GameplayTags; ParentTags is a recomputed transient cache
		"GameplayAttribute",		// Attribute is a TFieldPath UPROPERTY; editor-only PostSerialize
		"GameplayEffectModifierMagnitude",// clears unused reflected sub-structs then tagged fallback

		// Property bags (explicit Ness property-bag support)
		"InstancedPropertyBag",		// handled by Ness's explicit FInstancedPropertyBag / property-bag binding

		// Niagara (FNiagaraTypeDefinitionHandle is custom-bound by FNiagaraTypeDefinitionHandleBinding)
		"NiagaraVariable",
		"NiagaraVariableBase",		// TypeDefHandle round-trips via FNiagaraTypeDefinitionHandleBinding
		"NiagaraVariableWithOffset",
		"NiagaraDataChannelVariable",
		"VMExternalFunctionBindingInfo",// SerializeTaggedProperties + legacy Specifiers migration; reflected
		"NiagaraDataInterfaceGPUParamInfo",// writes only reflected HLSL symbol / class name / functions

		// PCG
		"PCGPinProperties",			// PostSerialize migrates a deprecated bool; reflected
		"PCGAttributePropertySelector",// version stamp + tagged fallback; legacy migration; reflected
		"PCGAttributePropertyInputSelector",
		"PCGAttributePropertyOutputSelector",
		"PCGAttributePropertyOutputNoSourceSelector",
		"PCGWorldRayHitQueryParams",// PostSerialize migration only; all reflected
		"PCGRuntimeGenerationRadii",// reflected radii; private Hash is a recomputed cache
		"PCGDataPtrWrapper",		// serializes only the reflected Data ptr; weak ref/counts are transient
		"PCGPoint",					// delta bitmask over the same 8 reflected fields

		// Optimus / StateTree / Nav / Blueprint / misc
		"OptimusDataTypeRef",		// PostSerialize only; TypeName/TypeObject reflected
		"OptimusDataDomain",		// PostSerialize legacy migration; all reflected
		"StateTreeTransition",		// PostSerialize migrates deprecated event tag; reflected
		"StateTreeStateLink",		// version stamp + tagged fallback + PostSerialize migration
		"StateTreeReference",		// version stamp + PostSerialize rebuilds parameter bag; reflected
		"StateTreePropertyPathBinding",// editor-only PostSerialize; paths reflected
		"NavigationLink",			// base PostSerialize legacy migration; runtime-only NavLinkId not serialized
		"NavigationSegmentLink",
		"NavLinkGenerationJumpConfig",// SerializeTaggedProperties + deprecated AreaClass migration
		"NavLinkGenerationJumpDownConfig",
		"GraphReference",			// PostSerialize only; MacroGraph/GraphBlueprint/GraphGuid reflected
		"ModuleReferenceData",		// PostSerialize migrates deprecated soft-class ref; reflected
		"AnimNode_ControlRig",		// PostSerialize migrates deprecated class refs; no non-reflected on-disk state
		"StructVariableDescription",// PostSerialize legacy flag fixup; reflected

		////////////////////////////////////////////////////////////////////////////////////////
		// Custom-bound structs: round-trip by construction. DeclNames from FNessBindingScope +
		// the CustomBind*Types entry points.
		////////////////////////////////////////////////////////////////////////////////////////

		// NessUObject core (FNessBindingScope)
		"Transform",					// FTransform
		"Guid",							// FGuid
		"Color",						// FColor
		"LinearColor",					// FLinearColor
		"FieldPath",					// FFieldPath
		"InstancedStruct",				// FInstancedStruct
		"InstancedStructContainer",		// FInstancedStructContainer
		"InstancedStructTypeHandle",	// bound in NessUObjectSave.cpp
		"PropertyBagContainerTypes",	// FPropertyBagContainerTypes
		"PropertyBagMeta",				// FPropertyBagMeta
		"NumberFormattingOptions",		// FNumberFormattingOptions
		"Text",							// FText (top-level dynamic-struct binding)
		"TextId",						// FTextId
		"TextFormat",					// FTextFormat
		"FormatArgumentValue",			// FFormatArgumentValue

		// NessEngine plugin (CustomBindEngineTypes)
		"GameplayEffectVersion",		// FGameplayEffectVersion
		"MovieSceneFrameRange",			// FMovieSceneFrameRange (TScopedStructBinding in NessEngineBindings.cpp)

		// NessEngine plugin (CustomBindAnimationTypes)
		"AnimationAttributeIdentifier",	// FAnimationAttributeIdentifier
		"AttributeCurve",				// FAttributeCurve

		// NessEngine plugin (CustomBindNiagaraTypes)
		"NiagaraTypeDefinition",		// FNiagaraTypeDefinition
		"NiagaraTypeDefinitionHandle",	// FNiagaraTypeDefinitionHandle

		// NessEngine plugin (CustomBindStateTreeTypes)
		"StateTreeInstanceData",		// FStateTreeInstanceData

		// NessEngine plugin (CustomBindRigVMTypes)
		"RigVMPropertyBag",				// FRigVMPropertyBag

		// VerseNess plugin module
		"VerseRational",				// FVerseRational
		"VerseString",					// FVerseString
		"VerseFunction",				// FVerseFunction
		"ReferencePropertyValue",		// FReferencePropertyValue

		// Verse VNI (UHT-generated UVerseStructs, named <Module>_<VerseName>)
		"SpatialMath_vector3",		// FVVector3: editor-only Serialize returns false (version stamp + tagged fallback); PostSerialize only flips/repairs the reflected Left on pre-VerseRightToLeftHandedness data
	};
}

// Explicitly supported: Ness custom-binds it or its custom serializer is schema-faithful (see
// AllowedStructs). Static list rather than GUE.Customs.FindStruct so the answer is
// bind-order independent.
bool FStructSupport::IsExplicitlySupported(const UScriptStruct* Struct) const
{
	return AllowedStructs.Contains(Struct->GetFName());

	// todo: something along those lines...
	/*UScriptStruct::ICppStructOps* CppStructOps = Struct->GetCppStructOps();
	return CppStructOps && CppStructOps->HasNessSerialize();*/
}

bool FStructSupport::HasUnsupportedSerializer(const UScriptStruct* Struct) const
{
	return !!(Struct->StructFlags & STRUCT_SerializeNative) && !IsExplicitlySupported(Struct);
}

void FStructSupport::ComputeUnsupportedStruct(FBindId Id, const TSet<FBindId>& DirectDependencies)
{
	TSet<FBindId> ComputedUnsupportedDependencies;
	for (FBindId Dependency : DirectDependencies)
	{
		if (const TSet<FBindId>* UnsupportedDependencies = UnsupportedStructs.Find(Dependency))
		{
			ComputedUnsupportedDependencies.Append(*UnsupportedDependencies);
		}
	}

	if (!ComputedUnsupportedDependencies.IsEmpty())
	{
		UnsupportedStructs.Add(Id, MoveTemp(ComputedUnsupportedDependencies));
	}
}

void FStructSupport::ClassifyBoundStruct(FBindId Id, const UStruct* Struct, const TSet<FBindId>& Dependencies, FReverseDependencies* ReverseDependencies)
{
	if (Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct) && HasUnsupportedSerializer(static_cast<const UScriptStruct*>(Struct)))
	{
		UnsupportedStructs.Add(Id, TSet<FBindId>{ Id });
		return;
	}

	if (ReverseDependencies)
	{
		for (FBindId Dependency : Dependencies)
		{
			ReverseDependencies->FindOrAdd(Dependency).Add(Id);
		}
	}
	else
	{
		ComputeUnsupportedStruct(Id, Dependencies);
	}
}

void FStructSupport::ComputeUnsupportedStructs(const FReverseDependencies& ReverseDependencies)
{
	TArray<FBindId> UnsupportedStructsToProcess;
	UnsupportedStructs.GetKeys(UnsupportedStructsToProcess);

	while (!UnsupportedStructsToProcess.IsEmpty())
	{
		const FBindId UnsupportedStruct = UnsupportedStructsToProcess.Pop(EAllowShrinking::No);
		// Copy before touching the map below - FindOrAdd may rehash and invalidate a held reference.
		const TSet<FBindId> UnsupportedDependencies = *UnsupportedStructs.Find(UnsupportedStruct);
		const TSet<FBindId>* DependentIds = ReverseDependencies.Find(UnsupportedStruct);

		if (!DependentIds)
		{
			continue;
		}

		for (FBindId Dependent : *DependentIds)
		{
			TSet<FBindId>& ComputedUnsupportedDependencies = UnsupportedStructs.FindOrAdd(Dependent);
			const int32 PreviousNum = ComputedUnsupportedDependencies.Num();
			ComputedUnsupportedDependencies.Append(UnsupportedDependencies);

			if (ComputedUnsupportedDependencies.Num() != PreviousNum)
			{
				UnsupportedStructsToProcess.Add(Dependent);
			}
		}
	}
}

inline void BindMembers(FPropertyBinder& Out, const UStruct* Struct)
{
	for (FProperty* It = Struct->PropertyLink; It && It->GetOwner<UStruct>() == Struct; It = It->PropertyLinkNext)
	{
		if (ShouldBind(It))
		{
			Out.BindMember(It);
		}
	}
}

static const UStruct* GetSuperToBind(const UStruct* Struct)
{
	return FindNearestStructToBind(Struct->GetInheritanceSuper());
}

// Should this UStruct have a struct schema?
// This heuristic might need more tuning
static bool ShouldBindStructSchema(const UStruct* Struct)
{
	if (Struct->HasAnyCastFlags(CASTCLASS_UFunction))
	{
		// Never bind native functions
		if (static_cast<const UFunction*>(Struct)->FunctionFlags & FUNC_Native)
		{
			return false;
		}
		if (Struct->GetPackage()->HasAnyPackageFlags(PKG_CompiledIn))
		{
			return false;
		}

		const UClass* OuterClass = Struct->GetTypedOuter<UClass>();
		check(OuterClass);

		// Always bind all data defined functions based on their outer class
		return ShouldBindStructSchema(OuterClass);
	}
	if (Struct->HasAnyCastFlags(CASTCLASS_UClass))
	{
		const UClass* Class = static_cast<const UClass*>(Struct);
		// Never bind REINST_/TRASHCLASS_ classes retired by blueprint recompilation
		if (Class->HasAnyClassFlags(CLASS_NewerVersionExists))
		{
			return false;
		}
		// Never bind empty native classes
		if (Class->HasAnyClassFlags(CLASS_Native))
		{
			return ShouldBindAsSelf(Struct);
		}
		// Always bind all data defined classes
		return true;
	}
	// Always bind all UScriptStructs, including empty ones.
	// Unlike classes, they may be referenced, saved and used in numerous ways like in
	// typed containers or in custom bound dynamic struct members, see e.g. FInstancedStructBinding
	check(Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct));
	return true;
}

static bool BindStructSchema(FBindId Id, const UStruct* Struct, FReverseDependencies* ReverseDependencies)
{
#if DO_CHECK
	checkf(Struct->DebugIsPropertyChainReady() || Struct->GetPackage() == GetTransientPackage(),
		TEXT("Non-transient struct '%s' has not been linked"), *Struct->GetFullName());
#endif

	if (GUE.Schemas.FindStruct(Id))
	{
		return false;
	}

	if (!ShouldBindStructSchema(Struct))
	{
		return false;
	}

	FPropertyBinder Binder(Id, GetOccupancy(Struct));
	if (const UStruct* Super = GetSuperToBind(Struct))
	{
		if (Binder.IsDense())
		{
			// Flatten inheritance chain for dense structs
			for (; Super; Super = GetSuperToBind(Super))
			{
				BindMembers(/* out */ Binder, Super);	
			}
		}
		else
		{
			FDeclId SuperId = GUE.Names.IndexDeclId(IndexType(Super));
			Binder.BindSuper(SuperId);
		}
	}

	BindMembers(/* out */ Binder, Struct);

	GUE.Schemas.BindStruct(Id, Binder.GetMembers(), Binder.Declare());
	GUE.Metadatas.BindMetadata(Id, Binder.GetMembersFlags());
	GUE.DynamicIds.AddStruct(Struct, Id);

	BindMetaStruct(GUE.Names.IndexBindId(IndexMetaType(Struct)), Struct);

	GUE.StructSupport->ClassifyBoundStruct(Id, Struct, Binder.GetDirectStructDependencies(), ReverseDependencies);

	return true;
}

bool BindStructSchema(FBindId Id, const UStruct* Struct)
{
	return BindStructSchema(Id, Struct, nullptr);
}

void BindStructDefaults(FBindId Id, const UStruct* Struct)
{
	// Don't bind CDO defaults, object defaults are passed in from top and objects aren't owned by containers 
	if (Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct))
	{
		GUE.Defaults.Bind(Id, static_cast<const UScriptStruct*>(Struct));
	}
}

void BindStruct(FBindId Id, const UStruct* Struct)
{
	if (BindStructSchema(Id, Struct))
	{
		BindStructDefaults(Id, Struct);
	}
}

//todo: improved solution to determine native 
bool IsTypeNative(FType Type)
{
	FScopeId Scope = Type.Scope;
	if (Scope != NoId)
	{
		while (!Scope.IsFlat())
		{
			Scope = GUE.Names.Resolve(Scope.AsNested()).Outer;
		}
		FSensitiveName Name = GUE.Names.ResolveName(Scope.AsFlat().Name);
		if (!Name.ToName().GetPlainNameString().StartsWith("/Script"))
		{
			return false;
		}
	}
	if (Type.Name.IsParametric())
	{
		FParametricTypeView View = GUE.Names.Resolve(Type.Name.AsParametric());
		for (FType ParamType : View.GetParameters())
		{
			if (!IsTypeNative(ParamType))
			{
				return false;
			}
		}
	}
	return true;
}

bool IsStaticArrayType(FType Type)
{
	if (Type.Name.IsParametric())
	{
		FParametricTypeView View = GUE.Names.Resolve(Type.Name.AsParametric());
		return View.Name && View.Name.Get() == GUE.Typenames.StaticArray;
	}
	return false;
}

void UnbindArray(FStructMemberBinding MemberStruct, FArrayProperty* Prop)
{
	// Overridable Array
	check(Prop->HasAnyPropertyFlags(CPF_ExperimentalOverridableLogic));
	GUE.Factories->Arrays.UnbindOverridableArray(MemberStruct.Id, Prop);
}

void UnbindArray(FRangeMemberBinding MemberRange, FArrayProperty* Prop)
{
	// Trivial / Non Trivial
	GUE.Factories->Arrays.RangeUnbind(MemberRange, Prop);
}

void UnbindSet(FStructMemberBinding MemberStruct, FSetProperty* Prop)
{
	GUE.Factories->Sets.Unbind(MemberStruct.Id, Prop);
}

void UnbindMember(FStructMemberBinding MemberStruct, FProperty* Prop);
void UnbindMember(FRangeMemberBinding Member, FProperty* Prop);

void UnbindPair(FBindId PairId, FMapProperty* Prop)
{
	FMemberVisitor It(GUE.Schemas.GetStruct(PairId));
	FProperty* InnerProps[2] = { Prop->KeyProp, Prop->ValueProp };
	for (FProperty* InnerProp : InnerProps)
	{
		switch (It.PeekKind())
		{
			case EMemberKind::Leaf:		It.SkipMember(); break;
			case EMemberKind::Range:	UnbindMember(It.GrabRange(), InnerProp); break;
			case EMemberKind::Struct:	UnbindMember(It.GrabStruct(), InnerProp); break;
		}
	}
	GUE.Factories->Pairs.Unbind(PairId);
}

void UnbindMap(FStructMemberBinding MemberStruct, FMapProperty* Prop)
{
	// Normal / Overridable
	FBindId PairId = GUE.Factories->Maps.UnbindNormal(MemberStruct.Id);
	UnbindPair(PairId, Prop);
}

void UnbindMap(FRangeMemberBinding MemberRange, FMapProperty* Prop)
{
	// Freezable
	FBindId PairId = MemberRange.InnermostId.Get().AsStructBindId();
	GUE.Factories->Maps.UnbindFreezable(PairId);
	UnbindPair(PairId, Prop);
}

void UnbindOptional(FRangeMemberBinding MemberRange, FOptionalProperty* Prop)
{
	GUE.Factories->Optionals.Unbind(MemberRange, Prop->GetValueProperty());
}

void UnbindMember(FStructMemberBinding MemberStruct, FProperty* Prop)
{
	// Ignore Super type member
	if (MemberStruct.Type.IsSuper)
	{
		return;
	}
	// Todo: determine from binding
	uint64 Flags = Prop ? Prop->GetCastFlags() : 0;
	if (HasAny<ContainerMask>(Flags))
	{
		if (HasAny<CASTCLASS_FArrayProperty>(Flags))
		{
			UnbindArray(MemberStruct, static_cast<FArrayProperty*>(Prop));
		}
		else if (HasAny<CASTCLASS_FMapProperty>(Flags))
		{
			UnbindMap(MemberStruct, static_cast<FMapProperty*>(Prop));
		}
		else if (HasAny<CASTCLASS_FSetProperty>(Flags))
		{
			UnbindSet(MemberStruct, static_cast<FSetProperty*>(Prop));
		}
		// Optional should be bound as range
		check(!HasAny<CASTCLASS_FOptionalProperty>(Flags));
	}
	else if (HasAny<MiscMask>(Flags))
	{
		if (HasAny<CASTCLASS_FInterfaceProperty>(Flags))
		{
			GUE.Factories->Interfaces.Unbind(MemberStruct.Id);
		}
		else
		{
			GUE.Factories->SparseDelegates.Unbind(MemberStruct.Id);
		}
	}
	// Todo: Unbind Verse Prop if needed once implemented
	//else if (HasAny<CASTCLASS_FVValueProperty | CASTCLASS_FVRestValueProperty>(Flags))

	FType PropType = GUE.Names.Resolve(MemberStruct.Id);
	if (IsStaticArrayType(PropType) && Prop)
	{
		uint32 TotalSize = static_cast<uint32>(Prop->GetSize());
		uint32 ElementSize = static_cast<uint32>(Prop->GetElementSize());
		uint32 ArrayDim = TotalSize / ElementSize;
		check(ArrayDim * ElementSize == TotalSize);
		check(ArrayDim > 1);
		
		GUE.Factories->Arrays.UnbindBindStaticArray(MemberStruct.Id, ArrayDim, ElementSize);
	}
}

void UnbindMember(FRangeMemberBinding Member, FProperty* Prop)
{
	FRangeBinding Binding = Member.RangeBindings[0];
	FMemberBindType InnerType = Member.InnerTypes[0];
	EMemberKind InnerKind = InnerType.GetKind();

	auto UnbindInner = [&Member, InnerKind](FProperty* InnerProp)
	{
		if (InnerKind == EMemberKind::Struct)
		{
			UnbindMember(GetInnerStruct(Member), InnerProp);
		}
		else if (InnerKind == EMemberKind::Range)
		{
			UnbindMember(GetInnerRange(Member), InnerProp);
		}
	};

	uint64 Flags = Prop ? Prop->GetCastFlags() : 0;
	if (HasAny<ContainerMask>(Flags))
	{
		if (HasAny<CASTCLASS_FArrayProperty>(Flags))
		{
			FArrayProperty* ArrayProp = static_cast<FArrayProperty*>(Prop);
			UnbindInner(ArrayProp->Inner);
			UnbindArray(Member, ArrayProp);
		}
		else if (HasAny<CASTCLASS_FMapProperty>(Flags))
		{
			UnbindMap(Member, static_cast<FMapProperty*>(Prop));
		}
		else if (HasAny<CASTCLASS_FOptionalProperty>(Flags))
		{
			FOptionalProperty* OptionalProp = static_cast<FOptionalProperty*>(Prop);
			UnbindInner(OptionalProp->GetValueProperty());
			UnbindOptional(Member, OptionalProp);
		}
		// Set should be bound as struct
		check(!HasAny<CASTCLASS_FSetProperty>(Flags));
	}
}

void UnbindMember(FMemberVisitor& It, const UStruct* Struct)
{
	switch (It.PeekKind())
	{
		case EMemberKind::Leaf:
			// Leaves can be ignored for unbinding
			It.SkipMember();
			break;
		case EMemberKind::Range:
		{
			FRangeMemberBinding Range = It.GrabRange();
			UnbindMember(Range, Struct->FindPropertyByOffset(static_cast<int32>(Range.Offset)));
			break;
		}
		case EMemberKind::Struct:
		{
			FStructMemberBinding Member = It.GrabStruct();
			UnbindMember(Member, Struct->FindPropertyByOffset(static_cast<int32>(Member.Offset)));
			break;
		}
	}
}

void UnbindMembers(const FSchemaBinding& Schema, const UStruct* Struct)
{
	FMemberVisitor It(Schema);
	
	if (Schema.HasSuper())
	{
		It.SkipMember();
	}

	while (It.HasMore())
	{
		UnbindMember(It, Struct);
	}
}

void DropStruct(FBindId Id, const UStruct* Struct)
{
	// Todo: Drop Defaults, Drop non native inner ids
	if (FOptionalBindId OpId = GUE.DynamicIds.DropStruct(Struct))
	{
		FBindId DynamicId = OpId.Get();
		if (DynamicId != Id)
		{
			UE_LOGFMT(LogNessUObject, Warning, " Dynamic class {BindId} was originally bound as {DynamicId}", GUE.Debug.Print(Id), GUE.Debug.Print(DynamicId));
		}
		// Todo: unbind DynamicId instead of id;
	}
	if (const FSchemaBinding* Schema = GUE.Schemas.FindStruct(Id))
	{
		UE_LOGFMT(LogNessUObject, Verbose, " Dropping loaded dynamic class {BindId}", GUE.Debug.Print(Id));
		UnbindMembers(*Schema, Struct);
		
		GUE.Schemas.DropStruct(Id);
		GUE.Metadatas.DropMetadata(Id);

		if (Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct))
		{
			if (!!GUE.Defaults.Find(Id))
			{
				GUE.Defaults.Drop(Id);
			}
		}
	}
	FBindId MetaId = GUE.Names.IndexBindId(IndexMetaType(Struct));
	if (GUE.Customs.FindStruct(MetaId))
	{
		UE_LOGFMT(LogNessUObject, Verbose, " Dropping meta schema {MetaId}", GUE.Debug.Print(MetaId));
		GUE.Customs.DropStruct(MetaId);
	}

	FBindId DefaultInstanceId = GUE.Names.IndexBindId(IndexStructDefaultInstance(Struct));
	if (GUE.Customs.FindStruct(DefaultInstanceId))
	{
		UE_LOGFMT(LogNessUObject, Verbose, " Dropping default instance schema {DefaultInstanceId}", GUE.Debug.Print(DefaultInstanceId));
		GUE.Customs.DropStruct(DefaultInstanceId);
	}
}

static EPropertyFlags GetPropertiesToSkip(EBindMode Mode)
{
	EPropertyFlags Common = CPF_SkipSerialization | CPF_Deprecated;
	switch (Mode)
	{
	case EBindMode::Source:		return Common | CPF_Transient;
	case EBindMode::Runtime:	return Common | CPF_Transient | CPF_EditorOnly;
	default:					return Common;
	}
}

static TArray<FBindId> GetStructsToSkip(EBatchType BatchType)
{
	// Todo: Temp work around for the ctti bound UStruct FMovieSceneFrameRange, fix assert: '/Script/MovieScene.MovieSceneFrameRange' already bound
	FDualStructId MovieScene(GUE.Names.IndexStruct({GUE.Names.MakeScope("/Script/MovieScene"), GUE.Names.MakeTypename("MovieSceneFrameRange")}));
	switch (BatchType)
	{
	case EBatchType::Linker:	return { GUE.Structs.SoftObjectPath, MovieScene };
	default:					return { MovieScene };
	}
}

static void InitBatchedProperties(EBatchType BatchType)
{
	GUE.Defaults.BindZeroes(GUE.Structs.FieldPath, sizeof(FFieldPath), alignof(FFieldPath));
	GUE.Defaults.BindZeroes(GUE.Structs.Name, sizeof(FName), alignof(FName));
	GUE.Defaults.BindStatic(GUE.Structs.Text, &FText::GetEmpty());
	GUE.Defaults.BindZeroes(GUE.Structs.ClassPtr, sizeof(TSubclassOf<UClass>), alignof(TSubclassOf<UClass>));
	GUE.Defaults.BindZeroes(GUE.Structs.ObjectPtr, sizeof(FObjectPtr), alignof(FObjectPtr));
	GUE.Defaults.BindZeroes(GUE.Structs.WeakObjectPtr, sizeof(FWeakObjectPtr), alignof(FWeakObjectPtr));
	GUE.Defaults.BindZeroes(GUE.Structs.SoftObjectPtr, sizeof(FSoftObjectPtr), alignof(FSoftObjectPtr));
	GUE.Defaults.BindZeroes(GUE.Structs.LazyObjectPtr, sizeof(FLazyObjectPtr), alignof(FLazyObjectPtr));
	if (BatchType == EBatchType::Linker)
	{
		GUE.Defaults.BindZeroes(GUE.Structs.SoftObjectPath, sizeof(FSoftObjectPath), alignof(FSoftObjectPath));
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

class FNessBindingCapture
{
public:
							FNessBindingCapture(EBatchType BatchType);
							~FNessBindingCapture();

	void					SchemaBindPendingDataDefinedTypes();
	void					OnTypeRegistered(const UField* Field);
	void					OnTypeUnregistered(const UField* Field);

private:
	void					OnNewEnums(TConstArrayView<const UEnum*> NewEnums);
	void					OnNewStructs(TConstArrayView<const UStruct*> NewStruct);
	void					OnNewCompiledInTypes();
	void					DispatchDefaultBinds();
	bool					ShouldSkip(const UStruct* Struct) const;
	bool					SuperShouldSkip(const UStruct* Struct) const;
	
	FDelegateHandle			PostCDODelegateHandle;
	TSet<TWeakObjectPtr<const UField>>	PendingDataDefinedTypes;
	TArray<const UStruct*>	PendingDefaultBinds;
	TArray<FBindId>			SkipStructs;
	TSet<FName>				CompletedCompiledInPackages;
};

FNessBindingCapture::FNessBindingCapture(EBatchType BatchType)
: SkipStructs(GetStructsToSkip(BatchType))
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
	check(Field)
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

void FNessBindingCapture::SchemaBindPendingDataDefinedTypes()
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
	DispatchDefaultBinds();

	GUE.Factories->BindScratch.Empty();
}

bool FNessBindingCapture::ShouldSkip(const UStruct* Struct) const
{
	FType Type = IndexType(Struct);
	FBindId Id = GUE.Names.IndexBindId(Type);
	return (Algo::Find(SkipStructs, Id) != nullptr);
}

bool FNessBindingCapture::SuperShouldSkip(const UStruct* Struct) const
{
	if (ShouldSkip(Struct))
	{
		return true;
	}

	for (const UStruct* Base : UStruct::FConstSuperStructIterator(Struct->GetClass()))
	{
		if (ShouldSkip(Base))
		{
			return true;
		}
	}

	return false;
}

void FNessBindingCapture::OnNewEnums(TConstArrayView<const UEnum*> NewEnums)
{
	for (const UEnum* Enum : NewEnums)
	{
		DeclareEnum(GUE.Names.IndexEnum(IndexType(Enum)), Enum);
		BindMetaEnum(GUE.Names.IndexBindId(IndexMetaType(Enum)), Enum);
	}
}

void FNessBindingCapture::OnNewStructs(TConstArrayView<const UStruct*> NewStructs)
{
	FReverseDependencies ReverseDependencies;

	for (const UStruct* Struct : NewStructs)
	{
		if (SuperShouldSkip(Struct))
		{
			continue;
		}
			
		FType Type = IndexType(Struct);
		FBindId BindId = GUE.Names.IndexBindId(Type);

		// Blueprint compilation can cause non native type to get re-linked.
		// todo: The native condition could be replaced with a check but the current OnNewCompiledInTypes implementation implies the same package can be processed more than once)
		if (GUE.Schemas.FindStruct(BindId) && !Struct->IsNative())
		{
			DropStruct(BindId, Struct);
		}
				
		if (BindStructSchema(BindId, Struct, &ReverseDependencies))
		{
			PendingDefaultBinds.Add(Struct);
		}

		GUE.Factories->BindScratch.Reset();
	}

	if (ReverseDependencies.Num())
	{
		GUE.StructSupport->ComputeUnsupportedStructs(ReverseDependencies);
	}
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
	GUE.Factories->BindScratch.Empty();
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

	FNessBindingScope(EBatchType BatchType)
	: FNessBindingCapture(BatchType)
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
	}

	TScopedStructBinding<FTransform, FDefaultRuntime> Transform;
	TScopedStructBinding<FGuid, FDefaultRuntime> Guid;
	TScopedStructBinding<FColor, FDefaultRuntime> Color;
	TScopedStructBinding<FLinearColor, FDefaultRuntime> LinearColor;
	TScopedStructBinding<FFieldPath, FDefaultRuntime> FieldPath{GUE.Structs.FieldPath};
	TScopedStructBinding<FScriptDelegate, FDefaultRuntime> Delegate{GUE.Structs.Delegate};
	TScopedStructBinding<FInstancedStruct, FDefaultRuntime> InstancedStruct{GUE.Structs.InstancedStruct};
	TScopedStructBinding<FInstancedStructContainer, FDefaultRuntime> InstancedStructContainer{GUE.Structs.InstancedStructContainer};
	TScopedStructBinding<FPropertyBagContainerTypes, FDefaultRuntime> PropertyBagContainerTypes{GUE.Structs.PropertyBagContainerTypes};
	TScopedStructBinding<FPropertyBagMeta, FDefaultRuntime> PropertyBagMeta{GUE.Structs.PropertyBagMeta};
	// MulticastDelegate declaration is shared with MulticastSparseDelegate
	TScopedStructBinding<FMulticastScriptDelegate, FDefaultRuntime> InlineMulticast{FBothStructId{GUE.Structs.MulticastInlineDelegate, GUE.Structs.MulticastDelegate}};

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
	TScopedStructBinding<FImplementedInterface, FDefaultRuntime> ImplementedInterface;
	TScopedStructBinding<TPair<FName, FString>, FDefaultRuntime> NameStringPair;
	TScopedStructBinding<TPair<FName, int64>, FDefaultRuntime> NameInt64Pair;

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
};

} // namespace UE::Ness

////////////////////////////////////////////////////////////////////////////////////////////////

static TUniquePtr<UE::Ness::FNessBindingScope> BindingScopePtr = nullptr;
static TUniquePtr<UE::Ness::DbgVis::FIdScope> DebugIdScopePtr = nullptr;

namespace UE::Ness
{

void SchemaBindPendingDataDefinedTypes()
{
	if (BindingScopePtr)
	{
		BindingScopePtr->SchemaBindPendingDataDefinedTypes();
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

static void PatchUeLoadSaveSettings()
{
	// Ness currently needs to adjust some operational settings of the
	// engine, which we do here implicitly.

	if (IsHookingEditor())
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
	BindingScopePtr = MakeUnique<FNessBindingScope>(BatchType);

	InitBatchedProperties(BatchType);
	GDontBind = GetPropertiesToSkip(BindMode);

	PatchUeLoadSaveSettings();

#if UE_WITH_NESS
	SetEngineHooks(IsHookingEditor(), IsRunningResaveCommandlet());
#endif
}

void FNessUObjectModule::ShutdownModule()
{
	BindingScopePtr.Reset();
	DebugIdScopePtr.Reset();
}
