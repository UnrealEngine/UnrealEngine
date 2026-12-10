// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Metasound.h"
#include "MetasoundAssetBase.h"
#include "MetasoundAssetSubsystem.h"
#include "MetasoundBuilderBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDocumentBuilderRegistry.h"
#include "MetasoundDocumentInterface.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundUObjectRegistry.h"
#include "Misc/DataValidation.h"
#include "Misc/Guid.h"
#include "Serialization/ArchiveReplaceObjectRef.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace Metasound::Editor::ReferenceFixupTestPrivate
{
	const FMetasoundFrontendClassName& GetClassName(const UMetaSoundPatch& MetaSound)
	{
		const TScriptInterface<const IMetaSoundDocumentInterface> DocInterface(&MetaSound);
		return DocInterface->GetConstDocument().RootGraph.Metadata.GetClassName();
	}

	bool HasDependencyOn(const UMetaSoundPatch& Referencer, const UMetaSoundPatch& NodeClass)
	{
		const TScriptInterface<const IMetaSoundDocumentInterface> DocInterface(&Referencer);
		const FMetasoundFrontendClassName& NodeClassName = GetClassName(NodeClass);
		for (const FMetasoundFrontendClass& Dependency : DocInterface->GetConstDocument().Dependencies)
		{
			if (Dependency.Metadata.GetClassName() == NodeClassName)
			{
				return true;
			}
		}
		return false;
	}

	bool ReferencesObject(const UMetaSoundPatch& Referencer, const UMetaSoundPatch& NodeClass)
	{
		for (const FMetasoundAssetBase* ReferencedAsset : Referencer.GetReferencedAssets())
		{
			if (ReferencedAsset->GetOwningAsset() == &NodeClass)
			{
				return true;
			}
		}
		return false;
	}

	// Stands in for the generic reference consolidation Advanced Copy runs before its pre-save hook
	void ReplaceObjectReference(UObject& SearchObject, UObject* OldObject, UObject* NewObject)
	{
		TMap<UObject*, UObject*> ReplacementMap;
		ReplacementMap.Add(OldObject, NewObject);
		FArchiveReplaceObjectRef<UObject> ReplaceAr(&SearchObject, ReplacementMap);
	}
} // namespace Metasound::Editor::ReferenceFixupTestPrivate

BEGIN_DEFINE_SPEC(
	FMetaSoundAssetReferenceFixupSpec,
	TEXT("Audio.Editor.MetaSoundAssetSubsystem.ReferenceFixup"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	TArray<TStrongObjectPtr<UPackage>> Packages;
	TArray<TStrongObjectPtr<UMetaSoundPatch>> MetaSounds;

	UMetaSoundPatch* CreatePatch(const FString& InNamePrefix);
	UMetaSoundPatch* DuplicatePatch(UMetaSoundPatch& InOriginal, Metasound::Engine::FMetaSoundAssetManager::FDuplicatedObjects& OutDuplicates);
	bool AddNodeOf(UMetaSoundPatch& InReferencer, UMetaSoundPatch& InNodeClass);
	void ClearReferenceable(UMetaSoundPatch& InMetaSound);

END_DEFINE_SPEC(FMetaSoundAssetReferenceFixupSpec)

UMetaSoundPatch* FMetaSoundAssetReferenceFixupSpec::CreatePatch(const FString& InNamePrefix)
{
	using namespace Metasound::Engine;

	EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
	UMetaSoundPatchBuilder* Builder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(FName(*InNamePrefix), Result);
	if (!TestNotNull(TEXT("Builder"), Builder))
	{
		return nullptr;
	}

	const FName AssetName(FString::Printf(TEXT("%s_%s"), *InNamePrefix, *FGuid::NewGuid().ToString()));
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundReferenceFixupTest/%s"), *AssetName.ToString()));
	UMetaSoundPatch* MetaSound = NewObject<UMetaSoundPatch>(Package, AssetName, RF_Public | RF_Standalone | RF_Transactional);
	Packages.Emplace(Package);
	MetaSounds.Emplace(MetaSound);

	FMetaSoundBuilderOptions Options;
	Options.Name = AssetName;
	Options.ExistingMetaSound = MetaSound;
	Options.bForceUniqueClassName = true;
	Options.bAddToRegistry = true;
	Builder->Build(Options);

	FMetaSoundAssetManager::GetChecked().AddOrUpdateFromObject(*MetaSound);
	return MetaSound;
}

UMetaSoundPatch* FMetaSoundAssetReferenceFixupSpec::DuplicatePatch(UMetaSoundPatch& InOriginal, Metasound::Engine::FMetaSoundAssetManager::FDuplicatedObjects& OutDuplicates)
{
	const FName AssetName(FString::Printf(TEXT("%s_Copy"), *InOriginal.GetName()));
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundReferenceFixupTest/%s"), *AssetName.ToString()));
	UMetaSoundPatch* Duplicate = DuplicateObject<UMetaSoundPatch>(&InOriginal, Package, AssetName);
	Duplicate->SetFlags(RF_Public | RF_Standalone);
	Packages.Emplace(Package);
	MetaSounds.Emplace(Duplicate);

	TMap<TSoftObjectPtr<UObject>, TSoftObjectPtr<UObject>>& PackageDuplicates = OutDuplicates.AddDefaulted_GetRef();
	PackageDuplicates.Add(TSoftObjectPtr<UObject>(&InOriginal), TSoftObjectPtr<UObject>(Duplicate));
	return Duplicate;
}

bool FMetaSoundAssetReferenceFixupSpec::AddNodeOf(UMetaSoundPatch& InReferencer, UMetaSoundPatch& InNodeClass)
{
	using namespace Metasound::Engine;

	UMetaSoundBuilderBase& Builder = FDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(InReferencer);
	EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
	Builder.AddNode(&InNodeClass, Result);
	return TestEqual(TEXT("Node added"), Result, EMetaSoundBuilderResult::Succeeded);
}

void FMetaSoundAssetReferenceFixupSpec::ClearReferenceable(UMetaSoundPatch& InMetaSound)
{
	using namespace Metasound::Engine;

	UMetaSoundBuilderBase& Builder = FDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(InMetaSound);
	Builder.GetBuilder().RemoveAccessFlags(EMetasoundFrontendClassAccessFlags::Referenceable);
}

void FMetaSoundAssetReferenceFixupSpec::Define()
{
	using namespace Metasound::Editor::ReferenceFixupTestPrivate;
	using namespace Metasound::Engine;

	AfterEach([this]()
	{
		using namespace Metasound::Frontend;

		IDocumentBuilderRegistry& BuilderRegistry = IDocumentBuilderRegistry::GetChecked();
		FMetaSoundAssetManager& AssetManager = FMetaSoundAssetManager::GetChecked();
		for (TStrongObjectPtr<UMetaSoundPatch>& MetaSound : MetaSounds)
		{
			if (!MetaSound)
			{
				continue;
			}

			BuilderRegistry.FinishBuilding(GetClassName(*MetaSound));
			FMetasoundAssetBase* AssetBase = Metasound::IMetasoundUObjectRegistry::Get().GetObjectAsAssetBase(MetaSound.Get());
			if (AssetBase)
			{
				INodeClassRegistry::Get()->WaitForAsyncGraphRegistration(AssetBase->GetGraphRegistryKey());
				AssetBase->UnregisterGraphWithFrontend();
			}
			AssetManager.RemoveAsset(*MetaSound);
			MetaSound->ClearFlags(RF_Public | RF_Standalone);
			MetaSound->MarkAsGarbage();
		}

		for (TStrongObjectPtr<UPackage>& Package : Packages)
		{
			if (Package)
			{
				Package->MarkAsGarbage();
			}
		}

		MetaSounds.Reset();
		Packages.Reset();
	});

	Describe(TEXT("ReplaceReferencesInBatchDuplicates"), [this]()
	{
		It(TEXT("keeps the reference to a copied non-Referenceable parent"), [this]()
		{
			UMetaSoundPatch* Parent = CreatePatch(TEXT("FixupParent"));
			UMetaSoundPatch* Referencer = CreatePatch(TEXT("FixupReferencer"));
			if (!TestNotNull(TEXT("Parent"), Parent) || !TestNotNull(TEXT("Referencer"), Referencer))
			{
				return;
			}

			if (!AddNodeOf(*Referencer, *Parent) || !TestTrue(TEXT("Original references parent"), ReferencesObject(*Referencer, *Parent)))
			{
				return;
			}
			ClearReferenceable(*Parent);

			FMetaSoundAssetManager::FDuplicatedObjects Duplicates;
			UMetaSoundPatch* ParentCopy = DuplicatePatch(*Parent, Duplicates);
			UMetaSoundPatch* ReferencerCopy = DuplicatePatch(*Referencer, Duplicates);
			ReplaceObjectReference(*ReferencerCopy, Parent, ParentCopy);

			FMetaSoundAssetManager::GetChecked().ReplaceReferencesInBatchDuplicates(Duplicates);

			TestTrue(TEXT("Copy depends on copied parent class"), HasDependencyOn(*ReferencerCopy, *ParentCopy));
			TestTrue(TEXT("Copy references copied parent object"), ReferencesObject(*ReferencerCopy, *ParentCopy));
		});

		It(TEXT("repairs the reference when the original's referenced objects are missing"), [this]()
		{
			UMetaSoundPatch* Parent = CreatePatch(TEXT("FixupParent"));
			UMetaSoundPatch* Referencer = CreatePatch(TEXT("FixupReferencer"));
			if (!TestNotNull(TEXT("Parent"), Parent) || !TestNotNull(TEXT("Referencer"), Referencer))
			{
				return;
			}

			if (!AddNodeOf(*Referencer, *Parent))
			{
				return;
			}
			ReplaceObjectReference(*Referencer, Parent, nullptr);
			if (!TestFalse(TEXT("Original reference cleared"), ReferencesObject(*Referencer, *Parent)))
			{
				return;
			}
			ClearReferenceable(*Parent);

			FMetaSoundAssetManager::FDuplicatedObjects Duplicates;
			UMetaSoundPatch* ParentCopy = DuplicatePatch(*Parent, Duplicates);
			UMetaSoundPatch* ReferencerCopy = DuplicatePatch(*Referencer, Duplicates);

			FMetaSoundAssetManager::GetChecked().ReplaceReferencesInBatchDuplicates(Duplicates);

			TestTrue(TEXT("Copy depends on copied parent class"), HasDependencyOn(*ReferencerCopy, *ParentCopy));
			TestTrue(TEXT("Copy references copied parent object"), ReferencesObject(*ReferencerCopy, *ParentCopy));
		});
	});

	Describe(TEXT("RebuildReferencedAssetClasses"), [this]()
	{
		It(TEXT("keeps a repointed object whose class isn't indexed while its stale key is"), [this]()
		{
			using namespace Metasound::Frontend;

			UMetaSoundPatch* Parent = CreatePatch(TEXT("RebuildParent"));
			UMetaSoundPatch* Referencer = CreatePatch(TEXT("RebuildReferencer"));
			if (!TestNotNull(TEXT("Parent"), Parent) || !TestNotNull(TEXT("Referencer"), Referencer) || !AddNodeOf(*Referencer, *Parent))
			{
				return;
			}

			// Copy the parent only, so its new class is never indexed
			FMetaSoundAssetManager::FDuplicatedObjects Duplicates;
			UMetaSoundPatch* ParentCopy = DuplicatePatch(*Parent, Duplicates);
			ReplaceObjectReference(*Referencer, Parent, ParentCopy);

			const TScriptInterface<const IMetaSoundDocumentInterface> ParentDoc(Parent);
			const TScriptInterface<const IMetaSoundDocumentInterface> ParentCopyDoc(ParentCopy);
			const FMetasoundFrontendClassMetadata& OldMetadata = ParentDoc->GetConstDocument().RootGraph.Metadata;
			const FMetasoundFrontendClassMetadata& NewMetadata = ParentCopyDoc->GetConstDocument().RootGraph.Metadata;
			TMap<FNodeRegistryKey, FNodeRegistryKey> OldToNewKeys;
			OldToNewKeys.Add(
				FNodeRegistryKey(EMetasoundFrontendClassType::External, OldMetadata.GetClassName(), OldMetadata.GetVersion()),
				FNodeRegistryKey(EMetasoundFrontendClassType::External, NewMetadata.GetClassName(), NewMetadata.GetVersion()));

			UMetaSoundBuilderBase& Builder = FDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(*Referencer);
			if (!TestTrue(TEXT("Dependency remapped"), Builder.GetBuilder().UpdateDependencyRegistryData(OldToNewKeys)))
			{
				return;
			}

			Referencer->RebuildReferencedAssetClasses();

			TestTrue(TEXT("Reference kept"), ReferencesObject(*Referencer, *ParentCopy));
		});
	});

	Describe(TEXT("IsDataValid"), [this]()
	{
		It(TEXT("passes when the used asset class is referenced"), [this]()
		{
			UMetaSoundPatch* Parent = CreatePatch(TEXT("ValidParent"));
			UMetaSoundPatch* Referencer = CreatePatch(TEXT("ValidReferencer"));
			if (!TestNotNull(TEXT("Parent"), Parent) || !TestNotNull(TEXT("Referencer"), Referencer) || !AddNodeOf(*Referencer, *Parent))
			{
				return;
			}

			FDataValidationContext Context;
			TestEqual(TEXT("Valid"), Referencer->IsDataValid(Context), EDataValidationResult::Valid);
		});

		It(TEXT("fails when a used asset class has no referenced object"), [this]()
		{
			UMetaSoundPatch* Parent = CreatePatch(TEXT("InvalidParent"));
			UMetaSoundPatch* Referencer = CreatePatch(TEXT("InvalidReferencer"));
			if (!TestNotNull(TEXT("Parent"), Parent) || !TestNotNull(TEXT("Referencer"), Referencer) || !AddNodeOf(*Referencer, *Parent))
			{
				return;
			}
			ReplaceObjectReference(*Referencer, Parent, nullptr);

			FDataValidationContext Context;
			TestEqual(TEXT("Invalid"), Referencer->IsDataValid(Context), EDataValidationResult::Invalid);
		});

		It(TEXT("passes when the used asset class is referenced transitively"), [this]()
		{
			UMetaSoundPatch* Leaf = CreatePatch(TEXT("TransitiveLeaf"));
			UMetaSoundPatch* Middle = CreatePatch(TEXT("TransitiveMiddle"));
			UMetaSoundPatch* Root = CreatePatch(TEXT("TransitiveRoot"));
			if (!TestNotNull(TEXT("Leaf"), Leaf) || !TestNotNull(TEXT("Middle"), Middle) || !TestNotNull(TEXT("Root"), Root))
			{
				return;
			}

			if (!AddNodeOf(*Middle, *Leaf) || !AddNodeOf(*Root, *Middle) || !AddNodeOf(*Root, *Leaf))
			{
				return;
			}
			ReplaceObjectReference(*Root, Leaf, nullptr);

			FDataValidationContext Context;
			TestEqual(TEXT("Valid"), Root->IsDataValid(Context), EDataValidationResult::Valid);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
