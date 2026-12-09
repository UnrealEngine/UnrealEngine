// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Component.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityTestUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "IVerseTagHolder.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "PrefabTestComponents.h"
#include "PropertyEditorClipboard.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "SceneGraphUtil.h"
#include "Tag.h"
#include "TagComponent.h"
#include "UObject/GCObject.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "VerseTagClipboard.h"
#include "VerseTagInstanceContainer.h"
#include "VerseTagInstanceContainerCustomization.h"
#include "VerseTagsTestUtil.h"
#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"
#include "VerseTagTypeInfoContainerCustomization.h"
#include "VerseTagTypeInfoCustomization.h"

/**
 * Copy/paste of the three tag property types through the details panel: the Copy and Paste actions of the property
 * context menu, which go through the tag holders, and the generic text import a category or whole-object paste uses.
 */
namespace FTagPropertyPasteTests
{
	using namespace UE::VerseTagsEditorUIUtil;

	enum class ETarget { PrefabArchetype, PlainLevelComponent };

	static TSharedPtr<IPropertyHandle> FindStructHandleRecursive(const TArray<TSharedRef<IDetailTreeNode>>& Nodes, const UScriptStruct* Struct)
	{
		for (const TSharedRef<IDetailTreeNode>& Node : Nodes)
		{
			TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
			if (Handle.IsValid())
			{
				if (const FStructProperty* StructProperty = CastField<FStructProperty>(Handle->GetProperty()))
				{
					if (StructProperty->Struct == Struct)
					{
						return Handle;
					}
				}
			}

			TArray<TSharedRef<IDetailTreeNode>> Children;
			Node->GetChildren(Children, true);
			if (TSharedPtr<IPropertyHandle> Found = FindStructHandleRecursive(Children, Struct))
			{
				return Found;
			}
		}
		return nullptr;
	}

	static TArray<TSharedPtr<IVerseTagHolder>> MakeTagHolders(const TSharedPtr<IPropertyHandle>& Handle, const UScriptStruct* Struct)
	{
		if (Struct == FVerseTagTypeInfo::StaticStruct())
		{
			return FVerseTagTypeInfoCustomization::MakeTagHolders(Handle);
		}
		if (Struct == FVerseTagTypeInfoContainer::StaticStruct())
		{
			return FVerseTagTypeInfoContainerCustomization::MakeTagHolders(Handle);
		}
		return FVerseTagInstanceContainerCustomization::MakeTagHolders(Handle);
	}

	static TArray<UVerseTagBase*> TagInstancesOwnedBy(UObject* Owner)
	{
		TArray<UObject*> Subobjects;
		GetObjectsWithOuter(Owner, Subobjects, EGetObjectsFlags::IncludeNestedObjects);
		TArray<UVerseTagBase*> Result;
		for (UObject* Subobject : Subobjects)
		{
			if (UVerseTagBase* TagInstance = Cast<UVerseTagBase>(Subobject))
			{
				Result.Add(TagInstance);
			}
		}
		return Result;
	}

	/** Keeps the fixture's objects alive across the latent commands of a spec. */
	struct FTagPropertyPasteGCObject : public FGCObject
	{
		FTagPropertyPasteGCObject(class FTagPropertyPasteFixture* InTest)
			: Test(InTest)
		{
		}

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override
		{
			AddReferencedObjectsOrConfirmNull(&Collector);
		}

		virtual FString GetReferencerName() const override
		{
			return TEXT("TagPropertyPasteTests");
		}

		void AddReferencedObjectsOrConfirmNull(FReferenceCollector* Collector);

		FTagPropertyPasteFixture* Test = nullptr;
	};

	BEGIN_DEFINE_SPEC(FTagPropertyPasteFixture, "SceneGraph.EditorWorkflows.TagPropertyPaste", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
		TUniquePtr<FTagPropertyPasteGCObject> GCObject;
		friend FTagPropertyPasteGCObject;
		UWorld* World = nullptr;
		UClass* TagClass = nullptr;
		TObjectPtr<verse::component> SrcComp = nullptr;
		TObjectPtr<verse::component> PlainComp = nullptr;
		TObjectPtr<UEntityPrefab> Prefab = nullptr;
		TObjectPtr<verse::component> ArchetypeComp = nullptr;
		TArray<UObject*> Assets;
		TArray<TSharedPtr<IPropertyRowGenerator>> Generators;
		/** Holders keep a weak pointer to their property handle, so the handles live here for the duration of a spec. */
		TArray<TSharedPtr<IPropertyHandle>> Handles;
		FString SavedClipboard;
		bool bSavedIsTestingRuntimeFlow = false;

		TSharedPtr<IPropertyHandle> MakeHandle(UObject* Obj, const UScriptStruct* Struct)
		{
			FPropertyEditorModule& Module = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
			TSharedRef<IPropertyRowGenerator> Generator = Module.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
			Generator->SetObjects({ Obj });
			Generators.Add(Generator);
			TSharedPtr<IPropertyHandle> Handle = FindStructHandleRecursive(Generator->GetRootTreeNodes(), Struct);
			TestNotNull(FString::Printf(TEXT("Property handle for %s on %s"), *Struct->GetName(), *GetNameSafe(Obj)), Handle.Get());
			Handles.Add(Handle);
			return Handle;
		}

		/** The single holder behind a struct property handle, or null with a test failure when there is not exactly one. */
		TSharedPtr<IVerseTagHolder> MakeSingleHolder(const TSharedPtr<IPropertyHandle>& Handle, const UScriptStruct* Struct)
		{
			if (!Handle)
			{
				return nullptr;
			}
			TArray<TSharedPtr<IVerseTagHolder>> Holders = MakeTagHolders(Handle, Struct);
			if (!TestEqual(FString::Printf(TEXT("One holder for %s"), *Struct->GetName()), Holders.Num(), 1))
			{
				return nullptr;
			}
			return Holders[0];
		}

		verse::component* DstFor(ETarget Target) const
		{
			return Target == ETarget::PrefabArchetype ? ArchetypeComp : PlainComp;
		}

		bool HasOnlyTag(const TSharedPtr<IVerseTagHolder>& Holder, UClass* ExpectedTagClass) const
		{
			TArray<FVerseTagTypeInfo> TagTypes;
			Holder->GetValidTagTypeInfos(TagTypes);
			return TagTypes.Num() == 1 && TagTypes[0].GetInternalType().Get() == ExpectedTagClass;
		}

		int32 NumTags(const TSharedPtr<IVerseTagHolder>& Holder) const
		{
			TArray<FVerseTagTypeInfo> TagTypes;
			Holder->GetValidTagTypeInfos(TagTypes);
			return TagTypes.Num();
		}

		/** The text Copy puts on the clipboard for Holder. */
		FString ExportOf(const TSharedPtr<IVerseTagHolder>& Holder) const
		{
			TArray<FVerseTagTypeInfo> TagTypes;
			Holder->GetValidTagTypeInfos(TagTypes);
			return Clipboard::ExportTagTypes(TagTypes);
		}

		/** Only a save reports illegal references and override-serialization failures, and a failed save was the reported symptom. */
		void SavePrefab()
		{
			UPackage* Package = Prefab->GetPackage();
			const FString Filename = FPaths::ProjectSavedDir() / TEXT("Automation") / TEXT("TagPropertyPaste") / Prefab->GetName() + TEXT(".uasset");
			FSavePackageArgs SaveArgs;
			SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
			SaveArgs.Error = GLog;
			const FSavePackageResultStruct Result = UPackage::Save(Package, nullptr, *Filename, SaveArgs);
			TestTrue(TEXT("Prefab with pasted tags saves"), Result.Result == ESavePackageResult::Success);
			IFileManager::Get().Delete(*Filename, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
		}

		/** Copy from SrcComp and Paste onto the target, with the copied text handed straight to the paste. */
		void CopyPaste(const UScriptStruct* Struct, ETarget Target, bool bSingleTag)
		{
			verse::component* Dst = DstFor(Target);
			if (!SrcComp || !Dst)
			{
				return;
			}
			TSharedPtr<IVerseTagHolder> SrcHolder = MakeSingleHolder(MakeHandle(SrcComp, Struct), Struct);
			TSharedPtr<IVerseTagHolder> DstHolder = MakeSingleHolder(MakeHandle(Dst, Struct), Struct);
			if (!SrcHolder || !DstHolder)
			{
				return;
			}

			SrcHolder->AddTag(FVerseTagTypeInfo(TagClass));
			TestTrue(TEXT("Source holds the tag"), HasOnlyTag(SrcHolder, TagClass));

			const FString Text = ExportOf(SrcHolder);
			TArray<FVerseTagTypeInfo> Parsed;
			TestTrue(TEXT("Copied text names the tag type"), Clipboard::ParseTagTypes(Text, Parsed) && Parsed.Num() == 1);
			TestTrue(TEXT("Paste applies"), Clipboard::PasteTagTypesFromText({ DstHolder }, Text, bSingleTag));

			TestTrue(TEXT("Destination holds the pasted tag"), HasOnlyTag(DstHolder, TagClass));
			TestEqual(TEXT("Paste created no tag instances under the destination"), TagInstancesOwnedBy(Dst).Num(), 0);

			if (Target == ETarget::PrefabArchetype)
			{
				SavePrefab();
			}
		}
	END_DEFINE_SPEC(FTagPropertyPasteFixture)

	void FTagPropertyPasteGCObject::AddReferencedObjectsOrConfirmNull(FReferenceCollector* Collector)
	{
		auto AddOrConfirmNull = [Collector](auto& Object)
		{
			if (Collector)
			{
				Collector->AddReferencedObject(Object);
			}
			else
			{
				check(Object == nullptr);
			}
		};

		AddOrConfirmNull(Test->SrcComp);
		AddOrConfirmNull(Test->PlainComp);
		AddOrConfirmNull(Test->Prefab);
		AddOrConfirmNull(Test->ArchetypeComp);
	}

	void FTagPropertyPasteFixture::Define()
	{
		BeforeEach([this]()
		{
			FPropertyEditorClipboard::ClipboardPaste(SavedClipboard);
			bSavedIsTestingRuntimeFlow = UE::SceneGraphUtil::GIsTestingRuntimeFlow;
			UE::SceneGraphUtil::GIsTestingRuntimeFlow = false;

			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
			World = TestContext->TestWorld;
			GCObject = MakeUnique<FTagPropertyPasteGCObject>(this);
			TagClass = verse::verse_tags_test_tag_vehicle_car_saab::StaticClass();

			verse::entity* SrcEntity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("TagPasteSrc")));
			verse::entity* DstEntity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("TagPasteDst")));
			verse::entity* PlainEntity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("TagPastePlain")));
			if (!TestNotNull(TEXT("Src entity"), SrcEntity) || !TestNotNull(TEXT("Dst entity"), DstEntity) || !TestNotNull(TEXT("Plain entity"), PlainEntity))
			{
				return;
			}

			SrcComp = UE::SceneGraphAPI::CreateComponent<verse::tag_paste_test_component>(SrcEntity);
			PlainComp = UE::SceneGraphAPI::CreateComponent<verse::tag_paste_test_component>(PlainEntity);
			verse::component* DstLevelComp = UE::SceneGraphAPI::CreateComponent<verse::tag_paste_test_component>(DstEntity);
			if (!TestNotNull(TEXT("Src component"), SrcComp.Get()) || !TestNotNull(TEXT("Dst component"), DstLevelComp) || !TestNotNull(TEXT("Plain component"), PlainComp.Get()))
			{
				return;
			}

			const FString PrefabName = TEXT("TagPastePrefab") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			Prefab = UE::SceneGraphUtil::CreateEmptyPrefab(PrefabName, FString(TEXT("/Game")) / PrefabName);
			if (!TestNotNull(TEXT("Prefab"), Prefab.Get()))
			{
				return;
			}
			Assets.Add(Prefab);

			verse::entity* Instance = UE::SceneGraphUtil::CreatePrefabFromEntity(DstEntity, Prefab);
			if (!TestNotNull(TEXT("Prefab instance"), Instance) || !TestNotNull(TEXT("Prefab generated class"), Prefab->GeneratedClass.Get()))
			{
				return;
			}

			verse::entity* ArchetypeEntity = Cast<verse::entity>(Prefab->GeneratedClass->GetDefaultObject());
			if (!TestNotNull(TEXT("Archetype entity"), ArchetypeEntity))
			{
				return;
			}
			for (TNonNullPtr<verse::component> Component : ArchetypeEntity->GetComponents())
			{
				if (Component->IsA<verse::tag_paste_test_component>())
				{
					ArchetypeComp = Component;
				}
			}
			TestNotNull(TEXT("Archetype component"), ArchetypeComp.Get());
		});

		AfterEach([this]()
		{
			Handles.Empty();
			Generators.Empty();
			SrcComp = nullptr;
			PlainComp = nullptr;
			ArchetypeComp = nullptr;
			Prefab = nullptr;
			World = nullptr;
			TestContext.Reset();

			GCObject->AddReferencedObjectsOrConfirmNull(nullptr);
			GCObject.Reset();

			ObjectTools::ForceDeleteObjects(Assets, false);
			Assets.Empty();

			UE::SceneGraphUtil::GIsTestingRuntimeFlow = bSavedIsTestingRuntimeFlow;
			FPropertyEditorClipboard::ClipboardCopy(*SavedClipboard);
		});

		Describe("Context menu copy/paste", [this]()
		{
			It("tag_type_info onto a prefab archetype", [this]() { CopyPaste(FVerseTagTypeInfo::StaticStruct(), ETarget::PrefabArchetype, /*bSingleTag*/ true); });
			It("tag_type_info onto a level component", [this]() { CopyPaste(FVerseTagTypeInfo::StaticStruct(), ETarget::PlainLevelComponent, /*bSingleTag*/ true); });
			It("tag_type_info_container onto a prefab archetype", [this]() { CopyPaste(FVerseTagTypeInfoContainer::StaticStruct(), ETarget::PrefabArchetype, /*bSingleTag*/ false); });
			It("tag_type_info_container onto a level component", [this]() { CopyPaste(FVerseTagTypeInfoContainer::StaticStruct(), ETarget::PlainLevelComponent, /*bSingleTag*/ false); });
			It("tag_instance_container onto a prefab archetype", [this]() { CopyPaste(FVerseTagInstanceContainer::StaticStruct(), ETarget::PrefabArchetype, /*bSingleTag*/ false); });
			It("tag_instance_container onto a level component", [this]() { CopyPaste(FVerseTagInstanceContainer::StaticStruct(), ETarget::PlainLevelComponent, /*bSingleTag*/ false); });

			It("pastes across tag property types", [this]()
			{
				if (!SrcComp || !PlainComp)
				{
					return;
				}
				TSharedPtr<IVerseTagHolder> SrcHolder = MakeSingleHolder(MakeHandle(SrcComp, FVerseTagInstanceContainer::StaticStruct()), FVerseTagInstanceContainer::StaticStruct());
				TSharedPtr<IVerseTagHolder> DstHolder = MakeSingleHolder(MakeHandle(PlainComp, FVerseTagTypeInfoContainer::StaticStruct()), FVerseTagTypeInfoContainer::StaticStruct());
				if (!SrcHolder || !DstHolder)
				{
					return;
				}
				SrcHolder->AddTag(FVerseTagTypeInfo(TagClass));

				TestTrue(TEXT("Paste applies"), Clipboard::PasteTagTypesFromText({ DstHolder }, ExportOf(SrcHolder)));
				TestTrue(TEXT("Destination holds the pasted tag"), HasOnlyTag(DstHolder, TagClass));
			});

			It("copies and pastes through the clipboard", [this]()
			{
				if (!SrcComp || !PlainComp)
				{
					return;
				}
				TSharedPtr<IVerseTagHolder> SrcHolder = MakeSingleHolder(MakeHandle(SrcComp, FVerseTagInstanceContainer::StaticStruct()), FVerseTagInstanceContainer::StaticStruct());
				TSharedPtr<IVerseTagHolder> DstHolder = MakeSingleHolder(MakeHandle(PlainComp, FVerseTagInstanceContainer::StaticStruct()), FVerseTagInstanceContainer::StaticStruct());
				TSharedPtr<IVerseTagHolder> EmptyTagHolder = MakeSingleHolder(MakeHandle(SrcComp, FVerseTagTypeInfo::StaticStruct()), FVerseTagTypeInfo::StaticStruct());
				if (!SrcHolder || !DstHolder || !EmptyTagHolder)
				{
					return;
				}
				// Clipboard sync tools such as remote desktop hold or rewrite the Windows clipboard; this case needs it to itself.
				const FString Probe = FString::Printf(TEXT("TagPropertyPaste %s"), *FGuid::NewGuid().ToString());
				FPlatformApplicationMisc::ClipboardCopy(*Probe);
				FString ProbeReadback;
				FPlatformApplicationMisc::ClipboardPaste(ProbeReadback);
				if (ProbeReadback != Probe)
				{
					AddInfo(TEXT("Skipped, the OS clipboard is not available to this process."));
					return;
				}
				SrcHolder->AddTag(FVerseTagTypeInfo(TagClass));

				Clipboard::CopyTagTypes({ SrcHolder });
				TestTrue(TEXT("Clipboard names a tag type"), Clipboard::CanPasteTagTypes());
				TestTrue(TEXT("Paste applies"), Clipboard::PasteTagTypes({ DstHolder }));
				TestTrue(TEXT("Destination holds the pasted tag"), HasOnlyTag(DstHolder, TagClass));

				// An unset tag_type_info copies as an empty list rather than leaving the previous clipboard in place.
				Clipboard::CopyTagTypes({ EmptyTagHolder });
				FString Text;
				FPropertyEditorClipboard::ClipboardPaste(Text);
				TArray<FVerseTagTypeInfo> TagTypes;
				TestTrue(TEXT("Clipboard holds tag text"), Clipboard::ParseTagTypes(Text, TagTypes));
				TestEqual(TEXT("Clipboard holds no tag types"), TagTypes.Num(), 0);
			});

			It("pasting onto a populated container adds to it", [this]()
			{
				if (!SrcComp || !PlainComp)
				{
					return;
				}
				TSharedPtr<IVerseTagHolder> SrcHolder = MakeSingleHolder(MakeHandle(SrcComp, FVerseTagInstanceContainer::StaticStruct()), FVerseTagInstanceContainer::StaticStruct());
				TSharedPtr<IVerseTagHolder> DstHolder = MakeSingleHolder(MakeHandle(PlainComp, FVerseTagInstanceContainer::StaticStruct()), FVerseTagInstanceContainer::StaticStruct());
				if (!SrcHolder || !DstHolder)
				{
					return;
				}
				const FVerseTagTypeInfo Ducati(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass());
				SrcHolder->AddTag(FVerseTagTypeInfo(TagClass));
				SrcHolder->AddTag(Ducati);
				DstHolder->AddTag(Ducati);

				TestTrue(TEXT("Paste applies"), Clipboard::PasteTagTypesFromText({ DstHolder }, ExportOf(SrcHolder)));
				TestEqual(TEXT("Destination holds both tags"), NumTags(DstHolder), 2);
				TestTrue(TEXT("Destination gained the missing tag"), DstHolder->ContainsTag(FVerseTagTypeInfo(TagClass)));
				TestTrue(TEXT("Destination kept its own tag"), DstHolder->ContainsTag(Ducati));
			});

			It("an empty copy is not pasteable and leaves the destination untouched", [this]()
			{
				if (!SrcComp || !PlainComp)
				{
					return;
				}
				TSharedPtr<IVerseTagHolder> EmptyHolder = MakeSingleHolder(MakeHandle(SrcComp, FVerseTagInstanceContainer::StaticStruct()), FVerseTagInstanceContainer::StaticStruct());
				TSharedPtr<IVerseTagHolder> DstHolder = MakeSingleHolder(MakeHandle(PlainComp, FVerseTagInstanceContainer::StaticStruct()), FVerseTagInstanceContainer::StaticStruct());
				if (!EmptyHolder || !DstHolder)
				{
					return;
				}
				DstHolder->AddTag(FVerseTagTypeInfo(TagClass));

				const FString Text = ExportOf(EmptyHolder);
				TArray<FVerseTagTypeInfo> Parsed;
				TestTrue(TEXT("An empty tag list is tag text"), Clipboard::ParseTagTypes(Text, Parsed) && Parsed.IsEmpty());
				TestFalse(TEXT("Paste is refused"), Clipboard::PasteTagTypesFromText({ DstHolder }, Text));
				TestTrue(TEXT("Destination keeps its tag"), HasOnlyTag(DstHolder, TagClass));
			});

			It("a clipboard naming several tags is not pasteable onto a tag_type_info", [this]()
			{
				if (!PlainComp)
				{
					return;
				}
				TSharedPtr<IVerseTagHolder> DstHolder = MakeSingleHolder(MakeHandle(PlainComp, FVerseTagTypeInfo::StaticStruct()), FVerseTagTypeInfo::StaticStruct());
				if (!DstHolder)
				{
					return;
				}
				const FString Text = Clipboard::ExportTagTypes({ FVerseTagTypeInfo(TagClass), FVerseTagTypeInfo(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()) });

				TestFalse(TEXT("Paste onto a single tag is refused"), Clipboard::PasteTagTypesFromText({ DstHolder }, Text, /*bSingleTag*/ true));
				TestEqual(TEXT("Destination is untouched"), NumTags(DstHolder), 0);
			});

			It("abstract tag types in the clipboard are not pasted", [this]()
			{
				if (!PlainComp)
				{
					return;
				}
				TSharedPtr<IVerseTagHolder> DstHolder = MakeSingleHolder(MakeHandle(PlainComp, FVerseTagInstanceContainer::StaticStruct()), FVerseTagInstanceContainer::StaticStruct());
				if (!DstHolder)
				{
					return;
				}
				UClass* AbstractTagClass = verse::verse_tags_test_tag_vehicle_car::StaticClass();
				TestTrue(TEXT("Fixture tag is abstract"), AbstractTagClass->HasAnyClassFlags(CLASS_Abstract));
				const FString Text = FString::Printf(TEXT("(Tags=(\"%s\",\"%s\"))"), *AbstractTagClass->GetPathName(), *TagClass->GetPathName());

				TestTrue(TEXT("Paste applies"), Clipboard::PasteTagTypesFromText({ DstHolder }, Text));
				TestTrue(TEXT("Only the instantiable tag was pasted"), HasOnlyTag(DstHolder, TagClass));
			});

			It("a clipboard naming only tags that do not resolve leaves the destination untouched", [this]()
			{
				if (!PlainComp)
				{
					return;
				}
				TSharedPtr<IVerseTagHolder> DstHolder = MakeSingleHolder(MakeHandle(PlainComp, FVerseTagInstanceContainer::StaticStruct()), FVerseTagInstanceContainer::StaticStruct());
				if (!DstHolder)
				{
					return;
				}
				DstHolder->AddTag(FVerseTagTypeInfo(TagClass));
				TestEqual(TEXT("Destination starts populated"), NumTags(DstHolder), 1);
				for (const TCHAR* Text : { TEXT("(Tags=(\"/Script/NoSuchModule.no_such_tag\"))"), TEXT("(Tags=foo)") })
				{
					TArray<FVerseTagTypeInfo> Parsed;
					TestTrue(TEXT("Envelope is tag text naming no tag type"), Clipboard::ParseTagTypes(Text, Parsed) && Parsed.IsEmpty());
					TestFalse(TEXT("Paste is refused"), Clipboard::PasteTagTypesFromText({ DstHolder }, Text));
					TestTrue(TEXT("Destination keeps its tag"), HasOnlyTag(DstHolder, TagClass));
				}
			});
		});

		Describe("Clipboard text", [this]()
		{
			It("parses the details-panel export of each tag property type", [this]()
			{
				// Text copied before these Copy actions existed, or by a category copy, is the generic struct export.
				if (!SrcComp)
				{
					return;
				}
				for (const UScriptStruct* Struct : { FVerseTagTypeInfo::StaticStruct(), FVerseTagTypeInfoContainer::StaticStruct(), FVerseTagInstanceContainer::StaticStruct() })
				{
					TSharedPtr<IPropertyHandle> Handle = MakeHandle(SrcComp, Struct);
					TSharedPtr<IVerseTagHolder> Holder = MakeSingleHolder(Handle, Struct);
					if (!Holder)
					{
						return;
					}
					TArray<FVerseTagTypeInfo> TagTypes;
					TArray<FString> Dropped;
					if (Struct == FVerseTagTypeInfo::StaticStruct())
					{
						FString UnsetText;
						Handle->GetValueAsFormattedString(UnsetText, PPF_Copy);
						TestTrue(TEXT("An unset tag_type_info exports as tag text naming nothing"), Clipboard::ParseTagTypes(UnsetText, TagTypes, &Dropped) && TagTypes.IsEmpty() && Dropped.IsEmpty());
					}
					Holder->AddTag(FVerseTagTypeInfo(TagClass));

					FString Text;
					TestEqual(FString::Printf(TEXT("%s exports"), *Struct->GetName()), Handle->GetValueAsFormattedString(Text, PPF_Copy), FPropertyAccess::Success);

					TestTrue(FString::Printf(TEXT("%s export parses"), *Struct->GetName()), Clipboard::ParseTagTypes(Text, TagTypes, &Dropped));
					TestTrue(FString::Printf(TEXT("%s export names the tag's class"), *Struct->GetName()), TagTypes.Num() == 1 && TagTypes[0].GetInternalType().Get() == TagClass);
					TestTrue(FString::Printf(TEXT("%s export drops nothing"), *Struct->GetName()), Dropped.IsEmpty());
				}
			});

			It("round-trips its own format", [this]()
			{
				const FVerseTagTypeInfo Saab(TagClass);
				const FVerseTagTypeInfo Ducati(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass());
				TArray<FVerseTagTypeInfo> TagTypes;
				TestTrue(TEXT("Parses"), Clipboard::ParseTagTypes(Clipboard::ExportTagTypes({ Saab, Ducati }), TagTypes));
				TestEqual(TEXT("Two tag types"), TagTypes.Num(), 2);
				TestTrue(TEXT("Contains saab"), TagTypes.Contains(Saab));
				TestTrue(TEXT("Contains ducati"), TagTypes.Contains(Ducati));

				TestTrue(TEXT("An empty envelope is tag text"), Clipboard::ParseTagTypes(Clipboard::ExportTagTypes({}), TagTypes));
				TestEqual(TEXT("An empty envelope names no tag types"), TagTypes.Num(), 0);
			});

			It("rejects text that is not a single tag property", [this]()
			{
				if (!SrcComp)
				{
					return;
				}
				TArray<FVerseTagTypeInfo> TagTypes;
				TestFalse(TEXT("Unrelated text"), Clipboard::ParseTagTypes(TEXT("(X=1.0,Y=2.0)"), TagTypes));
				TestFalse(TEXT("A bare tag path"), Clipboard::ParseTagTypes(TagClass->GetPathName(), TagTypes));
				TestFalse(TEXT("Truncated text"), Clipboard::ParseTagTypes(FString::Printf(TEXT("(Tags=(\"%s\")"), *TagClass->GetPathName()), TagTypes));
				TestFalse(TEXT("A closing parenthesis before the opening one"), Clipboard::ParseTagTypes(TEXT("(Tags=),Other=1)"), TagTypes));
				TestFalse(TEXT("An unclosed quote"), Clipboard::ParseTagTypes(TEXT("(Tags=(\"/A))"), TagTypes));

				// A whole-object export carrying two tag properties, built from the real export of each.
				TSharedPtr<IPropertyHandle> ContainerHandle = MakeHandle(SrcComp, FVerseTagTypeInfoContainer::StaticStruct());
				TSharedPtr<IPropertyHandle> InstancesHandle = MakeHandle(SrcComp, FVerseTagInstanceContainer::StaticStruct());
				TSharedPtr<IVerseTagHolder> ContainerHolder = MakeSingleHolder(ContainerHandle, FVerseTagTypeInfoContainer::StaticStruct());
				TSharedPtr<IVerseTagHolder> InstancesHolder = MakeSingleHolder(InstancesHandle, FVerseTagInstanceContainer::StaticStruct());
				if (!ContainerHolder || !InstancesHolder)
				{
					return;
				}
				ContainerHolder->AddTag(FVerseTagTypeInfo(TagClass));
				InstancesHolder->AddTag(FVerseTagTypeInfo(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()));
				FString ContainerText;
				FString InstancesText;
				ContainerHandle->GetValueAsFormattedString(ContainerText, PPF_Copy);
				InstancesHandle->GetValueAsFormattedString(InstancesText, PPF_Copy);
				const FString ObjectText = FString::Printf(TEXT("(PasteTagTypeInfoContainer=%s,PasteTagInstanceContainer=%s)"), *ContainerText, *InstancesText);
				TestFalse(TEXT("A two-property object export"), Clipboard::ParseTagTypes(ObjectText, TagTypes));
			});
		});

		Describe("Generic property text paste", [this]()
		{
			It("tag_instance_container survives a whole-value paste onto a level tag_component", [this]()
			{
				// The category and whole-object paste path: one index-less ValueSet on the struct, fanned into the overridable map.
				if (!World)
				{
					return;
				}
				verse::entity* EntityA = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("TagPasteGenericA")));
				verse::entity* EntityB = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("TagPasteGenericB")));
				verse::tag_component* CompA = UE::SceneGraphAPI::CreateComponent<verse::tag_component>(EntityA);
				verse::tag_component* CompB = UE::SceneGraphAPI::CreateComponent<verse::tag_component>(EntityB);
				if (!TestNotNull(TEXT("tag_component A"), CompA) || !TestNotNull(TEXT("tag_component B"), CompB))
				{
					return;
				}
				TSharedPtr<IPropertyHandle> SrcHandle = MakeHandle(CompA, FVerseTagInstanceContainer::StaticStruct());
				TSharedPtr<IPropertyHandle> DstHandle = MakeHandle(CompB, FVerseTagInstanceContainer::StaticStruct());
				TSharedPtr<IVerseTagHolder> SrcHolder = MakeSingleHolder(SrcHandle, FVerseTagInstanceContainer::StaticStruct());
				if (!SrcHolder || !DstHandle)
				{
					return;
				}
				SrcHolder->AddTag(FVerseTagTypeInfo(TagClass));

				FString Text;
				TestEqual(TEXT("Export succeeds"), SrcHandle->GetValueAsFormattedString(Text, PPF_Copy), FPropertyAccess::Success);
				TestEqual(TEXT("Import succeeds"), DstHandle->SetValueFromFormattedString(Text, EPropertyValueSetFlags::InstanceObjects), FPropertyAccess::Success);

				TSharedPtr<IVerseTagHolder> DstHolder = MakeSingleHolder(DstHandle, FVerseTagInstanceContainer::StaticStruct());
				if (DstHolder)
				{
					TestTrue(TEXT("Destination holds the tag type"), HasOnlyTag(DstHolder, TagClass));
				}
				TestEqual(TEXT("Generic paste keeps class default object references"), TagInstancesOwnedBy(CompB).Num(), 0);
			});
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
