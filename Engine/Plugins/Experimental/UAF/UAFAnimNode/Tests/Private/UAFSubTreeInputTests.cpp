// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"

#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "Misc/StringOutputDevice.h"
#include "UObject/GCObject.h"
#include "UObject/Package.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodeCore/UAFSubTreeInput.h"
#include "UAF/AnimNodes/UAFAnimTreeNode.h"
#include "UAF/AnimNodes/UAFSubTreeInputNode.h"
#include "UAFSubTreeInputTestTypes.h"
#include "UObject/Class.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::SubTreeInputTests
{

namespace
{

// A sub tree whose baked node is a Sub Tree Input node, a desc type that every UAFAnimNode target has.
FUAFAnimNodeDescEx MakeTestSubTree()
{
	return FUAFAnimNodeDescEx::Make(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSubTreeInputNodeDesc>(), {});
}

FUAFSubTreeInput MakeTestSubTreeInput()
{
	FUAFSubTreeInput SubTreeInput;
	SubTreeInput.SetSubTree(MakeTestSubTree());
	return SubTreeInput;
}

// Saves InValue with tagged property serialization, as a package or a duplication does.
// The object archives keep the struct types that the instanced structs reference.
template<typename StructType>
TArray<uint8> SaveTagged(const StructType& InValue)
{
	TArray<uint8> Bytes;
	FObjectWriter Writer(Bytes);
	StructType::StaticStruct()->SerializeItem(Writer, const_cast<StructType*>(&InValue), nullptr);
	return Bytes;
}

FUAFSubTreeInput LoadSubTreeInput(const TArray<uint8>& InBytes)
{
	FUAFSubTreeInput Value;
	FObjectReader Reader(InBytes);
	FUAFSubTreeInput::StaticStruct()->SerializeItem(Reader, &Value, nullptr);
	return Value;
}

const UScriptStruct* GetBakedNodeType(const FUAFSubTreeInput& InSubTreeInput)
{
	return InSubTreeInput.GetSubTree().Get().GetScriptStruct();
}

bool AreIdentical(const FUAFSubTreeInput& InA, const FUAFSubTreeInput& InB)
{
	return FUAFSubTreeInput::StaticStruct()->CompareScriptStruct(&InA, &InB, PPF_None);
}

FString ExportText(const FUAFSubTreeInput& InValue)
{
	FString Text;
	FUAFSubTreeInput::StaticStruct()->ExportText(Text, &InValue, nullptr, nullptr, PPF_None, nullptr);
	return Text;
}

// Keeps each object reference that it receives.
class FRecordingReferenceCollector : public FReferenceCollector
{
public:
	virtual bool IsIgnoringArchetypeRef() const override
	{
		return false;
	}

	virtual bool IsIgnoringTransient() const override
	{
		return false;
	}

	virtual TOptional<uint32> GetReachabilityPassCounter() const override
	{
		return PassCounter;
	}

	bool Contains(const UObject* InObject) const
	{
		return Referenced.Contains(InObject);
	}

	// The number of times the collector received InObject.
	int32 Count(const UObject* InObject) const
	{
		const int32* Found = Referenced.Find(InObject);
		return Found != nullptr ? *Found : 0;
	}

	// Set to act as the collector of a GC reachability pass.
	TOptional<uint32> PassCounter;

protected:
	virtual void HandleObjectReference(UObject*& InObject, const UObject* InReferencingObject, const FProperty* InReferencingProperty) override
	{
		if (InObject != nullptr)
		{
			++Referenced.FindOrAdd(InObject);
		}
	}

private:
	TMap<const UObject*, int32> Referenced;
};

} // namespace

TEST_CASE("FUAFSubTreeInput.CopiesShareTheSubTree", "[UAF][UAFAnimNode][unit][MustPass]")
{
	const FUAFSubTreeInput Original = MakeTestSubTreeInput();
	REQUIRE(Original.HasSubTree());

	const FUAFSubTreeInput Constructed(Original);
	CHECK(Constructed.GetSharedSubTree() == Original.GetSharedSubTree());

	FUAFSubTreeInput Assigned;
	Assigned = Original;
	CHECK(Assigned.GetSharedSubTree() == Original.GetSharedSubTree());

	// Property bags, bindables and instance variables copy through the reflection API.
	FUAFSubTreeInput ScriptCopied;
	FUAFSubTreeInput::StaticStruct()->CopyScriptStruct(&ScriptCopied, &Original);
	CHECK(ScriptCopied.GetSharedSubTree() == Original.GetSharedSubTree());

	const FInstancedStruct Instanced = FInstancedStruct::Make(Original);
	REQUIRE(Instanced.GetPtr<FUAFSubTreeInput>() != nullptr);
	CHECK(Instanced.GetPtr<FUAFSubTreeInput>()->GetSharedSubTree() == Original.GetSharedSubTree());
}

TEST_CASE("FUAFSubTreeInput.SettingTheSubTreeLeavesCopiesUnchanged", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FUAFSubTreeInput Original = MakeTestSubTreeInput();
	const FUAFSubTreeInput Copy = Original;
	const TSharedPtr<const FUAFAnimNodeDescEx> OldSubTree = Original.GetSharedSubTree();

	Original.SetSubTree(FUAFAnimNodeDescEx());
	CHECK_FALSE(Original.HasSubTree());
	CHECK(Copy.GetSharedSubTree() == OldSubTree);
	CHECK(Copy.HasSubTree());
}

TEST_CASE("FUAFSubTreeInput.AnUnsetSubTreeReadsAsEmpty", "[UAF][UAFAnimNode][unit][MustPass]")
{
	const FUAFSubTreeInput Empty;
	CHECK_FALSE(Empty.HasSubTree());
	CHECK_FALSE(Empty.GetSharedSubTree().IsValid());
	CHECK_FALSE(Empty.GetSubTree().IsValid());
}

TEST_CASE("FUAFSubTreeInput.SerializeRoundTrips", "[UAF][UAFAnimNode][unit][MustPass]")
{
	const FUAFSubTreeInput Original = MakeTestSubTreeInput();
	const FUAFSubTreeInput Loaded = LoadSubTreeInput(SaveTagged(Original));
	REQUIRE(Loaded.HasSubTree());
	CHECK(GetBakedNodeType(Loaded) == FUAFSubTreeInputNodeDesc::StaticStruct());
	CHECK(AreIdentical(Loaded, Original));

	const FUAFSubTreeInput LoadedEmpty = LoadSubTreeInput(SaveTagged(FUAFSubTreeInput()));
	CHECK_FALSE(LoadedEmpty.HasSubTree());
}

TEST_CASE("FUAFSubTreeInput.LoadsDataSavedBeforeTheSubTreeWasShared", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FUAFPlainSubTreeInputTestStruct Old;
	Old.SubTree = MakeTestSubTree();

	const FUAFSubTreeInput Loaded = LoadSubTreeInput(SaveTagged(Old));
	REQUIRE(Loaded.HasSubTree());
	CHECK(GetBakedNodeType(Loaded) == FUAFSubTreeInputNodeDesc::StaticStruct());
}

TEST_CASE("FUAFSubTreeInput.TextRoundTrips", "[UAF][UAFAnimNode][unit][MustPass]")
{
	const FUAFSubTreeInput Original = MakeTestSubTreeInput();
	FString Text;
	FUAFSubTreeInput::StaticStruct()->ExportText(Text, &Original, nullptr, nullptr, PPF_None, nullptr);

	FUAFSubTreeInput Imported;
	REQUIRE(FUAFSubTreeInput::StaticStruct()->ImportText(*Text, &Imported, nullptr, PPF_None, nullptr, FUAFSubTreeInput::StaticStruct()->GetName()) != nullptr);
	REQUIRE(Imported.HasSubTree());
	CHECK(GetBakedNodeType(Imported) == FUAFSubTreeInputNodeDesc::StaticStruct());
	CHECK(AreIdentical(Imported, Original));
}

TEST_CASE("FUAFSubTreeInput.ImportsTextSavedBeforeTheSubTreeWasShared", "[UAF][UAFAnimNode][unit][MustPass]")
{
	// RigVM pin and variable defaults store the value as text.
	FUAFPlainSubTreeInputTestStruct Old;
	Old.SubTree = MakeTestSubTree();
	FString Text;
	FUAFPlainSubTreeInputTestStruct::StaticStruct()->ExportText(Text, &Old, nullptr, nullptr, PPF_None, nullptr);

	FUAFSubTreeInput Imported;
	REQUIRE(FUAFSubTreeInput::StaticStruct()->ImportText(*Text, &Imported, nullptr, PPF_None, nullptr, FUAFSubTreeInput::StaticStruct()->GetName()) != nullptr);
	REQUIRE(Imported.HasSubTree());
	CHECK(GetBakedNodeType(Imported) == FUAFSubTreeInputNodeDesc::StaticStruct());
}

TEST_CASE("FUAFSubTreeInput.IdenticalComparesTheSubTree", "[UAF][UAFAnimNode][unit][MustPass]")
{
	const FUAFSubTreeInput Original = MakeTestSubTreeInput();
	const FUAFSubTreeInput Shared = Original;
	const FUAFSubTreeInput Equal = MakeTestSubTreeInput();
	REQUIRE(Equal.GetSharedSubTree() != Original.GetSharedSubTree());

	CHECK(AreIdentical(Original, Shared));
	CHECK(AreIdentical(Original, Equal));
	CHECK_FALSE(AreIdentical(Original, FUAFSubTreeInput()));

	// An unset sub tree equals an empty one, so a default value never saves a difference.
	FUAFSubTreeInput SetEmpty;
	SetEmpty.SetSubTree(FUAFAnimNodeDescEx());
	CHECK(AreIdentical(SetEmpty, FUAFSubTreeInput()));
}

TEST_CASE("FUAFSubTreeInput.LoadingLeavesCopiesUnchanged", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FUAFSubTreeInput Original = MakeTestSubTreeInput();
	const FUAFSubTreeInput Copy = Original;
	const TSharedPtr<const FUAFAnimNodeDescEx> OldSubTree = Original.GetSharedSubTree();

	// Each load writes the empty value over Original, which shares its node with Copy.
	FUAFPlainSubTreeInputTestStruct EmptyPlain;
	EmptyPlain.SubTree = FUAFAnimNodeDescEx();
	const TArray<uint8> NewFormat = SaveTagged(FUAFSubTreeInput());
	const TArray<uint8> OldFormat = SaveTagged(EmptyPlain);
	const FString Text = ExportText(FUAFSubTreeInput());

	{
		FObjectReader Reader(NewFormat);
		FUAFSubTreeInput::StaticStruct()->SerializeItem(Reader, &Original, nullptr);
	}
	CHECK(Copy.GetSharedSubTree() == OldSubTree);

	Original = Copy;
	{
		FObjectReader Reader(OldFormat);
		FUAFSubTreeInput::StaticStruct()->SerializeItem(Reader, &Original, nullptr);
	}
	CHECK(Copy.GetSharedSubTree() == OldSubTree);

	Original = Copy;
	REQUIRE(FUAFSubTreeInput::StaticStruct()->ImportText(*Text, &Original, nullptr, PPF_None, nullptr, FUAFSubTreeInput::StaticStruct()->GetName()) != nullptr);
	CHECK(Copy.GetSharedSubTree() == OldSubTree);

	REQUIRE(Copy.HasSubTree());
	CHECK(GetBakedNodeType(Copy) == FUAFSubTreeInputNodeDesc::StaticStruct());
}

// FUAFAnimNodeDescEx rejects a node of the wrong slot type only in its editor-only text import.
#if WITH_EDITOR
TEST_CASE("FUAFSubTreeInput.ImportTextFailureReportsFailure", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FUAFSharedAnimNodeDescEx Shared;
	Shared.Set(MakeTestSubTree());
	const TSharedPtr<const FUAFAnimNodeDescEx> OldSubTree = Shared.GetShared();

	// The baked node names a struct that does not derive from FUAFAnimNodeDesc, so the node import fails.
	// A reflected fallback would skip the text, report success and keep the old node.
	const FString Text = TEXT("(BakedNode=/Script/CoreUObject.Vector(X=1.000000,Y=0.000000,Z=0.000000))");
	FStringOutputDevice Errors;
	CHECK(FUAFSharedAnimNodeDescEx::StaticStruct()->ImportText(*Text, &Shared, nullptr, PPF_None, &Errors, FUAFSharedAnimNodeDescEx::StaticStruct()->GetName()) == nullptr);
	CHECK(Shared.GetShared() == OldSubTree);
}
#endif

TEST_CASE("FUAFSubTreeInput.ReportsTheObjectsInTheSubTree", "[UAF][UAFAnimNode][unit][MustPass]")
{
	UUAFAnimTree* Tree = NewObject<UUAFAnimTree>(GetTransientPackage());
	FUAFAnimTreeNodeDesc TreeNode;
	TreeNode.AnimTree = Tree;

	FUAFSubTreeInput Value;
	Value.SetSubTree(FUAFAnimNodeDescEx::Make(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAnimTreeNodeDesc>(TreeNode), {}));
	REQUIRE(Value.HasSubTree());

	FRecordingReferenceCollector Collector;
	Collector.AddPropertyReferencesWithStructARO(FUAFSubTreeInput::StaticStruct(), &Value);
	CHECK(Collector.Contains(Tree));
}

TEST_CASE("FUAFSubTreeInput.AGCPassCollectsASharedSubTreeOnce", "[UAF][UAFAnimNode][unit][MustPass]")
{
	UUAFAnimTree* Tree = NewObject<UUAFAnimTree>(GetTransientPackage());
	FUAFAnimTreeNodeDesc TreeNode;
	TreeNode.AnimTree = Tree;

	FUAFSubTreeInput Value;
	Value.SetSubTree(FUAFAnimNodeDescEx::Make(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAnimTreeNodeDesc>(TreeNode), {}));
	const FUAFSubTreeInput Copy = Value;

	// Parallel GC workers would otherwise both walk the node, and both clear a garbage reference in it.
	FRecordingReferenceCollector FirstPass;
	FirstPass.PassCounter = 1;
	FirstPass.AddPropertyReferencesWithStructARO(FUAFSubTreeInput::StaticStruct(), &Value);
	FirstPass.AddPropertyReferencesWithStructARO(FUAFSubTreeInput::StaticStruct(), const_cast<FUAFSubTreeInput*>(&Copy));
	CHECK(FirstPass.Count(Tree) == 1);

	// The next pass collects the node again.
	FRecordingReferenceCollector SecondPass;
	SecondPass.PassCounter = 2;
	SecondPass.AddPropertyReferencesWithStructARO(FUAFSubTreeInput::StaticStruct(), const_cast<FUAFSubTreeInput*>(&Copy));
	CHECK(SecondPass.Count(Tree) == 1);

	// A collector outside a GC pass, such as the copy barrier, always collects.
	FRecordingReferenceCollector NotAPass;
	NotAPass.AddPropertyReferencesWithStructARO(FUAFSubTreeInput::StaticStruct(), &Value);
	NotAPass.AddPropertyReferencesWithStructARO(FUAFSubTreeInput::StaticStruct(), const_cast<FUAFSubTreeInput*>(&Copy));
	CHECK(NotAPass.Count(Tree) == 2);
}

} // namespace UE::UAF::SubTreeInputTests
