// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Cooks assets holding data-defined structs and instances of data-defined classes, changes their layouts and modules in
// memory, and checks that the [CookedPropertyOrder] and [CookedScriptPathAliases] ini lists keep the cooked package, the
// Zen package IoStore stages from it and its package store entry byte for byte the same: the move costs no patch.

#if WITH_LOW_LEVEL_TESTS

#include "CookTestProject.h"
#include "IO/IoBuffer.h"
#include "Misc/ConfigCacheIni.h"
#include "PackageStoreOptimizer.h"
#include "Serialization/ArchiveUObjectFromStructuredArchive.h"
#include "Serialization/CookedPropertyOrder.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/PackageStore.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "TestHarness.h"
#include "UObject/Class.h"
#include "UObject/CookedScriptPathAliases.h"
#include "UObject/CoreRedirects.h"
#include "UObject/GarbageCollectionSchema.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

/** Asset holding one value of a struct the tests define at runtime. */
class UCookLayoutTestAsset : public UObject
{
	DECLARE_CLASS_INTRINSIC(UCookLayoutTestAsset, UObject, CLASS_None, TEXT("/Script/CookerTests"))

public:
	virtual void Serialize(FArchive& Ar) override;
	DECLARE_FSTRUCTUREDARCHIVE_SERIALIZER(UCookLayoutTestAsset, NO_API)

	TObjectPtr<UScriptStruct> Struct;
	TArray<uint8> Value;
};

IMPLEMENT_INTRINSIC_CLASS(UCookLayoutTestAsset, NO_API, UObject, COREUOBJECT_API, CookerTests,
	{
		UE::GC::DeclareIntrinsicMembers(Class, { UE_GC_MEMBER(UCookLayoutTestAsset, Struct) });
	}
);

IMPLEMENT_FSTRUCTUREDARCHIVE_SERIALIZER(UCookLayoutTestAsset)

namespace UE::Cook::Tests
{

static TArray<uint8> NewStructValue(const UScriptStruct* Struct)
{
	TArray<uint8> Value;
	Value.SetNumZeroed(Struct->GetStructureSize());
	Struct->InitializeStruct(Value.GetData());
	return Value;
}

// The way a struct property of a native class saves: against the struct's defaults, so default values are skipped.
static void SerializeStructValue(FArchive& Ar, UScriptStruct* Struct, TArray<uint8>& Value)
{
	if (Ar.IsLoading())
	{
		Value = NewStructValue(Struct);
	}
	TArray<uint8> Defaults = NewStructValue(Struct);
	Struct->SerializeItem(Ar, Value.GetData(), Defaults.GetData());
}

}

void UCookLayoutTestAsset::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);
	Ar << Struct;
	if (Struct)
	{
		UE::Cook::Tests::SerializeStructValue(Ar, Struct, Value);
	}
}

namespace UE::Cook::Tests
{

static const TCHAR* const OldModule = TEXT("/Script/CookerTestsOld");
static const TCHAR* const NewModule = TEXT("/Script/CookerTestsNew");
static const TCHAR* const StructName = TEXT("LayoutStruct");
static const TCHAR* const OldStruct = TEXT("/Script/CookerTestsOld.LayoutStruct");
static const TCHAR* const NewStruct = TEXT("/Script/CookerTestsNew.LayoutStruct");

// A module's script package; it stays loaded, the way the module a type moved out of does.
static UPackage* FindOrCreateModule(const TCHAR* PackageName)
{
	UPackage* Package = CreatePackage(PackageName);
	Package->SetPackageFlags(PKG_CompiledIn);
	Package->AddToRoot();
	return Package;
}

static void RenameToTransient(UObject* Object)
{
	const FName Name = MakeUniqueObjectName(GetTransientPackage(), Object->GetClass(), Object->GetFName());
	Object->Rename(*Name.ToString(), GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
}

// Moves a struct out of its module, so a new definition can take its path.
static void RemoveStruct(const TCHAR* PackageName, const TCHAR* Name)
{
	if (UScriptStruct* Struct = FindObject<UScriptStruct>(FindOrCreateModule(PackageName), Name))
	{
		RenameToTransient(Struct);
		Struct->RemoveFromRoot();
	}
}

// Defines a struct of int32 properties in PackageName, replacing the one of the same path. Its own properties are in
// the order given, followed by those of Super: the order of its unversioned schema.
static UScriptStruct* DefineStruct(const TCHAR* PackageName, const TCHAR* Name, std::initializer_list<const TCHAR*> Properties, UScriptStruct* Super = nullptr)
{
	RemoveStruct(PackageName, Name);
	UScriptStruct* Struct = NewObject<UScriptStruct>(FindOrCreateModule(PackageName), Name, RF_Public);
	Struct->AddToRoot();
	Struct->SetSuperStruct(Super);
	// AddCppProperty puts each property first
	for (int32 Index = int32(Properties.size()) - 1; Index >= 0; --Index)
	{
		Struct->AddCppProperty(new FIntProperty(Struct, Properties.begin()[Index]));
	}
	Struct->Bind();
	Struct->StaticLink(true);
	return Struct;
}

using FValues = std::initializer_list<TPair<const TCHAR*, int32>>;

// Sets the int32 properties named in Values that Struct has.
static void SetValues(const UStruct* Struct, void* Container, FValues Values)
{
	for (const TPair<const TCHAR*, int32>& Pair : Values)
	{
		if (const FIntProperty* Property = CastField<FIntProperty>(Struct->FindPropertyByName(Pair.Key)))
		{
			Property->SetPropertyValue_InContainer(Container, Pair.Value);
		}
	}
}

static int32 GetValue(const UStruct* Struct, const void* Container, const TCHAR* Name)
{
	return CastFieldChecked<FIntProperty>(Struct->FindPropertyByName(Name))->GetPropertyValue_InContainer(Container);
}

static const FValues GValues = { { TEXT("A"), 1 }, { TEXT("B"), 2 }, { TEXT("C"), 3 }, { TEXT("S"), 4 } };

static TArray<uint8> MakeValue(UScriptStruct* Struct)
{
	TArray<uint8> Value = NewStructValue(Struct);
	SetValues(Struct, Value.GetData(), GValues);
	return Value;
}

// The ini lists and redirects of a move, set in memory while it exists.
class FMoveConfig
{
public:
	explicit FMoveConfig(TArray<FString> InMoves = {}, TArray<FString> InAliasedPackages = {}, TArray<FCoreRedirect> InRedirects = {}, TArray<FString> InAliasedTypes = {})
		: Redirects(MoveTemp(InRedirects))
	{
		GConfig->GetArray(TEXT("CookedPropertyOrder"), TEXT("Move"), OriginalMoves, GEngineIni);
		GConfig->GetArray(TEXT("CookedScriptPathAliases"), TEXT("Package"), OriginalAliasedPackages, GEngineIni);
		GConfig->GetArray(TEXT("CookedScriptPathAliases"), TEXT("Type"), OriginalAliasedTypes, GEngineIni);
		Set(InMoves, InAliasedPackages, InAliasedTypes);
		FCoreRedirects::AddRedirectList(Redirects, "CookedLayoutMoveTests");
	}

	~FMoveConfig()
	{
		FCoreRedirects::RemoveRedirectList(Redirects, "CookedLayoutMoveTests");
		Set(OriginalMoves, OriginalAliasedPackages, OriginalAliasedTypes);
	}

private:
	static void Set(const TArray<FString>& Moves, const TArray<FString>& AliasedPackages, const TArray<FString>& AliasedTypes)
	{
		GConfig->SetArray(TEXT("CookedPropertyOrder"), TEXT("Move"), Moves, GEngineIni);
		GConfig->SetArray(TEXT("CookedScriptPathAliases"), TEXT("Package"), AliasedPackages, GEngineIni);
		GConfig->SetArray(TEXT("CookedScriptPathAliases"), TEXT("Type"), AliasedTypes, GEngineIni);
		UE::CookedPropertyOrder::ResetForTest();
		UE::CookedScriptPathAliases::ResetForTest();
	}

	TArray<FCoreRedirect> Redirects;
	TArray<FString> OriginalMoves;
	TArray<FString> OriginalAliasedPackages;
	TArray<FString> OriginalAliasedTypes;
};

// A cooked package in each form a build ships it in, all of which a patch diffs.
struct FCooked
{
	// The cooked package file
	TArray<uint8> Package;
	// The package IoStore stages from it
	TArray<uint8> ZenPackage;
	// Its package store entry: the packages it imports and references
	TArray<uint8> StoreEntry;
};

// Converts a committed package the way IoStore staging does.
static FCooked ToCooked(FName PackageName, const FTestPackageStore::FPackage& Committed)
{
	const uint8* Data = static_cast<const uint8*>(Committed.Data.GetData());
	const uint64 Size = Committed.Data.GetSize();
	REQUIRE(Committed.HeaderSize > 0);
	REQUIRE(Committed.HeaderSize < Size);

	FCooked Cooked;
	Cooked.Package = TArray<uint8>(Data, int32(Size));

	FPackageStoreOptimizer Optimizer;
	Optimizer.Initialize();
	const TUniquePtr<FPackageStorePackage> Package(Optimizer.CreatePackageFromCookedHeader(PackageName, FIoBuffer(FIoBuffer::Wrap, Data, Committed.HeaderSize)));
	REQUIRE(Package);
	const FIoBuffer ZenPackage = Optimizer.CreatePackageBuffer(Package.Get(), FIoBuffer(FIoBuffer::Wrap, Data + Committed.HeaderSize, Size - Committed.HeaderSize));
	Cooked.ZenPackage = TArray<uint8>(ZenPackage.Data(), int32(ZenPackage.DataSize()));

	FPackageStoreEntryResource StoreEntry = Optimizer.CreatePackageStoreEntry(Package.Get(), nullptr);
	FMemoryWriter Writer(Cooked.StoreEntry);
	Writer << StoreEntry;
	return Cooked;
}

// Saves the assets MakeAssets creates, top level objects in /CookerTests/ named after their packages, and cooks the
// first one and what it references, which must include the others. Returns their cooked packages in the same order.
static TArray<FCooked> CookAssets(TFunctionRef<TArray<UObject*>()> MakeAssets)
{
	FCookTestProject Project;
	Project.bUnversioned = true;
	const TArray<UObject*> Assets = MakeAssets();
	REQUIRE(!Assets.IsEmpty());
	for (UObject* Asset : Assets)
	{
		Project.SaveAsset(Asset);
	}

	const FString AssetName = Assets[0]->GetName();
	const TArray<FName> Committed = Project.Cook({ *AssetName });
	TArray<FCooked> Cooked;
	for (UObject* Asset : Assets)
	{
		const FName PackageName = Asset->GetPackage()->GetFName();
		REQUIRE(Committed.Contains(PackageName));
		Cooked.Add(ToCooked(PackageName, Project.Store.Packages.FindChecked(PackageName)));
	}
	return Cooked;
}

// Saves and cooks the asset MakeAsset creates, a top level object in /CookerTests/ named after its package.
static FCooked CookAsset(TFunctionRef<UObject*()> MakeAsset)
{
	return CookAssets([&MakeAsset]() { return TArray<UObject*>{ MakeAsset() }; })[0];
}

// Moves the asset Name out of Package, so a new one can take its path.
static void RemoveAsset(UPackage* Package, const TCHAR* Name)
{
	if (UObject* Previous = FindObject<UObject>(Package, Name))
	{
		Previous->ClearFlags(RF_Public | RF_Standalone);
		RenameToTransient(Previous);
		Previous->MarkAsGarbage();
	}
}

// The cooked package of an asset holding Value of Struct.
static FCooked Cook(UScriptStruct* Struct, TArray<uint8> Value)
{
	return CookAsset([Struct, &Value]() -> UObject*
	{
		UPackage* Package = CreatePackage(TEXT("/CookerTests/Layout"));
		UCookLayoutTestAsset* Asset = FindObject<UCookLayoutTestAsset>(Package, TEXT("Layout"));
		if (!Asset)
		{
			Asset = NewObject<UCookLayoutTestAsset>(Package, TEXT("Layout"), RF_Public | RF_Standalone);
		}
		Asset->Struct = Struct;
		Asset->Value = MoveTemp(Value);
		return Asset;
	});
}

// The cooked package of an asset holding a value of Struct with GValues.
static FCooked Cook(UScriptStruct* Struct)
{
	return Cook(Struct, MakeValue(Struct));
}

// Whether two buffers are the same, saying where they first differ when not.
static bool IsSame(const TCHAR* What, const TArray<uint8>& Cooked, const TArray<uint8>& Baseline)
{
	int32 Offset = 0;
	while (Offset < Cooked.Num() && Offset < Baseline.Num() && Cooked[Offset] == Baseline[Offset])
	{
		++Offset;
	}
	const bool bSame = Offset == Cooked.Num() && Offset == Baseline.Num();
	if (!bSame)
	{
		UE_LOGF(LogTemp, Display, "%ls of %d bytes differs from the baseline of %d bytes at %d", What, Cooked.Num(), Baseline.Num(), Offset);
	}
	return bSame;
}

// Whether a cook is the same as the baseline in each form a build ships it in.
static bool IsSame(const FCooked& Cooked, const FCooked& Baseline)
{
	const bool bPackage = IsSame(TEXT("Cooked package"), Cooked.Package, Baseline.Package);
	const bool bZenPackage = IsSame(TEXT("Zen package"), Cooked.ZenPackage, Baseline.ZenPackage);
	const bool bStoreEntry = IsSame(TEXT("Package store entry"), Cooked.StoreEntry, Baseline.StoreEntry);
	return bPackage && bZenPackage && bStoreEntry;
}

static bool IsSame(const TArray<FCooked>& Cooked, const TArray<FCooked>& Baseline)
{
	bool bSame = Cooked.Num() == Baseline.Num();
	for (int32 Index = 0; bSame && Index < Cooked.Num(); ++Index)
	{
		UE_LOGF(LogTemp, Display, "Comparing cooked package %d", Index);
		bSame = IsSame(Cooked[Index], Baseline[Index]) && bSame;
	}
	return bSame;
}

// The cooked package of the layout before the move: LayoutStruct { A, B, C } in CookerTestsOld.
static FCooked CookBaseline()
{
	RemoveStruct(NewModule, StructName);
	return Cook(DefineStruct(OldModule, StructName, { TEXT("A"), TEXT("B"), TEXT("C") }));
}

TEST_CASE("Cooker::CookedLayout::CooksTheSameBytesTwice", "[Cooker]")
{
	FMoveConfig Config;
	const FCooked Baseline = CookBaseline();
	CHECK(Baseline.ZenPackage.Num() > 0);
	CHECK(Baseline.StoreEntry.Num() > 0);
	CHECK(IsSame(CookBaseline(), Baseline));
}

TEST_CASE("Cooker::CookedLayout::PropertyMovedLater", "[Cooker]")
{
	// B moved to a partial, which goes after the struct's own properties
	const FCooked Baseline = CookBaseline();
	{
		FMoveConfig Config;
		CHECK_FALSE(IsSame(Cook(DefineStruct(OldModule, StructName, { TEXT("A"), TEXT("C"), TEXT("B") })), Baseline));
	}
	FMoveConfig Config({ "(Struct=/Script/CookerTestsOld.LayoutStruct,Property=B,Before=C)" });
	CHECK(IsSame(Cook(DefineStruct(OldModule, StructName, { TEXT("A"), TEXT("C"), TEXT("B") })), Baseline));
}

TEST_CASE("Cooker::CookedLayout::LastPropertyMovedEarlier", "[Cooker]")
{
	const FCooked Baseline = CookBaseline();
	{
		FMoveConfig Config;
		CHECK_FALSE(IsSame(Cook(DefineStruct(OldModule, StructName, { TEXT("C"), TEXT("A"), TEXT("B") })), Baseline));
	}
	FMoveConfig Config({ "(Struct=/Script/CookerTestsOld.LayoutStruct,Property=C,Before=None)" });
	CHECK(IsSame(Cook(DefineStruct(OldModule, StructName, { TEXT("C"), TEXT("A"), TEXT("B") })), Baseline));
}

TEST_CASE("Cooker::CookedLayout::PropertyMovedToBaseInAnotherModule", "[Cooker]")
{
	// LayoutStruct { A, C } : LayoutBase { B }, the base in another module; its schema is A, C, B
	const FCooked Baseline = CookBaseline();
	{
		FMoveConfig Config;
		UScriptStruct* Base = DefineStruct(NewModule, TEXT("LayoutBase"), { TEXT("B") });
		CHECK_FALSE(IsSame(Cook(DefineStruct(OldModule, StructName, { TEXT("A"), TEXT("C") }, Base)), Baseline));
	}
	FMoveConfig Config({ "(Struct=/Script/CookerTestsOld.LayoutStruct,Property=B,Before=C)" });
	UScriptStruct* Base = DefineStruct(NewModule, TEXT("LayoutBase"), { TEXT("B") });
	CHECK(IsSame(Cook(DefineStruct(OldModule, StructName, { TEXT("A"), TEXT("C") }, Base)), Baseline));
}

TEST_CASE("Cooker::CookedLayout::PropertyAddedAtEndIsFree", "[Cooker]")
{
	const FCooked Baseline = CookBaseline();
	FMoveConfig Config;
	CHECK(IsSame(Cook(DefineStruct(OldModule, StructName, { TEXT("A"), TEXT("B"), TEXT("C"), TEXT("D") })), Baseline));
}

TEST_CASE("Cooker::CookedLayout::PropertyAddedInMiddle", "[Cooker]")
{
	const FCooked Baseline = CookBaseline();
	{
		FMoveConfig Config;
		CHECK_FALSE(IsSame(Cook(DefineStruct(OldModule, StructName, { TEXT("A"), TEXT("D"), TEXT("B"), TEXT("C") })), Baseline));
	}
	FMoveConfig Config({ "(Struct=/Script/CookerTestsOld.LayoutStruct,Property=D,Before=None)" });
	CHECK(IsSame(Cook(DefineStruct(OldModule, StructName, { TEXT("A"), TEXT("D"), TEXT("B"), TEXT("C") })), Baseline));
}

static TArray<FCoreRedirect> MoveRedirect(ECoreRedirectFlags Type, const TCHAR* Name)
{
	return { FCoreRedirect(Type, FString(OldModule) + TEXT(".") + Name, FString(NewModule) + TEXT(".") + Name) };
}

static TArray<FCoreRedirect> StructMoveRedirect()
{
	return { FCoreRedirect(ECoreRedirectFlags::Type_Struct, OldStruct, NewStruct) };
}

TEST_CASE("Cooker::CookedLayout::TypeMovedToAnotherModule", "[Cooker]")
{
	const FCooked Baseline = CookBaseline();
	{
		FMoveConfig Config({}, {}, StructMoveRedirect());
		RemoveStruct(OldModule, StructName);
		CHECK_FALSE(IsSame(Cook(DefineStruct(NewModule, StructName, { TEXT("A"), TEXT("B"), TEXT("C") })), Baseline));
	}
	FMoveConfig Config({}, { NewModule }, StructMoveRedirect());
	RemoveStruct(OldModule, StructName);
	UScriptStruct* Moved = DefineStruct(NewModule, StructName, { TEXT("A"), TEXT("B"), TEXT("C") });

	FName CookedPackage;
	FName CookedName;
	REQUIRE(UE::CookedScriptPathAliases::FindCookedPath(FName(NewModule), FName(StructName), CookedPackage, CookedName));
	CHECK(CookedPackage == FName(OldModule));
	CHECK(CookedName == FName(StructName));
	CHECK(IsSame(Cook(Moved), Baseline));
}

TEST_CASE("Cooker::CookedLayout::MovesStringForCookSettings", "[Cooker]")
{
	{
		FMoveConfig Config;
		CHECK(UE::CookedPropertyOrder::GetMovesString().IsEmpty());
	}
	FMoveConfig Config({ "(Struct=/Script/CookerTestsOld.LayoutStruct,Property=B,Before=C)", "(Struct=/Script/CookerTestsOld.LayoutStruct,Property=D,Before=None)" });
	CHECK(UE::CookedPropertyOrder::GetMovesString() == TEXT("/Script/CookerTestsOld.LayoutStruct:B:C;/Script/CookerTestsOld.LayoutStruct:D:None;"));
}

TEST_CASE("Cooker::CookedLayout::PackageRedirectIsNotAnAlias", "[Cooker]")
{
	const FCoreRedirect PackageRedirect(ECoreRedirectFlags::Type_Package, OldModule, NewModule);
	FName CookedPackage;
	FName CookedName;
	{
		// A package redirect maps every type of the new package, also the ones never in the old one
		FMoveConfig Config({}, { NewModule }, { PackageRedirect });
		DefineStruct(NewModule, StructName, { TEXT("A") });
		CHECK_FALSE(UE::CookedScriptPathAliases::FindCookedPath(FName(NewModule), FName(StructName), CookedPackage, CookedName));
	}
	// A type redirect next to it still gives the old path
	TArray<FCoreRedirect> Redirects = StructMoveRedirect();
	Redirects.Add(PackageRedirect);
	FMoveConfig Config({}, { NewModule }, Redirects);
	DefineStruct(NewModule, StructName, { TEXT("A") });
	REQUIRE(UE::CookedScriptPathAliases::FindCookedPath(FName(NewModule), FName(StructName), CookedPackage, CookedName));
	CHECK(CookedPackage == FName(OldModule));
	CHECK(CookedName == FName(StructName));
}

TEST_CASE("Cooker::CookedLayout::TypeListedAlone", "[Cooker]")
{
	// Another type moved into the same package keeps its new path
	const TCHAR* OtherName = TEXT("OtherStruct");
	TArray<FCoreRedirect> Redirects = StructMoveRedirect();
	Redirects.Append(MoveRedirect(ECoreRedirectFlags::Type_Struct, OtherName));
	FMoveConfig Config({}, {}, Redirects, { NewStruct });
	CHECK(UE::CookedScriptPathAliases::GetAliasedPackages().Contains(FName(NewModule)));

	FName CookedPackage;
	FName CookedName;
	REQUIRE(UE::CookedScriptPathAliases::FindCookedPath(FName(NewModule), FName(StructName), CookedPackage, CookedName));
	CHECK(CookedPackage == FName(OldModule));
	CHECK(CookedName == FName(StructName));
	// The CDO of a listed type follows it
	REQUIRE(UE::CookedScriptPathAliases::FindCookedPath(FName(NewModule), FName(FString(TEXT("Default__")) + StructName), CookedPackage, CookedName));
	CHECK(CookedPackage == FName(OldModule));
	CHECK(CookedName == FName(FString(TEXT("Default__")) + StructName));
	CHECK_FALSE(UE::CookedScriptPathAliases::FindCookedPath(FName(NewModule), FName(OtherName), CookedPackage, CookedName));
}

TEST_CASE("Cooker::CookedLayout::AliasesStringForCookSettings", "[Cooker]")
{
	{
		FMoveConfig Config;
		CHECK(UE::CookedScriptPathAliases::GetAliasesString().IsEmpty());
	}
	DefineStruct(NewModule, StructName, { TEXT("A") });
	{
		FMoveConfig Config({}, { NewModule });
		CHECK(UE::CookedScriptPathAliases::GetAliasesString() == NewModule);
	}
	// The redirect is part of it, so that changing it invalidates the cook
	FMoveConfig Config({}, { NewModule }, StructMoveRedirect());
	CHECK(UE::CookedScriptPathAliases::GetAliasesString() == FString::Printf(TEXT("%s;%s.%s=%s.%s"), NewModule, NewModule, StructName, OldModule, StructName));
}

TEST_CASE("Cooker::CookedLayout::TypeMovedAndChanged", "[Cooker]")
{
	// LayoutStruct moves to CookerTestsNew, and B to its new base there
	const FCooked Baseline = CookBaseline();
	FMoveConfig Config({ "(Struct=/Script/CookerTestsNew.LayoutStruct,Property=B,Before=C)" }, { NewModule }, StructMoveRedirect());
	RemoveStruct(OldModule, StructName);
	UScriptStruct* Base = DefineStruct(NewModule, TEXT("LayoutBase"), { TEXT("B") });
	CHECK(IsSame(Cook(DefineStruct(NewModule, StructName, { TEXT("A"), TEXT("C") }, Base)), Baseline));
}

static const TCHAR* const InnerName = TEXT("LayoutInner");

// LayoutStruct { A, Inner, Items } in CookerTestsOld, holding an Inner by value and an array of them.
static UScriptStruct* DefineOuterStruct(UScriptStruct* Inner)
{
	RemoveStruct(OldModule, StructName);
	UScriptStruct* Struct = NewObject<UScriptStruct>(FindOrCreateModule(OldModule), StructName, RF_Public);
	Struct->AddToRoot();
	FArrayProperty* Items = new FArrayProperty(Struct, "Items");
	FStructProperty* Item = new FStructProperty(Items, "Items");
	Item->Struct = Inner;
	Items->AddCppProperty(Item);
	FStructProperty* Value = new FStructProperty(Struct, "Inner");
	Value->Struct = Inner;
	// AddCppProperty puts each property first
	Struct->AddCppProperty(Items);
	Struct->AddCppProperty(Value);
	Struct->AddCppProperty(new FIntProperty(Struct, "A"));
	Struct->Bind();
	Struct->StaticLink(true);
	return Struct;
}

static void SetInnerValue(const UScriptStruct* Inner, void* Value, int32 X, int32 Y)
{
	CastFieldChecked<FIntProperty>(Inner->FindPropertyByName("X"))->SetPropertyValue_InContainer(Value, X);
	CastFieldChecked<FIntProperty>(Inner->FindPropertyByName("Y"))->SetPropertyValue_InContainer(Value, Y);
}

// A = 1, Inner = { 4, 5 } and Items = { { 6, 7 }, { 8, 9 } }.
static TArray<uint8> MakeOuterValue(UScriptStruct* Outer)
{
	TArray<uint8> Value = NewStructValue(Outer);
	SetValues(Outer, Value.GetData(), GValues);
	const FStructProperty* Inner = CastFieldChecked<FStructProperty>(Outer->FindPropertyByName("Inner"));
	SetInnerValue(Inner->Struct, Inner->ContainerPtrToValuePtr<void>(Value.GetData()), 4, 5);
	FScriptArrayHelper_InContainer Items(CastFieldChecked<FArrayProperty>(Outer->FindPropertyByName("Items")), Value.GetData());
	Items.AddValues(2);
	SetInnerValue(Inner->Struct, Items.GetRawPtr(0), 6, 7);
	SetInnerValue(Inner->Struct, Items.GetRawPtr(1), 8, 9);
	return Value;
}

static FCooked CookOuter(const TCHAR* InnerModule, std::initializer_list<const TCHAR*> InnerProperties)
{
	UScriptStruct* Outer = DefineOuterStruct(DefineStruct(InnerModule, InnerName, InnerProperties));
	return Cook(Outer, MakeOuterValue(Outer));
}

TEST_CASE("Cooker::CookedLayout::PropertyMovedInNestedStruct", "[Cooker]")
{
	// LayoutInner { X, Y } becomes { Y, X }, which changes the value and each array element holding it
	FCooked Baseline;
	{
		FMoveConfig Config;
		RemoveStruct(NewModule, InnerName);
		Baseline = CookOuter(OldModule, { TEXT("X"), TEXT("Y") });
		CHECK(IsSame(CookOuter(OldModule, { TEXT("X"), TEXT("Y") }), Baseline));
		CHECK_FALSE(IsSame(CookOuter(OldModule, { TEXT("Y"), TEXT("X") }), Baseline));
	}
	{
		FMoveConfig Config({ "(Struct=/Script/CookerTestsOld.LayoutInner,Property=X,Before=Y)" });
		CHECK(IsSame(CookOuter(OldModule, { TEXT("Y"), TEXT("X") }), Baseline));
	}
	// LayoutInner also moves to CookerTestsNew
	FMoveConfig Config({ "(Struct=/Script/CookerTestsNew.LayoutInner,Property=X,Before=Y)" }, { NewModule },
		MoveRedirect(ECoreRedirectFlags::Type_Struct, InnerName));
	RemoveStruct(OldModule, InnerName);
	CHECK(IsSame(CookOuter(NewModule, { TEXT("Y"), TEXT("X") }), Baseline));
}

static const TCHAR* const SubName = TEXT("LayoutSub");
static const TCHAR* const BaseName = TEXT("LayoutBaseClass");
static const TCHAR* const RootName = TEXT("LayoutRootClass");

// Moves a class and its default object out of their module, so a new definition can take its path. Both stay rooted:
// native classes are not destroyed.
static void RemoveClass(const TCHAR* PackageName, const TCHAR* Name)
{
	if (UClass* Class = FindObject<UClass>(FindOrCreateModule(PackageName), Name))
	{
		if (UObject* Default = Class->GetDefaultObject(false))
		{
			RenameToTransient(Default);
		}
		RenameToTransient(Class);
	}
}

// Defines a native class in PackageName, replacing the one of the same path, with the properties AddProperties adds.
static UClass* DefineClassOf(const TCHAR* PackageName, const TCHAR* Name, UClass* Super, TFunctionRef<void(UClass*)> AddProperties)
{
	RemoveClass(PackageName, Name);
	UClass* Class = NewObject<UClass>(FindOrCreateModule(PackageName), Name, RF_Public | RF_Standalone);
	Class->AddToRoot();
	Class->ClassFlags |= CLASS_Native | (Super->ClassFlags & CLASS_ScriptInherit);
	Class->ClassCastFlags |= Super->ClassCastFlags;
	Class->SetSuperStruct(Super);
	AddProperties(Class);
	Class->Bind();
	Class->StaticLink(true);
	Class->AssembleReferenceTokenStream();
	Class->GetDefaultObject();
	return Class;
}

// Defines a native class of int32 properties in PackageName, replacing the one of the same path. Its own properties
// are in the order given, followed by those of Super: the order of its unversioned schema.
static UClass* DefineClass(const TCHAR* PackageName, const TCHAR* Name, std::initializer_list<const TCHAR*> Properties, UClass* Super = UObject::StaticClass())
{
	return DefineClassOf(PackageName, Name, Super, [&Properties](UClass* Class)
	{
		// AddCppProperty puts each property first
		for (int32 Index = int32(Properties.size()) - 1; Index >= 0; --Index)
		{
			Class->AddCppProperty(new FIntProperty(Class, Properties.begin()[Index]));
		}
	});
}


// An instance of Class with GValues; its default object has zeros.
static UObject* NewClassValue(UObject* Outer, UClass* Class, FName Name)
{
	UObject* Object = NewObject<UObject>(Outer, Class, Name, RF_Public | RF_Standalone);
	SetValues(Class, Object, GValues);
	return Object;
}

// The cooked package of an asset that is an instance of Class.
static FCooked Cook(UClass* Class)
{
	return CookAsset([Class]()
	{
		UPackage* Package = CreatePackage(TEXT("/CookerTests/ClassLayout"));
		RemoveAsset(Package, TEXT("ClassLayout"));
		return NewClassValue(Package, Class, "ClassLayout");
	});
}

// The cooked package of the class layout before the move: LayoutSub { S } : LayoutBaseClass { A, B, C }, both in
// CookerTestsOld. The subclass's schema is S, A, B, C.
static FCooked CookClassBaseline()
{
	RemoveClass(NewModule, SubName);
	RemoveClass(NewModule, BaseName);
	UClass* Base = DefineClass(OldModule, BaseName, { TEXT("A"), TEXT("B"), TEXT("C") });
	return Cook(DefineClass(OldModule, SubName, { TEXT("S") }, Base));
}

TEST_CASE("Cooker::CookedLayout::ClassCooksTheSameBytesTwice", "[Cooker]")
{
	FMoveConfig Config;
	const FCooked Baseline = CookClassBaseline();
	CHECK(IsSame(CookClassBaseline(), Baseline));
}

TEST_CASE("Cooker::CookedLayout::BaseClassPropertyMovedLater", "[Cooker]")
{
	// B moved to a partial of the base class; the subclass does not change, and the base's move applies to it
	const FCooked Baseline = CookClassBaseline();
	{
		FMoveConfig Config;
		UClass* Base = DefineClass(OldModule, BaseName, { TEXT("A"), TEXT("C"), TEXT("B") });
		CHECK_FALSE(IsSame(Cook(DefineClass(OldModule, SubName, { TEXT("S") }, Base)), Baseline));
	}
	FMoveConfig Config({ "(Struct=/Script/CookerTestsOld.LayoutBaseClass,Property=B,Before=C)" });
	UClass* Base = DefineClass(OldModule, BaseName, { TEXT("A"), TEXT("C"), TEXT("B") });
	CHECK(IsSame(Cook(DefineClass(OldModule, SubName, { TEXT("S") }, Base)), Baseline));
}

TEST_CASE("Cooker::CookedLayout::BaseClassPropertyMovedToNewBaseInAnotherModule", "[Cooker]")
{
	// LayoutSub { S } : LayoutBaseClass { A, C } : LayoutRootClass { B }, the new root in another module; the
	// subclass's schema is S, A, C, B
	const FCooked Baseline = CookClassBaseline();
	{
		FMoveConfig Config;
		UClass* Root = DefineClass(NewModule, RootName, { TEXT("B") });
		UClass* Base = DefineClass(OldModule, BaseName, { TEXT("A"), TEXT("C") }, Root);
		CHECK_FALSE(IsSame(Cook(DefineClass(OldModule, SubName, { TEXT("S") }, Base)), Baseline));
	}
	FMoveConfig Config({ "(Struct=/Script/CookerTestsOld.LayoutBaseClass,Property=B,Before=C)" });
	UClass* Root = DefineClass(NewModule, RootName, { TEXT("B") });
	UClass* Base = DefineClass(OldModule, BaseName, { TEXT("A"), TEXT("C") }, Root);
	CHECK(IsSame(Cook(DefineClass(OldModule, SubName, { TEXT("S") }, Base)), Baseline));
}

TEST_CASE("Cooker::CookedLayout::PropertyMovedFromBaseClassToSubclass", "[Cooker]")
{
	// LayoutSub { S, B } : LayoutBaseClass { A, C }; the subclass's schema is S, B, A, C
	const FCooked Baseline = CookClassBaseline();
	{
		FMoveConfig Config;
		UClass* Base = DefineClass(OldModule, BaseName, { TEXT("A"), TEXT("C") });
		CHECK_FALSE(IsSame(Cook(DefineClass(OldModule, SubName, { TEXT("S"), TEXT("B") }, Base)), Baseline));
	}
	FMoveConfig Config({ "(Struct=/Script/CookerTestsOld.LayoutSub,Property=B,Before=C)" });
	UClass* Base = DefineClass(OldModule, BaseName, { TEXT("A"), TEXT("C") });
	CHECK(IsSame(Cook(DefineClass(OldModule, SubName, { TEXT("S"), TEXT("B") }, Base)), Baseline));
}

TEST_CASE("Cooker::CookedLayout::SubclassMovedToAnotherModule", "[Cooker]")
{
	// The asset's class and its default object are imports of the cooked package
	const FCooked Baseline = CookClassBaseline();
	{
		FMoveConfig Config({}, {}, MoveRedirect(ECoreRedirectFlags::Type_Class, SubName));
		RemoveClass(OldModule, SubName);
		UClass* Base = FindObjectChecked<UClass>(FindOrCreateModule(OldModule), BaseName);
		CHECK_FALSE(IsSame(Cook(DefineClass(NewModule, SubName, { TEXT("S") }, Base)), Baseline));
	}
	FMoveConfig Config({}, { NewModule }, MoveRedirect(ECoreRedirectFlags::Type_Class, SubName));
	RemoveClass(OldModule, SubName);
	UClass* Base = FindObjectChecked<UClass>(FindOrCreateModule(OldModule), BaseName);
	CHECK(IsSame(Cook(DefineClass(NewModule, SubName, { TEXT("S") }, Base)), Baseline));
}

TEST_CASE("Cooker::CookedLayout::BaseClassMovedToAnotherModule", "[Cooker]")
{
	const FCooked Baseline = CookClassBaseline();
	FMoveConfig Config({}, { NewModule }, MoveRedirect(ECoreRedirectFlags::Type_Class, BaseName));
	RemoveClass(OldModule, BaseName);
	UClass* Base = DefineClass(NewModule, BaseName, { TEXT("A"), TEXT("B"), TEXT("C") });
	CHECK(IsSame(Cook(DefineClass(OldModule, SubName, { TEXT("S") }, Base)), Baseline));
}

TEST_CASE("Cooker::CookedLayout::SubclassMovedAndChanged", "[Cooker]")
{
	// LayoutSub moves to CookerTestsNew, and B from its base down to it
	const FCooked Baseline = CookClassBaseline();
	FMoveConfig Config({ "(Struct=/Script/CookerTestsNew.LayoutSub,Property=B,Before=C)" }, { NewModule },
		MoveRedirect(ECoreRedirectFlags::Type_Class, SubName));
	RemoveClass(OldModule, SubName);
	UClass* Base = DefineClass(OldModule, BaseName, { TEXT("A"), TEXT("C") });
	CHECK(IsSame(Cook(DefineClass(NewModule, SubName, { TEXT("S"), TEXT("B") }, Base)), Baseline));
}

static const TCHAR* const GameModule = TEXT("/Script/CookerTestsGame");
static const TCHAR* const HolderName = TEXT("LayoutHolder");

// LayoutHolder { Ref, ClassRef, Value } in CookerTestsGame, a module that does not move: an object reference and a
// class reference typed by RefClass and a value of Struct, the fields a game class has of the types that move.
static UClass* DefineHolderClass(UClass* RefClass, UScriptStruct* Struct)
{
	return DefineClassOf(GameModule, HolderName, UObject::StaticClass(), [RefClass, Struct](UClass* Class)
	{
		FStructProperty* Value = new FStructProperty(Class, "Value");
		Value->Struct = Struct;
		FClassProperty* ClassRef = new FClassProperty(Class, "ClassRef");
		ClassRef->SetPropertyClass(UClass::StaticClass());
		ClassRef->SetMetaClass(RefClass);
		FObjectProperty* Ref = new FObjectProperty(Class, "Ref");
		Ref->SetPropertyClass(RefClass);
		// AddCppProperty puts each property first
		Class->AddCppProperty(Value);
		Class->AddCppProperty(ClassRef);
		Class->AddCppProperty(Ref);
	});
}

// The cooked packages of /CookerTests/Holder, an instance of Holder, and of /CookerTests/ClassLayout it references,
// an instance of Referenced. The holder references the instance, its class Referenced and holds a value of its
// struct with GValues.
static TArray<FCooked> CookHolder(UClass* Holder, UClass* Referenced)
{
	return CookAssets([Holder, Referenced]()
	{
		UPackage* LayoutPackage = CreatePackage(TEXT("/CookerTests/ClassLayout"));
		RemoveAsset(LayoutPackage, TEXT("ClassLayout"));
		UObject* Layout = NewClassValue(LayoutPackage, Referenced, "ClassLayout");

		UPackage* HolderPackage = CreatePackage(TEXT("/CookerTests/Holder"));
		RemoveAsset(HolderPackage, TEXT("Holder"));
		UObject* Object = NewObject<UObject>(HolderPackage, Holder, "Holder", RF_Public | RF_Standalone);
		CastFieldChecked<FObjectProperty>(Holder->FindPropertyByName("Ref"))->SetObjectPropertyValue_InContainer(Object, Layout);
		CastFieldChecked<FClassProperty>(Holder->FindPropertyByName("ClassRef"))->SetObjectPropertyValue_InContainer(Object, Referenced);
		const FStructProperty* Value = CastFieldChecked<FStructProperty>(Holder->FindPropertyByName("Value"));
		SetValues(Value->Struct, Value->ContainerPtrToValuePtr<void>(Object), GValues);
		return TArray<UObject*>{ Object, Layout };
	});
}

// The holder layout before the move: LayoutSub { S } : LayoutBaseClass { A, B, C } and LayoutStruct { A, B, C }, all
// in CookerTestsOld, referenced by LayoutHolder in CookerTestsGame.
static TArray<FCooked> CookHolderBaseline()
{
	RemoveClass(NewModule, SubName);
	RemoveClass(NewModule, BaseName);
	RemoveStruct(NewModule, StructName);
	UScriptStruct* Struct = DefineStruct(OldModule, StructName, { TEXT("A"), TEXT("B"), TEXT("C") });
	UClass* Base = DefineClass(OldModule, BaseName, { TEXT("A"), TEXT("B"), TEXT("C") });
	UClass* Sub = DefineClass(OldModule, SubName, { TEXT("S") }, Base);
	return CookHolder(DefineHolderClass(Base, Struct), Sub);
}

static TArray<FCoreRedirect> MoveAllRedirects()
{
	TArray<FCoreRedirect> Redirects = MoveRedirect(ECoreRedirectFlags::Type_Class, SubName);
	Redirects.Append(MoveRedirect(ECoreRedirectFlags::Type_Class, BaseName));
	Redirects.Append(MoveRedirect(ECoreRedirectFlags::Type_Struct, StructName));
	return Redirects;
}

TEST_CASE("Cooker::CookedLayout::HolderCooksTheSameBytesTwice", "[Cooker]")
{
	FMoveConfig Config;
	const TArray<FCooked> Baseline = CookHolderBaseline();
	REQUIRE(Baseline.Num() == 2);
	CHECK(IsSame(CookHolderBaseline(), Baseline));
}

TEST_CASE("Cooker::CookedLayout::ReferencedTypesMovedToAnotherModule", "[Cooker]")
{
	// The base class, the subclass and the struct all move; the holder's package imports the instance (whose class
	// is in its import entry), the subclass and the subclass's default object, and the referenced package imports
	// its class and default object
	const TArray<FCooked> Baseline = CookHolderBaseline();
	{
		FMoveConfig Config({}, {}, MoveAllRedirects());
		RemoveClass(OldModule, SubName);
		RemoveClass(OldModule, BaseName);
		RemoveStruct(OldModule, StructName);
		UScriptStruct* Struct = DefineStruct(NewModule, StructName, { TEXT("A"), TEXT("B"), TEXT("C") });
		UClass* Base = DefineClass(NewModule, BaseName, { TEXT("A"), TEXT("B"), TEXT("C") });
		UClass* Sub = DefineClass(NewModule, SubName, { TEXT("S") }, Base);
		CHECK_FALSE(IsSame(CookHolder(DefineHolderClass(Base, Struct), Sub), Baseline));
	}
	FMoveConfig Config({}, { NewModule }, MoveAllRedirects());
	RemoveClass(OldModule, SubName);
	RemoveClass(OldModule, BaseName);
	RemoveStruct(OldModule, StructName);
	UScriptStruct* Struct = DefineStruct(NewModule, StructName, { TEXT("A"), TEXT("B"), TEXT("C") });
	UClass* Base = DefineClass(NewModule, BaseName, { TEXT("A"), TEXT("B"), TEXT("C") });
	UClass* Sub = DefineClass(NewModule, SubName, { TEXT("S") }, Base);
	CHECK(IsSame(CookHolder(DefineHolderClass(Base, Struct), Sub), Baseline));
}

TEST_CASE("Cooker::CookedLayout::ReferencedBaseClassSplitAcrossModules", "[Cooker]")
{
	// The subclass does not change. The base class moves to CookerTestsNew and B to a new root class in
	// CookerTestsRoot; the struct moves to CookerTestsNew and B to a new base struct in CookerTestsRoot.
	static const TCHAR* const RootModule = TEXT("/Script/CookerTestsRoot");
	const TArray<FCooked> Baseline = CookHolderBaseline();
	TArray<FCoreRedirect> Redirects = MoveRedirect(ECoreRedirectFlags::Type_Class, BaseName);
	Redirects.Append(MoveRedirect(ECoreRedirectFlags::Type_Struct, StructName));
	FMoveConfig Config({
			"(Struct=/Script/CookerTestsNew.LayoutBaseClass,Property=B,Before=C)",
			"(Struct=/Script/CookerTestsNew.LayoutStruct,Property=B,Before=C)" },
		{ NewModule }, Redirects);
	RemoveClass(OldModule, BaseName);
	RemoveStruct(OldModule, StructName);
	UScriptStruct* StructBase = DefineStruct(RootModule, TEXT("LayoutBase"), { TEXT("B") });
	UScriptStruct* Struct = DefineStruct(NewModule, StructName, { TEXT("A"), TEXT("C") }, StructBase);
	UClass* Root = DefineClass(RootModule, RootName, { TEXT("B") });
	UClass* Base = DefineClass(NewModule, BaseName, { TEXT("A"), TEXT("C") }, Root);
	UClass* Sub = DefineClass(OldModule, SubName, { TEXT("S") }, Base);
	CHECK(IsSame(CookHolder(DefineHolderClass(Base, Struct), Sub), Baseline));
}

// Unversioned data the way a cooked game saves and loads it.
static void SetCooked(FArchive& Ar)
{
	Ar.SetUseUnversionedPropertySerialization(true);
	Ar.SetFilterEditorOnly(true);
}

static TArray<uint8> SaveCooked(UScriptStruct* Struct)
{
	TArray<uint8> Value = MakeValue(Struct);
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	SetCooked(Writer);
	SerializeStructValue(Writer, Struct, Value);
	return Bytes;
}

static TArray<uint8> LoadCooked(UScriptStruct* Struct, TArray<uint8>& Bytes)
{
	TArray<uint8> Value;
	FMemoryReader Reader(Bytes);
	SetCooked(Reader);
	SerializeStructValue(Reader, Struct, Value);
	CHECK(Reader.Tell() == Bytes.Num());
	return Value;
}

TEST_CASE("Cooker::CookedLayout::OldCookedDataLoadsIntoMovedLayout", "[Cooker]")
{
	TArray<uint8> Bytes;
	{
		FMoveConfig Config;
		Bytes = SaveCooked(DefineStruct(OldModule, StructName, { TEXT("A"), TEXT("B"), TEXT("C") }));
	}
	{
		// Without the move, B and C read each other's value
		FMoveConfig Config;
		UScriptStruct* Base = DefineStruct(NewModule, TEXT("LayoutBase"), { TEXT("B") });
		UScriptStruct* Moved = DefineStruct(OldModule, StructName, { TEXT("A"), TEXT("C") }, Base);
		const TArray<uint8> Value = LoadCooked(Moved, Bytes);
		CHECK(GetValue(Moved, Value.GetData(), TEXT("B")) == 3);
		CHECK(GetValue(Moved, Value.GetData(), TEXT("C")) == 2);
	}
	FMoveConfig Config({ "(Struct=/Script/CookerTestsOld.LayoutStruct,Property=B,Before=C)" });
	UScriptStruct* Base = DefineStruct(NewModule, TEXT("LayoutBase"), { TEXT("B") });
	UScriptStruct* Moved = DefineStruct(OldModule, StructName, { TEXT("A"), TEXT("C") }, Base);
	const TArray<uint8> Value = LoadCooked(Moved, Bytes);
	CHECK(GetValue(Moved, Value.GetData(), TEXT("A")) == 1);
	CHECK(GetValue(Moved, Value.GetData(), TEXT("B")) == 2);
	CHECK(GetValue(Moved, Value.GetData(), TEXT("C")) == 3);
	CHECK(SaveCooked(Moved) == Bytes);
}

// The unversioned properties of Object, saved against its class default object the way a cooked export is.
static TArray<uint8> SaveCookedObject(UObject* Object)
{
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	SetCooked(Writer);
	UClass* Class = Object->GetClass();
	Class->SerializeTaggedProperties(Writer, reinterpret_cast<uint8*>(Object), Class, reinterpret_cast<const uint8*>(Class->GetDefaultObject()));
	return Bytes;
}

static UObject* LoadCookedObject(UClass* Class, TArray<uint8>& Bytes)
{
	UObject* Object = NewObject<UObject>(GetTransientPackage(), Class);
	FMemoryReader Reader(Bytes);
	SetCooked(Reader);
	Class->SerializeTaggedProperties(Reader, reinterpret_cast<uint8*>(Object), Class, reinterpret_cast<const uint8*>(Class->GetDefaultObject()));
	CHECK(Reader.Tell() == Bytes.Num());
	return Object;
}

TEST_CASE("Cooker::CookedLayout::OldCookedObjectLoadsIntoMovedBaseClassLayout", "[Cooker]")
{
	// B moves from the base class to a new root class in another module; the subclass does not change
	TArray<uint8> Bytes;
	{
		FMoveConfig Config;
		UClass* Base = DefineClass(OldModule, BaseName, { TEXT("A"), TEXT("B"), TEXT("C") });
		UClass* Sub = DefineClass(OldModule, SubName, { TEXT("S") }, Base);
		Bytes = SaveCookedObject(NewClassValue(GetTransientPackage(), Sub, NAME_None));
	}
	FMoveConfig Config({ "(Struct=/Script/CookerTestsOld.LayoutBaseClass,Property=B,Before=C)" });
	UClass* Root = DefineClass(NewModule, RootName, { TEXT("B") });
	UClass* Base = DefineClass(OldModule, BaseName, { TEXT("A"), TEXT("C") }, Root);
	UClass* Sub = DefineClass(OldModule, SubName, { TEXT("S") }, Base);
	UObject* Loaded = LoadCookedObject(Sub, Bytes);
	CHECK(GetValue(Sub, Loaded, TEXT("S")) == 4);
	CHECK(GetValue(Sub, Loaded, TEXT("A")) == 1);
	CHECK(GetValue(Sub, Loaded, TEXT("B")) == 2);
	CHECK(GetValue(Sub, Loaded, TEXT("C")) == 3);
	CHECK(SaveCookedObject(Loaded) == Bytes);
}

static TArray<FName> GetPropertyOrderNames(const UStruct* Struct, bool bSkipEditorOnly)
{
	TArray<FProperty*> Properties;
	TArray<FName> Names;
	if (UE::CookedPropertyOrder::GetPropertyOrder(Struct, bSkipEditorOnly, Properties))
	{
		for (const FProperty* Property : Properties)
		{
			Names.Add(Property->GetFName());
		}
	}
	return Names;
}

TEST_CASE("Cooker::CookedLayout::MoveBeforeEditorOnlyPropertyIsIgnored", "[Cooker]")
{
	// Builds without editor-only data do not have E, so a move before it could not give them the same order
	UScriptStruct* Struct = DefineStruct(OldModule, StructName, { TEXT("A"), TEXT("E"), TEXT("C"), TEXT("B") });
	FindFProperty<FProperty>(Struct, TEXT("E"))->SetPropertyFlags(CPF_EditorOnly);
	{
		FMoveConfig Config({ "(Struct=/Script/CookerTestsOld.LayoutStruct,Property=B,Before=E)" });
		CHECK(GetPropertyOrderNames(Struct, true).IsEmpty());
	}
	FMoveConfig Config({ "(Struct=/Script/CookerTestsOld.LayoutStruct,Property=B,Before=C)" });
	CHECK(GetPropertyOrderNames(Struct, true) == TArray<FName>({ "A", "B", "C" }));
	CHECK(GetPropertyOrderNames(Struct, false) == TArray<FName>({ "A", "E", "B", "C" }));
	RemoveStruct(OldModule, StructName);
}

// Microseconds per call of Function, called Count times.
static double TimePerCall(int32 Count, TFunctionRef<void()> Function)
{
	const double Start = FPlatformTime::Seconds();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Function();
	}
	return (FPlatformTime::Seconds() - Start) * 1e6 / Count;
}

// Microseconds per struct to order the schemas of every loaded struct, the way creating them does once per process.
static double TimeOrderAllStructs(int32& OutNumStructs, int32& OutNumOrdered)
{
	TArray<const UStruct*> Structs;
	for (TObjectIterator<UStruct> It; It; ++It)
	{
		Structs.Add(*It);
	}
	OutNumStructs = Structs.Num();
	OutNumOrdered = 0;
	TArray<FProperty*> Properties;
	// Reads the ini list, once per process, so the timing is of the per-struct cost
	UE::CookedPropertyOrder::GetPropertyOrder(UObject::StaticClass(), true, Properties);
	const double Start = FPlatformTime::Seconds();
	for (const UStruct* Struct : Structs)
	{
		OutNumOrdered += UE::CookedPropertyOrder::GetPropertyOrder(Struct, true, Properties) ? 1 : 0;
	}
	return (FPlatformTime::Seconds() - Start) * 1e6 / FMath::Max(Structs.Num(), 1);
}

TEST_CASE("Cooker::CookedLayout::Performance", "[Cooker]")
{
	int32 NumStructs = 0;
	int32 NumOrdered = 0;
	{
		FMoveConfig Config;
		const double Microseconds = TimeOrderAllStructs(NumStructs, NumOrdered);
		UE_LOGF(LogTemp, Display, "Property order without moves: %.3f us per struct, %d structs", Microseconds, NumStructs);
		CHECK(NumOrdered == 0);
		CHECK(Microseconds < 1.0);
	}
	{
		// 1000 moves on types that are not loaded, the way entries for editor-only modules are in a game
		TArray<FString> Moves;
		for (int32 Index = 0; Index < 1000; ++Index)
		{
			Moves.Add(FString::Printf(TEXT("(Struct=/Script/NotLoaded%d.Type%d,Property=A,Before=B)"), Index % 50, Index));
		}
		FMoveConfig Config(Moves);
		const double Microseconds = TimeOrderAllStructs(NumStructs, NumOrdered);
		UE_LOGF(LogTemp, Display, "Property order with 1000 moves that do not apply: %.3f us per struct, %d structs", Microseconds, NumStructs);
		CHECK(NumOrdered == 0);
		CHECK(Microseconds < 5.0);
	}
	{
		// A struct a move applies to, paid once per such struct per process
		FMoveConfig Config({ "(Struct=/Script/CookerTestsOld.LayoutStruct,Property=B,Before=C)" });
		const UScriptStruct* Struct = DefineStruct(OldModule, StructName, { TEXT("A"), TEXT("C"), TEXT("B") });
		TArray<FProperty*> Properties;
		REQUIRE(UE::CookedPropertyOrder::GetPropertyOrder(Struct, true, Properties));
		const double Microseconds = TimePerCall(100000, [&]() { UE::CookedPropertyOrder::GetPropertyOrder(Struct, true, Properties); });
		UE_LOGF(LogTemp, Display, "Property order of a struct with a move: %.3f us", Microseconds);
		CHECK(Microseconds < 20.0);
	}

	FMoveConfig Config({}, { NewModule }, StructMoveRedirect());
	RemoveStruct(OldModule, StructName);
	DefineStruct(NewModule, StructName, { TEXT("A") });
	FName CookedPackage;
	FName CookedName;
	const FName NotAliased(TEXT("/Script/CoreUObject"));
	const FName Aliased(NewModule);
	const FName Name(StructName);
	const double NotAliasedMicroseconds = TimePerCall(1000000, [&]() { UE::CookedScriptPathAliases::FindCookedPath(NotAliased, Name, CookedPackage, CookedName); });
	REQUIRE(UE::CookedScriptPathAliases::FindCookedPath(Aliased, Name, CookedPackage, CookedName));
	const double AliasedMicroseconds = TimePerCall(1000000, [&]() { UE::CookedScriptPathAliases::FindCookedPath(Aliased, Name, CookedPackage, CookedName); });
	UE_LOGF(LogTemp, Display, "FindCookedPath: %.4f us for a package that is not aliased, %.4f us for an aliased one", NotAliasedMicroseconds, AliasedMicroseconds);
	CHECK(NotAliasedMicroseconds < 0.1);
	CHECK(AliasedMicroseconds < 1.0);
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS
