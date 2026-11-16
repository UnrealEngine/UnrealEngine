// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"
#include "Math/RandomStream.h"
#include "Serialization/ArchiveReplaceObjectAndStructPropertyRef.h"
#include "Serialization/ArchiveReplaceObjectRef.h"
#include "TestHarness.h"
#include "TestObject.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#if WITH_LOW_LEVEL_TESTS

namespace UE
{
    TEST_CASE("CoreUObject::Serialization::FArchiveReplaceObjectRef", "[CoreUObject][Serialization]")
    {
        FName PackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName("/Memory/ArchiveReplaceObjectRefTest"));
        UPackage* Package = NewObject<UPackage>(nullptr, UPackage::StaticClass(), PackageName);
        UTestObject* Source = NewObject<UTestObject>(Package, "Source");
        UTestObject* From1 = NewObject<UTestObject>(Package, "From1");
        UTestObject* To1 = NewObject<UTestObject>(Package, "To1");
        UTestObject* From2 = NewObject<UTestObject>(Package, "From2");
        UTestObject* To2 = NewObject<UTestObject>(Package, "To2");

        TMap<UObject*, UObject*> ReplacementMap;
        ReplacementMap.Add(From1, To1);
        ReplacementMap.Add(From2, To2);

        SECTION("StrongReferences", "TObjectPtr fields should be replaced")
        {
            Source->StrongObjectReference = From1;
            Source->EmbeddedStruct.StrongObjectReference = From2; 
            FTestStruct& S = Source->ArrayStructs.AddZeroed_GetRef();
            S.StrongObjectReference = From1;
            FArchiveReplaceObjectRef Ar(Source, ReplacementMap);            
            CHECK(Source->StrongObjectReference == To1);
            CHECK(Source->EmbeddedStruct.StrongObjectReference == To2);
            REQUIRE(Source->ArrayStructs.Num() == 1);
            CHECK(Source->ArrayStructs[0].StrongObjectReference == To1);
        }
        
        SECTION("WeakReferences", "TWeakObjectPtr fields should be replaced")
        {
            Source->WeakObjectReference = From1;
            Source->EmbeddedStruct.WeakObjectReference = From2;
            FTestStruct& S = Source->ArrayStructs.AddZeroed_GetRef();
            S.WeakObjectReference = From1;
            FArchiveReplaceObjectRef Ar(Source, ReplacementMap);            
            CHECK(Source->WeakObjectReference == To1);
            CHECK(Source->EmbeddedStruct.WeakObjectReference == To2);
            REQUIRE(Source->ArrayStructs.Num() == 1);
            CHECK(Source->ArrayStructs[0].WeakObjectReference == To1);
        }
        
        SECTION("SoftReferences", "TSoftObjectPtr and FSoftObjectPath fields should be replaced")
        {
            Source->SoftObjectReference = From1;
            Source->SoftObjectPath = From2;
            Source->EmbeddedStruct.SoftObjectReference = From2;
            Source->EmbeddedStruct.SoftObjectPath = From1;
            FTestStruct& S = Source->ArrayStructs.AddZeroed_GetRef();
            S.SoftObjectReference = From1;
            S.SoftObjectPath = From2;
            FArchiveReplaceObjectRef Ar(Source, ReplacementMap);            
            CHECK(Source->SoftObjectReference.GetUniqueID() == FSoftObjectPath(To1));
            CHECK(Source->SoftObjectPath == FSoftObjectPath(To2));
            CHECK(Source->EmbeddedStruct.SoftObjectReference.GetUniqueID() == FSoftObjectPath(To2));
            CHECK(Source->EmbeddedStruct.SoftObjectPath == FSoftObjectPath(To1));
            REQUIRE(Source->ArrayStructs.Num() == 1);
            CHECK(Source->ArrayStructs[0].SoftObjectReference.GetUniqueID() == FSoftObjectPath(To1));
            CHECK(Source->ArrayStructs[0].SoftObjectPath == FSoftObjectPath(To2));
        }
    }

    // Counts how often each object is serialized and lets a test give an object one more reference
    template <typename ArchiveType>
    class TCountingReplaceObjectRef : public ArchiveType
    {
    public:
        explicit TCountingReplaceObjectRef(const TMap<UObject*, UObject*>& InReplacementMap)
            : ArchiveType(nullptr, InReplacementMap, EArchiveReplaceObjectFlags::DelayStart)
        {
        }

        int32 GetSerializeCount(const UObject* Object) const
        {
            return SerializeCounts.FindRef(Object);
        }

        int32 GetMaxSerializeCount() const
        {
            int32 MaxCount = 0;
            for (const TPair<const UObject*, int32>& SerializeCount : SerializeCounts)
            {
                MaxCount = FMath::Max(MaxCount, SerializeCount.Value);
            }
            return MaxCount;
        }

        TMap<UObject*, UObject*> ExtraReferences;
        TMap<UObject*, FField*> ExtraFields;

    protected:
        virtual void SerializeObject(UObject* ObjectToSerialize) override
        {
            ++SerializeCounts.FindOrAdd(ObjectToSerialize);
            ArchiveType::SerializeObject(ObjectToSerialize);
            FArchive& Ar = *this;
            if (UObject** ExtraReference = ExtraReferences.Find(ObjectToSerialize))
            {
                Ar << *ExtraReference;
            }
            if (FField** ExtraField = ExtraFields.Find(ObjectToSerialize))
            {
                Ar << *ExtraField;
            }
        }

    private:
        TMap<const UObject*, int32> SerializeCounts;
    };

    using FCountingReplaceObjectRef = TCountingReplaceObjectRef<FArchiveReplaceObjectRef<UObject>>;
    using FCountingReplaceObjectAndStructPropertyRef = TCountingReplaceObjectRef<FArchiveReplaceObjectAndStructPropertyRef<UObject>>;

    TEST_CASE("CoreUObject::Serialization::FArchiveReplaceObjectRef::SerializeSearchObjects", "[CoreUObject][Serialization]")
    {
        FName PackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName("/Memory/ArchiveReplaceObjectRefTest"));
        UPackage* Package = NewObject<UPackage>(nullptr, UPackage::StaticClass(), PackageName);
        UTestObject* Outer = NewObject<UTestObject>(Package, "Outer");
        UTestObject* Inner = NewObject<UTestObject>(Outer, "Inner");
        UTestObject* InOuter = NewObject<UTestObject>(Outer, "InOuter");
        UTestObject* InPackage = NewObject<UTestObject>(Package, "InPackage");
        UTestObject* From1 = NewObject<UTestObject>(Package, "From1");
        UTestObject* To1 = NewObject<UTestObject>(Package, "To1");
        UTestObject* From2 = NewObject<UTestObject>(Package, "From2");
        UTestObject* To2 = NewObject<UTestObject>(Package, "To2");

        TMap<UObject*, UObject*> ReplacementMap;
        ReplacementMap.Add(From1, To1);
        ReplacementMap.Add(From2, To2);

        SECTION("NestedSearchObjects", "An object inside two search objects should be serialized once")
        {
            Outer->StrongObjectReference = Inner;
            Inner->StrongObjectReference = From1;
            FCountingReplaceObjectRef Ar(ReplacementMap);
            Ar.SerializeSearchObjects({ Inner, Outer });
            CHECK(Inner->StrongObjectReference == To1);
            CHECK(Ar.GetCount() == 1);
            CHECK(Ar.GetSerializeCount(Outer) == 1);
            CHECK(Ar.GetSerializeCount(Inner) == 1);
        }

        SECTION("InnerSearchObjectFirst", "An object the inner search object leaves alone should still be serialized for the outer one")
        {
            Outer->StrongObjectReference = Inner;
            Inner->StrongObjectReference = InOuter;
            InOuter->StrongObjectReference = From1;
            FCountingReplaceObjectRef Ar(ReplacementMap);
            Ar.SerializeSearchObjects({ Inner, Outer });
            CHECK(InOuter->StrongObjectReference == To1);
            CHECK(Ar.GetMaxSerializeCount() == 1);
        }

        SECTION("UnreferencedInnerSearchObject", "A search object should be serialized when its outer does not reference it")
        {
            Inner->StrongObjectReference = From1;
            Inner->EmbeddedStruct.StrongObjectReference = InOuter;
            InOuter->StrongObjectReference = From2;
            InPackage->StrongObjectReference = From1;
            FCountingReplaceObjectRef Ar(ReplacementMap);
            Ar.SerializeSearchObjects({ Outer, Inner });
            CHECK(Inner->StrongObjectReference == To1);
            CHECK(InOuter->StrongObjectReference == From2);
            CHECK(InPackage->StrongObjectReference == From1);
        }

        SECTION("ReplacementInsideSearchObject", "An object that replaced a reference should be serialized when it is inside the search object")
        {
            UTestObject* InInner = NewObject<UTestObject>(Inner, "InInner");
            UTestObject* ToInInner = NewObject<UTestObject>(Inner, "ToInInner");
            ReplacementMap.Add(From1, ToInInner);
            Outer->StrongObjectReference = Inner;
            Inner->StrongObjectReference = From1;
            ToInInner->StrongObjectReference = InInner;
            InInner->StrongObjectReference = From2;
            FCountingReplaceObjectRef Ar(ReplacementMap);
            Ar.SerializeSearchObjects({ Outer, Inner, ToInInner });
            CHECK(Inner->StrongObjectReference == ToInInner);
            CHECK(InInner->StrongObjectReference == To2);
            CHECK(Ar.GetMaxSerializeCount() == 1);
        }

        SECTION("PackageSearchObject", "A package should serialize the objects in it that another search object serialized")
        {
            Outer->StrongObjectReference = Inner;
            Inner->StrongObjectReference = InPackage;
            InPackage->StrongObjectReference = From1;
            FCountingReplaceObjectRef Ar(ReplacementMap);
            Ar.ExtraReferences.Add(Package, Inner);
            Ar.SerializeSearchObjects({ Package, Outer });
            CHECK(InPackage->StrongObjectReference == To1);
            CHECK(Ar.GetSerializeCount(Inner) == 2);
        }

        SECTION("ReusedArchive", "Objects serialized before the call should be serialized again")
        {
            Outer->StrongObjectReference = From1;
            FArchiveReplaceObjectRef<UObject> Ar(Outer, ReplacementMap);
            CHECK(Outer->StrongObjectReference == To1);
            Outer->StrongObjectReference = From2;
            Ar.SerializeSearchObjects({ Outer, Inner });
            CHECK(Outer->StrongObjectReference == To2);
            CHECK(Ar.GetSearchObject() == Outer);
        }

        SECTION("NullAndRepeatedSearchObjects", "Null search objects should be skipped and a repeated one serialized once")
        {
            Outer->StrongObjectReference = From1;
            FCountingReplaceObjectRef Ar(ReplacementMap);
            Ar.SerializeSearchObjects({ nullptr, Outer, Outer });
            CHECK(Outer->StrongObjectReference == To1);
            CHECK(Ar.GetSerializeCount(Outer) == 1);
            Ar.SerializeSearchObjects({});
            CHECK(Outer->StrongObjectReference == To1);
        }
    }

    TEST_CASE("CoreUObject::Serialization::FArchiveReplaceObjectAndStructPropertyRef::SerializeSearchObjects", "[CoreUObject][Serialization]")
    {
        FName PackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName("/Memory/ArchiveReplaceObjectRefTest"));
        UPackage* Package = NewObject<UPackage>(nullptr, UPackage::StaticClass(), PackageName);
        UTestObject* Outer = NewObject<UTestObject>(Package, "Outer");

        auto MakeStruct = [](UObject* StructOuter, FName StructName, UScriptStruct* SuperStruct, bool bWithProperty) -> UScriptStruct*
        {
            UScriptStruct* Struct = NewObject<UScriptStruct>(StructOuter, StructName, RF_Public | RF_Transient);
            Struct->SetSuperStruct(SuperStruct);
            if (bWithProperty)
            {
                Struct->AddCppProperty(new FIntProperty(Struct, TEXT("Value")));
            }
            Struct->StaticLink(/*bRelinkExistingProperties =*/ true);
            return Struct;
        };
        UScriptStruct* OldStruct = MakeStruct(Package, "OldStruct", nullptr, true);

        TMap<UObject*, UObject*> ReplacementMap;

        SECTION("InheritedProperty", "The owner of the property that replaced a reference should be serialized when it is inside the search object")
        {
            UScriptStruct* SuperStruct = MakeStruct(Outer, "SuperStruct", nullptr, true);
            UScriptStruct* NewStruct = MakeStruct(Package, "NewStruct", SuperStruct, false);
            ReplacementMap.Add(OldStruct, NewStruct);
            FCountingReplaceObjectAndStructPropertyRef Ar(ReplacementMap);
            Ar.ExtraFields.Add(Outer, OldStruct->FindPropertyByName("Value"));
            Ar.SerializeSearchObjects({ Outer });
            CHECK(Ar.ExtraFields[Outer] == SuperStruct->FindPropertyByName("Value"));
            CHECK(Ar.GetSerializeCount(SuperStruct) == 1);
            CHECK(Ar.GetSerializeCount(NewStruct) == 0);
        }

        SECTION("RemovedProperty", "The new owner should not be serialized when it has no property to replace the reference")
        {
            UScriptStruct* NewStruct = MakeStruct(Outer, "NewStruct", nullptr, false);
            ReplacementMap.Add(OldStruct, NewStruct);
            FCountingReplaceObjectAndStructPropertyRef Ar(ReplacementMap);
            Ar.ExtraFields.Add(Outer, OldStruct->FindPropertyByName("Value"));
            Ar.SerializeSearchObjects({ Outer });
            CHECK(Ar.ExtraFields[Outer] == nullptr);
            CHECK(Ar.GetSerializeCount(NewStruct) == 0);
        }
    }

    // Random objects in random outers that reference each other, built the same way for the same seed
    struct FReplaceObjectRefTestGraph
    {
        static constexpr int32 NumObjects = 12;
        static constexpr int32 NumReplaced = 3;

        TArray<UTestObject*> Objects;
        TMap<UObject*, UObject*> ReplacementMap;
        TArray<UObject*> SearchObjects;

        explicit FReplaceObjectRefTestGraph(int32 Seed)
        {
            FRandomStream Random(Seed);

            FName PackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName("/Memory/ArchiveReplaceObjectRefTest"));
            UPackage* Package = NewObject<UPackage>(nullptr, UPackage::StaticClass(), PackageName);
            for (int32 Index = 0; Index < NumObjects; ++Index)
            {
                UObject* Outer = Package;
                if (Index > 0 && Random.FRand() < 0.7f)
                {
                    Outer = Objects[Random.RandHelper(Index)];
                }
                Objects.Add(NewObject<UTestObject>(Outer));
            }

            // The first objects in a random order are replaced, each by an object that is not replaced itself
            TArray<int32> Order;
            for (int32 Index = 0; Index < NumObjects; ++Index)
            {
                Order.Add(Index);
            }
            for (int32 Index = NumObjects - 1; Index > 0; --Index)
            {
                Order.Swap(Index, Random.RandHelper(Index + 1));
            }
            for (int32 Index = 0; Index < NumReplaced; ++Index)
            {
                ReplacementMap.Add(Objects[Order[Index]], Objects[Order[NumReplaced + Random.RandHelper(NumObjects - NumReplaced)]]);
            }

            auto RandomReference = [this, &Random, &Order]() -> UObject*
            {
                const float Choice = Random.FRand();
                if (Choice < 0.1f)
                {
                    return nullptr;
                }
                if (Choice < 0.45f)
                {
                    return Objects[Order[Random.RandHelper(NumReplaced)]];
                }
                return Objects[Random.RandHelper(NumObjects)];
            };
            for (UTestObject* Object : Objects)
            {
                Object->StrongObjectReference = RandomReference();
                Object->EmbeddedStruct.StrongObjectReference = RandomReference();
                for (int32 Index = Random.RandHelper(3); Index > 0; --Index)
                {
                    Object->ArrayStructs.AddZeroed_GetRef().StrongObjectReference = RandomReference();
                }
            }

            for (int32 Index = 1 + Random.RandHelper(6); Index > 0; --Index)
            {
                SearchObjects.Add(Objects[Random.RandHelper(NumObjects)]);
            }
        }

        int32 IndexOf(const UObject* Object) const
        {
            return Objects.IndexOfByPredicate([Object](const UTestObject* Other) { return Other == Object; });
        }

        // The index of the object that each reference points to
        TArray<int32> GetReferences() const
        {
            TArray<int32> References;
            for (const UTestObject* Object : Objects)
            {
                References.Add(IndexOf(Object->StrongObjectReference));
                References.Add(IndexOf(Object->EmbeddedStruct.StrongObjectReference));
                for (const FTestStruct& Struct : Object->ArrayStructs)
                {
                    References.Add(IndexOf(Struct.StrongObjectReference));
                }
            }
            return References;
        }

        // Replaces references with a new archive for each search object, returns the number of replaced references
        int64 ReplaceWithOneArchivePerSearchObject()
        {
            int64 Count = 0;
            for (UObject* SearchObject : SearchObjects)
            {
                FArchiveReplaceObjectRef<UObject> Ar(SearchObject, ReplacementMap);
                Count += Ar.GetCount();
            }
            return Count;
        }
    };

    TEST_CASE("CoreUObject::Serialization::FArchiveReplaceObjectRef::SerializeSearchObjects::MatchesOneArchivePerSearchObjectUntilConverged", "[CoreUObject][Serialization]")
    {
        for (int32 Seed = 0; Seed < 500; ++Seed)
        {
            INFO("Seed " << Seed);

            FReplaceObjectRefTestGraph Graph(Seed);
            FCountingReplaceObjectRef Ar(Graph.ReplacementMap);
            Ar.SerializeSearchObjects(Graph.SearchObjects);
            const TArray<int32> References = Graph.GetReferences();
            CHECK(Ar.GetMaxSerializeCount() == 1);

            // The same references as with one archive per search object until no more references are replaced.
            // Every round but the last replaces a reference and no reference is replaced twice
            FReplaceObjectRefTestGraph RepeatedGraph(Seed);
            const int32 MaxRounds = References.Num() + 1;
            int32 NumRounds = 0;
            while (NumRounds < MaxRounds && RepeatedGraph.ReplaceWithOneArchivePerSearchObject() != 0)
            {
                ++NumRounds;
            }
            REQUIRE(NumRounds < MaxRounds);
            CHECK((References == RepeatedGraph.GetReferences()));
        }
    }
}

#endif