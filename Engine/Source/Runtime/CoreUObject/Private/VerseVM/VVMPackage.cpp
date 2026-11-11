// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMPackage.h"
#include "Containers/AnsiString.h"
#include "Containers/UnrealString.h"
#include "Containers/Utf8String.h"
#include "Templates/Casts.h"
#include "UObject/CoreRedirects.h"
#include "UObject/Package.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/Inline/VVMPackageInline.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMEngineEnvironment.h"
#include "VerseVM/VVMGlobalProgram.h"
#include "VerseVM/VVMMutableArray.h"
#include "VerseVM/VVMPackageName.h"
#include "VerseVM/VVMProgram.h"
#include "VerseVM/VVMRef.h"
#include "VerseVM/VVMSession.h"
#include "VerseVM/VVMTupleType.h"
#include "VerseVM/VVMVerse.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseEnum.h"
#include "VerseVM/VVMVerseStruct.h"
#include "VerseVM/VVMWeakCellMap.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VPackage);
TGlobalTrivialEmergentTypePtr<&VPackage::StaticCppClassInfo> VPackage::GlobalTrivialEmergentType;

VPackage::VPackage(FAllocationContext Context, VUniqueString* InName, VUniqueString* InRootPath, uint32 Capacity)
	: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
	, Name(Context, InName)
	, RootPath(Context, InRootPath)
	, Definitions(Context, Capacity)
{
}

VPackage::~VPackage()
{
	ResetRedirects();
}

void VPackage::RecordCells(FAllocationContext Context)
{
	Context.RecordCell(this);
	Context.RecordCell(Definitions.NameAndValues.Get());
}

template <typename TVisitor>
void VPackage::VisitReferencesImpl(TVisitor& Visitor)
{
	if (FVersionedDigest* DigestVariant = DigestVariants[(int)EDigestVariant::PublicAndEpicInternal].GetPtrOrNull())
	{
		Visitor.Visit(DigestVariant->Code, TEXT("PublicAndEpicInternalDigest.Code"));
	}
	if (FVersionedDigest* DigestVariant = DigestVariants[(int)EDigestVariant::PublicOnly].GetPtrOrNull())
	{
		Visitor.Visit(DigestVariant->Code, TEXT("PublicOnlyDigest.Code"));
	}
	Visitor.Visit(Name, TEXT("Name"));
	Visitor.Visit(RootPath, TEXT("RootPath"));
	Visitor.Visit(Definitions, TEXT("Definitions"));
	Visitor.Visit(UsedImports, TEXT("UsedImports"));
	Visitor.Visit(SessionMaps, TEXT("SessionMaps"));
	Visitor.Visit(AssociatedUPackage, TEXT("AssociatedUPackage"));
}

void VPackage::ConductCensusImpl()
{
	FCellUniqueLock Lock(Mutex);
	for (auto It = WeakUsedTupleTypes.CreateIterator(); It; ++It)
	{
		if (!FHeap::IsMarked(*It))
		{
			It.RemoveCurrent();
		}
	}
}

void VPackage::SerializeLayout(FAllocationContext Context, VPackage*& This, FStructuredArchiveVisitor& Visitor)
{
	if (Visitor.IsLoading())
	{
		This = new (Context.Allocate(FHeap::DestructorAndCensusSpace, sizeof(VPackage))) VPackage(Context, nullptr, nullptr, 0);
	}
}

void VPackage::SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor)
{
	Visitor.Visit(Name, TEXT("Name"));
	Visitor.Visit(RootPath, TEXT("RootPath"));

	int32 ScratchNumDefinitions = Definitions.Num();
	Visitor.Visit(ScratchNumDefinitions, TEXT("NumDefinitions"));
	Visitor.VisitArray(TEXT("Definitions"), [this, Context, &Visitor, ScratchNumDefinitions] {
		for (int32 I = 0; I < ScratchNumDefinitions; ++I)
		{
			TPair<FUtf8String, VValue> Pair;
			if (!Visitor.IsLoading())
			{
				Pair.Key = Definitions.GetName(I).AsStringView();
				Pair.Value = Definitions.GetValue(I);
			}

			Visitor.Visit(Pair, TEXT(""));
			if (Visitor.IsLoading())
			{
				Definitions.AddValue(Context, VUniqueString::New(Context, Pair.Key), Pair.Value);
			}
		}
	});

	// We need to serialize the imports and register used types so that the interpreter can look up
	// the shapes of blueprint-generated classes at runtime.
	Visitor.Visit(UsedImports, TEXT("UsedImports"));

	// Serialize SessionMaps inline so the refs are available to be registered now.
	int32 ScratchNumSessionMaps = SessionMaps ? SessionMaps->Num() : 0;
	Visitor.Visit(ScratchNumSessionMaps, TEXT("NumSessionMaps"));
	Visitor.VisitArray(TEXT("SessionMaps"), [this, Context, &Visitor, ScratchNumSessionMaps] {
		for (int32 I = 0; I < ScratchNumSessionMaps; ++I)
		{
			VValue SessionMap;
			if (!Visitor.IsLoading())
			{
				SessionMap = SessionMaps->GetValue(I);
			}

			Visitor.Visit(SessionMap, TEXT(""));
			if (Visitor.IsLoading())
			{
				AddSessionMap(Context, SessionMap.StaticCast<VRef>());
			}
		}
	});

	// Serialize used tuple types so a package loaded from cooked data can remove its tuple UStructs from them when it is unloaded.
	TArray<VTupleType*> ScratchUsedTupleTypes;
	if (!Visitor.IsLoading())
	{
		ForEachUsedTupleType(Context, [&ScratchUsedTupleTypes](VTupleType* UsedTupleType) {
			ScratchUsedTupleTypes.Add(UsedTupleType);
		});
	}
	int32 ScratchNumUsedTupleTypes = ScratchUsedTupleTypes.Num();
	Visitor.Visit(ScratchNumUsedTupleTypes, TEXT("NumUsedTupleTypes"));
	Visitor.VisitArray(TEXT("UsedTupleTypes"), [this, Context, &Visitor, &ScratchUsedTupleTypes, ScratchNumUsedTupleTypes] {
		for (int32 I = 0; I < ScratchNumUsedTupleTypes; ++I)
		{
			VCell* UsedTupleType = nullptr;
			if (!Visitor.IsLoading())
			{
				UsedTupleType = ScratchUsedTupleTypes[I];
			}

			Visitor.Visit(UsedTupleType, TEXT(""));
			if (Visitor.IsLoading())
			{
				NotifyUsedTupleType(Context, &UsedTupleType->StaticCast<VTupleType>());
			}
		}
	});

	if (Visitor.IsLoading())
	{
		GetOrCreateUPackage(Context);
		GlobalProgram->AddPackage(Context, *Name, *this);
	}
}

UPackage* VPackage::GetUPackage() const
{
	return Cast<UPackage>(AssociatedUPackage.Get().ExtractUObject());
}

UPackage* VPackage::GetOrCreateUPackage(FAllocationContext Context)
{
	UPackage* Package = GetUPackage();
	if (Package != nullptr)
	{
		return Package;
	}

	IEngineEnvironment* Environment = VerseVM::GetEngineEnvironment();
	ensure(Environment);
	FString UEPackageName = FString(Verse::Names::GetUPackagePath<UTF8CHAR>(GetName().AsStringView()));
	Package = Environment->CreateUPackage(Context, *UEPackageName);
	AssociatedUPackage.Set(Context, VValue(Package));
	return Package;
}

void VPackage::AddRedirect(FCoreRedirect&& Redirect)
{
	Redirects.Add(MoveTemp(Redirect));
}

void VPackage::ApplyRedirects()
{
	FCoreRedirects::AddRedirectList(Redirects, Name->AsString());
}

void VPackage::ResetRedirects()
{
	FCoreRedirects::RemoveRedirectList(Redirects, Name->AsString());
	Redirects.Empty();
}

void VPackage::NotifyUsedTupleType(FAllocationContext Context, VTupleType* TupleType)
{
	FCellUniqueLock Lock(Mutex);
	WeakUsedTupleTypes.Add(TupleType);
}

void VPackage::NotifyUsedImport(FAllocationContext Context, VNamedType* TypeWithImport)
{
	if (!UsedImports)
	{
		UsedImports.Set(Context, &VMutableArray::New(Context, 0, 8, EArrayType::VValue));
	}
	UsedImports->AddValue(Context, *TypeWithImport);
}

void VPackage::AddSessionMap(FAllocationContext Context, VRef& SessionMap)
{
	if (!SessionMaps)
	{
		SessionMaps.Set(Context, &VMutableArray::New(Context, 0, 8, EArrayType::VValue));
	}
	SessionMaps->AddValue(Context, SessionMap);
	FSession::GetSession().AddSessionMap(SessionMap);
}

void VPackage::ResetUETypes()
{
	if (UPackage* Package = GetUPackage())
	{
		TArray<UObject*> ToMakeDead;
		TArray<UVerseClass*> UhtClasses;
		TArray<UVerseStruct*> UhtStructs;
		TArray<UVerseEnum*> UhtEnums;

		// Classify which objects need to be renamed and which UHT based objects need to be reset.
		// The actual work is done outside of the ForEach call since it limits the things that can be done in the lambda.
		ForEachObjectWithPackage(Package, [&ToMakeDead, &UhtClasses, &UhtStructs, &UhtEnums](UObject* Object) {
			if (Names::HasVerseDeadPrefix(Object->GetName()))
			{
				// Ignore anything that is already marked dead
			}
			else if (UVerseClass* VerseClass = Cast<UVerseClass>(Object))
			{
				if (VerseClass->IsUHTNative())
				{
					UhtClasses.Add(VerseClass);
				}
				else
				{
					ToMakeDead.Add(Object);
				}
			}
			else if (UVerseStruct* VerseStruct = Cast<UVerseStruct>(Object))
			{
				if (VerseStruct->IsUHTNative())
				{
					UhtStructs.Add(VerseStruct);
				}
				else
				{
					ToMakeDead.Add(Object);
				}
			}
			else if (UVerseEnum* VerseEnum = Cast<UVerseEnum>(Object))
			{
				if (VerseEnum->IsUHTNative())
				{
					UhtEnums.Add(VerseEnum);
				}
				else
				{
					ToMakeDead.Add(Object);
				}
			}
			return true;
		});

		for (UObject* OldObject : ToMakeDead)
		{
			Verse::Names::MakeTypeDead(OldObject, GetTransientPackage());
		}

		for (UVerseClass* VerseClass : UhtClasses)
		{
			VerseClass->ResetUHTNative();
		}

		for (UVerseStruct* VerseStruct : UhtStructs)
		{
			VerseStruct->ResetUHTNative();
		}

		for (UVerseEnum* VerseEnum : UhtEnums)
		{
			VerseEnum->ResetUHTNative(*this);
		}

		ResetRedirects();
	}
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
